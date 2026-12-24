#include "BitPerfectAudioAdapter.hpp"

#include <core/coresettings.h>
#include <core/engine/audioloader.h>
#include <core/engine/dsp/dspregistry.h>
#include <core/engine/visualisationservice.h>
#include <core/internalcoresettings.h>
#include <core/player/playercontroller.h>
#include <core/track.h>
#include <utils/settings/settingsmanager.h>

#include "dsp/channelmatrixdsp.h"
#include "dsp/equalizerdsp.h"
#include "enginehandler.h"
#include "input/ffmpeg/ffmpeginput.h"
#include "input/taglibparser.h"
#include "outputs/qtaudio/qtaudiooutput.h"

#if defined(PICAUDIO_ENABLE_ALSA)
#include "outputs/alsa/alsaoutput.h"
#endif

#if defined(PICAUDIO_ENABLE_PIPEWIRE)
#include "outputs/pipewire/pipewireoutput.h"
#endif

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <iostream>
#include <mutex>

namespace adapters {

namespace {

struct PluginDspBridgeState {
  std::atomic<bool> active{true};
  std::mutex lifecycleMutex;
  PicAudioPluginHandle pluginHandle{nullptr};
  const PicAudioDspVtable *vtable{nullptr};
  std::vector<PicAudioDspInstance> liveInstances;

  void deactivate() {
    active.store(false, std::memory_order_release);
    std::lock_guard<std::mutex> lock(lifecycleMutex);
    if (vtable && vtable->destroy_instance) {
      for (auto *inst : liveInstances) {
        if (inst) {
          vtable->destroy_instance(pluginHandle, inst);
        }
      }
    }
    liveInstances.clear();
    vtable = nullptr;
    pluginHandle = nullptr;
  }
};

struct PluginCodecBridgeState {
  std::atomic<bool> active{true};
  std::mutex lifecycleMutex;
  PicAudioPluginHandle pluginHandle{nullptr};
  const PicAudioCodecVtable *vtable{nullptr};
};

} // namespace

struct BitPerfectAudioEngine::Impl {
  std::shared_ptr<PicAudioEngine::SettingsManager> settings;
  std::unique_ptr<PicAudioEngine::CoreSettings> coreSettings;
  std::shared_ptr<PicAudioEngine::AudioLoader> audioLoader;
  std::unique_ptr<PicAudioEngine::DspRegistry> dspRegistry;
  std::unique_ptr<PicAudioEngine::PlayerController> playerController;
  std::unique_ptr<PicAudioEngine::EngineHandler> engineHandler;
  PicAudioEngine::VisualisationSessionPtr visSession;

  std::string currentFilePath;
  PicAudioEngine::Track currentTrack;
  std::function<void()> endOfTrackCallback;
  AudioBufferCallback audioBufferCallback;

  std::string activeBackend{"Linux PipeWire Lock-Free Client"};
  std::string activeDevice{"System Default Output"};
  uint32_t bufferLatencyMs{50};
  bool bitPerfectExclusive{true};
  std::atomic<float> currentAudioLevel{0.0f};

  // Equalizer state
  bool eqEnabled{true};
  int eqMode{0}; // 0: Graphic, 1: Parametric
  float eqPreampGain{0.0f};
  size_t eqBandCount{10};
  std::string eqPreset{"Flat"};
  std::vector<float> eqBands{10, 0.0f};
  std::vector<core::PeqFilterBand> peqBands;
  int dspRoutingOrder{0};
  bool dspMasterEnabled{true};

  // Channel Matrix state (8x8)
  int channelPreset{0};
  uint8_t outputChannels{2};
  float channelMatrix[8][8]{};

  // ReplayGain state
  int replayGainMode{3};
  float replayGainTaggedPreamp{0.0f};
  float replayGainUntaggedPreamp{0.0f};
  bool truePeakLimiter{true};

  // Crossfade & Gapless
  bool crossfadeEnabled{false};
  float crossfadeDurationSec{2.0f};
  int crossfadeCurve{0};
  bool gaplessEnabled{true};
  int ditherMode{1};

  // Stable DSP instance IDs
  static constexpr uint64_t kEqualizerInstanceId = 1001;
  static constexpr uint64_t kChannelMatrixInstanceId = 1002;

  uint64_t dspSettingsRevision{0};
  std::array<std::atomic<float>, 8> channelLevels{};
  mutable std::vector<float> smoothedBands;
  mutable std::mutex visBandsMutex;

  // Registered plugin DSP & codec entries
  struct PluginDspEntry {
    QString id;
    QString name;
    uint64_t instanceId{0};
    std::shared_ptr<PluginDspBridgeState> state;
    bool enabled{true};
  };
  std::vector<PluginDspEntry> pluginDsps;
  uint64_t nextPluginDspInstanceId{2000};
  std::vector<std::pair<std::string, std::shared_ptr<PluginCodecBridgeState>>>
      registeredCodecs;

  Impl() {
    for (int r = 0; r < 8; ++r) {
      for (int c = 0; c < 8; ++c) {
        channelMatrix[r][c] = (r == c) ? 1.0f : 0.0f;
      }
    }
    for (auto &lvl : channelLevels) {
      lvl.store(0.0f, std::memory_order_relaxed);
    }
  }

  [[nodiscard]] QByteArray serializeEqSettings() const {
    QJsonObject root;
    root[QStringLiteral("bypassed")] = !eqEnabled;
    root[QStringLiteral("preampDb")] = static_cast<double>(eqPreampGain);
    root[QStringLiteral("mode")] = eqMode;
    root[QStringLiteral("bandCount")] = static_cast<int>(eqBandCount);
    root[QStringLiteral("preset")] = QString::fromStdString(eqPreset);
    QJsonArray bands;
    for (float g : eqBands) {
      bands.append(static_cast<double>(g));
    }
    root[QStringLiteral("bands")] = bands;

    QJsonArray filters;
    for (const auto &b : peqBands) {
      QJsonObject obj;
      obj[QStringLiteral("type")] = static_cast<int>(b.type);
      obj[QStringLiteral("freq")] = static_cast<double>(b.frequency);
      obj[QStringLiteral("gain")] = static_cast<double>(b.gainDb);
      obj[QStringLiteral("q")] = static_cast<double>(b.q);
      obj[QStringLiteral("enabled")] = b.enabled;
      filters.append(obj);
    }
    root[QStringLiteral("filters")] = filters;

    return QJsonDocument(root).toJson(QJsonDocument::Compact);
  }

  [[nodiscard]] QByteArray serializeChannelMatrixSettings() const {
    QJsonObject root;
    root[QStringLiteral("bypassed")] = false;
    root[QStringLiteral("preset")] = channelPreset;
    root[QStringLiteral("inChannels")] = 2;
    root[QStringLiteral("outChannels")] = static_cast<int>(outputChannels);
    QJsonArray rows;
    for (int r = 0; r < 8; ++r) {
      QJsonArray row;
      for (int c = 0; c < 8; ++c) {
        row.append(static_cast<double>(channelMatrix[r][c]));
      }
      rows.append(row);
    }
    root[QStringLiteral("matrix")] = rows;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
  }

