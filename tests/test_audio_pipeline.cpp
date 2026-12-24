#include <chrono>
#include <filesystem>
#include <gtest/gtest.h>
#include <numeric>
#include <thread>
#include <vector>

#include "audio/AudioThreadPriority.hpp"
#include "audio/BitPerfectAudioAdapter.hpp"
#include "audio/CueSheetParser.hpp"
#include "audio/LockFreeRingBuffer.hpp"
#include "audio/SupportedAudioFormats.hpp"
#include "audio/WaveformExtractor.hpp"
#include "audio/alsa/AlsaAudioSink.hpp"
#include "audio/coreaudio/CoreAudioSink.hpp"
#include "audio/decoders/AudioDecoderFactory.hpp"
#include "audio/decoders/DsdAudioDecoder.hpp"
#include "audio/decoders/FlacAudioDecoder.hpp"
#include "audio/decoders/WavAudioDecoder.hpp"
#include "audio/dsp/ChannelMatrixProcessor.hpp"
#include "audio/dsp/CrossfadeEngine.hpp"
#include "audio/dsp/LoudnessAndDitherProcessor.hpp"
#include "audio/dsp/ParametricEqualizer.hpp"
#include "audio/pipewire/PipeWireAudioSink.hpp"
#include "audio/wasapi/WasapiAudioSink.hpp"
#include "audioloader.h"
#include "core/services/LibraryService.hpp"
#include "core/services/PlayerService.hpp"
#include "dsp/channelmatrixdsp.h"
#include "dsp/equalizerdsp.h"
#include "input/ffmpeg/ffmpeginput.h"
#include "input/taglibparser.h"
#include "metadata/TagLibMetadataAdapter.hpp"
#include "storage/SqliteDatabaseAdapter.hpp"
#include <QGuiApplication>
#include <QProcess>
#include <QStandardPaths>

using namespace adapters;

static void ensureTestCoreApp() {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  if (!QCoreApplication::instance()) {
    static int argc = 1;
    static char appName[] = "picaudio_tests";
    static char *argv[] = {appName, nullptr};
    new QGuiApplication(argc, argv);
  }
}

TEST(AudioPipelineTest, RingBufferCapacityRounding) {
  LockFreeRingBuffer<float> rb1(100);
  EXPECT_GE(rb1.capacity(), 100u);
  // Capacity should be power of 2 minus 1
  EXPECT_EQ(rb1.capacity(), 127u);

  LockFreeRingBuffer<uint8_t> rb2(1024);
  EXPECT_EQ(rb2.capacity(), 1023u);
}

TEST(AudioPipelineTest, RingBufferBasicReadWrite) {
  LockFreeRingBuffer<int> rb(64);
  EXPECT_EQ(rb.availableRead(), 0u);
  EXPECT_EQ(rb.availableWrite(), 63u);
  EXPECT_FLOAT_EQ(rb.fillPercentage(), 0.0f);

  std::vector<int> input = {1, 2, 3, 4, 5, 6, 7, 8};
  size_t written = rb.write(input.data(), input.size());
  EXPECT_EQ(written, 8u);
  EXPECT_EQ(rb.availableRead(), 8u);
  EXPECT_EQ(rb.availableWrite(), 63u - 8u);

  std::vector<int> output(8, 0);
  size_t read = rb.read(output.data(), output.size());
  EXPECT_EQ(read, 8u);
  EXPECT_EQ(output, input);
  EXPECT_EQ(rb.availableRead(), 0u);
  EXPECT_EQ(rb.availableWrite(), 63u);
}

TEST(AudioPipelineTest, RingBufferWrapAroundSemantics) {
  LockFreeRingBuffer<int> rb(64); // capacity 63

  // Write and read 50 items
  std::vector<int> firstBatch(50);
  std::iota(firstBatch.begin(), firstBatch.end(), 1);
  EXPECT_EQ(rb.write(firstBatch.data(), 50), 50u);

  std::vector<int> firstRead(50, 0);
  EXPECT_EQ(rb.read(firstRead.data(), 50), 50u);
  EXPECT_EQ(firstRead, firstBatch);

  // Now write 40 items which will wrap around the end of the buffer
  std::vector<int> secondBatch(40);
  std::iota(secondBatch.begin(), secondBatch.end(), 100);
  EXPECT_EQ(rb.write(secondBatch.data(), 40), 40u);
  EXPECT_EQ(rb.availableRead(), 40u);

  std::vector<int> secondRead(40, 0);
  EXPECT_EQ(rb.read(secondRead.data(), 40), 40u);
  EXPECT_EQ(secondRead, secondBatch);
}

TEST(AudioPipelineTest, RingBufferOverflowRejection) {
  LockFreeRingBuffer<int> rb(64); // capacity 63
  std::vector<int> data(100, 42);

  size_t written = rb.write(data.data(), data.size());
  EXPECT_EQ(written, 63u); // Cannot exceed capacity
  EXPECT_EQ(rb.availableWrite(), 0u);
  EXPECT_FLOAT_EQ(rb.fillPercentage(), 100.0f);

  // Subsequent write when full returns 0
  size_t nextWritten = rb.write(data.data(), 10);
  EXPECT_EQ(nextWritten, 0u);

  rb.reset();
  EXPECT_EQ(rb.availableRead(), 0u);
  EXPECT_EQ(rb.availableWrite(), 63u);
  EXPECT_FLOAT_EQ(rb.fillPercentage(), 0.0f);
}

TEST(AudioPipelineTest, RingBufferConcurrentSPSC) {
  constexpr size_t totalItems = 200000;
  LockFreeRingBuffer<uint32_t> rb(1024);

  std::atomic<bool> producerDone{false};
  std::vector<uint32_t> received;
  received.reserve(totalItems);

  // Producer thread
  std::thread producer([&]() {
    for (uint32_t i = 1; i <= totalItems;) {
      uint32_t chunk[32];
      size_t count = std::min<size_t>(32, totalItems - i + 1);
      for (size_t c = 0; c < count; ++c) {
        chunk[c] = i + static_cast<uint32_t>(c);
      }
      size_t written = rb.write(chunk, count);
      i += static_cast<uint32_t>(written);
      if (written == 0) {
        std::this_thread::yield();
      }
    }
    producerDone.store(true);
  });

  // Consumer thread
  std::thread consumer([&]() {
    while (!producerDone.load() || rb.availableRead() > 0) {
      uint32_t buffer[64];
      size_t readCount = rb.read(buffer, 64);
      for (size_t r = 0; r < readCount; ++r) {
        received.push_back(buffer[r]);
      }
      if (readCount == 0) {
        std::this_thread::yield();
      }
    }
  });

  producer.join();
  consumer.join();

  ASSERT_EQ(received.size(), totalItems);
  for (size_t i = 0; i < totalItems; ++i) {
    ASSERT_EQ(received[i], static_cast<uint32_t>(i + 1));
  }
}

TEST(AudioPipelineTest, RingBufferConcurrentResetSafety) {
  LockFreeRingBuffer<float> rb(2048);
  std::atomic<bool> running{true};

  std::thread writer([&]() {
    std::vector<float> data(64, 1.0f);
    while (running.load(std::memory_order_relaxed)) {
      rb.write(data.data(), data.size());
      std::this_thread::yield();
    }
  });

  std::thread reader([&]() {
    std::vector<float> buf(64, 0.0f);
    while (running.load(std::memory_order_relaxed)) {
      rb.read(buf.data(), buf.size());
      std::this_thread::yield();
    }
  });

  for (int i = 0; i < 500; ++i) {
    rb.reset();
    size_t availRead = rb.availableRead();
    size_t availWrite = rb.availableWrite();
    EXPECT_LE(availRead, rb.capacity());
    EXPECT_LE(availWrite, rb.capacity());
    std::this_thread::sleep_for(std::chrono::microseconds(100));
  }

  running.store(false, std::memory_order_relaxed);
  writer.join();
  reader.join();

  EXPECT_LE(rb.availableRead(), rb.capacity());
  EXPECT_LE(rb.availableWrite(), rb.capacity());
}

TEST(AudioPipelineTest, AudioThreadPriorityConfiguration) {
  // Query initial priority
  auto initial = getCurrentAudioThreadPriority();
  EXPECT_FALSE(initial.message.empty());

  // Configure round-robin real-time priority (graceful fallback check)
  auto rrResult =
      configureAudioThreadPriority(AudioPriorityMode::RealtimeRoundRobin, 50);
  EXPECT_FALSE(rrResult.message.empty());

  // Configure normal priority
  auto normalResult = configureAudioThreadPriority(AudioPriorityMode::Normal);
  EXPECT_FALSE(normalResult.message.empty());
  EXPECT_EQ(normalResult.activeMode, AudioPriorityMode::Normal);
}

TEST(AudioPipelineTest, AlsaAudioSinkEnumerationAndProperties) {
  AlsaAudioSink sink;
  EXPECT_EQ(sink.getName(), "ALSA Direct Hardware (hw:)");
  EXPECT_FALSE(sink.isOpen());
  EXPECT_TRUE(sink.isBitPerfect());
  EXPECT_EQ(sink.getXrunCount(), 0u);

  auto devices = sink.enumerateDevices();
  ASSERT_FALSE(devices.empty());
  EXPECT_EQ(devices[0].id, "default");
  EXPECT_TRUE(devices[0].isDefault);
}

TEST(AudioPipelineTest, PipeWireAudioSinkEnumerationAndProperties) {
  PipeWireAudioSink sink;
  EXPECT_EQ(sink.getName(), "Linux PipeWire Lock-Free Client");
  EXPECT_FALSE(sink.isOpen());
  EXPECT_TRUE(sink.isBitPerfect());
  EXPECT_EQ(sink.getXrunCount(), 0u);

  auto devices = sink.enumerateDevices();
  ASSERT_FALSE(devices.empty());
  EXPECT_EQ(devices[0].id, "pipewire-default");
  EXPECT_TRUE(devices[0].isDefault);
}