  [[nodiscard]] PicAudioEngine::Engine::DspChains buildDspChains() const {
    PicAudioEngine::Engine::DspDefinition eqDef;
    eqDef.id = QStringLiteral("equalizer");
    eqDef.name = QStringLiteral("Parametric Equalizer");
    eqDef.instanceId = kEqualizerInstanceId;
    eqDef.hasSettings = true;
    eqDef.enabled = eqEnabled && dspMasterEnabled;
    eqDef.settings = serializeEqSettings();

    PicAudioEngine::Engine::DspDefinition matrixDef;
    matrixDef.id = QStringLiteral("channel_matrix");
    matrixDef.name = QStringLiteral("Channel Matrix");
    matrixDef.instanceId = kChannelMatrixInstanceId;
    matrixDef.hasSettings = true;
    matrixDef.enabled = dspMasterEnabled;
    matrixDef.settings = serializeChannelMatrixSettings();

    PicAudioEngine::Engine::DspChains chains;
    if (dspRoutingOrder == 0) {
      chains.masterChain.push_back(eqDef);
      chains.masterChain.push_back(matrixDef);
    } else {
      chains.masterChain.push_back(matrixDef);
      chains.masterChain.push_back(eqDef);
    }
    for (const auto &pDsp : pluginDsps) {
      PicAudioEngine::Engine::DspDefinition pDef;
      pDef.id = pDsp.id;
      pDef.name = pDsp.name;
      pDef.instanceId = pDsp.instanceId;
      pDef.hasSettings = false;
      pDef.enabled = dspMasterEnabled && pDsp.enabled;
      chains.masterChain.push_back(pDef);
    }
    return chains;
  }

  void applyDspChain() {
    if (!engineHandler) {
      return;
    }
    engineHandler->setDspChain(buildDspChains(),
                               QStringLiteral("PicAudio Master Chain"));
  }

  void dispatchLiveEqUpdate() {
    if (!engineHandler) {
      return;
    }
    PicAudioEngine::Engine::LiveDspSettingsUpdate update;
    update.scope = PicAudioEngine::Engine::DspChainScope::Master;
    update.instanceId = kEqualizerInstanceId;
    update.settings = serializeEqSettings();
    update.revision = ++dspSettingsRevision;
    engineHandler->updateLiveDspSettings(update);
  }