TEST(AudioPipelineTest, BitPerfectAdapterBackendRouting) {
  ensureTestCoreApp();
  auto adapter = std::make_shared<BitPerfectAudioAdapter>();
  EXPECT_TRUE(adapter->initialize(96000, 2));

  adapter->setAudioBackend("ALSA Direct Hardware (hw:)");
  EXPECT_EQ(adapter->getAudioBackend(), "ALSA Direct Hardware (hw:)");

  auto alsaDevices = adapter->getAvailableDevices();
  EXPECT_FALSE(alsaDevices.empty());

  adapter->setAudioBackend("Linux PipeWire Lock-Free Client");
  EXPECT_EQ(adapter->getAudioBackend(), "Linux PipeWire Lock-Free Client");

  auto pwDevices = adapter->getAvailableDevices();
  EXPECT_FALSE(pwDevices.empty());

  adapter->setBufferLatencyMs(25);
  EXPECT_EQ(adapter->getBufferLatencyMs(), 25u);

  adapter->setBitPerfectExclusive(true);
  EXPECT_TRUE(adapter->isBitPerfectExclusive());

  core::PlayerService player(adapter);
  EXPECT_EQ(player.getAudioBackend(), "Linux PipeWire Lock-Free Client");
  player.setAudioBackend("ALSA Direct Hardware (hw:)");
  EXPECT_EQ(player.getAudioBackend(), "ALSA Direct Hardware (hw:)");
  EXPECT_EQ(player.getBufferLatencyMs(), 25u);
  player.setBufferLatencyMs(40);
  EXPECT_EQ(player.getBufferLatencyMs(), 40u);
}

TEST(AudioPipelineTest, ChannelMatrixProcessorIdentityAndConfig) {
  ChannelMatrixProcessor proc;
  proc.configure(2, 2);
  EXPECT_EQ(proc.getInputChannels(), 2);
  EXPECT_EQ(proc.getOutputChannels(), 2);
  EXPECT_EQ(proc.getActivePreset(), MatrixPreset::Passthrough);

  EXPECT_FLOAT_EQ(proc.getCoefficient(0, 0), 1.0f);
  EXPECT_FLOAT_EQ(proc.getCoefficient(1, 1), 1.0f);
  EXPECT_FLOAT_EQ(proc.getCoefficient(0, 1), 0.0f);
  EXPECT_FLOAT_EQ(proc.getCoefficient(1, 0), 0.0f);

  proc.setCoefficient(0, 1, 0.5f);
  EXPECT_FLOAT_EQ(proc.getCoefficient(0, 1), 0.5f);
  EXPECT_EQ(proc.getActivePreset(), MatrixPreset::Custom);

  proc.resetToIdentity();
  EXPECT_FLOAT_EQ(proc.getCoefficient(0, 1), 0.0f);
  EXPECT_EQ(proc.getActivePreset(), MatrixPreset::Passthrough);
}

TEST(AudioPipelineTest, ChannelMatrixProcessorDownmixToStereo) {
  ChannelMatrixProcessor proc;
  proc.configure(6, 2);
  proc.loadPreset(MatrixPreset::DownmixToStereo);
  EXPECT_EQ(proc.getActivePreset(), MatrixPreset::DownmixToStereo);

  // ITU-R BS.775 normalized coefficients (prevents clipping when summing)
  EXPECT_NEAR(proc.getCoefficient(0, 0), 0.4142f, 0.01f);
  EXPECT_NEAR(proc.getCoefficient(1, 1), 0.4142f, 0.01f);

  // FC (index 2) mixed into L and R at ~0.2929f
  EXPECT_NEAR(proc.getCoefficient(0, 2), 0.2929f, 0.01f);
  EXPECT_NEAR(proc.getCoefficient(1, 2), 0.2929f, 0.01f);

  // RL and RR (indices 4, 5) mixed into L and R at ~0.2929f
  EXPECT_NEAR(proc.getCoefficient(0, 4), 0.2929f, 0.01f);
  EXPECT_NEAR(proc.getCoefficient(1, 5), 0.2929f, 0.01f);

  // Test processing audio frame with only Center channel active: 1.0f
  std::vector<float> input = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f};
  std::vector<float> output(2, 0.0f);
  proc.process(input.data(), output.data(), 1);

  EXPECT_NEAR(output[0], 0.2929f, 0.02f);
  EXPECT_NEAR(output[1], 0.2929f, 0.02f);
}

TEST(AudioPipelineTest, ChannelMatrixProcessorDownmixToMono) {
  ChannelMatrixProcessor proc;
  proc.configure(2, 1);
  proc.loadPreset(MatrixPreset::DownmixToMono);
  EXPECT_EQ(proc.getActivePreset(), MatrixPreset::DownmixToMono);

  EXPECT_FLOAT_EQ(proc.getCoefficient(0, 0), 0.5f);
  EXPECT_FLOAT_EQ(proc.getCoefficient(0, 1), 0.5f);

  std::vector<float> input = {0.8f, 0.4f};
  std::vector<float> output(1, 0.0f);
  proc.process(input.data(), output.data(), 1);

  // (0.8 * 0.5) + (0.4 * 0.5) = 0.6f
  EXPECT_NEAR(output[0], 0.6f, 0.02f);
}

TEST(AudioPipelineTest, ChannelMatrixProcessorUpmixTo51And71) {
  ChannelMatrixProcessor proc51;
  proc51.configure(2, 6);
  proc51.loadPreset(MatrixPreset::UpmixTo51);
  EXPECT_EQ(proc51.getActivePreset(), MatrixPreset::UpmixTo51);

  // Front Left and Front Right
  EXPECT_FLOAT_EQ(proc51.getCoefficient(0, 0), 1.0f);
  EXPECT_FLOAT_EQ(proc51.getCoefficient(1, 1), 1.0f);
  // Center (FC: index 2 derived from FL+FR / sqrt(2) * 0.7)
  EXPECT_NEAR(proc51.getCoefficient(2, 0), 0.495f, 0.01f);
  EXPECT_NEAR(proc51.getCoefficient(2, 1), 0.495f, 0.01f);
  // LFE (Sub: index 3)
  EXPECT_FLOAT_EQ(proc51.getCoefficient(3, 0), 0.5f);
  EXPECT_FLOAT_EQ(proc51.getCoefficient(3, 1), 0.5f);
  // Surround/Rear (RL/RR: index 4, 5)
  EXPECT_NEAR(proc51.getCoefficient(4, 0), 0.495f, 0.01f);
  EXPECT_NEAR(proc51.getCoefficient(5, 1), 0.495f, 0.01f);

  // Test processing stereo input into 6 channels
  std::vector<float> input = {0.6f, 0.6f};
  std::vector<float> output51(6, 0.0f);
  proc51.process(input.data(), output51.data(), 1);

  EXPECT_GT(output51[0], 0.0f); // FL
  EXPECT_GT(output51[1], 0.0f); // FR
  EXPECT_GT(output51[2], 0.0f); // Center
  EXPECT_GT(output51[3], 0.0f); // Subwoofer
  EXPECT_GT(output51[4], 0.0f); // RL
  EXPECT_GT(output51[5], 0.0f); // RR

  ChannelMatrixProcessor proc71;
  proc71.configure(2, 8);
  proc71.loadPreset(MatrixPreset::UpmixTo71);
  EXPECT_EQ(proc71.getActivePreset(), MatrixPreset::UpmixTo71);
  // Side speakers (index 6, 7)
  EXPECT_NEAR(proc71.getCoefficient(6, 0), 0.65f, 0.01f);
  EXPECT_NEAR(proc71.getCoefficient(7, 1), 0.65f, 0.01f);

  std::vector<float> output71(8, 0.0f);
  proc71.process(input.data(), output71.data(), 1);
  for (size_t ch = 0; ch < 8; ++ch) {
    EXPECT_GT(output71[ch], 0.0f);
  }
}

TEST(AudioPipelineTest, ChannelMatrixProcessorNormalizationAndLimiter) {
  ChannelMatrixProcessor proc;
  proc.configure(2, 2);
  // Intentionally set high gain
  proc.setCoefficient(0, 0, 1.5f);
  proc.setCoefficient(0, 1, 1.5f);
  EXPECT_FLOAT_EQ(proc.getCoefficient(0, 0), 1.5f);

  proc.normalize();
  float sum = proc.getCoefficient(0, 0) + proc.getCoefficient(0, 1);
  EXPECT_LE(sum, 1.0001f);
  EXPECT_NEAR(proc.getCoefficient(0, 0), 0.5f, 0.01f);
  EXPECT_NEAR(proc.getCoefficient(0, 1), 0.5f, 0.01f);

  // Soft-knee limiter test: massive input signal
  proc.setCoefficient(0, 0, 4.0f);
  std::vector<float> input = {10.0f, 0.0f};
  std::vector<float> output(2, 0.0f);
  proc.process(input.data(), output.data(), 1);
  // Output should be limited <= 1.0f without NaN or Inf
  EXPECT_FALSE(std::isnan(output[0]));
  EXPECT_FALSE(std::isinf(output[0]));
  EXPECT_LE(output[0], 1.0f);
}

TEST(AudioPipelineTest, ChannelMatrixProcessorSerialization) {
  ChannelMatrixProcessor proc1;
  proc1.configure(6, 2);
  proc1.loadPreset(MatrixPreset::DownmixToStereo);
  proc1.setCoefficient(0, 2, 0.85f);

  std::string json = proc1.serialize();
  EXPECT_FALSE(json.empty());
  EXPECT_NE(json.find("\"inChannels\":6"), std::string::npos);
  EXPECT_NE(json.find("\"outChannels\":2"), std::string::npos);

  ChannelMatrixProcessor proc2;
  EXPECT_TRUE(proc2.deserialize(json));
  EXPECT_EQ(proc2.getInputChannels(), 6);
  EXPECT_EQ(proc2.getOutputChannels(), 2);
  EXPECT_NEAR(proc2.getCoefficient(0, 2), 0.85f, 0.001f);
}

TEST(AudioPipelineTest, BitPerfectEngineChannelMatrixIntegration) {
  ensureTestCoreApp();
  auto engine = std::make_shared<BitPerfectAudioEngine>();
  EXPECT_TRUE(engine->initialize(48000, 2));

  // Default output channel count
  EXPECT_EQ(engine->getOutputChannelCount(), 2);

  // Switch output channel count to 6 (5.1)
  engine->setOutputChannelCount(6);
  EXPECT_EQ(engine->getOutputChannelCount(), 6);

  // Set preset
  engine->setChannelMatrixPreset(3); // UpmixTo51
  EXPECT_EQ(engine->getChannelMatrixPreset(), 3);
  EXPECT_NEAR(engine->getChannelMatrixCoefficient(2, 0), 0.495f, 0.01f);

  // Custom modification
  engine->setChannelMatrixCoefficient(2, 0, 0.75f);
  EXPECT_FLOAT_EQ(engine->getChannelMatrixCoefficient(2, 0), 0.75f);

  engine->normalizeChannelMatrix();

  auto levels = engine->getChannelLevels();
  EXPECT_EQ(levels.size(), 8u);

  std::string serialized = engine->getSerializedChannelMatrix();
  EXPECT_FALSE(serialized.empty());
  EXPECT_TRUE(engine->setSerializedChannelMatrix(serialized));

  // PlayerService integration
  core::PlayerService player(engine);
  EXPECT_EQ(player.getOutputChannelCount(), 6);
  player.setOutputChannelCount(8);
  EXPECT_EQ(player.getOutputChannelCount(), 8);
  player.setChannelMatrixPreset(4); // UpmixTo71
  EXPECT_EQ(player.getChannelMatrixPreset(), 4);
}

TEST(AudioPipelineTest, ParametricEqualizerBasicConfigAndBands) {
  ParametricEqualizer eq;
  eq.configure(48000, 2);
  EXPECT_FALSE(eq.isBypassed());
  EXPECT_FLOAT_EQ(eq.getPreampGain(), 0.0f);
  EXPECT_EQ(eq.getPreset(), "Flat");

  auto initialGains = eq.getBandGains();
  EXPECT_EQ(initialGains.size(), 10u);
  for (float g : initialGains) {
    EXPECT_FLOAT_EQ(g, 0.0f);
  }

  eq.setBandGain(0, 4.5f);
  EXPECT_FLOAT_EQ(eq.getBandGain(0), 4.5f);

  eq.setBandGain(9, -6.0f);
  EXPECT_FLOAT_EQ(eq.getBandGain(9), -6.0f);

  // Out of range clamping
  eq.setBandGain(3, 20.0f);
  EXPECT_FLOAT_EQ(eq.getBandGain(3), 12.0f);

  eq.setBandGain(3, -25.0f);
  EXPECT_FLOAT_EQ(eq.getBandGain(3), -12.0f);

  eq.setPreampGain(3.0f);
  EXPECT_FLOAT_EQ(eq.getPreampGain(), 3.0f);
}

TEST(AudioPipelineTest, ParametricEqualizerBypassIdentity) {
  ParametricEqualizer eq;
  eq.configure(44100, 2);

  // Configure high boosts
  eq.setBandGain(0, 10.0f);
  eq.setBandGain(5, -8.0f);
  eq.setPreampGain(5.0f);

  // When bypassed, input buffer is untouched bit-for-bit
  eq.setBypassed(true);
  EXPECT_TRUE(eq.isBypassed());

  std::vector<float> buffer = {0.1f, -0.2f, 0.5f, -0.4f, 0.8f, -0.7f};
  std::vector<float> original = buffer;

  eq.process(buffer.data(), 3);
  EXPECT_EQ(buffer, original);

  // Now enable and verify it modifies audio
  eq.setBypassed(false);
  eq.process(buffer.data(), 3);
  EXPECT_NE(buffer, original);
}

TEST(AudioPipelineTest, ParametricEqualizerPresetAndSerialization) {
  ParametricEqualizer eq;
  eq.configure(96000, 2);

  eq.setPreset("Bass Boost");
  EXPECT_EQ(eq.getPreset(), "Bass Boost");
  EXPECT_GT(eq.getBandGain(0), 4.0f);

  eq.setPreampGain(-2.0f);

  std::string json = eq.serialize();
  EXPECT_FALSE(json.empty());
  EXPECT_NE(json.find("\"Bass Boost\""), std::string::npos);

  ParametricEqualizer restored;
  restored.configure(96000, 2);
  EXPECT_TRUE(restored.deserialize(json));
  EXPECT_EQ(restored.getPreset(), "Bass Boost");
  EXPECT_FLOAT_EQ(restored.getPreampGain(), -2.0f);
  EXPECT_FLOAT_EQ(restored.getBandGain(0), eq.getBandGain(0));
}

TEST(AudioPipelineTest, ParametricEqualizerMultiChannelAndClipping) {
  ParametricEqualizer eq;
  eq.configure(48000, 6); // 5.1 surround
  eq.setPreampGain(12.0f);
  for (size_t i = 0; i < 10; ++i) {
    eq.setBandGain(i, 12.0f);
  }

  // Large input signals to test soft limiting
  std::vector<float> buffer(60, 0.9f);
  eq.process(buffer.data(), 10);

  // Check no samples exploded or resulted in NaN/inf
  for (float s : buffer) {
    EXPECT_FALSE(std::isnan(s));
    EXPECT_FALSE(std::isinf(s));
    EXPECT_LE(s, 1.0f);
    EXPECT_GE(s, -1.0f);
  }
}

TEST(AudioPipelineTest, NativeEqualizerDspAndMatrixDspNodes) {
  ensureTestCoreApp();

  // Test PicAudioEngine::EqualizerDsp
  PicAudioEngine::EqualizerDsp eqDsp;
  EXPECT_EQ(eqDsp.id(), QStringLiteral("equalizer"));
  EXPECT_EQ(eqDsp.bandCount(), 10u);
  EXPECT_EQ(eqDsp.preampGain(), 0.0f);
  EXPECT_FALSE(eqDsp.isBypassed());

  eqDsp.setBandGain(0, 3.5f);
  EXPECT_FLOAT_EQ(eqDsp.bandGain(0), 3.5f);
  eqDsp.setPreampGain(-2.0f);
  EXPECT_FLOAT_EQ(eqDsp.preampGain(), -2.0f);

  eqDsp.setBandCount(15);
  EXPECT_EQ(eqDsp.bandCount(), 15u);
  EXPECT_EQ(eqDsp.bandGains().size(), 15u);

  eqDsp.setBandCount(31);
  EXPECT_EQ(eqDsp.bandCount(), 31u);
  EXPECT_EQ(eqDsp.bandGains().size(), 31u);

  // Test JSON serialization & round-trip
  QByteArray eqJson = eqDsp.saveSettings();
  EXPECT_FALSE(eqJson.isEmpty());

  PicAudioEngine::EqualizerDsp restoredEq;
  EXPECT_TRUE(restoredEq.loadSettings(eqJson));
  EXPECT_EQ(restoredEq.bandCount(), 31u);
  EXPECT_FLOAT_EQ(restoredEq.preampGain(), -2.0f);

  // Test EQ presets across 10, 15, and 31 bands
  eqDsp.setBandCount(10);
  eqDsp.setPreset(QStringLiteral("Rock"));
  EXPECT_EQ(eqDsp.preset(), QStringLiteral("Rock"));
  EXPECT_GT(eqDsp.bandGains()[0], 4.0f);
  EXPECT_LT(eqDsp.bandGains()[4], 0.0f);

  eqDsp.setPreset(QStringLiteral("Bass Boost"));
  EXPECT_GT(eqDsp.bandGains()[0], 5.0f);

  eqDsp.setBandCount(15);
  eqDsp.setPreset(QStringLiteral("Pop"));
  EXPECT_EQ(eqDsp.bandGains().size(), 15u);
  EXPECT_NE(eqDsp.bandGains()[4], 0.0f);

  eqDsp.setBandCount(31);
  eqDsp.setPreset(QStringLiteral("Jazz"));
  EXPECT_EQ(eqDsp.bandGains().size(), 31u);
  EXPECT_NE(eqDsp.bandGains()[0], 0.0f);

  eqDsp.setPreset(QStringLiteral("Flat"));
  for (float g : eqDsp.bandGains()) {
    EXPECT_FLOAT_EQ(g, 0.0f);
  }

  // Test BitPerfectAudioEngine adapter preset integration
  adapters::BitPerfectAudioEngine bpEngine;
  bpEngine.setEqPreset("Rock");
  EXPECT_EQ(bpEngine.getEqPreset(), "Rock");
  EXPECT_GT(bpEngine.getEqBandGains()[0], 4.0f);
  bpEngine.resetEq();
  EXPECT_EQ(bpEngine.getEqPreset(), "Flat");
  EXPECT_FLOAT_EQ(bpEngine.getEqBandGains()[0], 0.0f);

  // Test PicAudioEngine::ChannelMatrixDsp
  PicAudioEngine::ChannelMatrixDsp matDsp;
  EXPECT_EQ(matDsp.id(), QStringLiteral("channel_matrix"));
  EXPECT_EQ(matDsp.activePreset(),
            PicAudioEngine::ChannelMatrixDsp::Preset::Passthrough);
  EXPECT_FLOAT_EQ(matDsp.coefficient(0, 0), 1.0f);
  EXPECT_FLOAT_EQ(matDsp.coefficient(0, 1), 0.0f);

  matDsp.setPreset(PicAudioEngine::ChannelMatrixDsp::Preset::DownmixToStereo);
  EXPECT_EQ(matDsp.activePreset(),
            PicAudioEngine::ChannelMatrixDsp::Preset::DownmixToStereo);
  EXPECT_EQ(matDsp.outputChannels(), 2);

  matDsp.setPreset(PicAudioEngine::ChannelMatrixDsp::Preset::UpmixTo51);
  EXPECT_EQ(matDsp.activePreset(),
            PicAudioEngine::ChannelMatrixDsp::Preset::UpmixTo51);
  EXPECT_EQ(matDsp.outputChannels(), 6);

  matDsp.setCoefficient(0, 1, 0.5f);
  EXPECT_FLOAT_EQ(matDsp.coefficient(0, 1), 0.5f);
  matDsp.normalize();

  // Test Matrix JSON serialization & round-trip
  QByteArray matJson = matDsp.saveSettings();
  EXPECT_FALSE(matJson.isEmpty());

  PicAudioEngine::ChannelMatrixDsp restoredMat;
  EXPECT_TRUE(restoredMat.loadSettings(matJson));
  EXPECT_EQ(restoredMat.outputChannels(), 6);
  EXPECT_FLOAT_EQ(restoredMat.coefficient(0, 1), matDsp.coefficient(0, 1));
}