  void dispatchLiveMatrixUpdate() {
    if (!engineHandler) {
      return;
    }
    PicAudioEngine::Engine::LiveDspSettingsUpdate update;
    update.scope = PicAudioEngine::Engine::DspChainScope::Master;
    update.instanceId = kChannelMatrixInstanceId;
    update.settings = serializeChannelMatrixSettings();
    update.revision = ++dspSettingsRevision;
    engineHandler->updateLiveDspSettings(update);
  }
};

BitPerfectAudioEngine::BitPerfectAudioEngine()
    : m_impl(std::make_unique<Impl>()) {}

BitPerfectAudioEngine::~BitPerfectAudioEngine() {
  if (m_impl && m_impl->playerController) {
    m_impl->playerController->stop();
  }
}

bool BitPerfectAudioEngine::initialize(uint32_t sampleRate, uint8_t channels) {
  (void)sampleRate;
  (void)channels;

  QString configDir =
      QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
  QDir{}.mkpath(configDir);
  QString settingsFile = configDir + QStringLiteral("/engine_settings.ini");

  m_impl->settings =
      std::make_shared<PicAudioEngine::SettingsManager>(settingsFile);
  m_impl->coreSettings =
      std::make_unique<PicAudioEngine::CoreSettings>(m_impl->settings.get());

  m_impl->audioLoader = std::make_shared<PicAudioEngine::AudioLoader>();
  m_impl->dspRegistry = std::make_unique<PicAudioEngine::DspRegistry>();

  // Register Native In-Process FFmpeg Decoder supporting FLAC, WAV, MP3, AAC,
  // OGG, Opus, ALAC, DSD
  m_impl->audioLoader->addDecoder(
      QStringLiteral("FFmpeg"),
      []() { return std::make_unique<PicAudioEngine::FFmpegDecoder>(); }, 1000);

  // Register Readers for metadata and audio probing
  m_impl->audioLoader->addReader(
      QStringLiteral("TagLib"),
      []() { return std::make_unique<PicAudioEngine::TagLibReader>(); }, 100);
  m_impl->audioLoader->addReader(
      QStringLiteral("FFmpeg"),
      []() { return std::make_unique<PicAudioEngine::FFmpegReader>(); }, 1000);

  // Initialize PlayerController and EngineHandler
  m_impl->playerController = std::make_unique<PicAudioEngine::PlayerController>(
      m_impl->settings.get(), nullptr);
  m_impl->engineHandler = std::make_unique<PicAudioEngine::EngineHandler>(
      m_impl->audioLoader, m_impl->playerController.get(),
      m_impl->settings.get(), m_impl->dspRegistry.get());

  // Register Hardware Outputs
#if defined(PICAUDIO_ENABLE_PIPEWIRE)
  m_impl->engineHandler->addOutput(
      QStringLiteral("Linux PipeWire Lock-Free Client"), []() {
        return std::make_unique<PicAudioEngine::Pipewire::PipeWireOutput>();
      });
  m_impl->engineHandler->addOutput(QStringLiteral("PipeWire"), []() {
    return std::make_unique<PicAudioEngine::Pipewire::PipeWireOutput>();
  });
#endif

#if defined(PICAUDIO_ENABLE_ALSA)
  m_impl->engineHandler->addOutput(
      QStringLiteral("ALSA Direct Hardware (hw:)"),
      []() { return std::make_unique<PicAudioEngine::Alsa::AlsaOutput>(); });
  m_impl->engineHandler->addOutput(QStringLiteral("ALSA"), []() {
    return std::make_unique<PicAudioEngine::Alsa::AlsaOutput>();
  });
#endif

  m_impl->engineHandler->addOutput(
      QStringLiteral("Qt Multimedia Audio Sink"),
      []() { return std::make_unique<PicAudioEngine::QtAudioOutput>(); });
  m_impl->engineHandler->addOutput(
      QStringLiteral("System Default Output"),
      []() { return std::make_unique<PicAudioEngine::QtAudioOutput>(); });

  // Default audio output backend selection
#if defined(PICAUDIO_ENABLE_PIPEWIRE)
  const QString defaultBackend =
      QStringLiteral("Linux PipeWire Lock-Free Client");
#elif defined(PICAUDIO_ENABLE_ALSA)
  const QString defaultBackend = QStringLiteral("ALSA Direct Hardware (hw:)");
#else
  const QString defaultBackend = QStringLiteral("Qt Multimedia Audio Sink");
#endif
  m_impl->activeBackend = defaultBackend.toStdString();
  m_impl->activeDevice = "default";
  m_impl->settings->set<PicAudioEngine::Settings::Core::AudioOutput>(
      defaultBackend + QStringLiteral("|default"));

  // Initialise output wiring & signal relays
  m_impl->engineHandler->setup();

  // Initialize and attach native DSP master chain
  m_impl->applyDspChain();

  // Create pull-based visualisation session
  if (auto *vs = m_impl->engineHandler->visualisationService()) {
    m_impl->visSession = vs->createSession();
  }

  // Connect EngineHandler level & PCM hooks
  QObject::connect(
      m_impl->engineHandler.get(), &PicAudioEngine::EngineHandler::levelReady,
      [this](const PicAudioEngine::LevelFrame &frame) {
        float lvl = (frame.channelCount > 0) ? frame.rms[0] : 0.0f;
        m_impl->currentAudioLevel.store(lvl, std::memory_order_relaxed);
        for (int i = 0; i < 8; ++i) {
          float chLvl = (i < frame.channelCount)
                            ? frame.rms[static_cast<size_t>(i)]
                            : 0.0f;
          m_impl->channelLevels[static_cast<size_t>(i)].store(
              chLvl, std::memory_order_relaxed);
        }
      });

  QObject::connect(
      m_impl->engineHandler.get(), &PicAudioEngine::EngineHandler::pcmReady,
      [this](const PicAudioEngine::PcmFrame &frame) {
        if (m_impl->audioBufferCallback && frame.frameCount > 0) {
          m_impl->audioBufferCallback(
              frame.samples.data(), static_cast<size_t>(frame.frameCount),
              static_cast<uint32_t>(frame.format.sampleRate()),
              static_cast<uint8_t>(frame.format.channelCount()));
        }
      });

  QObject::connect(
      m_impl->engineHandler.get(),
      &PicAudioEngine::EngineHandler::trackBoundaryReached,
      [this](const PicAudioEngine::Engine::AboutToFinishContext &) {
        if (m_impl->endOfTrackCallback) {
          m_impl->endOfTrackCallback();
        }
      });

  return true;
}

bool BitPerfectAudioEngine::load(const std::string &filePath) {
  return load(filePath, 0, 0);
}

bool BitPerfectAudioEngine::supportsNativeVirtualTracks() const { return true; }

bool BitPerfectAudioEngine::load(const std::string &filePath,
                                 uint64_t startTimeMs, uint64_t durationMs) {
  if (!m_impl || !m_impl->playerController) {
    return false;
  }

  std::string physicalPath = filePath;
  auto cuePos = physicalPath.find("#cue:");
  const bool isCueTrack = (cuePos != std::string::npos);
  if (isCueTrack) {
    physicalPath = physicalPath.substr(0, cuePos);
  }

  m_impl->currentFilePath = filePath;
  PicAudioEngine::Track track{QString::fromStdString(physicalPath)};

  // Read metadata & audio specs via AudioLoader readers (with automatic fallback)
  if (!m_impl->audioLoader->readTrackMetadata(track)) {
    std::cerr << "[BitPerfectAudioAdapter] Warning: failed to probe track metadata via AudioLoader.\n";
  }

  if (isCueTrack || startTimeMs > 0) {
    track.setOffset(startTimeMs);
    if (durationMs > 0) {
      track.setDuration(durationMs);
    } else if (track.duration() > startTimeMs) {
      track.setDuration(track.duration() - startTimeMs);
    }
  }

  m_impl->currentTrack = track;
  m_impl->playerController->changeCurrentTrack(track);
  return true;
}

bool BitPerfectAudioEngine::play() {
  if (!m_impl || !m_impl->playerController) {
    return false;
  }
  m_impl->playerController->play();
  return true;
}

bool BitPerfectAudioEngine::pause() {
  if (!m_impl || !m_impl->playerController) {
    return false;
  }
  m_impl->playerController->pause();
  return true;
}

bool BitPerfectAudioEngine::stop() {
  if (!m_impl || !m_impl->playerController) {
    return false;
  }
  m_impl->playerController->stop();
  return true;
}

bool BitPerfectAudioEngine::seek(uint64_t positionMs) {
  if (!m_impl || !m_impl->playerController) {
    return false;
  }
  m_impl->playerController->seek(positionMs);
  return true;
}

void BitPerfectAudioEngine::setVolume(float volume) {
  if (!m_impl || !m_impl->settings) {
    return;
  }
  double vol = static_cast<double>(std::clamp(volume, 0.0f, 1.0f));
  m_impl->settings->set<PicAudioEngine::Settings::Core::OutputVolume>(vol);
}

float BitPerfectAudioEngine::getVolume() const {
  if (!m_impl || !m_impl->settings) {
    return 1.0f;
  }
  double vol =
      m_impl->settings->value<PicAudioEngine::Settings::Core::OutputVolume>();
  return static_cast<float>(std::clamp(vol, 0.0, 1.0));
}

uint64_t BitPerfectAudioEngine::getPositionMs() const {
  if (!m_impl || !m_impl->playerController) {
    return 0;
  }
  return m_impl->playerController->currentPosition();
}

uint64_t BitPerfectAudioEngine::getDurationMs() const {
  if (!m_impl) {
    return 0;
  }
  return static_cast<uint64_t>(m_impl->currentTrack.duration());
}

bool BitPerfectAudioEngine::isPlaying() const {
  if (!m_impl || !m_impl->playerController) {
    return false;
  }
  return m_impl->playerController->playState() ==
         PicAudioEngine::Player::PlayState::Playing;
}

core::AudioStreamInfo BitPerfectAudioEngine::getStreamInfo() const {
  core::AudioStreamInfo info;
  if (!m_impl || !m_impl->playerController) {
    return info;
  }
  const auto outInfo = m_impl->playerController->playbackOutputInfo();
  info.sampleRate =
      outInfo.format.sampleRate() > 0 ? outInfo.format.sampleRate() : 44100;
  info.channels =
      outInfo.format.channelCount() > 0 ? outInfo.format.channelCount() : 2;
  info.bitDepth =
      outInfo.format.bitdepth() > 0 ? outInfo.format.bitdepth() : 16;
  info.bitrate = m_impl->playerController->bitrate();
  QString dec = m_impl->playerController->decoder();
  info.codec = dec.isEmpty() ? "FLAC / PCM" : dec.toStdString();
  info.isBitPerfect = true;
  return info;
}

void BitPerfectAudioEngine::setEndOfTrackCallback(
    std::function<void()> callback) {
  if (m_impl) {
    m_impl->endOfTrackCallback = std::move(callback);
  }
}

void BitPerfectAudioEngine::setAudioBufferCallback(
    AudioBufferCallback callback) {
  if (m_impl) {
    m_impl->audioBufferCallback = std::move(callback);
  }
}

void BitPerfectAudioEngine::setPlaybackRate(float rate) { (void)rate; }

float BitPerfectAudioEngine::getPlaybackRate() const { return 1.0f; }

std::vector<float>
BitPerfectAudioEngine::getFrequencyBands(size_t bandCount) const {
  if (!m_impl || !m_impl->visSession || bandCount == 0) {
    return std::vector<float>(bandCount, 0.0f);
  }

  PicAudioEngine::VisualisationSession::SpectrumWindow spec;
  const uint64_t nowMs = m_impl->visSession->currentTimeMs();
  constexpr int fftSize = 2048;

  std::vector<float> bands(bandCount, 0.0f);
  bool hasSpectrum = false;

  if (m_impl->visSession->getSpectrumWindowEndingAt(spec, nowMs, fftSize) &&
      !spec.magnitudes.empty()) {
    hasSpectrum = true;
    const size_t totalBins = static_cast<size_t>(spec.binCount());
    const float sampleRate =
        spec.sampleRate > 0 ? static_cast<float>(spec.sampleRate) : 48000.0f;
    const float nyquist = sampleRate * 0.5f;
    const float minFreq = 25.0f;
    const float maxFreq = std::min(19500.0f, nyquist);
    const float hzPerBin = sampleRate / static_cast<float>(fftSize);
    const float logSpan = std::log(maxFreq / minFreq);

    for (size_t i = 0; i < bandCount; ++i) {
      const float f0 = minFreq * std::exp(logSpan * static_cast<float>(i) /
                                          static_cast<float>(bandCount));
      const float f1 = minFreq * std::exp(logSpan * static_cast<float>(i + 1) /
                                          static_cast<float>(bandCount));

      size_t startBin = static_cast<size_t>(std::floor(f0 / hzPerBin));
      size_t endBin = static_cast<size_t>(std::ceil(f1 / hzPerBin));
      startBin = std::clamp(startBin, size_t{1}, totalBins - 1);
      endBin = std::clamp(endBin, startBin + 1, totalBins);

      // Blend peak and RMS energy per band for punchy yet smooth bars
      float peakVal = 0.0f;
      double sumSq = 0.0;
      for (size_t b = startBin; b < endBin; ++b) {
        const float m = spec.magnitudes[b];
        if (m > peakVal) {
          peakVal = m;
        }
        sumSq += static_cast<double>(m) * static_cast<double>(m);
      }
      const float rmsVal = static_cast<float>(
          std::sqrt(sumSq / static_cast<double>(endBin - startBin)));
      const float mag = 0.65f * peakVal + 0.35f * rmsVal;

      // Convert to dB (-60 dB floor) with mild perceptual high-frequency tilt
      const float db = 20.0f * std::log10(std::max(mag, 1e-4f));
      const float tiltDb =
          (static_cast<float>(i) / static_cast<float>(std::max<size_t>(1, bandCount - 1))) *
          6.0f;
      const float normalized =
          std::clamp((db + tiltDb + 60.0f) / 60.0f, 0.0f, 1.0f);
      bands[i] = normalized;
    }
  }

  // Smooth attack/decay envelope (UI pull thread only)
  std::lock_guard<std::mutex> lock(m_impl->visBandsMutex);
  if (m_impl->smoothedBands.size() != bandCount) {
    m_impl->smoothedBands.assign(bandCount, 0.0f);
  }
  for (size_t i = 0; i < bandCount; ++i) {
    const float target = hasSpectrum ? bands[i] : 0.0f;
    const float prev = m_impl->smoothedBands[i];
    const float alpha = (target >= prev) ? 0.68f : 0.18f;
    float next = prev + (target - prev) * alpha;
    if (next < 0.001f) {
      next = 0.0f;
    }
    m_impl->smoothedBands[i] = next;
    bands[i] = next;
  }

  return bands;
}

std::vector<float>
BitPerfectAudioEngine::getWaveformSamples(size_t sampleCount) const {
  if (!m_impl || !m_impl->visSession || sampleCount == 0) {
    return std::vector<float>(sampleCount, 0.0f);
  }

  PicAudioEngine::VisualisationSession::PcmWindow pcm;
  uint64_t nowMs = m_impl->visSession->currentTimeMs();

  if (m_impl->visSession->getPcmWindowEndingAt(pcm, nowMs, 50)) {
    if (!pcm.samples.empty()) {
      std::vector<float> samples(sampleCount, 0.0f);
      size_t step = std::max<size_t>(1, pcm.samples.size() / sampleCount);
      for (size_t i = 0; i < sampleCount && (i * step) < pcm.samples.size();
           ++i) {
        samples[i] = std::clamp(pcm.samples[i * step], -1.0f, 1.0f);
      }
      return samples;
    }
  }

  return std::vector<float>(sampleCount, 0.0f);
}

float BitPerfectAudioEngine::getAudioLevel() const {
  if (!m_impl) {
    return 0.0f;
  }
  return m_impl->currentAudioLevel.load(std::memory_order_relaxed);
}

void BitPerfectAudioEngine::setAudioBackend(const std::string &backend) {
  if (!m_impl) {
    return;
  }
  m_impl->activeBackend = backend;
  if (m_impl->engineHandler) {
    QString be = backend.empty()
                     ? QStringLiteral("Linux PipeWire Lock-Free Client")
                     : QString::fromStdString(backend);
    QString dev = m_impl->activeDevice.empty()
                      ? QStringLiteral("default")
                      : QString::fromStdString(m_impl->activeDevice);
    PicAudioEngine::Engine::OutputProfileRequest req{be, dev};
    req.chain = m_impl->buildDspChains();
    req.dspPreset = QStringLiteral("PicAudio Master Chain");
    m_impl->engineHandler->applyOutputProfile(req);
    if (m_impl->settings) {
      using namespace Qt::StringLiterals;
      m_impl->settings->set<PicAudioEngine::Settings::Core::AudioOutput>(
          be + u"|"_s + dev);
    }
  }
}

std::string BitPerfectAudioEngine::getAudioBackend() const {
  return m_impl ? m_impl->activeBackend : "";
}

void BitPerfectAudioEngine::setAudioDevice(const std::string &deviceId) {
  if (!m_impl) {
    return;
  }
  m_impl->activeDevice = deviceId;
  if (m_impl->engineHandler) {
    QString be = m_impl->activeBackend.empty()
                     ? QStringLiteral("Linux PipeWire Lock-Free Client")
                     : QString::fromStdString(m_impl->activeBackend);
    QString dev = deviceId.empty() ? QStringLiteral("default")
                                   : QString::fromStdString(deviceId);
    PicAudioEngine::Engine::OutputProfileRequest req{be, dev};
    req.chain = m_impl->buildDspChains();
    req.dspPreset = QStringLiteral("PicAudio Master Chain");
    m_impl->engineHandler->applyOutputProfile(req);
    if (m_impl->settings) {
      using namespace Qt::StringLiterals;
      m_impl->settings->set<PicAudioEngine::Settings::Core::AudioOutput>(
          be + u"|"_s + dev);
    }
  }
}

std::string BitPerfectAudioEngine::getAudioDevice() const {
  return m_impl ? m_impl->activeDevice : "";
}

std::vector<core::IAudioEnginePort::DeviceInfo>
BitPerfectAudioEngine::getAvailableDevices(const std::string &backend) const {
  std::vector<DeviceInfo> result;
  if (!m_impl || !m_impl->engineHandler) {
    return result;
  }

  QString be = backend.empty() ? QString::fromStdString(m_impl->activeBackend)
                               : QString::fromStdString(backend);
  auto devs = m_impl->engineHandler->getOutputDevices(be);
  for (const auto &d : devs) {
    result.push_back(DeviceInfo{d.name.toStdString(), d.name.toStdString(),
                                d.desc.toStdString(), d.name == "default"});
  }

  if (result.empty()) {
    result.push_back(
        DeviceInfo{"default", "Default Device", "System Default Output", true});
  }
  return result;
}

void BitPerfectAudioEngine::setBufferLatencyMs(uint32_t ms) {
  if (m_impl) {
    m_impl->bufferLatencyMs = ms;
    if (m_impl->settings) {
      m_impl->settings->fileSet(QStringLiteral("ALSA/BufferLength"),
                                static_cast<int>(ms));
    }
  }
}

uint32_t BitPerfectAudioEngine::getBufferLatencyMs() const {
  return m_impl ? m_impl->bufferLatencyMs : 50;
}

void BitPerfectAudioEngine::setBitPerfectExclusive(bool exclusive) {
  if (m_impl) {
    m_impl->bitPerfectExclusive = exclusive;
  }
}

bool BitPerfectAudioEngine::isBitPerfectExclusive() const {
  return m_impl ? m_impl->bitPerfectExclusive : true;
}

uint64_t BitPerfectAudioEngine::getXrunCount() const { return 0; }

void BitPerfectAudioEngine::setChannelMatrixCoefficient(size_t outCh,
                                                        size_t inCh,
                                                        float gain) {
  if (m_impl && outCh < 8 && inCh < 8) {
    m_impl->channelMatrix[outCh][inCh] = gain;
    m_impl->channelPreset = 5; // Custom
    m_impl->dispatchLiveMatrixUpdate();
  }
}

float BitPerfectAudioEngine::getChannelMatrixCoefficient(size_t outCh,
                                                         size_t inCh) const {
  if (m_impl && outCh < 8 && inCh < 8) {
    return m_impl->channelMatrix[outCh][inCh];
  }
  return (outCh == inCh) ? 1.0f : 0.0f;
}

void BitPerfectAudioEngine::setChannelMatrixPreset(int preset) {
  if (!m_impl) {
    return;
  }
  m_impl->channelPreset = preset;
  for (int r = 0; r < 8; ++r) {
    for (int c = 0; c < 8; ++c) {
      m_impl->channelMatrix[r][c] = 0.0f;
    }
  }

  switch (preset) {
  case 0: // Passthrough
    for (int i = 0; i < 8; ++i) {
      m_impl->channelMatrix[i][i] = 1.0f;
    }
    m_impl->outputChannels = 2;
    break;
  case 1: // DownmixToStereo (ITU-R BS.775)
    m_impl->outputChannels = 2;
    m_impl->channelMatrix[0][0] = 0.4142f; // FL
    m_impl->channelMatrix[1][1] = 0.4142f; // FR
    m_impl->channelMatrix[0][2] = 0.2929f; // FC -> L
    m_impl->channelMatrix[1][2] = 0.2929f; // FC -> R
    m_impl->channelMatrix[0][4] = 0.2929f; // RL -> L
    m_impl->channelMatrix[1][5] = 0.2929f; // RR -> R
    break;
  case 2: // DownmixToMono
    m_impl->outputChannels = 1;
    m_impl->channelMatrix[0][0] = 0.5f;
    m_impl->channelMatrix[0][1] = 0.5f;
    break;
  case 3: // UpmixTo51
    m_impl->outputChannels = 6;
    m_impl->channelMatrix[0][0] = 1.0f;
    m_impl->channelMatrix[1][1] = 1.0f;
    m_impl->channelMatrix[2][0] = 0.5f;
    m_impl->channelMatrix[2][1] = 0.5f;
    m_impl->channelMatrix[3][0] = 0.3f;
    m_impl->channelMatrix[3][1] = 0.3f;
    m_impl->channelMatrix[4][0] = 0.7f;
    m_impl->channelMatrix[5][1] = 0.7f;
    break;
  case 4: // UpmixTo71
    m_impl->outputChannels = 8;
    for (int i = 0; i < 8; ++i) {
      m_impl->channelMatrix[i][i % 2] = 0.7f;
    }
    break;
  default:
    break;
  }

  m_impl->applyDspChain();
}

int BitPerfectAudioEngine::getChannelMatrixPreset() const {
  return m_impl ? m_impl->channelPreset : 0;
}

void BitPerfectAudioEngine::normalizeChannelMatrix() {
  if (!m_impl) {
    return;
  }
  for (int r = 0; r < 8; ++r) {
    float sum = 0.0f;
    for (int c = 0; c < 8; ++c) {
      sum += std::abs(m_impl->channelMatrix[r][c]);
    }
    if (sum > 1.0f) {
      for (int c = 0; c < 8; ++c) {
        m_impl->channelMatrix[r][c] /= sum;
      }
    }
  }
  m_impl->dispatchLiveMatrixUpdate();
}

std::vector<float> BitPerfectAudioEngine::getChannelLevels() const {
  std::vector<float> levels(8, 0.0f);
  if (m_impl) {
    for (size_t i = 0; i < 8; ++i) {
      levels[i] = m_impl->channelLevels[i].load(std::memory_order_relaxed);
    }
  }
  return levels;
}

void BitPerfectAudioEngine::setOutputChannelCount(uint8_t channels) {
  if (m_impl) {
    m_impl->outputChannels = std::clamp(channels, uint8_t{1}, uint8_t{8});
    m_impl->applyDspChain();
  }
}

uint8_t BitPerfectAudioEngine::getOutputChannelCount() const {
  return m_impl ? m_impl->outputChannels : 2;
}

std::string BitPerfectAudioEngine::getSerializedChannelMatrix() const {
  if (!m_impl) {
    return "{}";
  }
  return m_impl->serializeChannelMatrixSettings().toStdString();
}

bool BitPerfectAudioEngine::setSerializedChannelMatrix(
    const std::string &json) {
  if (!m_impl) {
    return false;
  }
  QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(json));
  if (!doc.isObject()) {
    return false;
  }
  QJsonObject root = doc.object();
  if (root.contains("preset")) {
    m_impl->channelPreset = root["preset"].toInt();
  }
  if (root.contains("outputChannels")) {
    m_impl->outputChannels =
        static_cast<uint8_t>(root["outputChannels"].toInt());
  } else if (root.contains("outChannels")) {
    m_impl->outputChannels = static_cast<uint8_t>(root["outChannels"].toInt());
  }
  if (root.contains("matrix")) {
    QJsonArray rows = root["matrix"].toArray();
    for (int r = 0; r < 8 && r < rows.size(); ++r) {
      QJsonArray row = rows[r].toArray();
      for (int c = 0; c < 8 && c < row.size(); ++c) {
        m_impl->channelMatrix[r][c] = static_cast<float>(row[c].toDouble());
      }
    }
  }
  m_impl->applyDspChain();
  return true;
}

void BitPerfectAudioEngine::setEqBandGain(size_t bandIndex, float gainDb) {
  if (m_impl && bandIndex < m_impl->eqBands.size()) {
    m_impl->eqBands[bandIndex] = gainDb;
    m_impl->eqPreset = "Custom";
    m_impl->dispatchLiveEqUpdate();
  }
}

float BitPerfectAudioEngine::getEqBandGain(size_t bandIndex) const {
  if (m_impl && bandIndex < m_impl->eqBands.size()) {
    return m_impl->eqBands[bandIndex];
  }
  return 0.0f;
}

void BitPerfectAudioEngine::setEqBandGains(const std::vector<float> &gains) {
  if (m_impl) {
    m_impl->eqBands = gains;
    bool isAllFlat = std::all_of(gains.begin(), gains.end(),
                                 [](float g) { return std::abs(g) < 0.001f; });
    m_impl->eqPreset = isAllFlat ? "Flat" : "Custom";
    m_impl->dispatchLiveEqUpdate();
  }
}

std::vector<float> BitPerfectAudioEngine::getEqBandGains() const {
  return m_impl ? m_impl->eqBands : std::vector<float>{};
}

void BitPerfectAudioEngine::setEqPreampGain(float gainDb) {
  if (m_impl) {
    m_impl->eqPreampGain = gainDb;
    m_impl->dispatchLiveEqUpdate();
  }
}