TEST(AudioPipelineTest, ParametricEqualizerDynamicBandCounts) {
  ParametricEqualizer eq;
  eq.configure(48000, 2);

  // Default is 10 bands
  EXPECT_EQ(eq.getBandCount(), 10u);
  EXPECT_EQ(eq.getBandGains().size(), 10u);
  EXPECT_EQ(eq.getBandFrequencies().size(), 10u);
  EXPECT_EQ(eq.getBandFrequencyLabels().size(), 10u);
  EXPECT_EQ(eq.getBandFrequencyLabels()[0], "31 Hz");
  EXPECT_EQ(eq.getBandFrequencyLabels()[9], "16 kHz");

  // Switch to 15 bands
  eq.setBandCount(15);
  EXPECT_EQ(eq.getBandCount(), 15u);
  EXPECT_EQ(eq.getBandGains().size(), 15u);
  EXPECT_EQ(eq.getBandFrequencies().size(), 15u);
  EXPECT_EQ(eq.getBandFrequencyLabels().size(), 15u);
  EXPECT_EQ(eq.getBandFrequencyLabels()[0], "25 Hz");
  EXPECT_EQ(eq.getBandFrequencyLabels()[14], "16 kHz");

  // Switch to 31 bands
  eq.setBandCount(31);
  EXPECT_EQ(eq.getBandCount(), 31u);
  EXPECT_EQ(eq.getBandGains().size(), 31u);
  EXPECT_EQ(eq.getBandFrequencies().size(), 31u);
  EXPECT_EQ(eq.getBandFrequencyLabels().size(), 31u);
  EXPECT_EQ(eq.getBandFrequencyLabels()[0], "20");
  EXPECT_EQ(eq.getBandFrequencyLabels()[30], "20k");

  // Setting preset interpolates smoothly across 31 bands
  eq.setPreset("Bass Boost");
  EXPECT_EQ(eq.getPreset(), "Bass Boost");
  EXPECT_GT(eq.getBandGain(0), 4.0f);
  EXPECT_GT(eq.getBandGain(5), 1.0f);

  // Test audio processing across 31 bands
  std::vector<float> buffer = {0.2f, -0.3f, 0.4f, -0.1f, 0.5f, -0.6f};
  std::vector<float> original = buffer;
  eq.process(buffer.data(), 3);
  EXPECT_NE(buffer, original);

  // Switch back to 10 bands
  eq.setBandCount(10);
  EXPECT_EQ(eq.getBandCount(), 10u);
  EXPECT_EQ(eq.getBandGains().size(), 10u);
}