float BitPerfectAudioEngine::getEqPreampGain() const {
  return m_impl ? m_impl->eqPreampGain : 0.0f;
}

void BitPerfectAudioEngine::setEqEnabled(bool enabled) {
  if (m_impl) {
    m_impl->eqEnabled = enabled;
    m_impl->applyDspChain();
  }
}

bool BitPerfectAudioEngine::isEqEnabled() const {
  return m_impl ? m_impl->eqEnabled : false;
}

void BitPerfectAudioEngine::setEqPreset(const std::string &preset) {
  if (!m_impl) {
    return;
  }
  m_impl->eqPreset = preset;
  m_impl->eqBands = PicAudioEngine::EqualizerDsp::presetGains(
      QString::fromStdString(preset), m_impl->eqBandCount);
  if (preset == "Flat") {
    m_impl->eqPreampGain = 0.0f;
  }
  m_impl->dispatchLiveEqUpdate();
}

std::string BitPerfectAudioEngine::getEqPreset() const {
  return m_impl ? m_impl->eqPreset : "Flat";
}

void BitPerfectAudioEngine::resetEq() {
  if (m_impl) {
    m_impl->eqPreampGain = 0.0f;
    m_impl->eqPreset = "Flat";
    m_impl->eqBands.assign(m_impl->eqBandCount, 0.0f);
    m_impl->dispatchLiveEqUpdate();
  }
}

void BitPerfectAudioEngine::setEqBandCount(size_t bandCount) {
  if (m_impl) {
    m_impl->eqBandCount = bandCount;
    if (m_impl->eqPreset != "Custom") {
      m_impl->eqBands = PicAudioEngine::EqualizerDsp::presetGains(
          QString::fromStdString(m_impl->eqPreset), bandCount);
    } else {
      m_impl->eqBands.resize(bandCount, 0.0f);
    }
    m_impl->applyDspChain();
  }
}

size_t BitPerfectAudioEngine::getEqBandCount() const {
  return m_impl ? m_impl->eqBandCount : 10;
}

std::vector<std::string>
BitPerfectAudioEngine::getEqBandFrequencyLabels() const {
  if (!m_impl) {
    return {};
  }
  auto qLabels = PicAudioEngine::EqualizerDsp::bandFrequencyLabelsForCount(
      m_impl->eqBandCount);
  std::vector<std::string> labels;
  labels.reserve(qLabels.size());
  for (const auto &lbl : qLabels) {
    labels.push_back(lbl.toStdString());
  }
  return labels;
}

void BitPerfectAudioEngine::setEqMode(int mode) {
  if (m_impl) {
    m_impl->eqMode = mode;
    m_impl->dispatchLiveEqUpdate();
  }
}

int BitPerfectAudioEngine::getEqMode() const {
  return m_impl ? m_impl->eqMode : 0;
}

void BitPerfectAudioEngine::setPeqBands(
    const std::vector<core::PeqFilterBand> &bands) {
  if (m_impl) {
    m_impl->peqBands = bands;
    m_impl->dispatchLiveEqUpdate();
  }
}

std::vector<core::PeqFilterBand> BitPerfectAudioEngine::getPeqBands() const {
  return m_impl ? m_impl->peqBands : std::vector<core::PeqFilterBand>{};
}

void BitPerfectAudioEngine::setDspRoutingOrder(int order) {
  if (m_impl) {
    m_impl->dspRoutingOrder = order;
    m_impl->applyDspChain();
  }
}

int BitPerfectAudioEngine::getDspRoutingOrder() const {
  return m_impl ? m_impl->dspRoutingOrder : 0;
}

void BitPerfectAudioEngine::setDspMasterEnabled(bool enabled) {
  if (m_impl) {
    m_impl->dspMasterEnabled = enabled;
    m_impl->applyDspChain();
  }
}

bool BitPerfectAudioEngine::isDspMasterEnabled() const {
  return m_impl ? m_impl->dspMasterEnabled : true;
}

void BitPerfectAudioEngine::setReplayGainMode(int mode) {
  if (m_impl) {
    m_impl->replayGainMode = mode;
    if (m_impl->settings) {
      m_impl->settings->set<PicAudioEngine::Settings::Core::RGMode>(mode);
    }
  }
}

int BitPerfectAudioEngine::getReplayGainMode() const {
  return m_impl ? m_impl->replayGainMode : 3;
}

void BitPerfectAudioEngine::setReplayGainPreamp(float taggedDb,
                                                float untaggedDb) {
  if (m_impl) {
    m_impl->replayGainTaggedPreamp = taggedDb;
    m_impl->replayGainUntaggedPreamp = untaggedDb;
    if (m_impl->settings) {
      m_impl->settings->set<PicAudioEngine::Settings::Core::RGPreAmp>(taggedDb);
      m_impl->settings->set<PicAudioEngine::Settings::Core::NonRGPreAmp>(
          untaggedDb);
    }
  }
}

void BitPerfectAudioEngine::setTruePeakLimiterEnabled(bool enabled) {
  if (m_impl) {
    m_impl->truePeakLimiter = enabled;
  }
}

bool BitPerfectAudioEngine::isTruePeakLimiterEnabled() const {
  return m_impl ? m_impl->truePeakLimiter : true;
}

void BitPerfectAudioEngine::setCurrentTrackReplayGain(
    bool hasGain, float trackGain, float trackPeak, float albumGain,
    float albumPeak, bool isAlbum) {
  (void)hasGain;
  (void)trackGain;
  (void)trackPeak;
  (void)albumGain;
  (void)albumPeak;
  (void)isAlbum;
}

void BitPerfectAudioEngine::setCrossfadeEnabled(bool enabled) {
  if (m_impl) {
    m_impl->crossfadeEnabled = enabled;
  }
}

bool BitPerfectAudioEngine::isCrossfadeEnabled() const {
  return m_impl ? m_impl->crossfadeEnabled : false;
}

void BitPerfectAudioEngine::setCrossfadeDurationSec(float sec) {
  if (m_impl) {
    m_impl->crossfadeDurationSec = sec;
  }
}

float BitPerfectAudioEngine::getCrossfadeDurationSec() const {
  return m_impl ? m_impl->crossfadeDurationSec : 2.0f;
}

void BitPerfectAudioEngine::setCrossfadeCurve(int curve) {
  if (m_impl) {
    m_impl->crossfadeCurve = curve;
  }
}

int BitPerfectAudioEngine::getCrossfadeCurve() const {
  return m_impl ? m_impl->crossfadeCurve : 0;
}

void BitPerfectAudioEngine::setGaplessEnabled(bool enabled) {
  if (m_impl) {
    m_impl->gaplessEnabled = enabled;
    if (m_impl->settings) {
      m_impl->settings->set<PicAudioEngine::Settings::Core::GaplessPlayback>(
          enabled);
    }
  }
}

bool BitPerfectAudioEngine::isGaplessEnabled() const {
  return m_impl ? m_impl->gaplessEnabled : true;
}

void BitPerfectAudioEngine::setDitherMode(int mode) {
  if (m_impl) {
    m_impl->ditherMode = mode;
    if (m_impl->settings) {
      m_impl->settings->set<PicAudioEngine::Settings::Core::OutputDither>(
          mode != 0);
    }
  }
}

int BitPerfectAudioEngine::getDitherMode() const {
  return m_impl ? m_impl->ditherMode : 1;
}

float BitPerfectAudioEngine::getBufferFillPercentage() const {
  return isPlaying() ? 100.0f : 0.0f;
}

std::string BitPerfectAudioEngine::getActiveDecoderName() const {
  return "FFmpeg";
}

namespace {

class PluginDspNode final : public PicAudioEngine::DspNode {
public:
  PluginDspNode(QString id, QString name,
                std::shared_ptr<PluginDspBridgeState> state)
      : m_id(std::move(id)), m_name(std::move(name)), m_state(std::move(state)) {
    if (m_state && m_state->active.load(std::memory_order_acquire)) {
      std::lock_guard<std::mutex> lock(m_state->lifecycleMutex);
      if (m_state->vtable && m_state->vtable->create_instance) {
        m_instance = m_state->vtable->create_instance(m_state->pluginHandle);
        if (m_instance) {
          m_state->liveInstances.push_back(m_instance);
        }
      }
    }
  }

  ~PluginDspNode() override {
    if (m_state && m_instance) {
      std::lock_guard<std::mutex> lock(m_state->lifecycleMutex);
      auto &live = m_state->liveInstances;
      auto it = std::find(live.begin(), live.end(), m_instance);
      if (it != live.end()) {
        live.erase(it);
        if (m_state->active.load(std::memory_order_acquire) &&
            m_state->vtable && m_state->vtable->destroy_instance) {
          m_state->vtable->destroy_instance(m_state->pluginHandle, m_instance);
        }
      }
    }
    m_instance = nullptr;
  }

  [[nodiscard]] QString name() const override { return m_name; }
  [[nodiscard]] QString id() const override { return m_id; }

  void prepare(const PicAudioEngine::AudioFormat &format) override {
    m_sampleRate =
        static_cast<uint32_t>(format.isValid() ? format.sampleRate() : 48000);
    m_channels =
        static_cast<uint32_t>(format.isValid() ? format.channelCount() : 2);
    // Pre-allocate scratch buffer here so process() never allocates on RT thread
    const size_t minSamples = static_cast<size_t>(std::max<uint32_t>(1, m_channels)) * 8192;
    if (m_scratchF32.size() < minSamples) {
      m_scratchF32.resize(minSamples, 0.0f);
    }
    if (m_state && m_state->active.load(std::memory_order_acquire) &&
        m_instance) {
      std::lock_guard<std::mutex> lock(m_state->lifecycleMutex);
      if (m_state->vtable && m_state->vtable->prepare) {
        m_state->vtable->prepare(m_instance, m_sampleRate, m_channels);
      }
    }
  }

  [[nodiscard]] PicAudioEngine::AudioFormat
  outputFormat(const PicAudioEngine::AudioFormat &input) const override {
    return input;
  }