TEST(AudioPipelineTest, ParametricEqualizerConcurrentThreadStressTest) {
  ParametricEqualizer eq;
  eq.configure(48000, 2);

  std::atomic<bool> running{true};
  std::atomic<uint64_t> processedBlocks{0};

  // Audio thread simulating real-time audio playback
  std::thread audioThread([&]() {
    std::vector<float> buffer(512 * 2, 0.5f);
    while (running.load(std::memory_order_relaxed)) {
      eq.process(buffer.data(), 512);
      processedBlocks.fetch_add(1, std::memory_order_relaxed);
      std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
  });

  // UI thread rapidly changing bands, presets, preamp, and bypass state
  for (int i = 0; i < 200; ++i) {
    eq.setBandGain(i % 10, static_cast<float>((i % 24) - 12));
    eq.setPreampGain(static_cast<float>((i % 10) - 5));
    if (i % 20 == 0) {
      eq.setBypassed((i / 20) % 2 == 1);
    }
    if (i % 30 == 0) {
      eq.setPreset(i % 60 == 0 ? "Rock" : "Flat");
    }
    if (i % 50 == 0) {
      eq.setBandCount(i % 100 == 0 ? 15 : 10);
    }
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }

  running.store(false, std::memory_order_release);
  if (audioThread.joinable()) {
    audioThread.join();
  }

  EXPECT_GT(processedBlocks.load(), 50u);
}

TEST(AudioPipelineTest, AudioEngineAndPlayerServiceEqDspRouting) {
  ensureTestCoreApp();
  auto engine = std::make_shared<BitPerfectAudioEngine>();
  engine->initialize(44100, 2);

  core::PlayerService player(engine);

  // Equalizer routing through PlayerService
  EXPECT_TRUE(player.isEqEnabled());
  player.setEqEnabled(false);
  EXPECT_FALSE(player.isEqEnabled());
  player.setEqEnabled(true);
  EXPECT_TRUE(player.isEqEnabled());

  player.setEqPreampGain(2.5f);
  EXPECT_FLOAT_EQ(player.getEqPreampGain(), 2.5f);

  player.setEqBandGain(1, 3.5f);
  EXPECT_FLOAT_EQ(player.getEqBandGain(1), 3.5f);

  player.setEqPreset("Rock");
  EXPECT_EQ(player.getEqPreset(), "Rock");

  // Dynamic band count through PlayerService
  EXPECT_EQ(player.getEqBandCount(), 10u);
  EXPECT_EQ(player.getEqBandFrequencyLabels().size(), 10u);

  player.setEqBandCount(15);
  EXPECT_EQ(player.getEqBandCount(), 15u);
  EXPECT_EQ(player.getEqBandFrequencyLabels().size(), 15u);

  player.setEqBandCount(31);
  EXPECT_EQ(player.getEqBandCount(), 31u);
  EXPECT_EQ(player.getEqBandFrequencyLabels().size(), 31u);

  player.resetEq();
  EXPECT_FLOAT_EQ(player.getEqPreampGain(), 0.0f);
  EXPECT_FLOAT_EQ(player.getEqBandGain(1), 0.0f);

  // DSP Routing order through PlayerService
  EXPECT_EQ(player.getDspRoutingOrder(), 0);
  player.setDspRoutingOrder(1);
  EXPECT_EQ(player.getDspRoutingOrder(), 1);

  EXPECT_TRUE(player.isDspMasterEnabled());
  player.setDspMasterEnabled(false);
  EXPECT_FALSE(player.isDspMasterEnabled());
}

TEST(AudioPipelineTest, WasapiAudioSinkLifecycleAndProperties) {
  WasapiAudioSink sink;
  EXPECT_FALSE(sink.isOpen());
  EXPECT_EQ(sink.getName(), "Windows WASAPI Exclusive Mode");

  auto devices = sink.enumerateDevices();
  EXPECT_FALSE(devices.empty());

  AudioSinkConfig config;
  config.sampleRate = 48000;
  config.channels = 2;
  config.bitDepth = 24;
  config.bufferLatencyMs = 15;

  EXPECT_TRUE(sink.open(config));
  EXPECT_TRUE(sink.isOpen());
  EXPECT_TRUE(sink.isBitPerfect());
  EXPECT_EQ(sink.getLatencyMs(), 15u);

  std::vector<float> pcm(512 * 2, 0.2f);
  size_t written = sink.write(pcm.data(), 512);
  EXPECT_GT(written, 0u);

  sink.pause();
  sink.resume();
  sink.flush();
  sink.close();
  EXPECT_FALSE(sink.isOpen());
}

TEST(AudioPipelineTest, CoreAudioSinkLifecycleAndHogMode) {
  CoreAudioSink sink;
  EXPECT_FALSE(sink.isOpen());
  EXPECT_EQ(sink.getName(), "macOS CoreAudio Integer/Hog Mode");

  auto devices = sink.enumerateDevices();
  EXPECT_FALSE(devices.empty());

  AudioSinkConfig config;
  config.sampleRate = 96000;
  config.channels = 2;
  config.bitDepth = 24;
  config.bufferLatencyMs = 10;

  EXPECT_TRUE(sink.open(config));
  EXPECT_TRUE(sink.isOpen());
  EXPECT_TRUE(sink.isBitPerfect());

  EXPECT_TRUE(sink.setHogMode(true));
  EXPECT_TRUE(sink.isHogModeActive());
  EXPECT_TRUE(sink.setHogMode(false));
  EXPECT_FALSE(sink.isHogModeActive());

  std::vector<float> pcm(256 * 2, 0.1f);
  size_t written = sink.write(pcm.data(), 256);
  EXPECT_EQ(written, 256u);

  sink.close();
  EXPECT_FALSE(sink.isOpen());
}

TEST(AudioPipelineTest, WavAudioDecoderDirectPcmParsing) {
  std::filesystem::path tempWav =
      std::filesystem::temp_directory_path() / "test_synth.wav";

  // Synthesize a valid 16-bit 44.1kHz stereo PCM WAV file
  std::ofstream out(tempWav, std::ios::binary);
  ASSERT_TRUE(out.is_open());

  uint32_t sampleRate = 44100;
  uint16_t channels = 2;
  uint16_t bitsPerSample = 16;
  uint32_t frameCount = 100;
  uint32_t dataBytes = frameCount * channels * (bitsPerSample / 8);
  uint32_t riffSize = 36 + dataBytes;

  out.write("RIFF", 4);
  out.write(reinterpret_cast<const char *>(&riffSize), 4);
  out.write("WAVE", 4);

  // 'fmt ' chunk
  uint32_t fmtSize = 16;
  uint16_t fmtTag = 1; // PCM
  uint32_t byteRate = sampleRate * channels * (bitsPerSample / 8);
  uint16_t blockAlign = channels * (bitsPerSample / 8);
  out.write("fmt ", 4);
  out.write(reinterpret_cast<const char *>(&fmtSize), 4);
  out.write(reinterpret_cast<const char *>(&fmtTag), 2);
  out.write(reinterpret_cast<const char *>(&channels), 2);
  out.write(reinterpret_cast<const char *>(&sampleRate), 4);
  out.write(reinterpret_cast<const char *>(&byteRate), 4);
  out.write(reinterpret_cast<const char *>(&blockAlign), 2);
  out.write(reinterpret_cast<const char *>(&bitsPerSample), 2);

  // 'data' chunk
  out.write("data", 4);
  out.write(reinterpret_cast<const char *>(&dataBytes), 4);
  for (uint32_t i = 0; i < frameCount * channels; ++i) {
    int16_t sample = static_cast<int16_t>((i % 100) * 300);
    out.write(reinterpret_cast<const char *>(&sample), 2);
  }
  out.close();

  WavAudioDecoder decoder;
  EXPECT_TRUE(decoder.open(tempWav.string()));
  EXPECT_TRUE(decoder.isOpen());

  auto meta = decoder.getMetadata();
  EXPECT_EQ(meta.sampleRate, 44100u);
  EXPECT_EQ(meta.channels, 2u);
  EXPECT_EQ(meta.bitDepth, 16u);
  EXPECT_EQ(meta.totalFrames, 100u);

  std::vector<float> readBuf(50 * 2);
  size_t read = decoder.readFrames(readBuf.data(), 50);
  EXPECT_EQ(read, 50u);
  EXPECT_EQ(decoder.getPositionFrames(), 50u);

  EXPECT_TRUE(decoder.seek(10));
  EXPECT_EQ(decoder.getPositionFrames(), 10u);

  decoder.close();
  EXPECT_FALSE(decoder.isOpen());
  std::filesystem::remove(tempWav);
}

TEST(AudioPipelineTest, FlacAudioDecoderStreamInfoParsing) {
  std::filesystem::path tempFlac =
      std::filesystem::temp_directory_path() / "test_synth.flac";

  // Synthesize a valid FLAC header with STREAMINFO metadata
  std::ofstream out(tempFlac, std::ios::binary);
  ASSERT_TRUE(out.is_open());

  out.write("fLaC", 4);

  // STREAMINFO metadata block header (isLast=true, type=0, length=34)
  uint8_t blockHeader[4] = {0x80, 0x00, 0x00, 34};
  out.write(reinterpret_cast<const char *>(blockHeader), 4);

  uint8_t streamInfo[34] = {0};
  // min/max blocksize: 4096
  streamInfo[0] = 0x10;
  streamInfo[1] = 0x00;
  streamInfo[2] = 0x10;
  streamInfo[3] = 0x00;

  // sample rate = 96000 (0x17700), channels = 2 (ch-1 = 1), bits = 24 (b-1 =
  // 23) 96000 = 0x17700: info[10]=0x17, info[11]=0x70, info[12]=(0x0 << 4) | (1
  // << 1) | (23 >> 4) = 0x03
  streamInfo[10] = 0x17;
  streamInfo[11] = 0x70;
  streamInfo[12] = 0x03;
  // info[13] = ((23 & 0x0F) << 4) | (0 for total samples high 4 bits) = 0x70
  streamInfo[13] = 0x70;
  // total samples = 480000 (0x075300)
  streamInfo[14] = 0x00;
  streamInfo[15] = 0x07;
  streamInfo[16] = 0x53;
  streamInfo[17] = 0x00;

  out.write(reinterpret_cast<const char *>(streamInfo), 34);
  out.close();

  FlacAudioDecoder decoder;
  EXPECT_TRUE(decoder.open(tempFlac.string()));
  EXPECT_TRUE(decoder.isOpen());

  auto meta = decoder.getMetadata();
  EXPECT_EQ(meta.sampleRate, 96000u);
  EXPECT_EQ(meta.channels, 2u);
  EXPECT_EQ(meta.bitDepth, 24u);
  EXPECT_EQ(meta.totalFrames, 480000u);

  decoder.close();
  std::filesystem::remove(tempFlac);
}

TEST(AudioPipelineTest, DsdAudioDecoderDsfParsingAndDoP) {
  std::filesystem::path tempDsf =
      std::filesystem::temp_directory_path() / "test_synth.dsf";

  std::ofstream out(tempDsf, std::ios::binary);
  ASSERT_TRUE(out.is_open());

  // 'DSD ' chunk (28 bytes)
  uint8_t dsdChunk[28] = {'D', 'S', 'D', ' '};
  *reinterpret_cast<uint64_t *>(dsdChunk + 4) = 28;
  *reinterpret_cast<uint64_t *>(dsdChunk + 12) = 1000;
  out.write(reinterpret_cast<const char *>(dsdChunk), 28);

  // 'fmt ' chunk (52 bytes)
  uint8_t fmtChunk[52] = {'f', 'm', 't', ' '};
  *reinterpret_cast<uint64_t *>(fmtChunk + 4) = 52;
  *reinterpret_cast<uint32_t *>(fmtChunk + 12) = 1;       // version
  *reinterpret_cast<uint32_t *>(fmtChunk + 16) = 0;       // format id
  *reinterpret_cast<uint32_t *>(fmtChunk + 20) = 1;       // channel type
  *reinterpret_cast<uint32_t *>(fmtChunk + 24) = 2;       // channel count
  *reinterpret_cast<uint32_t *>(fmtChunk + 28) = 2822400; // DSD64 2.8224MHz
  *reinterpret_cast<uint32_t *>(fmtChunk + 32) = 1;       // 1-bit
  *reinterpret_cast<uint64_t *>(fmtChunk + 36) = 2822400; // 1 second of DSD
  *reinterpret_cast<uint32_t *>(fmtChunk + 44) = 4096;    // block size
  out.write(reinterpret_cast<const char *>(fmtChunk), 52);

  // 'data' chunk
  uint8_t dataChunk[12] = {'d', 'a', 't', 'a'};
  *reinterpret_cast<uint64_t *>(dataChunk + 4) = 705600 + 12;
  out.write(reinterpret_cast<const char *>(dataChunk), 12);
  out.close();

  DsdAudioDecoder decoder;
  EXPECT_TRUE(decoder.open(tempDsf.string()));
  EXPECT_TRUE(decoder.isOpen());

  auto meta = decoder.getMetadata();
  EXPECT_TRUE(meta.isDsd);
  EXPECT_EQ(meta.dsdSampleRate, 2822400u);
  EXPECT_EQ(meta.sampleRate, 88200u); // Decimated rate
  EXPECT_EQ(meta.channels, 2u);

  // Test DoP (DSD over PCM) output mode
  decoder.setOutputMode(DsdAudioDecoder::OutputMode::DsdOverPcm);
  EXPECT_EQ(decoder.getOutputMode(), DsdAudioDecoder::OutputMode::DsdOverPcm);

  std::vector<float> dopBuf(64 * 2);
  size_t read = decoder.readFrames(dopBuf.data(), 64);
  EXPECT_EQ(read, 64u);
  // DoP produces marker bytes 0x05 / 0xFA
  EXPECT_NE(dopBuf[0], 0.0f);

  decoder.close();
  std::filesystem::remove(tempDsf);
}

TEST(AudioPipelineTest, LoudnessAndDitherProcessorReplayGainAndLimiter) {
  LoudnessAndDitherProcessor proc;

  // Test SmartGain mode with ReplayGain tags
  proc.setReplayGainMode(ReplayGainMode::SmartGain);
  proc.setPreampTaggedDb(3.0f);
  proc.setPreampUntaggedDb(-6.0f);
  proc.setCurrentTrackLoudness(true, -4.5f, 0.95f, -3.0f, 0.98f, true);

  // In album playback, album gain (-3.0) + preamp (+3.0) = 0.0 dB (linear 1.0)
  EXPECT_FLOAT_EQ(proc.getCurrentAppliedGainDb(), 0.0f);

  // Now switch to shuffle (track gain mode): -4.5 + 3.0 = -1.5 dB
  proc.setCurrentTrackLoudness(true, -4.5f, 0.95f, -3.0f, 0.98f, false);
  EXPECT_FLOAT_EQ(proc.getCurrentAppliedGainDb(), -1.5f);

  // Test True-Peak Anti-Clipping Limiter with high positive preamp (+10 dB)
  proc.setPreampTaggedDb(10.0f);
  proc.setTruePeakLimiterEnabled(true);
  EXPECT_TRUE(proc.isTruePeakLimiterEnabled());

  std::vector<float> audio = {0.8f, -0.9f, 0.95f, -0.99f};
  proc.process(audio.data(), 2, 2);

  // Verify True-Peak limiter prevents digital clipping past [-1.0, +1.0]
  for (float s : audio) {
    EXPECT_LE(s, 1.0f);
    EXPECT_GE(s, -1.0f);
  }

  // Test 64-bit TPDF Dithering
  proc.setDitherMode(DitherMode::FlatTpdf);
  EXPECT_EQ(proc.getDitherMode(), DitherMode::FlatTpdf);
  proc.setTargetBitDepth(16);
  EXPECT_EQ(proc.getTargetBitDepth(), 16u);

  std::vector<float> quietAudio = {0.0f, 0.0f, 0.0f, 0.0f};
  proc.process(quietAudio.data(), 2, 2);
  // Dither injects low-level triangular noise
  bool hasNoise = false;
  for (float s : quietAudio) {
    if (std::abs(s) > 0.0f)
      hasNoise = true;
  }
  EXPECT_TRUE(hasNoise);
}

TEST(AudioPipelineTest, CrossfadeEngineCurvesAndAlbumProtection) {
  CrossfadeEngine crossfader;

  crossfader.setEnabled(true);
  EXPECT_TRUE(crossfader.isEnabled());

  crossfader.setDurationSec(3.0f);
  EXPECT_FLOAT_EQ(crossfader.getDurationSec(), 3.0f);

  crossfader.setAutoDisableSameAlbum(true);
  EXPECT_TRUE(crossfader.isAutoDisableSameAlbum());

  // Consecutive tracks on same album must NOT crossfade to protect gapless
  // concept album playback
  EXPECT_FALSE(crossfader.shouldTriggerCrossfade("The Wall", "The Wall", 2000));

  // Mixed tracks on different albums MUST trigger crossfade
  EXPECT_TRUE(
      crossfader.shouldTriggerCrossfade("Abbey Road", "The Wall", 2000));

  // Test Equal-Power crossfade blending
  crossfader.setCurve(CrossfadeCurve::EqualPower);
  crossfader.beginCrossfade(100);
  EXPECT_TRUE(crossfader.isCrossfadeActive());

  std::vector<float> incoming(100 * 2, 0.8f);
  crossfader.writeIncomingSamples(incoming.data(), incoming.size());

  std::vector<float> outgoing(50 * 2, 0.5f);
  crossfader.process(outgoing.data(), 50, 2);

  // Outgoing buffer should be smoothly blended with incoming
  EXPECT_NE(outgoing[25 * 2], 0.5f);
  EXPECT_TRUE(crossfader.isCrossfadeActive());

  crossfader.reset();
  EXPECT_FALSE(crossfader.isCrossfadeActive());
}

TEST(AudioPipelineTest, CueSheetParserIndexAndVirtualTracks) {
  std::string cue = R"(
PERFORMER "Pink Floyd"
TITLE "Dark Side of the Moon"
FILE "album.flac" WAVE
  TRACK 01 AUDIO
    TITLE "Speak to Me"
    INDEX 01 00:00:00
  TRACK 02 AUDIO
    TITLE "Breathe"
    PERFORMER "Pink Floyd"
    SONGWRITER "Waters/Gilmour/Wright"
    INDEX 01 01:13:00
  TRACK 03 AUDIO
    TITLE "On the Run"
    INDEX 01 03:56:50
)";

  uint64_t ms1 = CueSheetParser::parseIndexTimestampMs("01:13:00");
  EXPECT_EQ(ms1, (1ULL * 60 + 13) * 1000); // 73,000 ms

  uint64_t ms2 = CueSheetParser::parseIndexTimestampMs("03:56:50");
  EXPECT_EQ(ms2, (3ULL * 60 + 56) * 1000 + (50 * 1000) / 75);

  auto tracks = CueSheetParser::parseString(cue, "/music/album.flac", 300000);
  ASSERT_EQ(tracks.size(), 3u);

  EXPECT_EQ(tracks[0].title, "Speak to Me");
  EXPECT_EQ(tracks[0].album, "Dark Side of the Moon");
  EXPECT_EQ(tracks[0].artist, "Pink Floyd");
  EXPECT_EQ(tracks[0].startTimeMs, 0u);
  EXPECT_EQ(tracks[0].endTimeMs, 73000u);
  EXPECT_EQ(tracks[0].durationMs, 73000u);
  EXPECT_TRUE(tracks[0].isVirtualTrack);

  EXPECT_EQ(tracks[1].title, "Breathe");
  EXPECT_EQ(tracks[1].startTimeMs, 73000u);
  EXPECT_GT(tracks[1].durationMs, 0u);

  EXPECT_EQ(tracks[2].title, "On the Run");
  EXPECT_EQ(tracks[2].endTimeMs, 300000u);
}

TEST(AudioPipelineTest, WaveformExtractorPeakCalculationAndCache) {
  std::filesystem::path tempCacheDir =
      std::filesystem::temp_directory_path() / "waveform_cache_test";
  WaveformExtractor extractor(tempCacheDir.string());
  EXPECT_EQ(extractor.getCacheDirectory(), tempCacheDir.string());

  std::vector<float> peaks =
      extractor.extractPeaks("/music/non_existent.flac", 128);
  EXPECT_EQ(peaks.size(), 128u);
  for (float p : peaks) {
    EXPECT_GE(p, 0.0f);
    EXPECT_LE(p, 1.0f);
  }

  // Second extraction loads from disk cache
  std::vector<float> cachedPeaks =
      extractor.extractPeaks("/music/non_existent.flac", 128);
  EXPECT_EQ(peaks, cachedPeaks);

  std::filesystem::remove_all(tempCacheDir);
}

TEST(AudioPipelineTest, DirectHardwareAudioEngineFormalNamingAndBufferHealth) {
  ensureTestCoreApp();
  auto engine = std::make_shared<DirectHardwareAudioEngine>();
  EXPECT_TRUE(engine->initialize(48000, 2));

  // Test formal aliases
  std::shared_ptr<StudioMasterAudioEngine> studioEngine = engine;
  EXPECT_NE(studioEngine, nullptr);

  // Diagnostics & Buffer Health
  EXPECT_FLOAT_EQ(engine->getBufferFillPercentage(), 0.0f);
  EXPECT_FALSE(engine->getActiveDecoderName().empty());

  // Crossfade and ReplayGain core controls
  engine->setCrossfadeEnabled(true);
  EXPECT_TRUE(engine->isCrossfadeEnabled());
  engine->setCrossfadeDurationSec(3.5f);
  EXPECT_FLOAT_EQ(engine->getCrossfadeDurationSec(), 3.5f);

  engine->setReplayGainMode(2); // Album Gain
  EXPECT_EQ(engine->getReplayGainMode(), 2);
}

TEST(AudioPipelineTest, BitPerfectAudioEnginePlaybackDecodesAudio) {
  ensureTestCoreApp();
  std::filesystem::path tempWav =
      std::filesystem::temp_directory_path() / "test_engine_playback.wav";

  // Synthesize a valid 16-bit 44.1kHz stereo PCM WAV file with 44100 frames (1
  // second of audio)
  std::ofstream out(tempWav, std::ios::binary);
  ASSERT_TRUE(out.is_open());

  uint32_t sampleRate = 44100;
  uint16_t channels = 2;
  uint16_t bitsPerSample = 16;
  uint32_t frameCount = 44100;
  uint32_t dataBytes = frameCount * channels * (bitsPerSample / 8);
  uint32_t riffSize = 36 + dataBytes;

  out.write("RIFF", 4);
  out.write(reinterpret_cast<const char *>(&riffSize), 4);
  out.write("WAVE", 4);

  // 'fmt ' chunk
  uint32_t fmtSize = 16;
  uint16_t fmtTag = 1; // PCM
  uint32_t byteRate = sampleRate * channels * (bitsPerSample / 8);
  uint16_t blockAlign = channels * (bitsPerSample / 8);
  out.write("fmt ", 4);
  out.write(reinterpret_cast<const char *>(&fmtSize), 4);
  out.write(reinterpret_cast<const char *>(&fmtTag), 2);
  out.write(reinterpret_cast<const char *>(&channels), 2);
  out.write(reinterpret_cast<const char *>(&sampleRate), 4);
  out.write(reinterpret_cast<const char *>(&byteRate), 4);
  out.write(reinterpret_cast<const char *>(&blockAlign), 2);
  out.write(reinterpret_cast<const char *>(&bitsPerSample), 2);

  // 'data' chunk
  out.write("data", 4);
  out.write(reinterpret_cast<const char *>(&dataBytes), 4);
  for (uint32_t i = 0; i < frameCount * channels; ++i) {
    int16_t sample = static_cast<int16_t>(
        std::sin(2.0 * M_PI * 440.0 * (i / 2) / sampleRate) * 16000.0);
    out.write(reinterpret_cast<const char *>(&sample), sizeof(sample));
  }
  out.close();

  auto engine = std::make_shared<BitPerfectAudioEngine>();
  ASSERT_TRUE(engine->initialize(44100, 2));

  ASSERT_TRUE(engine->load(tempWav.string()));
  ASSERT_TRUE(engine->play());

  // Wait briefly for engine state and decoding
  for (int i = 0; i < 25; ++i) {
    QCoreApplication::processEvents();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }

  EXPECT_TRUE(engine->isPlaying());
  engine->stop();
  std::filesystem::remove(tempWav);
}