  void reset() override {
    if (m_state && m_state->active.load(std::memory_order_acquire) &&
        m_instance) {
      std::lock_guard<std::mutex> lock(m_state->lifecycleMutex);
      if (m_state->vtable && m_state->vtable->reset) {
        m_state->vtable->reset(m_instance);
      }
    }
  }

  void process(PicAudioEngine::ProcessingBufferList &chunks) override {
    if (!isEnabled() || !m_instance || !m_state ||
        !m_state->active.load(std::memory_order_acquire)) {
      return;
    }
    const PicAudioDspVtable *vt = m_state->vtable;
    if (!vt || !vt->process_f32) {
      return;
    }

    const size_t chunkCount = chunks.count();
    for (size_t c = 0; c < chunkCount; ++c) {
      auto *buffer = chunks.item(c);
      if (!buffer || !buffer->isValid()) {
        continue;
      }
      auto span = buffer->data();
      if (span.empty()) {
        continue;
      }
      const uint32_t ch =
          static_cast<uint32_t>(std::max(1, buffer->format().channelCount()));
      const uint32_t sr =
          static_cast<uint32_t>(std::max(1, buffer->format().sampleRate()));
      const size_t totalFrames = static_cast<size_t>(std::max(0, buffer->frameCount()));
      const size_t maxBlockFrames =
          ch > 0 ? (m_scratchF32.size() / static_cast<size_t>(ch)) : 0;
      if (maxBlockFrames == 0) {
        continue;
      }

      size_t offsetFrames = 0;
      while (offsetFrames < totalFrames) {
        if (!m_state->active.load(std::memory_order_acquire)) {
          return;
        }
        const size_t blockFrames = std::min(maxBlockFrames, totalFrames - offsetFrames);
        const size_t blockSamples = blockFrames * static_cast<size_t>(ch);
        const size_t baseSample = offsetFrames * static_cast<size_t>(ch);
        for (size_t i = 0; i < blockSamples; ++i) {
          m_scratchF32[i] = static_cast<float>(span[baseSample + i]);
        }
        vt->process_f32(m_instance, m_scratchF32.data(), blockFrames, sr, ch);
        for (size_t i = 0; i < blockSamples; ++i) {
          span[baseSample + i] = static_cast<double>(m_scratchF32[i]);
        }
        offsetFrames += blockFrames;
      }
    }
  }

  [[nodiscard]] int latencyFrames() const override {
    if (m_state && m_state->active.load(std::memory_order_acquire) &&
        m_instance && m_state->vtable && m_state->vtable->get_latency_frames) {
      return std::max(
          0, static_cast<int>(m_state->vtable->get_latency_frames(m_instance)));
    }
    return 0;
  }

private:
  QString m_id;
  QString m_name;
  std::shared_ptr<PluginDspBridgeState> m_state;
  PicAudioDspInstance m_instance{nullptr};
  uint32_t m_sampleRate{48000};
  uint32_t m_channels{2};
  std::vector<float> m_scratchF32;
};

QStringList splitExtensionsCsv(const char *csv) {
  QStringList list;
  if (!csv) {
    return list;
  }
  const QString raw = QString::fromUtf8(csv);
  for (const auto &part : raw.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
    QString ext = part.trimmed().toLower();
    while (ext.startsWith(QLatin1Char('.'))) {
      ext.remove(0, 1);
    }
    if (!ext.isEmpty()) {
      list.append(ext);
    }
  }
  return list;
}

class PluginCodecDecoder final : public PicAudioEngine::AudioDecoder {
public:
  PluginCodecDecoder(PicAudioPluginHandle pluginHandle,
                     const PicAudioCodecVtable *vtable)
      : m_pluginHandle(pluginHandle), m_vtable(vtable) {}

  ~PluginCodecDecoder() override { stop(); }

  [[nodiscard]] QStringList extensions() const override {
    if (m_vtable && m_vtable->get_extensions) {
      return splitExtensionsCsv(m_vtable->get_extensions(m_pluginHandle));
    }
    return {};
  }

  [[nodiscard]] bool isSeekable() const override { return m_seekable; }
  [[nodiscard]] int bitrate() const override { return m_bitrate; }

  std::optional<PicAudioEngine::AudioFormat>
  init(const PicAudioEngine::AudioSource &source,
       const PicAudioEngine::Track & /*track*/,
       DecoderOptions /*options*/) override {
    stop();
    if (!m_vtable || !m_vtable->open || source.filepath.isEmpty()) {
      return std::nullopt;
    }

    PicAudioAudioFormat fmt{};
    fmt.struct_size = sizeof(PicAudioAudioFormat);
    const QByteArray utf8Path = source.filepath.toUtf8();
    m_stream = m_vtable->open(m_pluginHandle, utf8Path.constData(), &fmt);
    if (!m_stream || fmt.sample_rate == 0 || fmt.channels == 0) {
      stop();
      return std::nullopt;
    }

    m_seekable = (fmt.seekable != 0);
    m_bitrate = static_cast<int>(fmt.bitrate);
    m_format = PicAudioEngine::AudioFormat{
        PicAudioEngine::SampleFormat::F32,
        static_cast<int>(fmt.sample_rate),
        static_cast<int>(fmt.channels)};
    m_currentPosMs = 0;
    return m_format;
  }

  void stop() override {
    if (m_stream && m_vtable && m_vtable->close) {
      m_vtable->close(m_pluginHandle, m_stream);
    }
    m_stream = nullptr;
    m_format = {};
    m_seekable = false;
    m_currentPosMs = 0;
  }

  void seek(uint64_t pos) override {
    if (m_stream && m_vtable && m_vtable->seek && m_seekable) {
      if (m_vtable->seek(m_pluginHandle, m_stream, pos) != 0) {
        m_currentPosMs = pos;
      }
    }
  }

  ReadResult readAudio(size_t bytes) override {
    if (!m_stream || !m_vtable || !m_vtable->read_pcm_f32 ||
        !m_format.isValid()) {
      return ReadResult::endOfStream();
    }

    const size_t bytesPerFrame = static_cast<size_t>(m_format.bytesPerFrame());
    const size_t maxFrames =
        bytesPerFrame > 0 ? std::max<size_t>(1, bytes / bytesPerFrame) : 1024;
    const size_t sampleCount =
        maxFrames * static_cast<size_t>(m_format.channelCount());
    if (m_readScratch.size() < sampleCount) {
      m_readScratch.resize(sampleCount);
    }

    size_t framesRead = 0;
    const PicAudioCodecReadStatus status = m_vtable->read_pcm_f32(
        m_pluginHandle, m_stream, m_readScratch.data(), maxFrames, &framesRead);

    if (status == PICAUDIO_CODEC_ERROR) {
      return ReadResult::errorResult(QStringLiteral("Plugin codec read error"));
    }
    if (status == PICAUDIO_CODEC_EOF && framesRead == 0) {
      return ReadResult::endOfStream();
    }

    const uint64_t startMs = m_currentPosMs;
    const size_t byteCount = framesRead * bytesPerFrame;
    m_currentPosMs +=
        static_cast<uint64_t>(m_format.durationForFrames(static_cast<int>(framesRead)));

    auto *rawBytes = reinterpret_cast<const uint8_t *>(m_readScratch.data());
    return ReadResult::data(
        PicAudioEngine::AudioBuffer{rawBytes, byteCount, m_format, startMs});
  }

  PicAudioEngine::AudioBuffer readBuffer(size_t bytes) override {
    auto res = readAudio(bytes);
    return (res.status == ReadStatus::DecodedAudio) ? std::move(res.buffer)
                                                    : PicAudioEngine::AudioBuffer{};
  }

private:
  PicAudioPluginHandle m_pluginHandle{nullptr};
  const PicAudioCodecVtable *m_vtable{nullptr};
  PicAudioCodecStream m_stream{nullptr};
  PicAudioEngine::AudioFormat m_format;
  bool m_seekable{false};
  int m_bitrate{0};
  uint64_t m_currentPosMs{0};
  std::vector<float> m_readScratch;
};

class PluginCodecReader final : public PicAudioEngine::AudioReader {
public:
  PluginCodecReader(PicAudioPluginHandle pluginHandle,
                    const PicAudioCodecVtable *vtable)
      : m_pluginHandle(pluginHandle), m_vtable(vtable) {}