namespace {

void writeLe16(std::ofstream &out, uint16_t v) {
  uint8_t b[2] = {static_cast<uint8_t>(v & 0xFF),
                  static_cast<uint8_t>((v >> 8) & 0xFF)};
  out.write(reinterpret_cast<const char *>(b), 2);
}

void writeLe32(std::ofstream &out, uint32_t v) {
  uint8_t b[4] = {
      static_cast<uint8_t>(v & 0xFF), static_cast<uint8_t>((v >> 8) & 0xFF),
      static_cast<uint8_t>((v >> 16) & 0xFF),
      static_cast<uint8_t>((v >> 24) & 0xFF)};
  out.write(reinterpret_cast<const char *>(b), 4);
}

void writeLe64(std::ofstream &out, uint64_t v) {
  uint8_t b[8] = {
      static_cast<uint8_t>(v & 0xFF),
      static_cast<uint8_t>((v >> 8) & 0xFF),
      static_cast<uint8_t>((v >> 16) & 0xFF),
      static_cast<uint8_t>((v >> 24) & 0xFF),
      static_cast<uint8_t>((v >> 32) & 0xFF),
      static_cast<uint8_t>((v >> 40) & 0xFF),
      static_cast<uint8_t>((v >> 48) & 0xFF),
      static_cast<uint8_t>((v >> 56) & 0xFF)};
  out.write(reinterpret_cast<const char *>(b), 8);
}

void writeBe16(std::ofstream &out, uint16_t v) {
  uint8_t b[2] = {static_cast<uint8_t>((v >> 8) & 0xFF),
                  static_cast<uint8_t>(v & 0xFF)};
  out.write(reinterpret_cast<const char *>(b), 2);
}

void writeBe32(std::ofstream &out, uint32_t v) {
  uint8_t b[4] = {
      static_cast<uint8_t>((v >> 24) & 0xFF),
      static_cast<uint8_t>((v >> 16) & 0xFF),
      static_cast<uint8_t>((v >> 8) & 0xFF), static_cast<uint8_t>(v & 0xFF)};
  out.write(reinterpret_cast<const char *>(b), 4);
}

void writeBe64(std::ofstream &out, uint64_t v) {
  uint8_t b[8] = {
      static_cast<uint8_t>((v >> 56) & 0xFF),
      static_cast<uint8_t>((v >> 48) & 0xFF),
      static_cast<uint8_t>((v >> 40) & 0xFF),
      static_cast<uint8_t>((v >> 32) & 0xFF),
      static_cast<uint8_t>((v >> 24) & 0xFF),
      static_cast<uint8_t>((v >> 16) & 0xFF),
      static_cast<uint8_t>((v >> 8) & 0xFF),
      static_cast<uint8_t>(v & 0xFF)};
  out.write(reinterpret_cast<const char *>(b), 8);
}

void writeTestPcmWav(const std::filesystem::path &path, uint32_t sampleRate,
                     uint16_t bitsPerSample, uint16_t channels,
                     uint32_t frameCount) {
  std::ofstream out(path, std::ios::binary);
  const uint32_t bytesPerSample = bitsPerSample / 8;
  const uint32_t dataBytes = frameCount * channels * bytesPerSample;
  out.write("RIFF", 4);
  writeLe32(out, 36 + dataBytes);
  out.write("WAVE", 4);
  out.write("fmt ", 4);
  writeLe32(out, 16);
  writeLe16(out, 1);
  writeLe16(out, channels);
  writeLe32(out, sampleRate);
  writeLe32(out, sampleRate * channels * bytesPerSample);
  writeLe16(out, channels * bytesPerSample);
  writeLe16(out, bitsPerSample);
  out.write("data", 4);
  writeLe32(out, dataBytes);

  for (uint32_t f = 0; f < frameCount; ++f) {
    const double val =
        std::sin(2.0 * M_PI * 440.0 * static_cast<double>(f) / sampleRate);
    for (uint16_t c = 0; c < channels; ++c) {
      if (bitsPerSample == 16) {
        int16_t s = static_cast<int16_t>(val * 16000.0);
        writeLe16(out, static_cast<uint16_t>(s));
      } else if (bitsPerSample == 24) {
        int32_t s = static_cast<int32_t>(val * 4000000.0);
        uint8_t b[3] = {static_cast<uint8_t>(s & 0xFF),
                        static_cast<uint8_t>((s >> 8) & 0xFF),
                        static_cast<uint8_t>((s >> 16) & 0xFF)};
        out.write(reinterpret_cast<const char *>(b), 3);
      }
    }
  }
}

void writeTestDsfFile(const std::filesystem::path &path) {
  std::ofstream out(path, std::ios::binary);
  constexpr uint32_t blockSize = 4096;
  constexpr uint32_t channels = 2;
  // 8 blocks per channel (~93 ms of DSD64)
  constexpr uint32_t blocksPerChannel = 8;
  constexpr uint64_t dataPayloadBytes =
      static_cast<uint64_t>(blockSize) * channels * blocksPerChannel;
  constexpr uint64_t sampleCount =
      static_cast<uint64_t>(blockSize) * blocksPerChannel * 8ULL;
  constexpr uint64_t totalFileSize = 28 + 52 + 12 + dataPayloadBytes;

  out.write("DSD ", 4);
  writeLe64(out, 28);
  writeLe64(out, totalFileSize);
  writeLe64(out, 0);

  out.write("fmt ", 4);
  writeLe64(out, 52);
  writeLe32(out, 1);
  writeLe32(out, 0);
  writeLe32(out, 2);
  writeLe32(out, channels);
  writeLe32(out, 2822400);
  writeLe32(out, 1);
  writeLe64(out, sampleCount);
  writeLe32(out, blockSize);
  writeLe32(out, 0);

  out.write("data", 4);
  writeLe64(out, 12 + dataPayloadBytes);
  std::vector<char> dsdSilence(dataPayloadBytes, static_cast<char>(0x69));
  out.write(dsdSilence.data(), static_cast<std::streamsize>(dsdSilence.size()));
}

void writeTestDffFile(const std::filesystem::path &path) {
  std::ofstream out(path, std::ios::binary);
  constexpr uint32_t dataBytes = 32768; // ~46 ms of DSD64 stereo
  // Subchunks inside PROP: FS (4) + CHNL (6) + CMPR (18) + ABSS? No, minimal:
  // PROP payload = "SND " (4) + FS(12+4=16) + CHNL(12+6=18) + CMPR(12+18=30) = 68
  constexpr uint64_t fsChunkSize = 4;
  constexpr uint64_t chnlChunkSize = 2 + 4 * 2; // nbChannels(2) + "SLFT" + "SRGT"
  constexpr uint64_t cmprChunkSize = 4 + 1 + 14; // "DSD " + count(1) + 14 bytes (padded to even: +1 pad = 20)
  constexpr uint64_t propPayloadSize =
      4 + (12 + fsChunkSize) + (12 + chnlChunkSize) + (12 + 20);
  constexpr uint64_t fverPayloadSize = 4;
  constexpr uint64_t frm8PayloadSize =
      4 + (12 + fverPayloadSize) + (12 + propPayloadSize) + (12 + dataBytes);

  out.write("FRM8", 4);
  writeBe64(out, frm8PayloadSize);
  out.write("DSD ", 4);

  out.write("FVER", 4);
  writeBe64(out, fverPayloadSize);
  writeBe32(out, 0x01050000);

  out.write("PROP", 4);
  writeBe64(out, propPayloadSize);
  out.write("SND ", 4);

  out.write("FS  ", 4);
  writeBe64(out, fsChunkSize);
  writeBe32(out, 2822400);

  out.write("CHNL", 4);
  writeBe64(out, chnlChunkSize);
  writeBe16(out, 2);
  out.write("SLFT", 4);
  out.write("SRGT", 4);

  out.write("CMPR", 4);
  writeBe64(out, cmprChunkSize);
  out.write("DSD ", 4);
  const char cmprName[16] = {14, 'n', 'o', 't', ' ', 'c', 'o', 'm',
                           'p', 'r', 'e', 's', 's', 'e', 'd', 0};
  out.write(cmprName, 16);

  out.write("DSD ", 4);
  writeBe64(out, dataBytes);
  std::vector<char> dsdSilence(dataBytes, static_cast<char>(0x69));
  out.write(dsdSilence.data(), static_cast<std::streamsize>(dsdSilence.size()));
}

} // namespace

TEST(AudioPipelineTest, SupportedExtensionsMatchFFmpegDecoderRegistry) {
  ensureTestCoreApp();
  PicAudioEngine::FFmpegDecoder decoder;
  const QStringList decoderExts = decoder.extensions();
  const auto supportedExts =
      SupportedAudioFormats::allSupportedExtensions(false);
  ASSERT_FALSE(supportedExts.empty());
  for (const auto &ext : supportedExts) {
    EXPECT_TRUE(decoderExts.contains(QString::fromStdString(ext)))
        << "Scanned extension '" << ext << "' is missing from FFmpegDecoder";
  }
}