  [[nodiscard]] QStringList extensions() const override {
    if (m_vtable && m_vtable->get_extensions) {
      return splitExtensionsCsv(m_vtable->get_extensions(m_pluginHandle));
    }
    return {};
  }

  [[nodiscard]] bool canReadCover() const override { return false; }
  [[nodiscard]] bool canWriteMetaData() const override { return false; }

  [[nodiscard]] bool readTrack(const PicAudioEngine::AudioSource &source,
                               PicAudioEngine::Track &track) override {
    if (!m_vtable || !m_vtable->probe_metadata || source.filepath.isEmpty()) {
      return false;
    }

    PicAudioMetadataOutput meta{};
    meta.struct_size = sizeof(PicAudioMetadataOutput);
    const QByteArray utf8Path = source.filepath.toUtf8();
    if (m_vtable->probe_metadata(m_pluginHandle, utf8Path.constData(), &meta) ==
        0) {
      return false;
    }

    if (meta.title[0] != '\0')
      track.setTitle(QString::fromUtf8(meta.title));
    if (meta.artist[0] != '\0')
      track.setArtists({QString::fromUtf8(meta.artist)});
    if (meta.album[0] != '\0')
      track.setAlbum(QString::fromUtf8(meta.album));
    if (meta.album_artist[0] != '\0')
      track.setAlbumArtists({QString::fromUtf8(meta.album_artist)});
    if (meta.genre[0] != '\0')
      track.setGenres({QString::fromUtf8(meta.genre)});
    if (meta.codec[0] != '\0')
      track.setCodec(QString::fromUtf8(meta.codec));
    if (meta.year > 0)
      track.setYear(static_cast<int>(meta.year));
    if (meta.track_number > 0)
      track.setTrackNumber(QString::number(meta.track_number));
    if (meta.disc_number > 0)
      track.setDiscNumber(QString::number(meta.disc_number));
    if (meta.sample_rate > 0)
      track.setSampleRate(static_cast<int>(meta.sample_rate));
    if (meta.bitrate > 0)
      track.setBitrate(static_cast<int>(meta.bitrate));
    if (meta.bit_depth > 0)
      track.setBitDepth(static_cast<int>(meta.bit_depth));
    if (meta.channels > 0)
      track.setChannels(static_cast<int>(meta.channels));
    if (meta.duration_ms > 0)
      track.setDuration(meta.duration_ms);
    return true;
  }

private:
  PicAudioPluginHandle m_pluginHandle{nullptr};
  const PicAudioCodecVtable *m_vtable{nullptr};
};

} // namespace

bool BitPerfectAudioEngine::registerPluginDsp(
    PicAudioPluginHandle pluginHandle, const PicAudioDspVtable *vtable) {
  if (!m_impl || !m_impl->dspRegistry || !vtable || !vtable->dsp_id ||
      !vtable->process_f32) {
    return false;
  }

  const QString dspId = QString::fromUtf8(vtable->dsp_id);
  const QString dspName =
      vtable->dsp_name ? QString::fromUtf8(vtable->dsp_name) : dspId;

  auto state = std::make_shared<PluginDspBridgeState>();
  state->pluginHandle = pluginHandle;
  state->vtable = vtable;

  m_impl->dspRegistry->unregisterDsp(dspId);
  m_impl->dspRegistry->registerDsp(
      {.id = dspId,
       .name = dspName,
       .factory = [dspId, dspName, state]() {
         return std::make_unique<PluginDspNode>(dspId, dspName, state);
       }});

  auto it = std::find_if(m_impl->pluginDsps.begin(), m_impl->pluginDsps.end(),
                         [&dspId](const auto &e) { return e.id == dspId; });
  if (it == m_impl->pluginDsps.end()) {
    m_impl->pluginDsps.push_back(Impl::PluginDspEntry{
        .id = dspId,
        .name = dspName,
        .instanceId = m_impl->nextPluginDspInstanceId++,
        .state = state,
        .enabled = true});
  } else {
    if (it->state) {
      it->state->deactivate();
    }
    it->state = state;
    it->enabled = true;
  }

  m_impl->applyDspChain();
  return true;
}

void BitPerfectAudioEngine::unregisterPluginDsp(const std::string &dspId) {
  if (!m_impl || !m_impl->dspRegistry) {
    return;
  }
  const QString qId = QString::fromStdString(dspId);
  for (auto &entry : m_impl->pluginDsps) {
    if (entry.id == qId && entry.state) {
      entry.state->deactivate();
    }
  }
  std::erase_if(m_impl->pluginDsps,
                [&qId](const auto &e) { return e.id == qId; });
  m_impl->dspRegistry->unregisterDsp(qId);
  m_impl->applyDspChain();
}

bool BitPerfectAudioEngine::registerPluginCodec(
    const std::string &codecId, PicAudioPluginHandle pluginHandle,
    const PicAudioCodecVtable *vtable) {
  if (!m_impl || !m_impl->audioLoader || !vtable || !vtable->open ||
      !vtable->read_pcm_f32 || !vtable->get_extensions) {
    return false;
  }

  const QString name = QString::fromStdString(codecId);
  auto state = std::make_shared<PluginCodecBridgeState>();
  state->pluginHandle = pluginHandle;
  state->vtable = vtable;

  // Lower priority number (50) lets custom codec plugins handle their formats
  m_impl->audioLoader->addDecoder(
      name,
      [state]() -> std::unique_ptr<PicAudioEngine::AudioDecoder> {
        if (!state->active.load(std::memory_order_acquire)) {
          return nullptr;
        }
        return std::make_unique<PluginCodecDecoder>(state->pluginHandle,
                                                    state->vtable);
      },
      50);
  if (vtable->probe_metadata) {
    m_impl->audioLoader->addReader(
        name,
        [state]() -> std::unique_ptr<PicAudioEngine::AudioReader> {
          if (!state->active.load(std::memory_order_acquire)) {
            return nullptr;
          }
          return std::make_unique<PluginCodecReader>(state->pluginHandle,
                                                     state->vtable);
        },
        50);
  }
  m_impl->audioLoader->setDecoderEnabled(name, true);
  m_impl->audioLoader->setReaderEnabled(name, true);
  m_impl->registeredCodecs.emplace_back(codecId, state);
  return true;
}

void BitPerfectAudioEngine::unregisterPluginCodec(const std::string &codecId) {
  if (!m_impl || !m_impl->audioLoader) {
    return;
  }
  const QString name = QString::fromStdString(codecId);
  m_impl->audioLoader->setDecoderEnabled(name, false);
  m_impl->audioLoader->setReaderEnabled(name, false);
  for (auto &pair : m_impl->registeredCodecs) {
    if (pair.first == codecId && pair.second) {
      pair.second->active.store(false, std::memory_order_release);
      std::lock_guard<std::mutex> lock(pair.second->lifecycleMutex);
      pair.second->vtable = nullptr;
      pair.second->pluginHandle = nullptr;
    }
  }
  std::erase_if(m_impl->registeredCodecs,
                [&codecId](const auto &p) { return p.first == codecId; });
}

PicAudioEngine::EngineHandler *BitPerfectAudioEngine::engineHandler() const {
  return m_impl ? m_impl->engineHandler.get() : nullptr;
}

PicAudioEngine::PlayerController *
BitPerfectAudioEngine::playerController() const {
  return m_impl ? m_impl->playerController.get() : nullptr;
}

} // namespace adapters