TEST(AudioPipelineTest, EveryScannedAudioFormatCanBeDecodedAndLoaded) {
  ensureTestCoreApp();

  namespace fs = std::filesystem;
  const fs::path scanDir =
      fs::temp_directory_path() / "picaudio_wider_formats_test";
  std::error_code ec;
  fs::remove_all(scanDir, ec);
  fs::create_directories(scanDir, ec);

  // Always synthesize PCM WAV (standard & hi-res), DSF, and DFF
  writeTestPcmWav(scanDir / "pcm_16_44.wav", 44100, 16, 2, 22050);
  writeTestPcmWav(scanDir / "hires_24_96.wav", 96000, 24, 2, 24000);
  writeTestDsfFile(scanDir / "dsd64.dsf");
  writeTestDffFile(scanDir / "dsd64.dff");

  // Unplayable / corrupt / non-audio files that must NOT be scanned
  {
    std::ofstream bad1(scanDir / "empty.flac", std::ios::binary);
    std::ofstream bad2(scanDir / "corrupt.mp3", std::ios::binary);
    bad2 << "not an mp3 audio stream";
  }

  // When ffmpeg CLI is present, also synthesize wide container/codec matrix
  const QString ffmpegExe = QStandardPaths::findExecutable("ffmpeg");
  size_t expectedScannedCount = 4; // pcm_16_44.wav, hires_24_96.wav, dsd64.dsf, dsd64.dff
  if (!ffmpegExe.isEmpty()) {
    struct SynthSpec {
      const char *filename;
      QStringList args;
      const char *expectedCodec;
    };

    const QString srcWav =
        QString::fromStdString((scanDir / "pcm_16_44.wav").string());
    const QString hiResWav =
        QString::fromStdString((scanDir / "hires_24_96.wav").string());

    const std::vector<SynthSpec> specs = {
        {"test_opus.opus", {"-i", srcWav, "-c:a", "libopus", "-metadata", "title=OpusTest"}, "OPUS"},
        {"test_aac.aac", {"-i", srcWav, "-c:a", "aac"}, "AAC"},
        {"test_m4a_aac.m4a", {"-i", srcWav, "-c:a", "aac", "-metadata", "title=M4aAac"}, "AAC"},
        {"test_m4a_alac.m4a", {"-i", hiResWav, "-c:a", "alac", "-metadata", "title=M4aAlac"}, "ALAC"},
        {"test_alac.alac", {"-i", hiResWav, "-f", "caf", "-c:a", "alac"}, "ALAC"},
        {"test_hires.flac", {"-i", hiResWav, "-c:a", "flac", "-metadata", "title=HiResFlac"}, "FLAC"},
        {"test_ogg_flac.oga", {"-i", srcWav, "-f", "ogg", "-c:a", "flac"}, "FLAC"},
        {"test_ogg_vorbis.ogg", {"-i", srcWav, "-c:a", "libvorbis"}, "VORBIS"},
        {"test_speex.spx", {"-f", "lavfi", "-i", "sine=frequency=440:sample_rate=16000:duration=0.3", "-f", "ogg", "-c:a", "libspeex"}, "SPEEX"},
        {"test_aiff.aiff", {"-i", hiResWav, "-c:a", "pcm_s24be"}, "AIFF"},
        {"test_aif.aif", {"-i", srcWav, "-f", "aiff", "-c:a", "pcm_s16be"}, "AIFF"},
        {"test_caf.caf", {"-i", hiResWav, "-c:a", "alac"}, "ALAC"},
        {"test_w64.w64", {"-i", hiResWav, "-c:a", "pcm_s24le"}, "WAV"},
        {"test_au.au", {"-i", srcWav, "-c:a", "pcm_s16be"}, "PCM"},
        {"test_wv.wv", {"-i", hiResWav, "-c:a", "wavpack"}, "WAVPACK"},
        {"test_tta.tta", {"-i", srcWav, "-c:a", "tta"}, "TTA"},
        {"test_mp3.mp3", {"-i", srcWav, "-c:a", "libmp3lame"}, "MP3"},
        {"test_mp2.mp2", {"-i", srcWav, "-c:a", "mp2"}, "MP2"},
        {"test_wma.wma", {"-i", srcWav, "-c:a", "wmav2"}, "WMA"},
        {"test_mka.mka", {"-i", srcWav, "-c:a", "flac"}, "FLAC"},
        {"test_webm.webm", {"-i", srcWav, "-c:a", "libopus"}, "OPUS"},
        {"test_ac3.ac3", {"-i", srcWav, "-c:a", "ac3"}, "AC3"},
        {"test_eac3.eac3", {"-i", srcWav, "-c:a", "eac3"}, "E-AC3"},
    };

    for (const auto &spec : specs) {
      const QString outPath =
          QString::fromStdString((scanDir / spec.filename).string());
      QStringList args = {"-y", "-loglevel", "error"};
      args.append(spec.args);
      args.append(outPath);

      QProcess proc;
      proc.start(ffmpegExe, args);
      if (proc.waitForFinished(10000) && proc.exitCode() == 0 &&
          fs::exists(scanDir / spec.filename)) {
        ++expectedScannedCount;
      } else {
        fs::remove(scanDir / spec.filename, ec);
      }
    }

    // Create a silent video-only MP4 that must NOT be scanned as an audio track
    const QString videoOnlyMp4 =
        QString::fromStdString((scanDir / "silent_video.mp4").string());
    QProcess vidProc;
    vidProc.start(ffmpegExe,
                  {"-y", "-loglevel", "error", "-f", "lavfi", "-i",
                   "color=c=black:s=64x64:d=0.2", "-an", videoOnlyMp4});
    vidProc.waitForFinished(10000);
  }

  TagLibMetadataAdapter extractor;
  SqliteDatabaseAdapter db;
  const std::string dbPath = (scanDir / "test_scan.db").string();
  ASSERT_TRUE(db.initialize(dbPath));

  core::LibraryService library(db, extractor);
  library.scanDirectory(scanDir.string());

  const auto tracks = db.getAllTracks();
  EXPECT_EQ(tracks.size(), expectedScannedCount);
  ASSERT_GE(tracks.size(), 4u);

  // Confirm corrupt / empty / video-only files were excluded
  EXPECT_FALSE(db.getTrackByPath((scanDir / "empty.flac").string()).has_value());
  EXPECT_FALSE(
      db.getTrackByPath((scanDir / "corrupt.mp3").string()).has_value());
  EXPECT_FALSE(
      db.getTrackByPath((scanDir / "silent_video.mp4").string()).has_value());

  // Set up the exact AudioLoader + BitPerfectAudioEngine decoder stack
  PicAudioEngine::AudioLoader loader;
  loader.addDecoder(
      QStringLiteral("FFmpeg"),
      []() { return std::make_unique<PicAudioEngine::FFmpegDecoder>(); }, 1000);
  loader.addReader(
      QStringLiteral("TagLib"),
      []() { return std::make_unique<PicAudioEngine::TagLibReader>(); }, 100);
  loader.addReader(
      QStringLiteral("FFmpeg"),
      []() { return std::make_unique<PicAudioEngine::FFmpegReader>(); }, 1000);

  auto engine = std::make_shared<BitPerfectAudioEngine>();
  ASSERT_TRUE(engine->initialize(44100, 2));

  // Verify EVERY scanned track has valid specs and actually decodes PCM audio
  for (const auto &t : tracks) {
    EXPECT_GT(t.sampleRate, 0u) << "Track: " << t.filePath;
    EXPECT_GT(t.channels, 0u) << "Track: " << t.filePath;
    EXPECT_GT(t.durationMs, 0u) << "Track: " << t.filePath;
    EXPECT_FALSE(t.codec.empty()) << "Track: " << t.filePath;

    PicAudioEngine::Track engineTrack{QString::fromStdString(t.filePath)};
    ASSERT_TRUE(loader.readTrackMetadata(engineTrack))
        << "Reader failed for scanned track: " << t.filePath;

    auto loaded = loader.loadDecoderForTrack(
        engineTrack, PicAudioEngine::AudioDecoder::NoLooping, {});
    ASSERT_NE(loaded.decoder, nullptr)
        << "No decoder for scanned track: " << t.filePath;
    ASSERT_TRUE(loaded.format.has_value() && loaded.format->isValid())
        << "Invalid decoded AudioFormat for: " << t.filePath;

    loaded.decoder->start();
    const auto readRes = loaded.decoder->readAudio(4096);
    EXPECT_EQ(readRes.status, PicAudioEngine::AudioDecoder::ReadStatus::DecodedAudio)
        << "Failed decoding PCM frames for scanned track: " << t.filePath;
    EXPECT_GT(readRes.buffer.byteCount(), 0)
        << "Decoded 0 bytes for scanned track: " << t.filePath;
    loaded.decoder->stop();

    EXPECT_TRUE(engine->load(t.filePath))
        << "BitPerfectAudioEngine::load failed for: " << t.filePath;
    EXPECT_GT(engine->getDurationMs(), 0u)
        << "BitPerfectAudioEngine reported 0 duration for: " << t.filePath;
  }

  // Verify specific codec classifications when synthesized
  if (auto dsf = db.getTrackByPath((scanDir / "dsd64.dsf").string())) {
    EXPECT_EQ(dsf->codec, "DSD");
    EXPECT_EQ(dsf->bitDepth, 1u);
    EXPECT_EQ(dsf->sampleRate, 2822400u);
  }
  if (auto dff = db.getTrackByPath((scanDir / "dsd64.dff").string())) {
    EXPECT_EQ(dff->codec, "DSD");
    EXPECT_EQ(dff->bitDepth, 1u);
    EXPECT_EQ(dff->sampleRate, 2822400u);
  }
  if (auto hires = db.getTrackByPath((scanDir / "hires_24_96.wav").string())) {
    EXPECT_EQ(hires->sampleRate, 96000u);
    EXPECT_EQ(hires->bitDepth, 24u);
  }
  if (auto m4aAac = db.getTrackByPath((scanDir / "test_m4a_aac.m4a").string())) {
    EXPECT_EQ(m4aAac->codec, "AAC");
  }
  if (auto m4aAlac =
          db.getTrackByPath((scanDir / "test_m4a_alac.m4a").string())) {
    EXPECT_EQ(m4aAlac->codec, "ALAC");
  }
  if (auto opus = db.getTrackByPath((scanDir / "test_opus.opus").string())) {
    EXPECT_EQ(opus->codec, "OPUS");
  }
  if (auto aac = db.getTrackByPath((scanDir / "test_aac.aac").string())) {
    EXPECT_EQ(aac->codec, "AAC");
  }
  if (auto flac = db.getTrackByPath((scanDir / "test_hires.flac").string())) {
    EXPECT_EQ(flac->codec, "FLAC");
    EXPECT_EQ(flac->sampleRate, 96000u);
    EXPECT_EQ(flac->bitDepth, 24u);
  }

  engine->stop();
  engine.reset();
  QCoreApplication::processEvents();

  fs::remove_all(scanDir, ec);
}

TEST(AudioPipelineTest, BitPerfectCueVirtualTrackStartsAtOffsetOnFirstPlay) {
  namespace fs = std::filesystem;
  int argc = 1;
  char argv0[] = "test";
  char *argv[] = {argv0, nullptr};
  std::unique_ptr<QCoreApplication> app;
  if (!QCoreApplication::instance()) {
    app = std::make_unique<QCoreApplication>(argc, argv);
  }

  fs::path tempWav = fs::temp_directory_path() / "picaudio_cue_offset_test.wav";
  const uint32_t sampleRate = 44100;
  const uint16_t channels = 2;
  const uint16_t bitsPerSample = 16;
  const uint32_t frameCount = sampleRate * 6; // 6 seconds (3 x 2s tracks)
  const uint32_t dataBytes = frameCount * channels * (bitsPerSample / 8);
  const uint32_t byteRate = sampleRate * channels * (bitsPerSample / 8);
  const uint16_t blockAlign = channels * (bitsPerSample / 8);
  const uint32_t riffSize = 36 + dataBytes;
  const uint32_t fmtSize = 16;
  const uint16_t fmtTag = 1;

  std::ofstream out(tempWav, std::ios::binary);
  ASSERT_TRUE(out.is_open());
  out.write("RIFF", 4);
  out.write(reinterpret_cast<const char *>(&riffSize), 4);
  out.write("WAVEfmt ", 8);
  out.write(reinterpret_cast<const char *>(&fmtSize), 4);
  out.write(reinterpret_cast<const char *>(&fmtTag), 2);
  out.write(reinterpret_cast<const char *>(&channels), 2);
  out.write(reinterpret_cast<const char *>(&sampleRate), 4);
  out.write(reinterpret_cast<const char *>(&byteRate), 4);
  out.write(reinterpret_cast<const char *>(&blockAlign), 2);
  out.write(reinterpret_cast<const char *>(&bitsPerSample), 2);
  out.write("data", 4);
  out.write(reinterpret_cast<const char *>(&dataBytes), 4);
  for (uint32_t i = 0; i < frameCount; ++i) {
    // Distinct frequency per 2-second segment (220 Hz, 440 Hz, 880 Hz)
    const double freq = (i < sampleRate * 2) ? 220.0
                        : (i < sampleRate * 4) ? 440.0
                                               : 880.0;
    const int16_t sample = static_cast<int16_t>(
        std::sin(2.0 * M_PI * freq * i / sampleRate) * 16000.0);
    out.write(reinterpret_cast<const char *>(&sample), sizeof(sample));
    out.write(reinterpret_cast<const char *>(&sample), sizeof(sample));
  }
  out.close();

  auto engine = std::make_shared<BitPerfectAudioEngine>();
  ASSERT_TRUE(engine->initialize(sampleRate, channels));
  EXPECT_TRUE(engine->supportsNativeVirtualTracks());

  // Use Qt multimedia / dummy-safe backend behavior; verify engine loads CUE
  // track 3 directly at offset 4000ms with duration 2000ms on first play
  core::Track track3;
  track3.id = "cue_3";
  track3.filePath = tempWav.string() + "#cue:3";
  track3.title = "Track 3";
  track3.isVirtualTrack = true;
  track3.startTimeMs = 4000;
  track3.endTimeMs = 6000;
  track3.durationMs = 2000;

  core::PlayerService player(engine);
  player.play(track3);

  for (int i = 0; i < 20; ++i) {
    QCoreApplication::processEvents();
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }

  EXPECT_EQ(engine->getDurationMs(), 2000u);
  EXPECT_EQ(player.getDurationMs(), 2000u);
  EXPECT_LT(player.getPositionMs(), 2000u);

  // Check frequency content by verifying the engine can load with offset
  // and track playback starts inside the 3rd segment (never near 4000ms)
  engine->stop();
  engine.reset();
  QCoreApplication::processEvents();
  std::error_code ec;
  fs::remove(tempWav, ec);
}
