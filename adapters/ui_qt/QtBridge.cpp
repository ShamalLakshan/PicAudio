#include "QtBridge.hpp"
#include "audio/CueSheetParser.hpp"
#include "audio/SupportedAudioFormats.hpp"
#include "audio/WaveformExtractor.hpp"
#include "audio/dsp/AutoEqDatabase.hpp"
#include "audio/dsp/EqFileParser.hpp"
#include "core/services/PlaylistService.hpp"
#include "dsp/equalizerdsp.h"
#include "metadata/TagLibMetadataAdapter.hpp"
#include "plugin/PluginManager.hpp"
#include "providers/AlbumArtImageProvider.hpp"
#include "providers/ArtistImageManager.hpp"
#include "providers/CoverArtArchiveService.hpp"
#include "providers/PluginCanvasItem.hpp"
#include <QQmlEngine>
#include <mutex>
#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QMimeData>
#include <QQmlApplicationEngine>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTextStream>
#include <QTranslator>
#include <QUrl>
#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <random>
#include <set>

QtBridge::QtBridge(core::PlayerService &player, core::LibraryService &library,
                   adapters::ThemeLoader *themeLoader, QObject *parent)
  : QObject(parent), m_player(player), m_library(library),
    m_themeLoader(themeLoader) {

  static std::once_flag s_canvasTypeRegistered;
  std::call_once(s_canvasTypeRegistered, []() {
    qmlRegisterType<PluginCanvasItem>("PicAudioCanvas", 1, 0,
                                      "PluginCanvasItem");
  });

  // Initialize hotkeys registry
  initDefaultHotkeys();

  // Initialize AutoEq database
  adapters::AutoEqDatabase::instance().initialize();

  m_albumModel = new AlbumListModel(&m_library.getDatabasePort(), this);
  m_trackModel = new TrackListModel(&m_library.getDatabasePort(), this);
  m_albumDetailTrackModel =
      new TrackListModel(&m_library.getDatabasePort(), this);
  m_queueTrackModel = new TrackListModel(&m_library.getDatabasePort(), this);
  m_historyTrackModel = new TrackListModel(&m_library.getDatabasePort(), this);

  m_tabService = std::make_unique<core::TabService>();
  QString configDir =
      QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
  QDir().mkpath(configDir);
  QString tabSessionPath = configDir + "/tab_session.json";
  m_tabService->loadFromFile(tabSessionPath.toStdString());

  m_tabModel = new TabListModel(m_tabService.get(), this);
  m_layoutModel = new LayoutModel(this);
  m_layoutModel->setAutoSave(true);
  m_viewRegistryModel = new ViewRegistryModel(this);

  // Tabs only switch the main panel source; sidebars and surrounding panels
  // stay consistent across tabs.
  connect(m_tabModel, &TabListModel::tabSwitched, this,
          [this](int /*oldIndex*/, int /*newIndex*/, const QString &sourceId,
                 const QString & /*viewId*/) { applyTabSource(sourceId); });

  // Wire layout preset changes to active tab view recommendations
  connect(
      m_layoutModel, &LayoutModel::presetApplied, this,
      [this](const QString & /*presetId*/, const QString &recommendedViewId) {
        if (m_tabModel && !recommendedViewId.isEmpty()) {
          if (!m_tabModel->isActiveTabLocked()) {
            m_tabModel->updateActiveView(recommendedViewId);
          }
        }
      });

  // Apply initial source scoping for active tab
  if (m_tabModel) {
    applyTabSource(m_tabModel->activeSourceId());
  }

  m_waveformExtractor = std::make_unique<adapters::WaveformExtractor>();

  m_mediaDevices = new QMediaDevices(this);
  connect(m_mediaDevices, &QMediaDevices::audioOutputsChanged, this,
          &QtBridge::refreshAudioDevices);
  refreshAudioDevices();

  if (m_themeLoader) {
    connect(m_themeLoader, &adapters::ThemeLoader::themeChanged, this,
            [this]() {
              QSettings s("PicAudio", "PicAudio");
              s.setValue("appearance/themeId", m_themeLoader->themeId());
            });
    connect(m_themeLoader, &adapters::ThemeLoader::uiScaleChanged, this,
            [this]() {
              QSettings s("PicAudio", "PicAudio");
              s.setValue("appearance/uiScale", m_themeLoader->uiScale());
              s.setValue("appearance/densityPreset",
                         m_themeLoader->densityPreset());
            });
  }

  initTableColumns();
  loadColumnSettings();
  loadViewLayoutSettings();
  loadSettings();

  QString artistsCacheDir =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/artists";
  m_artistImageManager =
      std::make_unique<adapters::ArtistImageManager>(artistsCacheDir, this);
  m_artistImageManager->setOnlineFetchingEnabled(m_fetchArtistImagesOnline);
  connect(m_artistImageManager.get(),
          &adapters::ArtistImageManager::artistImageReady, this,
          [this](const QString &artistName, const QString & /*diskPath*/) {
            emit artistArtChanged(artistName);
          });

  m_coverArtArchiveService =
      std::make_unique<adapters::CoverArtArchiveService>(nullptr, this);
  m_coverArtArchiveService->setEnabled(m_coverArtArchiveEnabled);
  connect(m_coverArtArchiveService.get(),
          &adapters::CoverArtArchiveService::searchStarted, this,
          &QtBridge::coverArtSearchStarted);
  connect(m_coverArtArchiveService.get(),
          &adapters::CoverArtArchiveService::searchStatus, this,
          &QtBridge::coverArtSearchStatus);
  connect(m_coverArtArchiveService.get(),
          &adapters::CoverArtArchiveService::searchResultsReady, this,
          &QtBridge::coverArtSearchResultsReady);
  connect(m_coverArtArchiveService.get(),
          &adapters::CoverArtArchiveService::thumbnailReady, this,
          &QtBridge::coverArtThumbnailReady);
  connect(m_coverArtArchiveService.get(),
          &adapters::CoverArtArchiveService::searchFailed, this,
          &QtBridge::coverArtSearchFailed);
  connect(m_coverArtArchiveService.get(),
          &adapters::CoverArtArchiveService::artworkDownloaded, this,
          [this](const QString &mbid, const QByteArray &data,
                 const QString &mimeType) {
            m_pendingArchiveMbid = mbid;
            m_pendingArchiveBytes = data;
            m_pendingArchiveMime = mimeType;
            const QString dataUrl =
                QStringLiteral("data:%1;base64,%2")
                    .arg(mimeType, QString::fromLatin1(data.toBase64()));
            emit coverArtArchiveReady(mbid, dataUrl);
          });
  connect(m_coverArtArchiveService.get(),
          &adapters::CoverArtArchiveService::artworkDownloadFailed, this,
          &QtBridge::coverArtArchiveDownloadFailed);

  populateDefaultSmartPlaylists();
  setupFilesystemWatcher();
  refreshLibraryStats();
  refreshHistory();
  setupPositionTimer();
  setupVisualizerTimer();

  m_dspSettingsSaveTimer = new QTimer(this);
  m_dspSettingsSaveTimer->setSingleShot(true);
  m_dspSettingsSaveTimer->setInterval(350);
  connect(m_dspSettingsSaveTimer, &QTimer::timeout, this,
          &QtBridge::flushDspAndEqSettings);

  connect(m_trackModel, &TrackListModel::sortChanged, this,
          &QtBridge::saveColumnSettings);

  if (m_autoScanOnStartup && !m_monitoredFolders.isEmpty()) {
    rescanAllMonitoredFolders();
  }
}

QtBridge::~QtBridge() {
  if (m_tabService) {
    QString configDir =
        QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    m_tabService->saveToFile((configDir + "/tab_session.json").toStdString());
  }
  savePlaybackSession();
  saveViewLayoutSettings();
  saveColumnSettings();
  flushDspAndEqSettings();
  saveSettings();
}

void QtBridge::loadSettings() {
  loadDspAndEqSettings();
  QSettings s("PicAudio", "PicAudio");

  // Playback & DSP
  m_gaplessPlayback = s.value("playback/gaplessPlayback", true).toBool();
  m_crossfadeEnabled = s.value("playback/crossfadeEnabled", false).toBool();
  m_crossfadeDurationSec =
      s.value("playback/crossfadeDurationSec", 2.0).toReal();
  m_crossfadeCurve =
      s.value("playback/crossfadeCurve", "Equal Power (Constant Volume)")
          .toString();
  m_replayGainMode =
      s.value("playback/replayGainMode", "Smart Gain (Auto Track/Album)")
          .toString();
  m_replayGainPreampDb = s.value("playback/replayGainPreampDb", 0).toInt();
  m_replayGainPreampWithoutGainDb =
      s.value("playback/replayGainPreampWithoutGainDb", -6).toInt();
  m_truePeakLimiter = s.value("playback/truePeakLimiter", true).toBool();
  m_shortSeekStepSec = s.value("playback/shortSeekStepSec", 5).toInt();
  m_longSeekStepSec = s.value("playback/longSeekStepSec", 30).toInt();
  m_stopAfterCurrentTrack =
      s.value("playback/stopAfterCurrentTrack", false).toBool();
  m_showRemainingTime = s.value("playback/showRemainingTime", false).toBool();
  m_volumeLocked = s.value("playback/volumeLocked", false).toBool();

  // Queue
  m_doubleClickAction =
      s.value("playback/doubleClickAction", "Play Now").toString();
  m_middleClickAction =
      s.value("playback/middleClickAction", "Queue Last").toString();
  m_queueAutoFillMode =
      s.value("playback/queueAutoFillMode", "Loop Context").toString();
  m_historyRetentionLimit =
      s.value("playback/historyRetentionLimit", 200).toInt();
  m_player.setHistoryLimit(static_cast<size_t>(m_historyRetentionLimit));

  int rMode = s.value("playback/repeatMode", 0).toInt();
  int sMode = s.value("playback/shuffleMode", 0).toInt();
  m_player.setRepeatMode(static_cast<core::RepeatMode>(rMode));
  m_player.setShuffleMode(static_cast<core::ShuffleMode>(sMode));

  // Library & Folders
  m_monitoredFolders = s.value("library/monitoredFolders").toStringList();
  m_filesystemWatcher = s.value("library/filesystemWatcher", true).toBool();
  m_autoScanOnStartup = s.value("library/autoScanOnStartup", false).toBool();
  const QStringList defaultFormats = availableFormatFilterGroups();
  if (s.contains("library/formatFilters")) {
    m_formatFilters = s.value("library/formatFilters").toStringList();
    if (s.value("library/formatFiltersVersion", 1).toInt() < 2) {
      for (const QString &group : defaultFormats) {
        if (!m_formatFilters.contains(group, Qt::CaseInsensitive)) {
          m_formatFilters.append(group);
        }
      }
      s.setValue("library/formatFilters", m_formatFilters);
      s.setValue("library/formatFiltersVersion", 2);
    }
  } else {
    m_formatFilters = defaultFormats;
  }
  syncMetadataFilterGroups();
  m_excludeFolders =
      s.value("library/excludeFolders",
              ".*, node_modules, temp, @eaDir, System Volume Information")
          .toString();
  m_artworkPriority =
      s.value("library/artworkPriority", "Embedded Tags First").toString();
  m_library.getMetadataExtractor().setArtworkPriority(
      m_artworkPriority != "External Folder Art First");
  m_syncRatingsToTags = s.value("library/syncRatingsToTags", false).toBool();
  m_coverArtArchiveEnabled =
      s.value("library/coverArtArchiveEnabled", true).toBool();
  if (m_coverArtArchiveService) {
    m_coverArtArchiveService->setEnabled(m_coverArtArchiveEnabled);
  }
  m_groupAlbumsByTitle = s.value("library/groupAlbumsByTitle", true).toBool();
  m_library.getDatabasePort().setGroupAlbumsByTitle(m_groupAlbumsByTitle);

  // General
  m_language = s.value("general/language", "System Default").toString();
  m_startupAction =
      s.value("general/startupAction", "Restore Session").toString();
  m_closeAction = s.value("general/closeAction", "Exit Application").toString();
  m_minimizeAction =
      s.value("general/minimizeAction", "Minimize to Taskbar").toString();
  m_singleInstance = s.value("general/singleInstance", true).toBool();
  m_updateCheckInterval =
      s.value("general/updateCheckInterval", "Weekly").toString();
  m_showNotifications = s.value("general/showNotifications", true).toBool();
  m_notificationDurationSec =
      s.value("general/notificationDurationSec", 4).toInt();
  m_suppressNotificationsWhenFocused =
      s.value("general/suppressNotificationsWhenFocused", true).toBool();

  // Appearance
  m_fontFamily =
      s.value("appearance/fontFamily", "Inter, sans-serif").toString();
  m_baseFontSize = s.value("appearance/baseFontSize", 11).toInt();
  m_waveformSeekbar = s.value("appearance/waveformSeekbar", true).toBool();
  m_tableRowHeight = s.value("appearance/tableRowHeight", 32).toInt();
  m_tableAlternatingRows =
      s.value("appearance/tableAlternatingRows", false).toBool();
  m_artThumbnailQuality =
      s.value("appearance/artThumbnailQuality", "Smooth (High Quality)")
          .toString();
  m_artCacheLimitMb = s.value("appearance/artCacheLimitMb", 1024).toInt();
  m_showStatusBar = s.value("appearance/showStatusBar", true).toBool();

  if (m_themeLoader) {
    QString savedTheme =
        s.value("appearance/themeId", "dark-studio").toString();
    m_themeLoader->setThemeId(savedTheme);
    qreal savedScale = s.value("appearance/uiScale", 1.15).toReal();
    m_themeLoader->setUiScale(savedScale);
    QString savedDensity =
        s.value("appearance/densityPreset", "Comfortable").toString();
    m_themeLoader->setDensityPreset(savedDensity);
  }

  // Audio Output
  m_audioBackend =
      s.value("audio/backend", "Linux PipeWire Lock-Free Client").toString();
  m_currentAudioDevice =
      s.value("audio/device", "System Default Output").toString();
  m_bitPerfectExclusive = s.value("audio/bitPerfectExclusive", true).toBool();
  m_bufferLatencyMs = s.value("audio/bufferLatencyMs", 50).toInt();
  m_resamplerQuality =
      s.value("audio/resamplerQuality", "SoX Resampler High Quality")
          .toString();
  m_ditherMode =
      s.value("audio/ditherMode", "Flat TPDF (Triangular)").toString();
  m_channelProcessing =
      s.value("audio/channelProcessing", "Stereo Passthrough").toString();
  QString customMat = s.value("audio/customChannelMatrix", "").toString();
  if (!customMat.isEmpty()) {
    m_player.setSerializedChannelMatrix(customMat.toStdString());
  } else {
    setChannelProcessing(m_channelProcessing);
  }

  // Hotkeys & Accelerators
  m_globalMediaKeysEnabled =
      s.value("hotkeys/globalMediaKeysEnabled", true).toBool();
  for (auto &hk : m_hotkeys) {
    hk.currentSequence =
        s.value("hotkeys/" + hk.id, hk.defaultSequence).toString();
  }

  // Metadata & Scrobbling
  m_scrobbleThresholdPercent =
      s.value("metadata/scrobbleThresholdPercent", 50).toInt();
  m_scrobbleThresholdTimeSec =
      s.value("metadata/scrobbleThresholdTimeSec", 240).toInt();
  m_lyricsProviderOrder =
      s.value("metadata/lyricsProviderOrder", "Local .lrc sidecar first")
          .toString();
  m_autoFetchLyrics = s.value("metadata/autoFetchLyrics", true).toBool();
  m_fetchArtistImagesOnline =
      s.value("metadata/fetchArtistImagesOnline", true).toBool();

  // Diagnostics
  m_loggingVerbosity =
      s.value("diagnostics/loggingVerbosity", "Info").toString();
}

void QtBridge::saveSettings() {
  QSettings s("PicAudio", "PicAudio");

  // Playback & DSP
  s.setValue("playback/gaplessPlayback", m_gaplessPlayback);
  s.setValue("playback/crossfadeEnabled", m_crossfadeEnabled);
  s.setValue("playback/crossfadeDurationSec", m_crossfadeDurationSec);
  s.setValue("playback/crossfadeCurve", m_crossfadeCurve);
  s.setValue("playback/replayGainMode", m_replayGainMode);
  s.setValue("playback/replayGainPreampDb", m_replayGainPreampDb);
  s.setValue("playback/replayGainPreampWithoutGainDb",
             m_replayGainPreampWithoutGainDb);
  s.setValue("playback/truePeakLimiter", m_truePeakLimiter);
  s.setValue("playback/shortSeekStepSec", m_shortSeekStepSec);
  s.setValue("playback/longSeekStepSec", m_longSeekStepSec);
  s.setValue("playback/stopAfterCurrentTrack", m_stopAfterCurrentTrack);
  s.setValue("playback/showRemainingTime", m_showRemainingTime);
  s.setValue("playback/volumeLocked", m_volumeLocked);

  // Queue
  s.setValue("playback/doubleClickAction", m_doubleClickAction);
  s.setValue("playback/middleClickAction", m_middleClickAction);
  s.setValue("playback/queueAutoFillMode", m_queueAutoFillMode);
  s.setValue("playback/historyRetentionLimit", m_historyRetentionLimit);
  s.setValue("playback/repeatMode", static_cast<int>(m_player.getRepeatMode()));
  s.setValue("playback/shuffleMode",
             static_cast<int>(m_player.getShuffleMode()));

  // Library & Folders
  s.setValue("library/monitoredFolders", m_monitoredFolders);
  s.setValue("library/filesystemWatcher", m_filesystemWatcher);
  s.setValue("library/autoScanOnStartup", m_autoScanOnStartup);
  s.setValue("library/formatFilters", m_formatFilters);
  s.setValue("library/formatFiltersVersion", 2);
  s.setValue("library/excludeFolders", m_excludeFolders);
  s.setValue("library/artworkPriority", m_artworkPriority);
  s.setValue("library/syncRatingsToTags", m_syncRatingsToTags);
  s.setValue("library/coverArtArchiveEnabled", m_coverArtArchiveEnabled);
  s.setValue("library/groupAlbumsByTitle", m_groupAlbumsByTitle);

  // General
  s.setValue("general/language", m_language);
  s.setValue("general/startupAction", m_startupAction);
  s.setValue("general/closeAction", m_closeAction);
  s.setValue("general/minimizeAction", m_minimizeAction);
  s.setValue("general/singleInstance", m_singleInstance);
  s.setValue("general/updateCheckInterval", m_updateCheckInterval);
  s.setValue("general/showNotifications", m_showNotifications);
  s.setValue("general/notificationDurationSec", m_notificationDurationSec);
  s.setValue("general/suppressNotificationsWhenFocused",
             m_suppressNotificationsWhenFocused);

  // Appearance
  s.setValue("appearance/fontFamily", m_fontFamily);
  s.setValue("appearance/baseFontSize", m_baseFontSize);
  s.setValue("appearance/waveformSeekbar", m_waveformSeekbar);
  s.setValue("appearance/tableRowHeight", m_tableRowHeight);
  s.setValue("appearance/tableAlternatingRows", m_tableAlternatingRows);
  s.setValue("appearance/artThumbnailQuality", m_artThumbnailQuality);
  s.setValue("appearance/artCacheLimitMb", m_artCacheLimitMb);
  s.setValue("appearance/showStatusBar", m_showStatusBar);

  if (m_themeLoader) {
    s.setValue("appearance/themeId", m_themeLoader->themeId());
    s.setValue("appearance/uiScale", m_themeLoader->uiScale());
    s.setValue("appearance/densityPreset", m_themeLoader->densityPreset());
  }

  // Audio Output
  s.setValue("audio/backend", m_audioBackend);
  s.setValue("audio/device", m_currentAudioDevice);
  s.setValue("audio/bitPerfectExclusive", m_bitPerfectExclusive);
  s.setValue("audio/bufferLatencyMs", m_bufferLatencyMs);
  s.setValue("audio/resamplerQuality", m_resamplerQuality);
  s.setValue("audio/ditherMode", m_ditherMode);
  s.setValue("audio/channelProcessing", m_channelProcessing);
  s.setValue("audio/customChannelMatrix", serializeChannelMatrix());

  // Hotkeys
  s.setValue("hotkeys/globalMediaKeysEnabled", m_globalMediaKeysEnabled);
  for (const auto &hk : m_hotkeys) {
    s.setValue("hotkeys/" + hk.id, hk.currentSequence);
  }

  // Metadata & Scrobbling
  s.setValue("metadata/scrobbleThresholdPercent", m_scrobbleThresholdPercent);
  s.setValue("metadata/scrobbleThresholdTimeSec", m_scrobbleThresholdTimeSec);
  s.setValue("metadata/lyricsProviderOrder", m_lyricsProviderOrder);
  s.setValue("metadata/autoFetchLyrics", m_autoFetchLyrics);
  s.setValue("metadata/fetchArtistImagesOnline", m_fetchArtistImagesOnline);

  // Diagnostics
  s.setValue("diagnostics/loggingVerbosity", m_loggingVerbosity);

  emit settingsChanged();
  emit playbackSettingsChanged();
  emit queueSettingsChanged();
  emit librarySettingsChanged();
  emit audioSettingsChanged();
  emit hotkeysChanged();
  emit metadataSettingsChanged();
  emit diagnosticsSettingsChanged();
}

void QtBridge::setupPositionTimer() {
  m_positionTimer = new QTimer(this);
  m_positionTimer->setInterval(250);
  connect(m_positionTimer, &QTimer::timeout, this, [this]() {
    if (m_isPlaying) {
      uint64_t realPos = m_player.getPositionMs();
      m_positionMs = static_cast<qint64>(realPos);
      m_positionStr = formatTime(m_positionMs);

      // A-B Looping check
      if (m_loopPointA >= 0 && m_loopPointB > m_loopPointA &&
          m_positionMs >= m_loopPointB) {
        seek(m_loopPointA);
      }

      // CUE virtual track boundary check
      auto curOpt = m_player.getCurrentTrack();
      if (curOpt.has_value() && curOpt->isVirtualTrack &&
          curOpt->durationMs > 0) {
        if (m_positionMs >= static_cast<qint64>(curOpt->durationMs)) {
          nextTrack();
        }
      }

      // Listening statistics & scrobble threshold
      m_currentTrackListenMs += 250;
      if (m_pluginManager) {
        m_pluginManager->routePositionChanged(
            realPos, static_cast<uint64_t>(std::max<qint64>(0, m_durationMs)));
      }
      if (!m_hasScrobbledCurrentTrack && curOpt.has_value()) {
        const qint64 pct = std::clamp(m_scrobbleThresholdPercent, 10, 100);
        const qint64 thresholdMs =
            std::max<qint64>(1000, m_scrobbleThresholdTimeSec * 1000LL);
        const bool pctReached =
            (m_durationMs > 0 && m_positionMs >= (m_durationMs * pct) / 100);
        const bool timeReached =
            (m_positionMs >= thresholdMs ||
             m_currentTrackListenMs >= thresholdMs);
        if (pctReached || timeReached) {
          m_hasScrobbledCurrentTrack = true;
          const uint64_t ts =
              static_cast<uint64_t>(QDateTime::currentSecsSinceEpoch());
          m_library.recordTrackPlayed(curOpt->id, ts);
          if (m_pluginManager) {
            PicAudioTrackInfo info{};
            info.struct_size = sizeof(PicAudioTrackInfo);
            info.id = curOpt->id.c_str();
            info.title = curOpt->title.c_str();
            info.artist = curOpt->artist.c_str();
            info.album = curOpt->album.c_str();
            info.album_artist = curOpt->albumArtist.c_str();
            info.genre = curOpt->genre.c_str();
            info.file_path = curOpt->filePath.c_str();
            info.year = curOpt->year;
            info.track_number = curOpt->trackNumber;
            info.disc_number = curOpt->discNumber;
            info.sample_rate = curOpt->sampleRate;
            info.bitrate = curOpt->bitrate;
            info.bit_depth = curOpt->bitDepth;
            info.channels = static_cast<uint8_t>(curOpt->channels);
            info.duration_ms = curOpt->durationMs;
            m_pluginManager->routeTrackScrobbled(info, ts);
          }
          emit ratingsChanged();
          refreshHistory();
        }
      }

      emit positionChanged();
      updateActiveLyricIndex();

      // Check duration
      uint64_t realDur = m_player.getDurationMs();
      if (realDur > 0 && static_cast<qint64>(realDur) != m_durationMs) {
        m_durationMs = static_cast<qint64>(realDur);
        m_durationStr = formatTime(m_durationMs);
        emit playbackChanged();
      }
    }
  });
}

void QtBridge::setupVisualizerTimer() {
  m_visualizerTimer = new QTimer(this);
  m_visualizerTimer->setInterval(33); // ~30 Hz update timer
  connect(m_visualizerTimer, &QTimer::timeout, this,
          &QtBridge::updateVisualizerData);
  m_visualizerTimer->start();
}

void QtBridge::updateVisualizerData() {
  constexpr size_t kBandCount = 48;
  std::vector<float> bands;

  if (m_pluginManager && !m_pluginManager->activeVisualizerId().isEmpty()) {
    float pluginBands[kBandCount]{};
    const size_t count =
        m_pluginManager->getFrequencyBands(pluginBands, kBandCount);
    if (count > 0) {
      bands.assign(pluginBands, pluginBands + count);
    }
  }

  if (bands.empty()) {
    bands = m_player.getFrequencyBands(kBandCount);
  }

  auto wave = m_player.getWaveformSamples(96);
  const float level = m_player.getAudioLevel();

  const bool hasEnergy = (level > 0.001f);
  bool hasPeakEnergy = false;
  for (float p : m_visualizerPeakState) {
    if (p > 0.005f) {
      hasPeakEnergy = true;
      break;
    }
  }
  if (!hasEnergy && !hasPeakEnergy && !m_isPlaying &&
      m_visualizerLevel < 0.001f && m_visualizerBands.isEmpty()) {
    return;
  }

  // Update peak-hold caps with slow gravity decay
  if (m_visualizerPeakState.size() != bands.size()) {
    m_visualizerPeakState.assign(bands.size(), 0.0f);
  }
  m_visualizerBands.clear();
  m_visualizerPeaks.clear();
  m_visualizerBands.reserve(static_cast<qsizetype>(bands.size()));
  m_visualizerPeaks.reserve(static_cast<qsizetype>(bands.size()));
  for (size_t i = 0; i < bands.size(); ++i) {
    const float val = std::clamp(bands[i], 0.0f, 1.0f);
    float &peak = m_visualizerPeakState[i];
    if (val >= peak) {
      peak = val;
    } else {
      peak = std::max(0.0f, peak - 0.016f);
    }
    m_visualizerBands.append(val);
    m_visualizerPeaks.append(peak);
  }

  m_visualizerWaveform.clear();
  m_visualizerWaveform.reserve(static_cast<qsizetype>(wave.size()));
  for (float w : wave) {
    m_visualizerWaveform.append(w);
  }

  m_visualizerLevel = level;
  emit visualizerDataChanged();
  emit channelLevelsChanged();
}

int QtBridge::visualizerStyle() const {
  QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
  return s.value(QStringLiteral("visualizer/style"), 1).toInt();
}

void QtBridge::setVisualizerStyle(int style) {
  const int clamped = std::clamp(style, 0, 3);
  if (clamped != visualizerStyle()) {
    QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
    s.setValue(QStringLiteral("visualizer/style"), clamped);
    emit visualizerStyleChanged();
  }
}

QString QtBridge::activeVisualizerId() const {
  return m_pluginManager ? m_pluginManager->activeVisualizerId() : QString();
}

void QtBridge::setActiveVisualizerId(const QString &pluginId) {
  if (m_pluginManager) {
    m_pluginManager->setActiveVisualizerId(pluginId);
  }
}

QVariantList QtBridge::getAvailableVisualizers() const {
  QVariantList list;
  QVariantMap builtIn;
  builtIn[QStringLiteral("id")] = QString();
  builtIn[QStringLiteral("name")] = QStringLiteral("Built-in Spectrum");
  list.append(builtIn);

  if (m_pluginManager) {
    for (const auto &p : m_pluginManager->getVisualizerPlugins()) {
      QVariantMap entry;
      entry[QStringLiteral("id")] = p.id;
      entry[QStringLiteral("name")] = p.name;
      list.append(entry);
    }
  }
  return list;
}

QString QtBridge::activeVisualizerName() const {
  if (m_pluginManager) {
    const QString activeId = m_pluginManager->activeVisualizerId();
    if (!activeId.isEmpty()) {
      for (const auto &p : m_pluginManager->getVisualizerPlugins()) {
        if (p.id == activeId) {
          return p.name;
        }
      }
    }
  }
  return QStringLiteral("Built-in Spectrum");
}

bool QtBridge::hasActiveVisualizerPlugin() const {
  if (m_pluginManager) {
    const QString activeId = m_pluginManager->activeVisualizerId();
    if (!activeId.isEmpty()) {
      for (const auto &p : m_pluginManager->getVisualizerPlugins()) {
        if (p.id == activeId) {
          return true;
        }
      }
    }
  }
  return false;
}

void QtBridge::openVisualizerView() {
  setVisualizerStyle(1);
  if (m_tabModel) {
    m_tabModel->updateActiveView(QStringLiteral("now_playing_default"));
  }
  showToast(tr("Switched to Visualizer view (%1)").arg(activeVisualizerName()),
            QStringLiteral("info"));
}

void QtBridge::openVisualizerWindow() { emit openVisualizerWindowRequested(); }

QString QtBridge::formatTime(qint64 ms) {
  if (ms < 0)
    return "00:00";
  qint64 totalSec = ms / 1000;
  qint64 hrs = totalSec / 3600;
  qint64 min = (totalSec % 3600) / 60;
  qint64 sec = totalSec % 60;
  char buf[32];
  if (hrs > 0) {
    std::snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld",
                  static_cast<long long>(hrs), static_cast<long long>(min),
                  static_cast<long long>(sec));
  } else {
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld",
                  static_cast<long long>(min), static_cast<long long>(sec));
  }
  return QString::fromUtf8(buf);
}

QString QtBridge::formatBytes(uint64_t bytes) {
  if (bytes == 0)
    return "0 MB";
  double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
  if (mb >= 1024.0) {
    double gb = mb / 1024.0;
    return QString::asprintf("%.2f GB", gb);
  }
  return QString::asprintf("%.1f MB", mb);
}

QString QtBridge::currentArtUrl() const {
  const QString suffix =
      (m_artRevision > 0) ? QStringLiteral("?v=%1").arg(m_artRevision)
                          : QString();
  if (m_currentArtHash.isEmpty()) {
    if (!m_currentFilePath.isEmpty()) {
      return "image://albumart/" + m_currentFilePath + suffix;
    }
    return "image://albumart/default";
  }
  return "image://albumart/" + m_currentArtHash + suffix;
}

int QtBridge::repeatMode() const {
  return static_cast<int>(m_player.getRepeatMode());
}

int QtBridge::shuffleMode() const {
  return static_cast<int>(m_player.getShuffleMode());
}

int QtBridge::queueRemainingCount() const {
  return static_cast<int>(m_player.getQueueService().getRemainingCount());
}

QString QtBridge::queueRemainingDurationStr() const {
  return formatTime(
      static_cast<qint64>(m_player.getQueueService().getRemainingDurationMs()));
}

int QtBridge::upNextCount() const {
  return static_cast<int>(m_player.getQueueService().getUpNext().size());
}

QStringList QtBridge::availablePlaylists() const {
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QDir dir(dirPath);
  if (!dir.exists()) {
    return QStringList();
  }
  QStringList filters;
  filters << "*.m3u8" << "*.m3u" << "*.pls" << "*.xspf" << "*.smart.json";
  QStringList files = dir.entryList(filters, QDir::Files, QDir::Name);
  QStringList playlistNames;
  for (const auto &f : files) {
    if (f.endsWith(".smart.json")) {
      QString base = f;
      base.chop(11);
      playlistNames.append(base);
    } else {
      QFileInfo fi(f);
      playlistNames.append(fi.completeBaseName());
    }
  }
  playlistNames.removeDuplicates();
  return playlistNames;
}

int QtBridge::totalAlbums() const {
  return static_cast<int>(m_library.getDatabasePort().getAlbumCount());
}

int QtBridge::totalTracks() const {
  return static_cast<int>(m_library.getDatabasePort().getTrackCount());
}

QString QtBridge::totalDurationStr() const {
  auto all = m_library.getTracks();
  uint64_t totalMs = 0;
  for (const auto &t : all)
    totalMs += t.durationMs;
  uint64_t totalSec = totalMs / 1000;
  uint64_t hours = totalSec / 3600;
  uint64_t min = (totalSec % 3600) / 60;
  uint64_t sec = totalSec % 60;
  if (hours > 0) {
    return QString::asprintf("%lluh %02llum %02llus", (unsigned long long)hours,
                             (unsigned long long)min, (unsigned long long)sec);
  }
  return QString::asprintf("%llum %02llus", (unsigned long long)min,
                           (unsigned long long)sec);
}

QString QtBridge::totalLibrarySizeStr() const {
  auto all = m_library.getTracks();
  uint64_t totalBytes = 0;
  for (const auto &t : all)
    totalBytes += t.fileSizeBytes;
  return formatBytes(totalBytes);
}

void QtBridge::refreshLibraryStats() {
  auto all = m_library.getTracks();
  auto allAlbums = m_library.getAlbums();

  struct CaseInsensitiveCompare {
    bool operator()(const std::string &a, const std::string &b) const {
      return QString::compare(QString::fromStdString(a),
                              QString::fromStdString(b),
                              Qt::CaseInsensitive) < 0;
    }
  };

  std::set<std::string> genres;
  std::set<std::string, CaseInsensitiveCompare> artists;
  m_artistTrackCounts.clear();
  m_artistAlbumCounts.clear();

  for (const auto &t : all) {
    if (!t.genre.empty()) {
      QString g = QString::fromStdString(t.genre).trimmed();
      if (!g.isEmpty())
        genres.insert(g.toStdString());
    }
    if (!t.artist.empty()) {
      QString a = QString::fromStdString(t.artist).trimmed();
      if (!a.isEmpty()) {
        artists.insert(a.toStdString());
        m_artistTrackCounts[a.toLower().toStdString()]++;
      }
    } else {
      artists.insert(core::Track::UNKNOWN_ARTIST);
      m_artistTrackCounts["unknown artist"]++;
    }
  }

  for (const auto &alb : allAlbums) {
    if (!alb.artist.empty()) {
      QString a = QString::fromStdString(alb.artist).trimmed();
      if (!a.isEmpty()) {
        m_artistAlbumCounts[a.toLower().toStdString()]++;
      }
    }
  }

  m_genresList.clear();
  for (const auto &g : genres)
    m_genresList.append(QString::fromStdString(g));

  m_artistsList.clear();
  bool hasUnknownArtist = false;
  if (artists.find(core::Track::UNKNOWN_ARTIST) != artists.end()) {
    hasUnknownArtist = true;
    artists.erase(core::Track::UNKNOWN_ARTIST);
  }
  if (hasUnknownArtist || m_totalUntaggedTracks > 0) {
    m_artistsList.append(QString::fromStdString(core::Track::UNKNOWN_ARTIST));
  }
  for (const auto &a : artists)
    m_artistsList.append(QString::fromStdString(a));

  m_totalUntaggedTracks =
      static_cast<int>(m_library.getDatabasePort().getUntaggedTrackCount());

  emit libraryStatsChanged();
}

void QtBridge::syncQueueModel() {
  auto upcoming = m_player.getQueueService().getUpcomingQueue();
  m_queueTrackModel->setTracks(upcoming);
  emit queueChanged();
}

void QtBridge::scanDirectory(const QString &folderPath) {
  if (m_isScanning)
    return;

  QString localPath = folderPath;
  QUrl url = QUrl::fromUserInput(folderPath);
  if (url.isLocalFile()) {
    localPath = url.toLocalFile();
  } else if (localPath.startsWith("file://")) {
    localPath = localPath.mid(7);
  }

  std::string path = localPath.toStdString();
  m_isScanning = true;
  m_scanStatusText = QString("Indexing: %1...").arg(localPath);
  m_scanScanned = 0;
  m_scanTotal = 0;
  emit scanningChanged();

  std::thread([this, path]() {
    size_t count = m_library.scanDirectory(path, [this](size_t scanned,
                                                        size_t total) {
      QMetaObject::invokeMethod(
          this,
          [this, scanned, total]() {
            m_scanScanned = static_cast<int>(scanned);
            m_scanTotal = static_cast<int>(total);
            m_scanStatusText =
                QString("Indexed %1 / %2 tracks...").arg(scanned).arg(total);
            emit scanningChanged();
          },
          Qt::QueuedConnection);
    });

    QMetaObject::invokeMethod(
        this,
        [this, count]() {
          m_albumModel->reload();
          m_trackModel->loadAllTracks();
          refreshLibraryStats();
          m_isScanning = false;
          m_scanStatusText =
              QString("Scan complete: %1 tracks indexed").arg(count);
          emit scanningChanged();
          emit scanFinished(static_cast<int>(count));
          if (m_pluginManager) {
            m_pluginManager->routeScanCompleted(count);
          }
        },
        Qt::QueuedConnection);
  }).detach();
}

int QtBridge::purgeMissingTracks() {
  size_t count = m_library.purgeNonExistentTracks();
  m_albumModel->reload();
  m_trackModel->loadAllTracks();
  refreshLibraryStats();
  syncQueueModel();
  m_scanStatusText = QString("Purged %1 non-existent tracks").arg(count);
  emit scanningChanged();
  return static_cast<int>(count);
}

void QtBridge::clearLibrary() {
  m_library.clearLibrary();
  m_player.clearQueue();
  m_queueTrackModel->setTracks({});
  m_albumModel->reload();
  m_trackModel->loadAllTracks();
  refreshLibraryStats();
  syncQueueModel();
  m_scanStatusText = "Library cleared";
  emit scanningChanged();
}

void QtBridge::search(const QString &query) {
  m_albumModel->setSearchQuery(query);
  m_trackModel->setSearchQuery(query);
}

void QtBridge::filterByLetter(const QString &letter) {
  m_albumModel->setLetterFilter(letter);
  m_trackModel->setLetterFilter(letter);
}

void QtBridge::filterByGenre(const QString &genre) {
  m_trackModel->setGenreFilter(genre);
  m_albumModel->setGenreFilter(genre);
}

void QtBridge::filterByArtist(const QString &artist) {
  m_trackModel->setArtistFilter(artist);
  m_albumModel->setArtistFilter(artist);
}

void QtBridge::filterByAlbum(const QString &album) {
  m_trackModel->setAlbumFilter(album);
}

bool QtBridge::hiResOnly() const {
  return m_trackModel ? m_trackModel->hiResOnly() : false;
}

void QtBridge::setHiResOnly(bool enable) {
  if (m_trackModel) {
    m_trackModel->setHiResOnly(enable);
  }
  if (m_albumModel) {
    m_albumModel->setHiResOnly(enable);
  }
  emit hiResFilterChanged();
}

void QtBridge::toggleHiResFilter() { setHiResOnly(!hiResOnly()); }

void QtBridge::resetFilters() {
  m_activePlaylistName.clear();
  m_activeNavSection = 0;
  m_albumModel->resetAllFilters();
  m_trackModel->resetAllFilters();
  m_trackModel->loadAllTracks();
  m_albumModel->reload();
  saveViewLayoutSettings();
  emit playlistsChanged();
  emit viewLayoutChanged();
  emit filtersReset();
  emit hiResFilterChanged();
}

void QtBridge::showAllTracks() {
  m_activePlaylistName.clear();
  m_activeNavSection = 0;
  m_albumModel->resetAllFilters();
  m_trackModel->resetAllFilters();
  m_trackModel->loadAllTracks();
  m_albumModel->reload();
  saveViewLayoutSettings();
  emit playlistsChanged();
  emit viewLayoutChanged();
  emit filtersReset();
  emit hiResFilterChanged();
}

void QtBridge::applyTabSource(const QString &sourceId) {
  QString cleanSource = sourceId.trimmed();
  if (cleanSource.isEmpty() || cleanSource == "library://music") {
    m_activePlaylistName.clear();
    m_activeNavSection = 0;
    m_albumModel->resetAllFilters();
    m_trackModel->resetAllFilters();
    m_trackModel->loadAllTracks();
    m_albumModel->reload();
    refreshLibraryStats();
    emit playlistsChanged();
    emit viewLayoutChanged();
    emit filtersReset();
    return;
  }

  if (cleanSource.startsWith("folder://") ||
      cleanSource.startsWith("file://")) {
    QString folderPath = cleanSource;
    if (folderPath.startsWith("folder://")) {
      folderPath = folderPath.mid(9);
    } else if (folderPath.startsWith("file://")) {
      folderPath = folderPath.mid(7);
    }
    QUrl url = QUrl::fromUserInput(folderPath);
    if (url.isLocalFile()) {
      folderPath = url.toLocalFile();
    }
    folderPath = QDir::cleanPath(folderPath);

    QDir dir(folderPath);
    if (dir.exists()) {
      auto all = m_library.getTracks();
      std::vector<core::Track> folderTracks;
      std::string prefix = folderPath.toStdString();
      for (const auto &t : all) {
        if (t.filePath.rfind(prefix, 0) == 0) {
          folderTracks.push_back(t);
        }
      }

      if (folderTracks.empty()) {
        m_library.scanDirectory(folderPath.toStdString());
        all = m_library.getTracks();
        for (const auto &t : all) {
          if (t.filePath.rfind(prefix, 0) == 0) {
            folderTracks.push_back(t);
          }
        }
      }

      m_trackModel->resetAllFilters();
      m_albumModel->resetAllFilters();
      m_trackModel->setTracks(folderTracks);
      m_albumModel->setAlbumsFromTracks(folderTracks);
      m_activePlaylistName.clear();
      m_activeNavSection = 2;
      refreshLibraryStats();
      emit playlistsChanged();
      emit viewLayoutChanged();
      emit filtersReset();
      return;
    }
  }

  if (cleanSource.startsWith("playlist://")) {
    QString plName = cleanSource.mid(11);
    openPlaylist(plName);
    return;
  }

  if (cleanSource == "library://favorites" ||
      cleanSource == "playlist://Favorites") {
    auto all = m_library.getTracks();
    std::vector<core::Track> favTracks;
    for (const auto &t : all) {
      if (t.isFavorite) {
        favTracks.push_back(t);
      }
    }
    m_trackModel->resetAllFilters();
    m_albumModel->resetAllFilters();
    m_trackModel->setTracks(favTracks);
    m_albumModel->setAlbumsFromTracks(favTracks);
    m_activePlaylistName = "Favorites";
    m_activeNavSection = 6;
    refreshLibraryStats();
    emit playlistsChanged();
    emit viewLayoutChanged();
    emit filtersReset();
    return;
  }

  if (cleanSource == "library://history") {
    auto history = m_historyTrackModel ? m_historyTrackModel->tracks()
                                       : std::vector<core::Track>{};
    if (history.empty()) {
      auto histPairs = m_library.getDatabasePort().getListeningHistory(100);
      for (const auto &pair : histPairs) {
        history.push_back(pair.first);
      }
    }
    m_trackModel->resetAllFilters();
    m_albumModel->resetAllFilters();
    m_trackModel->setTracks(history);
    m_albumModel->setAlbumsFromTracks(history);
    m_activePlaylistName.clear();
    m_activeNavSection = 7;
    refreshLibraryStats();
    emit playlistsChanged();
    emit viewLayoutChanged();
    emit filtersReset();
    return;
  }

  if (cleanSource == "library://inbox") {
    auto all = m_library.getTracks();
    std::vector<core::Track> inboxTracks;
    for (const auto &t : all) {
      if (t.rating == 0 && t.playCount == 0) {
        inboxTracks.push_back(t);
      }
    }
    if (inboxTracks.empty())
      inboxTracks = all;
    m_trackModel->resetAllFilters();
    m_albumModel->resetAllFilters();
    m_trackModel->setTracks(inboxTracks);
    m_albumModel->setAlbumsFromTracks(inboxTracks);
    m_activePlaylistName.clear();
    m_activeNavSection = 8;
    refreshLibraryStats();
    emit playlistsChanged();
    emit viewLayoutChanged();
    emit filtersReset();
    return;
  }

  if (cleanSource == "library://now_playing") {
    const auto &qTracks = m_player.getQueue();
    m_trackModel->resetAllFilters();
    m_albumModel->resetAllFilters();
    m_trackModel->setTracks(qTracks);
    m_albumModel->setAlbumsFromTracks(qTracks);
    m_activePlaylistName.clear();
    m_activeNavSection = 4;
    refreshLibraryStats();
    emit playlistsChanged();
    emit viewLayoutChanged();
    emit filtersReset();
    return;
  }
}

void QtBridge::applyLayoutPreset(const QString &presetId) {
  if (m_layoutModel) {
    m_layoutModel->applyPreset(presetId);
  }
}

void QtBridge::openUntaggedTracks() {
  m_selectedAlbumTitle = QStringLiteral("Unknown Album");
  m_selectedAlbumArtist = QStringLiteral("Various / Unknown");
  m_selectedAlbumYear = "";
  m_selectedAlbumGenre = QStringLiteral("Various");
  m_selectedAlbumQuality = QStringLiteral("Mixed");
  m_selectedAlbumDuration = "";
  m_selectedAlbumTrackCount = m_totalUntaggedTracks;
  m_selectedAlbumArtHash = "";

  m_albumDetailTrackModel->loadUntaggedTracks();
  emit selectedAlbumChanged();
}

void QtBridge::playUntaggedTracks() {
  auto untagged = m_library.getDatabasePort().getUntaggedTracks();
  if (!untagged.empty()) {
    m_player.playQueue(untagged, 0);
    updatePlaybackState(untagged[0]);
    syncQueueModel();
  }
}

void QtBridge::queueUntaggedTracks() {
  auto untagged = m_library.getDatabasePort().getUntaggedTracks();
  if (!untagged.empty()) {
    m_player.queueLast(untagged);
    syncQueueModel();
  }
}

void QtBridge::openAlbumDetails(const QString &albumTitle,
                                const QString &albumArtist) {
  if (albumTitle == "Unknown Album" ||
      albumTitle == "Untagged & Loose Tracks" ||
      albumTitle == "alb_special_untagged") {
    openUntaggedTracks();
    return;
  }

  auto albumOpt = m_library.getDatabasePort().getAlbumById(
      "alb_" + albumTitle.toStdString() + "_" + albumArtist.toStdString());
  if (albumOpt) {
    const auto &a = *albumOpt;
    m_selectedAlbumTitle = QString::fromStdString(a.title);
    m_selectedAlbumArtist = QString::fromStdString(a.artist);
    m_selectedAlbumYear = a.year > 0 ? QString::number(a.year) : "";
    m_selectedAlbumGenre = QString::fromStdString(a.genre);
    m_selectedAlbumQuality = QString::fromStdString(a.qualityBadge);
    m_selectedAlbumDuration = QString::fromStdString(a.durationFormatted());
    m_selectedAlbumTrackCount = static_cast<int>(a.trackCount);
    m_selectedAlbumArtHash = QString::fromStdString(a.artHash);
  } else {
    m_selectedAlbumTitle = albumTitle;
    m_selectedAlbumArtist = albumArtist;
    m_selectedAlbumYear = "";
    m_selectedAlbumGenre = "";
    m_selectedAlbumQuality = "Lossless";
    m_selectedAlbumDuration = "";
    m_selectedAlbumTrackCount = 0;
    m_selectedAlbumArtHash = "";
  }

  m_albumDetailTrackModel->loadAlbumTracks(albumTitle, albumArtist);
  emit selectedAlbumChanged();
}

void QtBridge::openArtistDetails(const QString &artist) {
  m_selectedAlbumTitle = "";
  m_selectedAlbumArtist = artist;
  m_selectedAlbumYear = "";
  m_selectedAlbumGenre = "";
  m_selectedAlbumQuality = "Lossless";
  m_selectedAlbumDuration = "";
  m_selectedAlbumTrackCount = getArtistTrackCount(artist);
  m_selectedAlbumArtHash = "";
  if (m_albumDetailTrackModel) {
    m_albumDetailTrackModel->loadArtistTracks(artist);
  }
  emit selectedAlbumChanged();
}

void QtBridge::playAlbum(const QString &albumTitle,
                         const QString &albumArtist) {
  playAlbumNow(albumTitle, albumArtist);
}

void QtBridge::playTrack(const QString &trackId) { playNow(trackId); }

void QtBridge::playNow(const QString &trackId) {
  playSelectionNow(QStringList{trackId});
}

void QtBridge::playSelectionNow(const QStringList &selectedIds) {
  if (selectedIds.isEmpty())
    return;

  auto allTracks = m_trackModel->tracks();
  if (allTracks.empty()) {
    allTracks = m_library.getTracks();
  }

  std::vector<core::Track> selectedTracks;
  std::vector<core::Track> remainingTracks;
  std::unordered_set<std::string> selectedSet;
  for (const auto &id : selectedIds) {
    selectedSet.insert(id.toStdString());
  }

  for (const auto &id : selectedIds) {
    for (const auto &t : allTracks) {
      if (t.id == id.toStdString()) {
        selectedTracks.push_back(t);
        break;
      }
    }
  }

  if (selectedTracks.size() < static_cast<size_t>(selectedIds.size())) {
    for (const auto &id : selectedIds) {
      bool found = false;
      for (const auto &st : selectedTracks) {
        if (st.id == id.toStdString()) {
          found = true;
          break;
        }
      }
      if (!found) {
        auto opt = m_library.getTrackById(id.toStdString());
        if (opt)
          selectedTracks.push_back(*opt);
      }
    }
  }

  for (const auto &t : allTracks) {
    if (selectedSet.find(t.id) == selectedSet.end()) {
      remainingTracks.push_back(t);
    }
  }

  std::vector<core::Track> newQueue;
  newQueue.reserve(selectedTracks.size() + remainingTracks.size());
  newQueue.insert(newQueue.end(), selectedTracks.begin(), selectedTracks.end());
  newQueue.insert(newQueue.end(), remainingTracks.begin(),
                  remainingTracks.end());

  if (!newQueue.empty()) {
    m_player.playQueue(newQueue, 0);
    updatePlaybackState(newQueue[0]);
    syncQueueModel();
  }
}

void QtBridge::playNext(const QString &trackId) {
  playTracksNext(QStringList{trackId});
}

void QtBridge::playTracksNext(const QStringList &trackIds) {
  if (trackIds.isEmpty())
    return;
  std::vector<core::Track> tracks;
  for (const auto &id : trackIds) {
    auto opt = m_library.getTrackById(id.toStdString());
    if (opt) {
      tracks.push_back(*opt);
    }
  }
  if (!tracks.empty()) {
    m_player.playNext(tracks);
    syncQueueModel();
  }
}

void QtBridge::queueLast(const QString &trackId) {
  queueTracksLast(QStringList{trackId});
}

void QtBridge::queueTracksLast(const QStringList &trackIds) {
  if (trackIds.isEmpty())
    return;
  std::vector<core::Track> tracks;
  for (const auto &id : trackIds) {
    auto opt = m_library.getTrackById(id.toStdString());
    if (opt) {
      tracks.push_back(*opt);
    }
  }
  if (!tracks.empty()) {
    m_player.queueLast(tracks);
    syncQueueModel();
  }
}

void QtBridge::playNextInAlbumShuffle(const QStringList &trackIds) {
  if (trackIds.isEmpty())
    return;
  std::vector<std::pair<std::string, std::string>> albums;
  std::unordered_set<std::string> seenAlbums;

  for (const auto &id : trackIds) {
    auto opt = m_library.getTrackById(id.toStdString());
    if (opt && !opt->album.empty()) {
      std::string key = opt->album + "|||" + opt->artist;
      if (seenAlbums.find(key) == seenAlbums.end()) {
        seenAlbums.insert(key);
        albums.emplace_back(opt->album, opt->artist);
      }
    }
  }

  std::vector<core::Track> allAlbumTracks;
  for (const auto &alb : albums) {
    auto trks = m_library.getTracksForAlbum(alb.first, alb.second);
    allAlbumTracks.insert(allAlbumTracks.end(), trks.begin(), trks.end());
  }

  if (!allAlbumTracks.empty()) {
    m_player.playNext(allAlbumTracks);
    syncQueueModel();
  }
}

void QtBridge::playArtistNow(const QString &artist) {
  if (m_albumDetailTrackModel) {
    m_albumDetailTrackModel->loadArtistTracks(artist);
    auto tracks = m_albumDetailTrackModel->tracks();
    if (!tracks.empty()) {
      m_player.playQueue(tracks, 0);
      updatePlaybackState(tracks[0]);
      syncQueueModel();
    }
  }
}

int QtBridge::getArtistTrackCount(const QString &artist) const {
  auto it = m_artistTrackCounts.find(artist.trimmed().toLower().toStdString());
  return it != m_artistTrackCounts.end() ? it->second : 0;
}

int QtBridge::getArtistAlbumCount(const QString &artist) const {
  auto it = m_artistAlbumCounts.find(artist.trimmed().toLower().toStdString());
  return it != m_artistAlbumCounts.end() ? it->second : 0;
}

void QtBridge::playAlbumNow(const QString &albumTitle,
                            const QString &albumArtist) {
  if (albumTitle.trimmed().isEmpty() && !albumArtist.trimmed().isEmpty()) {
    playArtistNow(albumArtist);
    return;
  }
  auto tracks = m_library.getTracksForAlbum(albumTitle.toStdString(),
                                            albumArtist.toStdString());
  if (!tracks.empty()) {
    m_player.playQueue(tracks, 0);
    updatePlaybackState(tracks[0]);
    syncQueueModel();
  }
}

void QtBridge::playAlbumNext(const QString &albumTitle,
                             const QString &albumArtist) {
  auto tracks = m_library.getTracksForAlbum(albumTitle.toStdString(),
                                            albumArtist.toStdString());
  if (!tracks.empty()) {
    m_player.playNext(tracks);
    syncQueueModel();
  }
}

void QtBridge::queueAlbumLast(const QString &albumTitle,
                              const QString &albumArtist) {
  auto tracks = m_library.getTracksForAlbum(albumTitle.toStdString(),
                                            albumArtist.toStdString());
  if (!tracks.empty()) {
    m_player.queueLast(tracks);
    syncQueueModel();
  }
}

bool QtBridge::addAlbumToPlaylist(const QString &albumTitle,
                                  const QString &albumArtist,
                                  const QString &playlistName) {
  auto tracks = m_library.getTracksForAlbum(albumTitle.toStdString(),
                                            albumArtist.toStdString());
  if (tracks.empty()) {
    return false;
  }
  QVariantList list;
  for (const auto &t : tracks) {
    QVariantMap map;
    map["id"] = QString::fromStdString(t.id);
    map["title"] = QString::fromStdString(t.title);
    map["artist"] = QString::fromStdString(t.artist);
    map["filePath"] = QString::fromStdString(t.filePath);
    map["durationMs"] = static_cast<qint64>(t.durationMs);
    list.append(map);
  }
  return addTracksToPlaylist(playlistName, list);
}

void QtBridge::showAlbumInFileManager(const QString &albumTitle,
                                      const QString &albumArtist) {
  auto tracks = m_library.getTracksForAlbum(albumTitle.toStdString(),
                                            albumArtist.toStdString());
  if (!tracks.empty()) {
    showInFileManager(QString::fromStdString(tracks[0].filePath));
  }
}

QVariantList QtBridge::getAlbumTracks(const QString &albumTitle,
                                      const QString &albumArtist) const {
  auto tracks = m_library.getTracksForAlbum(albumTitle.toStdString(),
                                            albumArtist.toStdString());
  QVariantList list;
  for (const auto &t : tracks) {
    QVariantMap map;
    map["id"] = QString::fromStdString(t.id);
    map["title"] = QString::fromStdString(t.title);
    map["artist"] = QString::fromStdString(t.artist);
    map["album"] = QString::fromStdString(t.album);
    map["albumArtist"] = QString::fromStdString(t.albumArtist);
    map["genre"] = QString::fromStdString(t.genre);
    map["year"] = t.year;
    map["trackNumber"] = t.trackNumber;
    map["discNumber"] = t.discNumber;
    map["comment"] = QString::fromStdString(t.comment);
    map["artHash"] = QString::fromStdString(t.artHash);
    map["isVirtualTrack"] = t.isVirtualTrack;
    map["filePath"] = QString::fromStdString(t.filePath);
    map["durationMs"] = static_cast<qint64>(t.durationMs);
    map["durationFormatted"] = formatTime(t.durationMs);
    map["codec"] = QString::fromStdString(t.codec);
    map["sampleRate"] = t.sampleRate;
    map["bitDepth"] = t.bitDepth;
    map["bitrate"] = t.bitrate;
    list.append(map);
  }
  return list;
}

void QtBridge::searchAlbumArtworkOnline(const QString &albumTitle,
                                        const QString &albumArtist) {
  QString query = albumTitle + " " + albumArtist + " album cover art";
  QUrl url("https://musicbrainz.org/search?type=release&query=" +
           QUrl::toPercentEncoding(query));
  QDesktopServices::openUrl(url);
}

bool QtBridge::exportAlbumArtwork(const QString &albumTitle,
                                  const QString &albumArtist,
                                  const QString &targetFilePath) {
  auto tracks = m_library.getTracksForAlbum(albumTitle.toStdString(),
                                            albumArtist.toStdString());
  if (tracks.empty()) {
    tracks = m_library.getTracksForAlbum(albumTitle.toStdString(), "");
    if (tracks.empty()) {
      return false;
    }
  }
  QString clean = targetFilePath;
  if (clean.startsWith("file://")) {
    clean = QUrl(clean).toLocalFile();
  }
  auto art =
      m_library.getMetadataExtractor().extractArtwork(tracks[0].filePath);
  if (art && !art->data.empty()) {
    QFile file(clean);
    if (file.open(QIODevice::WriteOnly)) {
      file.write(reinterpret_cast<const char *>(art->data.data()),
                 art->data.size());
      file.close();
      return true;
    }
  }
  QString appDataDir =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  QString cachedCover = appDataDir + "/covers/" +
                        QString::fromStdString(tracks[0].artHash) + ".jpg";
  if (QFile::exists(cachedCover)) {
    QFile::remove(clean);
    return QFile::copy(cachedCover, clean);
  }
  return false;
}

void QtBridge::removeFromQueue(int index) {
  if (index >= 0) {
    m_player.removeFromQueue(static_cast<size_t>(index));
    syncQueueModel();
  }
}

void QtBridge::moveQueueItem(int fromIndex, int toIndex) {
  if (fromIndex >= 0 && toIndex >= 0) {
    m_player.moveQueueItem(static_cast<size_t>(fromIndex),
                           static_cast<size_t>(toIndex));
    syncQueueModel();
  }
}

void QtBridge::clearQueue() {
  m_player.clearQueue();
  syncQueueModel();
}

void QtBridge::shuffleRemainingQueue() {
  m_player.shuffleRemaining();
  syncQueueModel();
}

bool QtBridge::saveQueueAsPlaylist(const QString &playlistName) {
  QString cleanName = playlistName.trimmed();
  if (cleanName.isEmpty()) {
    return false;
  }
  auto queueTracks = m_player.getQueueService().exportQueueAsPlaylist();
  if (queueTracks.empty()) {
    queueTracks = m_queueTrackModel->tracks();
  }
  if (queueTracks.empty()) {
    return false;
  }
  QVariantList list;
  for (const auto &t : queueTracks) {
    QVariantMap map;
    map["id"] = QString::fromStdString(t.id);
    map["title"] = QString::fromStdString(t.title);
    map["artist"] = QString::fromStdString(t.artist);
    map["filePath"] = QString::fromStdString(t.filePath);
    map["durationMs"] = static_cast<qint64>(t.durationMs);
    list.append(map);
  }
  return addTracksToPlaylist(cleanName, list);
}

void QtBridge::playTrackAtIndex(int index) {
  auto trackMap = m_trackModel->getTrackAt(index);
  if (!trackMap.isEmpty()) {
    auto all = m_library.getTracks();
    size_t idx = std::clamp(static_cast<size_t>(index), size_t(0),
                            all.empty() ? 0 : all.size() - 1);
    m_player.playQueue(all, idx);
    if (!all.empty()) {
      updatePlaybackState(all[idx]);
    }
    syncQueueModel();
  }
}

void QtBridge::playTrackFromDetail(int index) {
  auto trackMap = m_albumDetailTrackModel->getTrackAt(index);
  if (!trackMap.isEmpty()) {
    auto tracks =
        m_library.getTracksForAlbum(m_selectedAlbumTitle.toStdString(),
                                    m_selectedAlbumArtist.toStdString());
    if (!tracks.empty()) {
      size_t idx =
          std::clamp(static_cast<size_t>(index), size_t(0), tracks.size() - 1);
      m_player.playQueue(tracks, idx);
      updatePlaybackState(tracks[idx]);
      syncQueueModel();
    }
  }
}

void QtBridge::playQueueTrack(int index) {
  auto upcoming = m_player.getQueueService().getUpcomingQueue();
  if (index >= 0 && index < static_cast<int>(upcoming.size())) {
    m_player.play(upcoming[static_cast<size_t>(index)]);
    updatePlaybackState(upcoming[static_cast<size_t>(index)]);
    // Remove current track from upcoming list
    m_player.removeFromQueue(static_cast<size_t>(index));
    syncQueueModel();
  }
}

void QtBridge::queueTrack(const QString &trackId) { queueLast(trackId); }

void QtBridge::updatePlaybackState(const core::Track &track) {
  // Skip tracking: increment skipCount if skipped before 30 seconds
  if (!m_lastTrackIdPlayed.isEmpty() && !m_hasScrobbledCurrentTrack) {
    if (m_currentTrackListenMs > 500 && m_currentTrackListenMs < 30000) {
      m_library.recordTrackSkipped(m_lastTrackIdPlayed.toStdString());
    }
  }

  m_hasScrobbledCurrentTrack = false;
  m_currentTrackListenMs = 0;
  m_lastTrackIdPlayed = QString::fromStdString(track.id);
  m_currentTrackRating = track.rating;
  m_currentTrackFavorite = track.isFavorite;
  emit currentTrackRatingChanged();

  m_isPlaying = true;

  m_currentTrackTitle = QString::fromStdString(track.title);
  m_currentArtist = QString::fromStdString(track.artist);
  m_currentAlbum = QString::fromStdString(track.album);
  m_currentYear = track.year > 0 ? QString::number(track.year) : "";
  m_currentGenre = QString::fromStdString(track.genre);
  m_currentCodec = QString::fromStdString(track.codec);
  m_currentFilePath = QString::fromStdString(track.filePath);
  m_currentFileSizeStr = formatBytes(track.fileSizeBytes);
  m_currentBitrate = static_cast<int>(track.bitrate);
  m_currentSampleRate = static_cast<int>(track.sampleRate);
  m_currentBitDepth = static_cast<int>(track.bitDepth);
  m_currentChannels = static_cast<int>(track.channels);

  // Audio specs
  QString spec = m_currentCodec;
  if (track.sampleRate > 0) {
    double khz = static_cast<double>(track.sampleRate) / 1000.0;
    spec += QString(" • %1 kHz").arg(khz, 0, 'f', 1);
  }
  if (track.bitDepth > 0) {
    spec += QString(" • %1-bit").arg(track.bitDepth);
  }
  if (track.bitrate > 0) {
    spec += QString(" • %1 kbps").arg(track.bitrate);
  }
  if (track.channels == 1)
    spec += " • Mono";
  else if (track.channels == 2)
    spec += " • Stereo";
  else if (track.channels > 2)
    spec += QString(" • %1 Ch").arg(track.channels);

  m_currentAudioSpecs = spec;
  m_currentArtHash = QString::fromStdString(track.artHash);
  m_durationMs = static_cast<qint64>(track.durationMs);
  m_positionMs = 0;
  m_positionStr = "00:00";
  m_durationStr = QString::fromStdString(track.durationFormatted());
  loadLyricsForTrack(m_currentFilePath);
  loadWaveform(m_currentFilePath);

  // ReplayGain & Loudness Normalization hook
  m_player.setCurrentTrackReplayGain(
      track.hasReplayGain, track.replayGainTrackGain, track.replayGainTrackPeak,
      track.replayGainAlbumGain, track.replayGainAlbumPeak, true);

  m_positionTimer->start();
  emit playbackChanged();
  emit positionChanged();
  syncQueueModel();
  refreshHistory();

  if (m_pluginManager) {
    PicAudioTrackInfo info{};
    info.struct_size = sizeof(PicAudioTrackInfo);
    info.id = track.id.c_str();
    info.title = track.title.c_str();
    info.artist = track.artist.c_str();
    info.album = track.album.c_str();
    info.album_artist = track.albumArtist.c_str();
    info.genre = track.genre.c_str();
    info.file_path = track.filePath.c_str();
    info.year = track.year;
    info.track_number = track.trackNumber;
    info.disc_number = track.discNumber;
    info.sample_rate = track.sampleRate;
    info.bitrate = track.bitrate;
    info.bit_depth = track.bitDepth;
    info.channels = static_cast<uint8_t>(track.channels);
    info.duration_ms = track.durationMs;
    m_pluginManager->routeTrackStarted(info);
    m_pluginManager->routePlaybackStateChanged(PICAUDIO_STATE_PLAYING);
  }
}

void QtBridge::togglePlayPause() {
  m_player.togglePlayPause();
  m_isPlaying = m_player.isPlaying();
  if (m_isPlaying) {
    m_positionTimer->start();
    if (m_pluginManager) {
      m_pluginManager->routePlaybackStateChanged(PICAUDIO_STATE_PLAYING);
    }
  } else {
    m_positionTimer->stop();
    if (m_pluginManager) {
      m_pluginManager->routePlaybackStateChanged(PICAUDIO_STATE_PAUSED);
    }
  }
  emit playbackChanged();
}

void QtBridge::stop() {
  if (!m_lastTrackIdPlayed.isEmpty() && !m_hasScrobbledCurrentTrack) {
    if (m_currentTrackListenMs > 500 && m_currentTrackListenMs < 30000) {
      m_library.recordTrackSkipped(m_lastTrackIdPlayed.toStdString());
    }
  }
  m_hasScrobbledCurrentTrack = false;
  m_currentTrackListenMs = 0;

  m_player.stop();
  m_isPlaying = false;
  m_positionMs = 0;
  m_positionStr = "00:00";
  m_activeLyricIndex = -1;
  m_positionTimer->stop();
  if (m_pluginManager) {
    m_pluginManager->routePlaybackStateChanged(PICAUDIO_STATE_STOPPED);
  }
  emit playbackChanged();
  emit positionChanged();
  emit activeLyricIndexChanged();
}

void QtBridge::nextTrack() {
  if (m_stopAfterCurrentTrack) {
    m_stopAfterCurrentTrack = false;
    stop();
    emit playbackSettingsChanged();
    return;
  }
  m_player.next();
  auto current = m_player.getCurrentTrack();
  if (current.has_value()) {
    updatePlaybackState(*current);
  } else {
    stop();
  }
}

void QtBridge::previousTrack() {
  if (m_positionMs > 3000) {
    seek(0);
    return;
  }
  m_player.previous();
  auto current = m_player.getCurrentTrack();
  if (current.has_value()) {
    updatePlaybackState(*current);
  }
}

void QtBridge::seek(qint64 posMs) {
  qint64 maxPos =
      (m_durationMs > 0) ? m_durationMs : std::max(posMs, qint64(0));
  m_positionMs = std::clamp(posMs, qint64(0), maxPos);
  m_positionStr = formatTime(m_positionMs);
  m_player.seek(static_cast<uint64_t>(m_positionMs));
  if (m_pluginManager) {
    m_pluginManager->routeTrackSeeked(static_cast<uint64_t>(m_positionMs));
  }
  emit positionChanged();
  updateActiveLyricIndex();
}

void QtBridge::seekRelative(qint64 offsetMs) { seek(m_positionMs + offsetMs); }

void QtBridge::setVolume(float volume) {
  m_volume = std::clamp(volume, 0.0f, 1.0f);
  m_player.setVolume(m_volume);
  m_isMuted = (m_volume == 0.0f);
  emit volumeChanged();
}

void QtBridge::toggleMute() {
  if (m_isMuted) {
    setVolume(m_prevVolume > 0.0f ? m_prevVolume : 0.8f);
  } else {
    m_prevVolume = m_volume;
    setVolume(0.0f);
  }
}

void QtBridge::setRepeatMode(int mode) {
  m_player.setRepeatMode(static_cast<core::RepeatMode>(mode));
  saveSettings();
  emit playbackModeChanged();
}

void QtBridge::cycleRepeatMode() {
  m_player.cycleRepeatMode();
  saveSettings();
  emit playbackModeChanged();
}

void QtBridge::setShuffleMode(int mode) {
  m_player.setShuffleMode(static_cast<core::ShuffleMode>(mode));
  saveSettings();
  syncQueueModel();
  emit playbackModeChanged();
}

void QtBridge::cycleShuffleMode() {
  int next = (shuffleMode() + 1) % 3;
  setShuffleMode(next);
}

void QtBridge::setPlaybackRate(qreal rate) {
  qreal clamped = std::clamp(rate, 0.25, 4.0);
  if (qFuzzyCompare(m_playbackRate, clamped))
    return;
  m_playbackRate = clamped;
  m_player.setPlaybackRate(static_cast<float>(m_playbackRate));
  emit playbackRateChanged();
}

void QtBridge::cyclePlaybackRate() {
  static const std::array<qreal, 6> rates = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};
  for (size_t i = 0; i < rates.size(); ++i) {
    if (qAbs(m_playbackRate - rates[i]) < 0.05) {
      setPlaybackRate(rates[(i + 1) % rates.size()]);
      return;
    }
  }
  setPlaybackRate(1.0);
}

void QtBridge::setLoopPointA() {
  m_loopPointA = m_positionMs;
  if (m_loopPointB >= 0 && m_loopPointB <= m_loopPointA) {
    m_loopPointB = -1;
  }
  emit loopPointsChanged();
}

void QtBridge::setLoopPointB() {
  if (m_positionMs > m_loopPointA) {
    m_loopPointB = m_positionMs;
  } else if (m_loopPointA >= 0) {
    m_loopPointB = m_loopPointA;
    m_loopPointA = m_positionMs;
  } else {
    m_loopPointA = 0;
    m_loopPointB = m_positionMs;
  }
  emit loopPointsChanged();
}

void QtBridge::clearLoop() {
  m_loopPointA = -1;
  m_loopPointB = -1;
  emit loopPointsChanged();
}

void QtBridge::startSleepTimer(int minutes) {
  if (minutes <= 0) {
    cancelSleepTimer();
    return;
  }
  m_preFadeVolume = static_cast<float>(m_volume);
  m_sleepTimerRemainingSec = minutes * 60;
  m_sleepTimerActive = true;
  if (!m_sleepTimer) {
    m_sleepTimer = new QTimer(this);
    m_sleepTimer->setInterval(1000);
    connect(m_sleepTimer, &QTimer::timeout, this, [this]() {
      if (m_sleepTimerRemainingSec > 0) {
        --m_sleepTimerRemainingSec;
        if (m_sleepSmoothFadeOut && m_sleepTimerRemainingSec <= 30) {
          float ratio = static_cast<float>(m_sleepTimerRemainingSec) / 30.0f;
          m_player.setVolume(m_preFadeVolume * ratio);
        }
        emit sleepTimerChanged();
      }
      if (m_sleepTimerRemainingSec <= 0) {
        cancelSleepTimer();
        stop();
        m_player.setVolume(m_preFadeVolume);
      }
    });
  }
  m_sleepTimer->start();
  emit sleepTimerChanged();
}

void QtBridge::cancelSleepTimer() {
  m_sleepTimerActive = false;
  m_sleepTimerRemainingSec = 0;
  if (m_sleepTimer) {
    m_sleepTimer->stop();
  }
  m_player.setVolume(m_preFadeVolume);
  emit sleepTimerChanged();
}

void QtBridge::setSleepStopAfterTrack(bool enable) {
  if (m_sleepStopAfterTrack != enable) {
    m_sleepStopAfterTrack = enable;
    emit sleepTimerChanged();
  }
}

void QtBridge::setSleepSmoothFadeOut(bool enable) {
  if (m_sleepSmoothFadeOut != enable) {
    m_sleepSmoothFadeOut = enable;
    emit sleepTimerChanged();
  }
}

void QtBridge::loadWaveform(const QString &filePath) {
  if (filePath.isEmpty() || !m_waveformExtractor)
    return;
  QString cleanPath = filePath;
  int cueIdx = cleanPath.indexOf("#cue:");
  if (cueIdx >= 0) {
    cleanPath = cleanPath.left(cueIdx);
  }
  m_waveformExtractor->extractPeaksAsync(
      cleanPath.toStdString(), 128, [this](std::vector<float> peaks) {
        QMetaObject::invokeMethod(
            this,
            [this, peaks = std::move(peaks)]() {
              m_waveformPeaks.clear();
              m_waveformPeaks.reserve(static_cast<qsizetype>(peaks.size()));
              for (float p : peaks) {
                m_waveformPeaks.append(p);
              }
              emit waveformPeaksChanged();
            },
            Qt::QueuedConnection);
      });
}

bool QtBridge::createPlaylist(const QString &name) {
  QString cleanName = name.trimmed();
  if (cleanName.isEmpty())
    return false;
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QDir().mkpath(dirPath);
  QString filePath = dirPath + "/" + cleanName + ".m3u8";
  QFile file(filePath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
    return false;
  QTextStream out(&file);
  out << "#EXTM3U\n";
  out << "#PLAYLIST:" << cleanName << "\n";
  auto selected = m_trackModel->getSelectedTracks();
  for (const auto &item : selected) {
    QVariantMap map = item.toMap();
    out << "#EXTINF:" << (map["durationMs"].toLongLong() / 1000) << ","
        << map["artist"].toString() << " - " << map["title"].toString() << "\n";
    out << map["filePath"].toString() << "\n";
  }
  file.close();
  emit playlistsChanged();
  return true;
}

bool QtBridge::createSmartPlaylist(const QString &name,
                                   const QString &rulesJson) {
  QString cleanName = name.trimmed();
  if (cleanName.isEmpty())
    return false;
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QDir().mkpath(dirPath);
  QString filePath = dirPath + "/" + cleanName + ".smart.json";
  QFile file(filePath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
    return false;
  QJsonObject obj;
  obj["name"] = cleanName;
  obj["type"] = "smart";
  obj["rules"] = rulesJson;
  QJsonDocument doc(obj);
  file.write(doc.toJson());
  file.close();
  emit playlistsChanged();
  return true;
}

bool QtBridge::importPlaylist(const QString &filePath) {
  QString clean = filePath;
  if (clean.startsWith("file://")) {
    clean = QUrl(clean).toLocalFile();
  }
  auto plOpt = core::PlaylistService::importPlaylist(clean.toStdString());
  if (!plOpt || plOpt->items.empty())
    return false;

  std::vector<core::Track> tracks;
  for (const auto &item : plOpt->items) {
    auto trkOpt = m_library.getDatabasePort().getTrackByPath(item.filePath);
    if (!trkOpt) {
      trkOpt = m_library.getMetadataExtractor().extract(item.filePath);
      if (trkOpt) {
        m_library.getDatabasePort().saveTrack(*trkOpt);
      }
    }
    if (trkOpt) {
      tracks.push_back(*trkOpt);
    }
  }

  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QDir().mkpath(dirPath);
  QFileInfo fi(clean);
  QString dest = dirPath + "/" + fi.fileName();
  QFile::remove(dest);
  QFile::copy(clean, dest);

  if (!tracks.empty()) {
    m_player.queueLast(tracks);
    m_trackModel->loadAllTracks();
    m_albumModel->reload();
    syncQueueModel();
    refreshLibraryStats();
    emit playlistsChanged();
    return true;
  }
  return false;
}

bool QtBridge::addTracksToPlaylist(const QString &playlistName,
                                   const QVariantList &tracks) {
  QString cleanName = playlistName.trimmed();
  if (cleanName.isEmpty() || tracks.isEmpty())
    return false;
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QDir().mkpath(dirPath);
  QString filePath = dirPath + "/" + cleanName + ".m3u8";
  bool isNew = !QFile::exists(filePath);
  QFile file(filePath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
    return false;
  QTextStream out(&file);
  if (isNew) {
    out << "#EXTM3U\n";
    out << "#PLAYLIST:" << cleanName << "\n";
  }
  for (const auto &item : tracks) {
    QVariantMap map = item.toMap();
    out << "#EXTINF:" << (map["durationMs"].toLongLong() / 1000) << ","
        << map["artist"].toString() << " - " << map["title"].toString() << "\n";
    out << map["filePath"].toString() << "\n";
  }
  file.close();
  emit playlistsChanged();
  return true;
}

bool QtBridge::removeTracksFromPlaylist(const QString &playlistName,
                                        const QVariantList &tracks) {
  QString cleanName = playlistName.trimmed();
  if (cleanName.isEmpty() || tracks.isEmpty())
    return false;
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QString filePath = dirPath + "/" + cleanName + ".m3u8";
  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    return false;

  std::unordered_set<std::string> pathsToRemove;
  for (const auto &item : tracks) {
    QVariantMap map = item.toMap();
    pathsToRemove.insert(map["filePath"].toString().toStdString());
  }

  QTextStream in(&file);
  QStringList remainingLines;
  QString pendingExtInf;
  while (!in.atEnd()) {
    QString line = in.readLine();
    QString trimmed = line.trimmed();
    if (trimmed.startsWith("#EXTINF:")) {
      pendingExtInf = line;
      continue;
    }
    if (!trimmed.isEmpty() && !trimmed.startsWith("#")) {
      if (pathsToRemove.count(trimmed.toStdString())) {
        pendingExtInf.clear();
        continue;
      }
    }
    if (!pendingExtInf.isEmpty()) {
      remainingLines.append(pendingExtInf);
      pendingExtInf.clear();
    }
    remainingLines.append(line);
  }
  file.close();

  if (file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
    QTextStream out(&file);
    for (const auto &line : remainingLines) {
      out << line << "\n";
    }
    file.close();
    emit playlistsChanged();
    return true;
  }
  return false;
}

static void parseSmartPlaylistJson(const QJsonObject &obj,
                                   std::string &outWhere, std::string &outOrder,
                                   size_t &outLimit) {
  bool matchAll = obj.value("matchAll").toBool(true);
  QString opJoin = matchAll ? " AND " : " OR ";

  QJsonValue rulesVal = obj.value("rules");
  QStringList conditions;

  if (rulesVal.isArray()) {
    QJsonArray arr = rulesVal.toArray();
    for (const auto &rVal : arr) {
      if (!rVal.isObject())
        continue;
      QJsonObject rObj = rVal.toObject();
      QString field = rObj.value("field").toString().trimmed();
      QString op = rObj.value("operator").toString().trimmed();

      QJsonValue valObj = rObj.value("value");
      QString val;
      if (valObj.isString()) {
        val = valObj.toString().trimmed();
      } else if (valObj.isDouble()) {
        double d = valObj.toDouble();
        if (d == static_cast<qint64>(d)) {
          val = QString::number(static_cast<qint64>(d));
        } else {
          val = QString::number(d);
        }
      } else if (valObj.isBool()) {
        val = valObj.toBool() ? "1" : "0";
      }

      QString col = "title";
      bool isText = true;
      if (field.compare("title", Qt::CaseInsensitive) == 0) {
        col = "title";
      } else if (field.compare("artist", Qt::CaseInsensitive) == 0) {
        col = "artist";
      } else if (field.compare("album", Qt::CaseInsensitive) == 0) {
        col = "album";
      } else if (field.compare("albumArtist", Qt::CaseInsensitive) == 0 ||
                 field.compare("album_artist", Qt::CaseInsensitive) == 0) {
        col = "album_artist";
      } else if (field.compare("genre", Qt::CaseInsensitive) == 0) {
        col = "genre";
      } else if (field.compare("codec", Qt::CaseInsensitive) == 0) {
        col = "codec";
      } else if (field.compare("year", Qt::CaseInsensitive) == 0) {
        col = "year";
        isText = false;
      } else if (field.compare("rating", Qt::CaseInsensitive) == 0) {
        col = "rating";
        isText = false;
      } else if (field.compare("isFavorite", Qt::CaseInsensitive) == 0 ||
                 field.compare("is_favorite", Qt::CaseInsensitive) == 0) {
        col = "is_favorite";
        isText = false;
      } else if (field.compare("playCount", Qt::CaseInsensitive) == 0 ||
                 field.compare("play_count", Qt::CaseInsensitive) == 0) {
        col = "play_count";
        isText = false;
      } else if (field.compare("skipCount", Qt::CaseInsensitive) == 0 ||
                 field.compare("skip_count", Qt::CaseInsensitive) == 0) {
        col = "skip_count";
        isText = false;
      } else if (field.compare("bitDepth", Qt::CaseInsensitive) == 0 ||
                 field.compare("bit_depth", Qt::CaseInsensitive) == 0) {
        col = "bit_depth";
        isText = false;
      } else if (field.compare("sampleRate", Qt::CaseInsensitive) == 0 ||
                 field.compare("sample_rate", Qt::CaseInsensitive) == 0) {
        col = "sample_rate";
        isText = false;
      } else if (field.compare("dateAdded", Qt::CaseInsensitive) == 0 ||
                 field.compare("date_added", Qt::CaseInsensitive) == 0) {
        col = "date_added";
        isText = false;
      } else if (field.compare("lastPlayed", Qt::CaseInsensitive) == 0 ||
                 field.compare("last_played", Qt::CaseInsensitive) == 0) {
        col = "last_played";
        isText = false;
      } else if (field.compare("channels", Qt::CaseInsensitive) == 0) {
        col = "channels";
        isText = false;
      } else if (field.compare("bitrate", Qt::CaseInsensitive) == 0) {
        col = "bitrate";
        isText = false;
      }

      // Handle relative dates dynamically (e.g. "30d" or Recently Added)
      if (col == "date_added" || col == "last_played") {
        if (val.endsWith("d", Qt::CaseInsensitive)) {
          int days = val.left(val.length() - 1).toInt();
          if (days <= 0)
            days = 30;
          val = QString::number(
              QDateTime::currentDateTime().addDays(-days).toSecsSinceEpoch());
        } else if (val.compare("last30days", Qt::CaseInsensitive) == 0 ||
                   val.compare("30days", Qt::CaseInsensitive) == 0) {
          val = QString::number(
              QDateTime::currentDateTime().addDays(-30).toSecsSinceEpoch());
        } else if (obj.value("name").toString() == "Recently Added" &&
                   val.toLongLong() > 1000000) {
          val = QString::number(
              QDateTime::currentDateTime().addDays(-30).toSecsSinceEpoch());
        }
      }

      QString escapedVal = val;
      escapedVal.replace("'", "''");

      QString opNorm = op.trimmed().toLower();
      if (opNorm == "greaterthanorequals" || opNorm == "atleast") {
        op = ">=";
      } else if (opNorm == "lessthanorequals" || opNorm == "atmost") {
        op = "<=";
      } else if (opNorm == "greaterthan") {
        op = ">";
      } else if (opNorm == "lessthan") {
        op = "<";
      } else if (opNorm == "equals" || opNorm == "is" || opNorm == "==") {
        op = "=";
      } else if (opNorm == "notequals" || opNorm == "isnot" || opNorm == "<>") {
        op = "!=";
      } else if (opNorm == "like") {
        op = "contains";
      } else if (opNorm == "notlike") {
        op = "doesNotContain";
      }

      if (op == "contains") {
        conditions.append(QString("%1 LIKE '%%%2%%'").arg(col, escapedVal));
      } else if (op == "doesNotContain") {
        conditions.append(QString("%1 NOT LIKE '%%%2%%'").arg(col, escapedVal));
      } else if (op == "startsWith") {
        conditions.append(QString("%1 LIKE '%2%%'").arg(col, escapedVal));
      } else if (op == "endsWith") {
        conditions.append(QString("%1 LIKE '%%%2'").arg(col, escapedVal));
      } else if (op == "=") {
        if (isText)
          conditions.append(QString("%1 = '%2'").arg(col, escapedVal));
        else
          conditions.append(
              QString("%1 = %2").arg(col, val.isEmpty() ? "0" : val));
      } else if (op == "!=") {
        if (isText)
          conditions.append(QString("%1 != '%2'").arg(col, escapedVal));
        else
          conditions.append(
              QString("%1 != %2").arg(col, val.isEmpty() ? "0" : val));
      } else if (op == ">") {
        conditions.append(
            QString("%1 > %2").arg(col, val.isEmpty() ? "0" : val));
      } else if (op == ">=") {
        conditions.append(
            QString("%1 >= %2").arg(col, val.isEmpty() ? "0" : val));
      } else if (op == "<") {
        conditions.append(
            QString("%1 < %2").arg(col, val.isEmpty() ? "0" : val));
      } else if (op == "<=") {
        conditions.append(
            QString("%1 <= %2").arg(col, val.isEmpty() ? "0" : val));
      } else if (op == "isTrue") {
        conditions.append(QString("%1 = 1").arg(col));
      } else if (op == "isFalse") {
        conditions.append(QString("%1 = 0").arg(col));
      }
    }
  } else if (rulesVal.isString()) {
    QString rawStr = rulesVal.toString().trimmed();
    if (!rawStr.isEmpty()) {
      QString escaped = rawStr;
      escaped.replace("'", "''");
      conditions.append(QString("(genre LIKE '%%1%' OR artist LIKE '%%1%' OR "
                                "album LIKE '%%1%' OR title LIKE '%%1%')")
                            .arg(escaped));
    }
  }

  if (!conditions.isEmpty()) {
    outWhere = conditions.join(opJoin).toStdString();
  } else {
    outWhere = "";
  }

  QString order = obj.value("orderBy").toString().trimmed();
  outOrder = order.isEmpty() ? "title ASC" : order.toStdString();
  outLimit = static_cast<size_t>(obj.value("limit").toInt(0));
}

void QtBridge::openPlaylist(const QString &playlistName) {
  QString cleanName = playlistName.trimmed();
  if (cleanName.isEmpty())
    return;
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";

  QString smartPath = dirPath + "/" + cleanName + ".smart.json";
  if (QFile::exists(smartPath)) {
    QFile file(smartPath);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
      QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
      file.close();
      if (doc.isObject()) {
        std::string whereClause, orderBy;
        size_t limit = 0;
        parseSmartPlaylistJson(doc.object(), whereClause, orderBy, limit);
        auto matched = m_library.getDatabasePort().queryTracksDynamic(
            whereClause, orderBy, limit);
        m_trackModel->resetAllFilters();
        m_albumModel->resetAllFilters();
        m_trackModel->setTracks(matched);
        m_albumModel->setAlbumsFromTracks(matched);
        m_activePlaylistName = cleanName;
        m_activeNavSection = 5;
        saveViewLayoutSettings();
        emit playlistsChanged();
        emit viewLayoutChanged();
        emit filtersReset();
        return;
      }
    }
  }

  QStringList exts = {".m3u8", ".m3u", ".pls", ".xspf"};
  QString foundPath;
  for (const auto &ext : exts) {
    QString p = dirPath + "/" + cleanName + ext;
    if (QFile::exists(p)) {
      foundPath = p;
      break;
    }
  }
  if (foundPath.isEmpty() && QFile::exists(cleanName)) {
    foundPath = cleanName;
  }

  if (!foundPath.isEmpty()) {
    auto plOpt = core::PlaylistService::importPlaylist(foundPath.toStdString());
    if (plOpt) {
      std::vector<core::Track> playlistTracks;
      for (const auto &item : plOpt->items) {
        auto trackOpt =
            m_library.getDatabasePort().getTrackByPath(item.filePath);
        if (trackOpt) {
          playlistTracks.push_back(*trackOpt);
        } else {
          auto extracted =
              m_library.getMetadataExtractor().extract(item.filePath);
          if (extracted) {
            playlistTracks.push_back(*extracted);
          }
        }
      }
      m_trackModel->resetAllFilters();
      m_albumModel->resetAllFilters();
      m_trackModel->setTracks(playlistTracks);
      m_albumModel->setAlbumsFromTracks(playlistTracks);
      m_activePlaylistName = cleanName;
      m_activeNavSection = 5;
      saveViewLayoutSettings();
      emit playlistsChanged();
      emit viewLayoutChanged();
      emit filtersReset();
      return;
    }
  }
}

void QtBridge::playPlaylist(const QString &playlistName) {
  openPlaylist(playlistName);
  const auto &tracks = m_trackModel->tracks();
  if (!tracks.empty()) {
    m_player.playQueue(tracks, 0);
    updatePlaybackState(tracks[0]);
    syncQueueModel();
  }
}

void QtBridge::playPlaylistNext(const QString &playlistName) {
  openPlaylist(playlistName);
  const auto &tracks = m_trackModel->tracks();
  if (!tracks.empty()) {
    m_player.playNext(tracks);
    syncQueueModel();
  }
}

void QtBridge::queuePlaylistLast(const QString &playlistName) {
  openPlaylist(playlistName);
  const auto &tracks = m_trackModel->tracks();
  if (!tracks.empty()) {
    m_player.queueLast(tracks);
    syncQueueModel();
  }
}

bool QtBridge::renamePlaylist(const QString &oldName, const QString &newName) {
  QString cleanOld = oldName.trimmed();
  QString cleanNew = newName.trimmed();
  if (cleanOld.isEmpty() || cleanNew.isEmpty() || cleanOld == cleanNew)
    return false;
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  bool ok = false;
  QString oldM3u = dirPath + "/" + cleanOld + ".m3u8";
  QString newM3u = dirPath + "/" + cleanNew + ".m3u8";
  if (QFile::exists(oldM3u)) {
    QFile::remove(newM3u);
    ok = QFile::rename(oldM3u, newM3u);
  }
  QString oldSmart = dirPath + "/" + cleanOld + ".smart.json";
  QString newSmart = dirPath + "/" + cleanNew + ".smart.json";
  if (QFile::exists(oldSmart)) {
    QFile::remove(newSmart);
    ok = QFile::rename(oldSmart, newSmart) || ok;
  }
  if (ok) {
    emit playlistsChanged();
  }
  return ok;
}

bool QtBridge::duplicatePlaylist(const QString &playlistName) {
  QString cleanName = playlistName.trimmed();
  if (cleanName.isEmpty())
    return false;
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QString m3uPath = dirPath + "/" + cleanName + ".m3u8";
  QString smartPath = dirPath + "/" + cleanName + ".smart.json";
  QString newBase = cleanName + " (Copy)";
  int counter = 2;
  while (QFile::exists(dirPath + "/" + newBase + ".m3u8") ||
         QFile::exists(dirPath + "/" + newBase + ".smart.json")) {
    newBase = QString("%1 (Copy %2)").arg(cleanName).arg(counter++);
  }
  bool copied = false;
  if (QFile::exists(m3uPath)) {
    copied = QFile::copy(m3uPath, dirPath + "/" + newBase + ".m3u8");
  }
  if (QFile::exists(smartPath)) {
    copied = QFile::copy(smartPath, dirPath + "/" + newBase + ".smart.json") ||
             copied;
  }
  if (copied) {
    emit playlistsChanged();
  }
  return copied;
}

bool QtBridge::exportPlaylistFile(const QString &playlistName,
                                  const QString &targetFilePath) {
  QString cleanName = playlistName.trimmed();
  if (cleanName.isEmpty())
    return false;
  QString target = targetFilePath;
  if (target.startsWith("file://")) {
    target = QUrl(target).toLocalFile();
  }

  openPlaylist(cleanName);
  const auto &tracks = m_trackModel->tracks();

  core::StaticPlaylist pl;
  pl.name = cleanName.toStdString();
  for (const auto &t : tracks) {
    core::PlaylistItem item;
    item.filePath = t.filePath;
    item.title = t.title;
    item.artist = t.artist;
    item.album = t.album;
    item.durationMs = t.durationMs;
    pl.items.push_back(item);
  }

  core::PlaylistFormat fmt =
      core::PlaylistService::detectFormat(target.toStdString());
  if (fmt == core::PlaylistFormat::Unknown) {
    fmt = core::PlaylistFormat::M3U8;
  }
  if (core::PlaylistService::exportPlaylist(pl, target.toStdString(), fmt)) {
    return true;
  }

  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QString src = dirPath + "/" + cleanName + ".m3u8";
  if (!QFile::exists(src)) {
    src = dirPath + "/" + cleanName + ".smart.json";
  }
  if (!QFile::exists(src))
    return false;
  QFile::remove(target);
  return QFile::copy(src, target);
}

bool QtBridge::deletePlaylist(const QString &playlistName) {
  QString cleanName = playlistName.trimmed();
  if (cleanName.isEmpty())
    return false;
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QString m3uPath = dirPath + "/" + cleanName + ".m3u8";
  QString smartPath = dirPath + "/" + cleanName + ".smart.json";
  bool removed = false;
  if (QFile::exists(m3uPath)) {
    removed = QFile::remove(m3uPath);
  }
  if (QFile::exists(smartPath)) {
    removed = QFile::remove(smartPath) || removed;
  }
  if (removed) {
    emit playlistsChanged();
  }
  return removed;
}

bool QtBridge::isSmartPlaylist(const QString &playlistName) const {
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  return QFile::exists(dirPath + "/" + playlistName.trimmed() + ".smart.json");
}

QString QtBridge::getSmartPlaylistRules(const QString &playlistName) const {
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QFile file(dirPath + "/" + playlistName.trimmed() + ".smart.json");
  if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    file.close();
    if (doc.isObject()) {
      return doc.object()["rules"].toString();
    }
  }
  return "";
}

bool QtBridge::updateSmartPlaylistRules(const QString &playlistName,
                                        const QString &rulesJson) {
  QString cleanName = playlistName.trimmed();
  if (cleanName.isEmpty())
    return false;
  return createSmartPlaylist(cleanName, rulesJson);
}

int QtBridge::deduplicateTracks() {
  auto all = m_library.getTracks();
  std::unordered_set<std::string> seen;
  std::vector<std::string> duplicateIds;
  std::vector<core::Track> removedTracks;

  for (const auto &track : all) {
    std::string key = track.title + "\n" + track.artist;
    if (seen.find(key) != seen.end()) {
      duplicateIds.push_back(track.id);
      removedTracks.push_back(track);
    } else {
      seen.insert(key);
    }
  }

  if (duplicateIds.empty())
    return 0;

  for (const auto &id : duplicateIds) {
    m_library.getDatabasePort().deleteTrack(id);
  }

  pushUndoCommand(
      QString("Deduplicate %1 Tracks").arg(duplicateIds.size()),
      [this, removedTracks]() {
        for (const auto &t : removedTracks) {
          m_library.getDatabasePort().saveTrack(t);
        }
        m_trackModel->loadAllTracks();
        m_albumModel->reload();
        refreshLibraryStats();
      },
      [this, duplicateIds]() {
        for (const auto &id : duplicateIds) {
          m_library.getDatabasePort().deleteTrack(id);
        }
        m_trackModel->loadAllTracks();
        m_albumModel->reload();
        refreshLibraryStats();
      });

  m_trackModel->loadAllTracks();
  m_albumModel->reload();
  refreshLibraryStats();
  return static_cast<int>(duplicateIds.size());
}

QString QtBridge::getLogFilePath() const {
  QString logDir =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  QDir().mkpath(logDir);
  QString logPath = logDir + "/picaudio.log";
  if (!QFile::exists(logPath)) {
    QFile f(logPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
      QTextStream out(&f);
      out << "[PicAudio Session Log]\n";
      out << "Version: 0.1.0\n";
      out << "Backend: " << m_audioBackend << "\n";
      f.close();
    }
  }
  return logPath;
}

QVariantMap QtBridge::audioPipelineDiagnostics() const {
  QVariantMap map;
  map["sampleRate"] = m_currentSampleRate > 0 ? m_currentSampleRate : 44100;
  map["bitDepth"] = m_currentBitDepth > 0 ? m_currentBitDepth : 16;
  map["channels"] = m_currentChannels > 0 ? m_currentChannels : 2;
  map["codec"] = m_currentCodec.isEmpty() ? "FLAC / PCM" : m_currentCodec;
  map["bitrate"] = m_currentBitrate;
  map["bufferLatencyMs"] = m_bufferLatencyMs;
  map["audioBackend"] = m_audioBackend;
  map["currentAudioDevice"] = m_currentAudioDevice;
  map["isBitPerfect"] = m_bitPerfectExclusive;
  map["resamplerQuality"] = m_resamplerQuality;
  map["ditherMode"] = m_ditherMode;
  map["channelProcessing"] = m_channelProcessing;
  map["xruns"] = static_cast<qulonglong>(m_player.getXrunCount());
  map["state"] = m_isPlaying ? "Playing" : "Stopped";
  map["loopActive"] = isLoopActive();
  map["loopPointA"] = m_loopPointA;
  map["loopPointB"] = m_loopPointB;
  map["playbackRate"] = m_playbackRate;
  map["activeDecoder"] =
      QString::fromStdString(m_player.getActiveDecoderName());
  map["bufferFillPercentage"] = m_player.getBufferFillPercentage();
  map["bufferFrames"] =
      (m_currentSampleRate > 0 ? m_currentSampleRate : 44100) *
      m_bufferLatencyMs / 1000;
  map["callbackLatencyMs"] = m_bufferLatencyMs;
  return map;
}

void QtBridge::playAll() {
  auto all = m_library.getTracks();
  if (!all.empty()) {
    m_player.playQueue(all, 0);
    updatePlaybackState(all[0]);
    syncQueueModel();
  }
}

void QtBridge::shuffleAll() {
  auto all = m_library.getTracks();
  if (!all.empty()) {
    std::random_device rd;
    std::mt19937 g(rd());
    std::shuffle(all.begin(), all.end(), g);
    m_player.playQueue(all, 0);
    updatePlaybackState(all[0]);
    syncQueueModel();
  }
}

void QtBridge::showInFileManager(const QString &filePath) {
  QFileInfo fi(filePath);
  if (fi.exists()) {
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absolutePath()));
  }
}

void QtBridge::copyToClipboard(const QString &text) {
  QClipboard *cb = QGuiApplication::clipboard();
  if (cb) {
    cb->setText(text);
  }
}

QString QtBridge::formatDuration(qint64 ms) const { return formatTime(ms); }

void QtBridge::setShowRemainingTime(bool enable) {
  if (m_showRemainingTime != enable) {
    m_showRemainingTime = enable;
    saveSettings();
    emit showRemainingTimeChanged();
  }
}

void QtBridge::setVolumeLocked(bool locked) {
  if (m_volumeLocked != locked) {
    m_volumeLocked = locked;
    saveSettings();
    emit volumeLockedChanged();
  }
}

void QtBridge::openAudioFile(const QString &filePath) {
  QString cleanPath = filePath;
  QUrl url = QUrl::fromUserInput(filePath);
  if (url.isLocalFile()) {
    cleanPath = url.toLocalFile();
  } else if (cleanPath.startsWith("file://")) {
    cleanPath = cleanPath.mid(7);
  }

  QFileInfo fi(cleanPath);
  if (!fi.exists() || !fi.isFile())
    return;

  auto trackOpt =
      m_library.getMetadataExtractor().extract(cleanPath.toStdString());
  if (trackOpt) {
    auto track = *trackOpt;
    m_library.getDatabasePort().saveTrack(track);
    m_player.play(track);
    updatePlaybackState(track);
    m_trackModel->loadAllTracks();
    m_albumModel->reload();
    syncQueueModel();
  } else {
    showToast("Unsupported or unplayable audio file", "warning");
  }
}

void QtBridge::openFolder(const QString &folderPath, bool enqueue) {
  QString cleanPath = folderPath;
  QUrl url = QUrl::fromUserInput(folderPath);
  if (url.isLocalFile()) {
    cleanPath = url.toLocalFile();
  } else if (cleanPath.startsWith("file://")) {
    cleanPath = cleanPath.mid(7);
  }

  QDir dir(cleanPath);
  if (!dir.exists())
    return;

  m_library.scanDirectory(cleanPath.toStdString());
  m_trackModel->loadAllTracks();
  m_albumModel->reload();
  refreshLibraryStats();

  auto all = m_library.getTracks();
  std::vector<core::Track> folderTracks;
  std::string prefix = cleanPath.toStdString();
  for (const auto &t : all) {
    if (t.filePath.rfind(prefix, 0) == 0) {
      folderTracks.push_back(t);
    }
  }

  if (folderTracks.empty())
    folderTracks = all;
  if (!folderTracks.empty()) {
    if (enqueue) {
      m_player.queueLast(folderTracks);
      syncQueueModel();
    } else {
      m_player.playQueue(folderTracks, 0);
      updatePlaybackState(folderTracks[0]);
      syncQueueModel();
    }
  }
}

QStringList QtBridge::extractAudioFilesFromUrls(const QList<QUrl> &urls) {
  QStringList audioFiles;
  auto isSupportedDropExt = [](const QString &extWithDot) {
    if (extWithDot == QStringLiteral(".cue") ||
        extWithDot == QStringLiteral(".m3u") ||
        extWithDot == QStringLiteral(".m3u8") ||
        extWithDot == QStringLiteral(".pls") ||
        extWithDot == QStringLiteral(".xspf")) {
      return true;
    }
    return adapters::SupportedAudioFormats::isExtensionSupported(
        extWithDot.toStdString());
  };

  for (const QUrl &url : urls) {
    QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    if (path.startsWith(QStringLiteral("file://"))) {
      path = path.mid(7);
    }
    QFileInfo fi(path);
    if (!fi.exists()) {
      continue;
    }

    if (fi.isDir()) {
      QDirIterator it(path, QDir::Files | QDir::NoSymLinks,
                      QDirIterator::Subdirectories);
      while (it.hasNext()) {
        it.next();
        QString ext = QStringLiteral(".") + it.fileInfo().suffix().toLower();
        if (isSupportedDropExt(ext)) {
          audioFiles.append(it.filePath());
        }
      }
    } else if (fi.isFile()) {
      QString ext = QStringLiteral(".") + fi.suffix().toLower();
      if (isSupportedDropExt(ext)) {
        audioFiles.append(fi.absoluteFilePath());
      }
    }
  }
  return audioFiles;
}

void QtBridge::handleDropOnTracks(const QList<QUrl> &urls,
                                  bool playImmediately) {
  QStringList files = extractAudioFilesFromUrls(urls);
  if (files.isEmpty()) {
    return;
  }

  std::vector<core::Track> tracks;
  tracks.reserve(files.size());

  for (const QString &file : files) {
    if (file.endsWith(QStringLiteral(".cue"), Qt::CaseInsensitive)) {
      openCueSheet(file);
      continue;
    }
    auto trackOpt =
        m_library.getMetadataExtractor().extract(file.toStdString());
    if (trackOpt) {
      m_library.getDatabasePort().saveTrack(*trackOpt);
      tracks.push_back(*trackOpt);
    }
  }

  if (tracks.empty()) {
    return;
  }

  m_trackModel->loadAllTracks();
  m_albumModel->reload();
  refreshLibraryStats();

  if (playImmediately) {
    m_player.playQueue(tracks, 0);
    updatePlaybackState(tracks[0]);
  } else {
    m_player.queueLast(tracks);
  }
  syncQueueModel();
}

void QtBridge::handleDropOnQueue(const QList<QUrl> &urls) {
  QStringList files = extractAudioFilesFromUrls(urls);
  if (files.isEmpty()) {
    return;
  }

  std::vector<core::Track> tracks;
  tracks.reserve(files.size());

  for (const QString &file : files) {
    if (file.endsWith(QStringLiteral(".cue"), Qt::CaseInsensitive)) {
      auto cueTracks = adapters::CueSheetParser::parseFile(file.toStdString());
      for (const auto &ct : cueTracks) {
        m_library.getDatabasePort().saveTrack(ct);
        tracks.push_back(ct);
      }
      continue;
    }
    auto trackOpt =
        m_library.getMetadataExtractor().extract(file.toStdString());
    if (trackOpt) {
      m_library.getDatabasePort().saveTrack(*trackOpt);
      tracks.push_back(*trackOpt);
    }
  }

  if (!tracks.empty()) {
    m_player.queueLast(tracks);
    syncQueueModel();
  }
}

void QtBridge::handleDropOnPlaylist(const QList<QUrl> &urls,
                                    const QString &targetPlaylist) {
  QStringList files = extractAudioFilesFromUrls(urls);
  if (files.isEmpty()) {
    return;
  }

  QString plName = targetPlaylist.trimmed();
  if (plName.isEmpty()) {
    if (!urls.isEmpty()) {
      QString firstPath = urls.first().isLocalFile()
                              ? urls.first().toLocalFile()
                              : urls.first().toString();
      if (firstPath.startsWith(QStringLiteral("file://"))) {
        firstPath = firstPath.mid(7);
      }
      QFileInfo fi(firstPath);
      if (fi.isDir()) {
        plName = fi.fileName();
      } else {
        plName = fi.dir().dirName();
      }
    }
    if (plName.isEmpty()) {
      plName = QStringLiteral("Dropped Tracks");
    }
    createPlaylist(plName);
  }

  QVariantList trackVariants;
  for (const QString &file : files) {
    auto trackOpt =
        m_library.getMetadataExtractor().extract(file.toStdString());
    if (trackOpt) {
      m_library.getDatabasePort().saveTrack(*trackOpt);
      QVariantMap map;
      map.insert(QStringLiteral("filePath"),
                 QString::fromStdString(trackOpt->filePath));
      map.insert(QStringLiteral("title"),
                 QString::fromStdString(trackOpt->title));
      map.insert(QStringLiteral("artist"),
                 QString::fromStdString(trackOpt->artist));
      map.insert(QStringLiteral("durationMs"),
                 static_cast<qint64>(trackOpt->durationMs));
      trackVariants.append(map);
    }
  }

  if (!trackVariants.isEmpty()) {
    addTracksToPlaylist(plName, trackVariants);
    if (m_activePlaylistName == plName) {
      openPlaylist(plName);
    }
  }
}

void QtBridge::handleDropOnExplorer(const QList<QUrl> &urls) {
  for (const QUrl &url : urls) {
    QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    if (path.startsWith(QStringLiteral("file://"))) {
      path = path.mid(7);
    }
    QFileInfo fi(path);
    if (fi.isDir()) {
      addMonitoredFolder(path);
      scanDirectory(path);
    } else if (fi.isFile()) {
      openAudioFile(path);
    }
  }
}

void QtBridge::openCueSheet(const QString &cueFilePath) {
  QString cleanPath = cueFilePath;
  QUrl url = QUrl::fromUserInput(cueFilePath);
  if (url.isLocalFile()) {
    cleanPath = url.toLocalFile();
  } else if (cleanPath.startsWith("file://")) {
    cleanPath = cleanPath.mid(7);
  }

  auto cueTracks = adapters::CueSheetParser::parseFile(cleanPath.toStdString());
  if (cueTracks.empty())
    return;

  std::string companionPath = cueTracks.front().filePath;
  auto cueTagPos = companionPath.find("#cue:");
  if (cueTagPos != std::string::npos) {
    companionPath = companionPath.substr(0, cueTagPos);
  }
  auto existingOpt = m_library.getDatabasePort().getTrackByPath(companionPath);
  if (existingOpt.has_value() && !existingOpt->isVirtualTrack) {
    m_library.getDatabasePort().deleteTrack(existingOpt->id);
  }

  for (const auto &t : cueTracks) {
    m_library.getDatabasePort().saveTrack(t);
  }

  m_trackModel->loadAllTracks();
  m_albumModel->reload();
  refreshLibraryStats();

  m_player.playQueue(cueTracks, 0);
  updatePlaybackState(cueTracks[0]);
  syncQueueModel();
}

void QtBridge::openNetworkStream(const QString &streamUrl,
                                 const QString &streamName) {
  if (streamUrl.trimmed().isEmpty())
    return;

  core::Track streamTrack;
  streamTrack.id =
      "stream_" +
      std::to_string(
          std::chrono::system_clock::now().time_since_epoch().count());
  streamTrack.filePath = streamUrl.trimmed().toStdString();
  streamTrack.title = streamName.trimmed().isEmpty()
                          ? streamUrl.trimmed().toStdString()
                          : streamName.trimmed().toStdString();
  streamTrack.artist = "Internet Radio";
  streamTrack.album = "Live Stream";
  streamTrack.genre = "Radio";
  streamTrack.codec =
      streamUrl.contains(".flac", Qt::CaseInsensitive) ? "FLAC" : "MP3";
  streamTrack.sampleRate = 44100;
  streamTrack.bitDepth = 16;
  streamTrack.channels = 2;
  streamTrack.bitrate = 320;

  m_player.play(streamTrack);
  updatePlaybackState(streamTrack);
  syncQueueModel();
}

bool QtBridge::exportActiveView(const QString &filePath,
                                const QString &format) {
  QString cleanPath = filePath;
  QUrl url = QUrl::fromUserInput(filePath);
  if (url.isLocalFile()) {
    cleanPath = url.toLocalFile();
  } else if (cleanPath.startsWith("file://")) {
    cleanPath = cleanPath.mid(7);
  }

  QFile file(cleanPath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
    return false;
  }

  QTextStream out(&file);
  const auto &tracks = m_trackModel->tracks();
  QString fmt = format.toLower();
  if (fmt.isEmpty()) {
    if (cleanPath.endsWith(".m3u8", Qt::CaseInsensitive) ||
        cleanPath.endsWith(".m3u", Qt::CaseInsensitive))
      fmt = "m3u8";
    else if (cleanPath.endsWith(".csv", Qt::CaseInsensitive))
      fmt = "csv";
    else if (cleanPath.endsWith(".json", Qt::CaseInsensitive))
      fmt = "json";
    else
      fmt = "m3u8";
  }

  if (fmt == "m3u8" || fmt == "m3u") {
    out << "#EXTM3U\n";
    for (const auto &t : tracks) {
      uint64_t sec = t.durationMs / 1000;
      out << "#EXTINF:" << sec << "," << QString::fromStdString(t.artist)
          << " - " << QString::fromStdString(t.title) << "\n";
      out << QString::fromStdString(t.filePath) << "\n";
    }
  } else if (fmt == "csv") {
    out << "Track,Title,Artist,Album,Genre,Year,Duration,Bitrate,Codec,"
           "FilePath\n";
    for (const auto &t : tracks) {
      auto escapeCsv = [](const std::string &s) {
        QString str = QString::fromStdString(s);
        str.replace("\"", "\"\"");
        return "\"" + str + "\"";
      };
      out << t.trackNumber << "," << escapeCsv(t.title) << ","
          << escapeCsv(t.artist) << "," << escapeCsv(t.album) << ","
          << escapeCsv(t.genre) << "," << t.year << ","
          << QString::fromStdString(t.durationFormatted()) << "," << t.bitrate
          << "," << QString::fromStdString(t.codec) << ","
          << escapeCsv(t.filePath) << "\n";
    }
  } else if (fmt == "json") {
    QJsonArray arr;
    for (const auto &t : tracks) {
      QJsonObject obj;
      obj["id"] = QString::fromStdString(t.id);
      obj["title"] = QString::fromStdString(t.title);
      obj["artist"] = QString::fromStdString(t.artist);
      obj["album"] = QString::fromStdString(t.album);
      obj["albumArtist"] = QString::fromStdString(t.albumArtist);
      obj["genre"] = QString::fromStdString(t.genre);
      obj["year"] = static_cast<int>(t.year);
      obj["trackNumber"] = static_cast<int>(t.trackNumber);
      obj["discNumber"] = static_cast<int>(t.discNumber);
      obj["durationMs"] = static_cast<qint64>(t.durationMs);
      obj["durationFormatted"] = QString::fromStdString(t.durationFormatted());
      obj["sampleRate"] = static_cast<int>(t.sampleRate);
      obj["bitDepth"] = static_cast<int>(t.bitDepth);
      obj["channels"] = static_cast<int>(t.channels);
      obj["bitrate"] = static_cast<int>(t.bitrate);
      obj["codec"] = QString::fromStdString(t.codec);
      obj["filePath"] = QString::fromStdString(t.filePath);
      arr.append(obj);
    }
    QJsonDocument doc(arr);
    out << doc.toJson(QJsonDocument::Indented);
  }
  file.close();
  return true;
}

QString QtBridge::undoActionName() const {
  return m_undoStack.empty() ? QString() : m_undoStack.back().name;
}

QString QtBridge::redoActionName() const {
  return m_redoStack.empty() ? QString() : m_redoStack.back().name;
}

void QtBridge::pushUndoCommand(const QString &name,
                               std::function<void()> undoFn,
                               std::function<void()> redoFn) {
  m_undoStack.push_back({name, std::move(undoFn), std::move(redoFn)});
  m_redoStack.clear();
  emit undoRedoChanged();
}

void QtBridge::undo() {
  if (m_undoStack.empty())
    return;
  auto cmd = m_undoStack.back();
  m_undoStack.pop_back();
  if (cmd.undoFn)
    cmd.undoFn();
  m_redoStack.push_back(cmd);
  emit undoRedoChanged();
}

void QtBridge::redo() {
  if (m_redoStack.empty())
    return;
  auto cmd = m_redoStack.back();
  m_redoStack.pop_back();
  if (cmd.redoFn)
    cmd.redoFn();
  m_undoStack.push_back(cmd);
  emit undoRedoChanged();
}

void QtBridge::refreshHistory() {
  auto historyPairs = m_library.getListeningHistory(
      static_cast<size_t>(m_historyRetentionLimit));
  std::vector<core::Track> tracks;
  tracks.reserve(historyPairs.size());
  for (const auto &pair : historyPairs) {
    tracks.push_back(pair.first);
  }
  if (m_historyTrackModel) {
    m_historyTrackModel->setTracks(tracks);
  }
  emit listeningHistoryChanged();
}

QVariantList QtBridge::getListeningHistoryGrouped() const {
  auto historyPairs = m_library.getListeningHistory(
      static_cast<size_t>(m_historyRetentionLimit));
  QDateTime now = QDateTime::currentDateTime();
  QDateTime startOfToday(now.date().startOfDay());
  QDateTime startOfYesterday = startOfToday.addDays(-1);
  QDateTime startOfWeek = startOfToday.addDays(-7);

  QVariantList todayList, yesterdayList, thisWeekList, olderList;

  for (const auto &p : historyPairs) {
    QDateTime playedAt = QDateTime::fromSecsSinceEpoch(p.second);
    QVariantMap item;
    item["id"] = QString::fromStdString(p.first.id);
    item["title"] = QString::fromStdString(p.first.title);
    item["artist"] = QString::fromStdString(p.first.artist);
    item["album"] = QString::fromStdString(p.first.album);
    item["filePath"] = QString::fromStdString(p.first.filePath);
    item["durationFormatted"] =
        QString::fromStdString(p.first.durationFormatted());
    item["codec"] = QString::fromStdString(p.first.codec);
    item["playedAtFormatted"] = playedAt.toString("hh:mm AP");
    item["playedDateFormatted"] = playedAt.toString("MMM d, yyyy");
    item["rating"] = static_cast<int>(p.first.rating);
    item["isFavorite"] = p.first.isFavorite;

    if (playedAt >= startOfToday) {
      todayList.append(item);
    } else if (playedAt >= startOfYesterday) {
      yesterdayList.append(item);
    } else if (playedAt >= startOfWeek) {
      thisWeekList.append(item);
    } else {
      olderList.append(item);
    }
  }

  QVariantList groups;
  if (!todayList.isEmpty()) {
    QVariantMap g;
    g["section"] = QStringLiteral("Today");
    g["tracks"] = todayList;
    groups.append(g);
  }
  if (!yesterdayList.isEmpty()) {
    QVariantMap g;
    g["section"] = QStringLiteral("Yesterday");
    g["tracks"] = yesterdayList;
    groups.append(g);
  }
  if (!thisWeekList.isEmpty()) {
    QVariantMap g;
    g["section"] = QStringLiteral("This Week");
    g["tracks"] = thisWeekList;
    groups.append(g);
  }
  if (!olderList.isEmpty()) {
    QVariantMap g;
    g["section"] = QStringLiteral("Older");
    g["tracks"] = olderList;
    groups.append(g);
  }
  return groups;
}

void QtBridge::setAlbumArtProvider(AlbumArtImageProvider *provider) {
  m_albumArtProvider = provider;
}

void QtBridge::setLastTagEditorError(const QString &error) {
  if (m_lastTagEditorError != error) {
    m_lastTagEditorError = error;
    emit lastTagEditorErrorChanged();
  }
}

void QtBridge::setCoverArtArchiveEnabled(bool enabled) {
  if (m_coverArtArchiveEnabled != enabled) {
    m_coverArtArchiveEnabled = enabled;
    if (m_coverArtArchiveService) {
      m_coverArtArchiveService->setEnabled(enabled);
    }
    saveSettings();
    emit coverArtArchiveEnabledChanged();
  }
}

void QtBridge::refreshNowPlayingIfAffected(
    const std::vector<core::Track> &updated) {
  if (m_currentFilePath.isEmpty()) {
    return;
  }
  const std::string curPath = m_currentFilePath.toStdString();
  for (const auto &t : updated) {
    if (t.filePath == curPath) {
      m_currentTrackTitle = QString::fromStdString(t.title);
      m_currentArtist = QString::fromStdString(t.artist);
      m_currentAlbum = QString::fromStdString(t.album);
      m_currentYear = t.year > 0 ? QString::number(t.year) : QString();
      m_currentGenre = QString::fromStdString(t.genre);
      m_currentArtHash = QString::fromStdString(t.artHash);
      emit playbackChanged();
      break;
    }
  }
}

bool QtBridge::updateTrackTags(const QString &trackId,
                               const QVariantMap &tags) {
  setLastTagEditorError(QString());
  auto trackOpt = m_library.getTrackById(trackId.toStdString());
  if (!trackOpt) {
    setLastTagEditorError(QStringLiteral("Track not found in library."));
    return false;
  }

  core::Track oldTrack = *trackOpt;
  core::Track newTrack = oldTrack;
  std::unordered_map<std::string, std::string> tagMap;

  if (tags.contains("title")) {
    newTrack.title = tags["title"].toString().toStdString();
    tagMap["title"] = newTrack.title;
  }
  if (tags.contains("artist")) {
    newTrack.artist = tags["artist"].toString().toStdString();
    tagMap["artist"] = newTrack.artist;
  }
  if (tags.contains("album")) {
    newTrack.album = tags["album"].toString().toStdString();
    tagMap["album"] = newTrack.album;
  }
  if (tags.contains("albumArtist")) {
    newTrack.albumArtist = tags["albumArtist"].toString().toStdString();
    tagMap["albumArtist"] = newTrack.albumArtist;
  }
  if (tags.contains("genre")) {
    newTrack.genre = tags["genre"].toString().toStdString();
    tagMap["genre"] = newTrack.genre;
  }
  if (tags.contains("year")) {
    const int y = tags["year"].toInt();
    newTrack.year = (y > 0) ? static_cast<uint32_t>(y) : 0u;
    tagMap["year"] = (newTrack.year > 0) ? std::to_string(newTrack.year) : "";
  }
  if (tags.contains("trackNumber")) {
    const int trk = tags["trackNumber"].toInt();
    newTrack.trackNumber = (trk > 0) ? static_cast<uint32_t>(trk) : 0u;
    tagMap["trackNumber"] =
        (newTrack.trackNumber > 0) ? std::to_string(newTrack.trackNumber) : "";
  }
  if (tags.contains("discNumber")) {
    const int disc = tags["discNumber"].toInt();
    newTrack.discNumber = (disc > 0) ? static_cast<uint32_t>(disc) : 0u;
    tagMap["discNumber"] =
        (newTrack.discNumber > 0) ? std::to_string(newTrack.discNumber) : "";
  }
  if (tags.contains("comment")) {
    newTrack.comment = tags["comment"].toString().toStdString();
    tagMap["comment"] = newTrack.comment;
  }

  if (tagMap.empty()) {
    return true;
  }

  const bool isCue = newTrack.isVirtualTrack ||
                     newTrack.filePath.find("#cue:") != std::string::npos;
  if (isCue) {
    // Update external .cue sheet atomically with an app-data original backup;
    // never overwrite the single-image container audio file's track tags.
    const std::string cuePath =
        adapters::CueSheetParser::findCompanionCueFile(newTrack.filePath);
    if (!cuePath.empty()) {
      const QString backupDir =
          QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
          QStringLiteral("/cue_backups");
      std::string err;
      if (!adapters::CueSheetParser::updateCueTrackTags(
              cuePath, newTrack.trackNumber, tagMap, backupDir.toStdString(),
              &err)) {
        setLastTagEditorError(QString::fromStdString(err));
        return false;
      }
    }
  } else {
    auto *tagLib = dynamic_cast<adapters::TagLibMetadataAdapter *>(
        &m_library.getMetadataExtractor());
    if (tagLib) {
      std::string err;
      if (!tagLib->writeTags(newTrack.filePath, tagMap, &err)) {
        setLastTagEditorError(err.empty()
                                  ? QStringLiteral("Failed to write file tags.")
                                  : QString::fromStdString(err));
        return false;
      }
    }
  }

  m_library.getDatabasePort().saveTrack(newTrack);
  refreshNowPlayingIfAffected({newTrack});
  m_trackModel->loadAllTracks();
  m_albumModel->reload();

  pushUndoCommand(
      "Edit Tags: " + QString::fromStdString(newTrack.title),
      [this, oldTrack]() {
        m_library.getDatabasePort().saveTrack(oldTrack);
        refreshNowPlayingIfAffected({oldTrack});
        m_trackModel->loadAllTracks();
        m_albumModel->reload();
      },
      [this, newTrack]() {
        m_library.getDatabasePort().saveTrack(newTrack);
        refreshNowPlayingIfAffected({newTrack});
        m_trackModel->loadAllTracks();
        m_albumModel->reload();
      });

  return true;
}

bool QtBridge::updateMultipleTrackTags(const QStringList &trackIds,
                                       const QVariantMap &tags) {
  setLastTagEditorError(QString());
  if (trackIds.isEmpty())
    return false;

  std::vector<core::Track> oldTracks;
  std::vector<core::Track> newTracks;
  QStringList errors;
  std::set<std::string> updatedCueAlbums;
  auto *tagLib = dynamic_cast<adapters::TagLibMetadataAdapter *>(
      &m_library.getMetadataExtractor());
  const QString cueBackupDir =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      QStringLiteral("/cue_backups");

  for (const auto &id : trackIds) {
    auto opt = m_library.getTrackById(id.toStdString());
    if (!opt) {
      continue;
    }
    oldTracks.push_back(*opt);
    core::Track nt = *opt;
    std::unordered_map<std::string, std::string> tagMap;

    if (tags.contains("artist")) {
      nt.artist = tags["artist"].toString().toStdString();
      tagMap["artist"] = nt.artist;
    }
    if (tags.contains("album")) {
      nt.album = tags["album"].toString().toStdString();
      tagMap["album"] = nt.album;
    }
    if (tags.contains("albumArtist")) {
      nt.albumArtist = tags["albumArtist"].toString().toStdString();
      tagMap["albumArtist"] = nt.albumArtist;
    }
    if (tags.contains("genre")) {
      nt.genre = tags["genre"].toString().toStdString();
      tagMap["genre"] = nt.genre;
    }
    if (tags.contains("year")) {
      const int y = tags["year"].toInt();
      nt.year = (y > 0) ? static_cast<uint32_t>(y) : 0u;
      tagMap["year"] = (nt.year > 0) ? std::to_string(nt.year) : "";
    }
    if (tags.contains("discNumber")) {
      const int d = tags["discNumber"].toInt();
      nt.discNumber = (d > 0) ? static_cast<uint32_t>(d) : 0u;
      tagMap["discNumber"] = (nt.discNumber > 0) ? std::to_string(nt.discNumber) : "";
    }
    if (tags.contains("comment")) {
      nt.comment = tags["comment"].toString().toStdString();
      tagMap["comment"] = nt.comment;
    }

    if (tagMap.empty()) {
      continue;
    }

    const bool isCue =
        nt.isVirtualTrack || nt.filePath.find("#cue:") != std::string::npos;
    bool fileOk = true;
    if (isCue) {
      const std::string cuePath =
          adapters::CueSheetParser::findCompanionCueFile(nt.filePath);
      if (!cuePath.empty()) {
        std::unordered_map<std::string, std::string> cueTags = tagMap;
        // Write album-level CUE fields once per sheet in a batch
        if (updatedCueAlbums.count(cuePath) > 0) {
          cueTags.erase("album");
          cueTags.erase("albumArtist");
          cueTags.erase("genre");
          cueTags.erase("year");
          cueTags.erase("discNumber");
        } else {
          updatedCueAlbums.insert(cuePath);
        }
        if (!cueTags.empty()) {
          std::string err;
          if (!adapters::CueSheetParser::updateCueTrackTags(
                  cuePath, nt.trackNumber, cueTags, cueBackupDir.toStdString(),
                  &err)) {
            fileOk = false;
            errors.append(QString::fromStdString(err));
          }
        }
      }
    } else if (tagLib) {
      std::string err;
      if (!tagLib->writeTags(nt.filePath, tagMap, &err)) {
        fileOk = false;
        errors.append(QString::fromStdString(err));
      }
    }

    if (fileOk) {
      newTracks.push_back(nt);
      m_library.getDatabasePort().saveTrack(nt);
    }
  }

  if (!newTracks.empty()) {
    refreshNowPlayingIfAffected(newTracks);
    m_trackModel->loadAllTracks();
    m_albumModel->reload();

    pushUndoCommand(
        QString("Edit Tags (%1 tracks)").arg(newTracks.size()),
        [this, oldTracks]() {
          for (const auto &t : oldTracks) {
            m_library.getDatabasePort().saveTrack(t);
          }
          refreshNowPlayingIfAffected(oldTracks);
          m_trackModel->loadAllTracks();
          m_albumModel->reload();
        },
        [this, newTracks]() {
          for (const auto &t : newTracks) {
            m_library.getDatabasePort().saveTrack(t);
          }
          refreshNowPlayingIfAffected(newTracks);
          m_trackModel->loadAllTracks();
          m_albumModel->reload();
        });
  }

  if (!errors.isEmpty()) {
    setLastTagEditorError(errors.first());
    return false;
  }
  return !newTracks.empty();
}

void QtBridge::deleteSelectedTracks(const QStringList &trackIds) {
  if (trackIds.isEmpty())
    return;

  std::vector<core::Track> deletedTracks;
  for (const auto &id : trackIds) {
    auto trk = m_library.getTrackById(id.toStdString());
    if (trk) {
      deletedTracks.push_back(*trk);
      m_library.getDatabasePort().deleteTrack(trk->id);
    }
  }

  if (deletedTracks.empty())
    return;

  pushUndoCommand(
      QString("Delete %1 Tracks").arg(deletedTracks.size()),
      [this, deletedTracks]() {
        for (const auto &t : deletedTracks) {
          m_library.getDatabasePort().saveTrack(t);
        }
        m_trackModel->loadAllTracks();
        m_albumModel->reload();
        refreshLibraryStats();
      },
      [this, trackIds]() {
        for (const auto &id : trackIds) {
          m_library.getDatabasePort().deleteTrack(id.toStdString());
        }
        m_trackModel->loadAllTracks();
        m_albumModel->reload();
        refreshLibraryStats();
      });

  m_trackModel->loadAllTracks();
  m_albumModel->reload();
  refreshLibraryStats();
}

bool QtBridge::deleteFilesFromDisk(const QStringList &trackIds) {
  if (trackIds.isEmpty())
    return false;

  bool allDeleted = true;
  for (const auto &id : trackIds) {
    auto trk = m_library.getTrackById(id.toStdString());
    if (trk && !trk->filePath.empty()) {
      QString path = QString::fromStdString(trk->filePath);
      bool ok = QFile::moveToTrash(path);
      if (!ok) {
        ok = QFile::remove(path);
      }
      if (ok) {
        m_library.getDatabasePort().deleteTrack(trk->id);
      } else {
        allDeleted = false;
      }
    }
  }

  m_trackModel->loadAllTracks();
  m_albumModel->reload();
  refreshLibraryStats();
  return allDeleted;
}

QVariantMap QtBridge::getSharedTrackTags(const QStringList &trackIds) const {
  QVariantMap map;
  if (trackIds.isEmpty())
    return map;

  std::vector<core::Track> tracks;
  for (const auto &id : trackIds) {
    auto opt = m_library.getTrackById(id.toStdString());
    if (opt)
      tracks.push_back(*opt);
  }
  if (tracks.empty())
    return map;

  auto isSameString = [&](auto memberPtr) -> bool {
    const std::string &first = tracks[0].*memberPtr;
    for (size_t i = 1; i < tracks.size(); ++i) {
      if ((tracks[i].*memberPtr) != first)
        return false;
    }
    return true;
  };
  auto isSameUint = [&](auto memberPtr) -> bool {
    uint32_t first = tracks[0].*memberPtr;
    for (size_t i = 1; i < tracks.size(); ++i) {
      if ((tracks[i].*memberPtr) != first)
        return false;
    }
    return true;
  };

  map["title"] = tracks.size() == 1 ? QString::fromStdString(tracks[0].title)
                                    : QString();
  map["sameArtist"] = isSameString(&core::Track::artist);
  map["artist"] =
      map["sameArtist"].toBool() ? QString::fromStdString(tracks[0].artist) : QString();
  map["sameAlbum"] = isSameString(&core::Track::album);
  map["album"] =
      map["sameAlbum"].toBool() ? QString::fromStdString(tracks[0].album) : QString();
  map["sameAlbumArtist"] = isSameString(&core::Track::albumArtist);
  map["albumArtist"] = map["sameAlbumArtist"].toBool()
                           ? QString::fromStdString(tracks[0].albumArtist)
                           : QString();
  map["sameGenre"] = isSameString(&core::Track::genre);
  map["genre"] =
      map["sameGenre"].toBool() ? QString::fromStdString(tracks[0].genre) : QString();
  map["sameYear"] = isSameUint(&core::Track::year);
  map["year"] = (map["sameYear"].toBool() && tracks[0].year > 0)
                    ? QString::number(tracks[0].year)
                    : QString();
  map["trackNumber"] =
      (tracks.size() == 1 && tracks[0].trackNumber > 0)
          ? QString::number(tracks[0].trackNumber)
          : QString();
  map["sameDiscNumber"] = isSameUint(&core::Track::discNumber);
  map["discNumber"] = (map["sameDiscNumber"].toBool() && tracks[0].discNumber > 0)
                          ? QString::number(tracks[0].discNumber)
                          : QString();
  map["sameComment"] = isSameString(&core::Track::comment);
  map["comment"] = map["sameComment"].toBool()
                       ? QString::fromStdString(tracks[0].comment)
                       : QString();

  // Provide shared artHash for both single and batch selection
  QString sharedArtHash;
  const bool sameArt = isSameString(&core::Track::artHash);
  if (sameArt && !tracks[0].artHash.empty()) {
    sharedArtHash = QString::fromStdString(tracks[0].artHash);
  }
  map["artHash"] = sharedArtHash;
  map["artUrl"] =
      !sharedArtHash.isEmpty()
          ? ("image://albumart/" + sharedArtHash)
          : (tracks.size() == 1
                 ? ("image://albumart/" +
                    QString::fromStdString(tracks[0].filePath))
                 : QString());

  bool anyCue = false;
  bool hasExternalCue = false;
  for (const auto &t : tracks) {
    if (t.isVirtualTrack || t.filePath.find("#cue:") != std::string::npos) {
      anyCue = true;
      if (!adapters::CueSheetParser::findCompanionCueFile(t.filePath).empty()) {
        hasExternalCue = true;
      }
    }
  }
  map["isVirtualTrack"] = anyCue;
  map["hasExternalCue"] = hasExternalCue;
  map["filePath"] = QString::fromStdString(tracks[0].filePath);
  return map;
}

bool QtBridge::extractCoverArtToFile(const QString &trackId,
                                     const QString &targetFilePath) {
  setLastTagEditorError(QString());
  auto trk = m_library.getTrackById(trackId.toStdString());
  if (!trk || trk->filePath.empty() || targetFilePath.isEmpty()) {
    setLastTagEditorError(QStringLiteral("No artwork available to export."));
    return false;
  }

  QString target = targetFilePath;
  if (target.startsWith("file://")) {
    target = QUrl(target).toLocalFile();
  }

  auto artOpt = m_library.getMetadataExtractor().extractArtwork(trk->filePath);
  if (!artOpt || artOpt->data.empty()) {
    setLastTagEditorError(QStringLiteral("No artwork found for this track."));
    return false;
  }

  if (QFileInfo(target).suffix().isEmpty()) {
    const std::string mime = adapters::TagLibMetadataAdapter::detectMimeType(
        artOpt->data.data(), artOpt->data.size());
    target += (mime == "image/png") ? QStringLiteral(".png")
                                    : QStringLiteral(".jpg");
  }

  QFile file(target);
  if (!file.open(QIODevice::WriteOnly)) {
    setLastTagEditorError(
        QStringLiteral("Failed to save exported image: %1")
            .arg(file.errorString()));
    return false;
  }
  const qint64 written = file.write(
      reinterpret_cast<const char *>(artOpt->data.data()),
      static_cast<qint64>(artOpt->data.size()));
  file.close();
  if (written != static_cast<qint64>(artOpt->data.size())) {
    setLastTagEditorError(QStringLiteral("Failed to write full image file."));
    return false;
  }
  return true;
}

bool QtBridge::clipboardHasImage() const {
  const QClipboard *cb = QGuiApplication::clipboard();
  if (!cb || !cb->mimeData()) {
    return false;
  }
  const QMimeData *md = cb->mimeData();
  if (md->hasImage()) {
    return true;
  }
  if (md->hasUrls()) {
    for (const auto &url : md->urls()) {
      if (url.isLocalFile()) {
        const QString ext = QFileInfo(url.toLocalFile()).suffix().toLower();
        if (ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "webp" ||
            ext == "gif" || ext == "bmp") {
          return true;
        }
      }
    }
  }
  if (md->hasText()) {
    QString text = md->text().trimmed();
    if (text.startsWith("file://")) {
      text = QUrl(text).toLocalFile();
    }
    if (QFile::exists(text)) {
      const QString ext = QFileInfo(text).suffix().toLower();
      return (ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "webp" ||
              ext == "gif" || ext == "bmp");
    }
  }
  return false;
}

bool QtBridge::pasteCoverArtFromClipboard(const QStringList &trackIds) {
  setLastTagEditorError(QString());
  if (trackIds.isEmpty()) {
    setLastTagEditorError(QStringLiteral("No tracks selected."));
    return false;
  }
  const QClipboard *cb = QGuiApplication::clipboard();
  if (!cb || !cb->mimeData()) {
    setLastTagEditorError(QStringLiteral("Clipboard is empty."));
    return false;
  }
  const QMimeData *md = cb->mimeData();

  if (md->hasImage()) {
    const QImage img = qvariant_cast<QImage>(md->imageData());
    if (!img.isNull()) {
      QByteArray bytes;
      QBuffer buf(&bytes);
      buf.open(QIODevice::WriteOnly);
      const bool hasAlpha = img.hasAlphaChannel();
      if (hasAlpha) {
        img.save(&buf, "PNG");
        return applyCoverArtBytes(trackIds, bytes, QStringLiteral("image/png"));
      } else {
        img.save(&buf, "JPEG", 92);
        return applyCoverArtBytes(trackIds, bytes, QStringLiteral("image/jpeg"));
      }
    }
  }

  if (md->hasUrls()) {
    for (const auto &url : md->urls()) {
      if (url.isLocalFile()) {
        return replaceCoverArtFromFile(trackIds, url.toLocalFile());
      }
    }
  }

  if (md->hasText()) {
    QString text = md->text().trimmed();
    if (text.startsWith("file://")) {
      text = QUrl(text).toLocalFile();
    }
    if (QFile::exists(text)) {
      return replaceCoverArtFromFile(trackIds, text);
    }
  }

  setLastTagEditorError(
      QStringLiteral("Clipboard does not contain an image or local image file."));
  return false;
}

bool QtBridge::applyCoverArtBytes(const QStringList &trackIds,
                                  const QByteArray &rawBytes,
                                  const QString & /*mimeType*/) {
  setLastTagEditorError(QString());
  if (trackIds.isEmpty() || rawBytes.isEmpty()) {
    setLastTagEditorError(QStringLiteral("Image data or track selection is empty."));
    return false;
  }

  auto *tagLib = dynamic_cast<adapters::TagLibMetadataAdapter *>(
      &m_library.getMetadataExtractor());
  if (!tagLib) {
    setLastTagEditorError(QStringLiteral("Metadata adapter unavailable."));
    return false;
  }

  const std::vector<uint8_t> origData(rawBytes.begin(), rawBytes.end());
  const std::string origMime = adapters::TagLibMetadataAdapter::detectMimeType(
      origData.data(), origData.size());

  // Lazy MP4-compatible transcode (JPEG/PNG) if source is WebP
  std::vector<uint8_t> mp4SafeData;
  std::string mp4SafeMime;
  auto ensureMp4Safe = [&]() -> bool {
    if (origMime == "image/jpeg" || origMime == "image/png" ||
        origMime == "image/gif" || origMime == "image/bmp") {
      mp4SafeData = origData;
      mp4SafeMime = origMime;
      return true;
    }
    QImage img;
    if (!img.loadFromData(rawBytes)) {
      return false;
    }
    QByteArray converted;
    QBuffer buf(&converted);
    buf.open(QIODevice::WriteOnly);
    if (img.hasAlphaChannel()) {
      img.save(&buf, "PNG");
      mp4SafeMime = "image/png";
    } else {
      img.save(&buf, "JPEG", 92);
      mp4SafeMime = "image/jpeg";
    }
    mp4SafeData.assign(converted.begin(), converted.end());
    return !mp4SafeData.empty();
  };

  // Deduplicate underlying container files (critical for CUE virtual tracks)
  std::set<std::string> processedContainers;
  std::unordered_map<std::string, std::string> containerToHash;
  std::unordered_map<std::string, std::string> containerToMime;
  QStringList invalidateKeys;
  QString firstError;
  bool anyOk = false;

  for (const auto &id : trackIds) {
    auto trk = m_library.getTrackById(id.toStdString());
    if (!trk || trk->filePath.empty()) {
      continue;
    }
    const std::string containerPath =
        adapters::TagLibMetadataAdapter::stripCueSuffix(trk->filePath);
    if (processedContainers.count(containerPath) > 0) {
      continue;
    }
    processedContainers.insert(containerPath);

    const QString ext =
        QFileInfo(QString::fromStdString(containerPath)).suffix().toLower();
    const bool isMp4 = (ext == "m4a" || ext == "mp4" || ext == "alac" ||
                        ext == "m4b" || ext == "m4r");
    const std::vector<uint8_t> *useData = &origData;
    const std::string *useMime = &origMime;
    if (isMp4 && origMime == "image/webp") {
      if (!ensureMp4Safe()) {
        if (firstError.isEmpty()) {
          firstError = QStringLiteral("Failed to convert WebP artwork for MP4/M4A.");
        }
        continue;
      }
      useData = &mp4SafeData;
      useMime = &mp4SafeMime;
    }

    std::string err;
    if (!tagLib->writeCoverArt(containerPath, *useData, *useMime, &err)) {
      if (firstError.isEmpty()) {
        firstError = err.empty()
                         ? QStringLiteral("Failed to embed artwork.")
                         : QString::fromStdString(err);
      }
      continue;
    }

    const std::string newHash =
        adapters::TagLibMetadataAdapter::computeHash(useData->data(),
                                                     useData->size());
    containerToHash[containerPath] = newHash;
    containerToMime[containerPath] = *useMime;
    if (m_albumArtProvider) {
      const QByteArray bytesToStore(
          reinterpret_cast<const char *>(useData->data()),
          static_cast<qsizetype>(useData->size()));
      m_albumArtProvider->storeArtwork(QString::fromStdString(newHash),
                                       bytesToStore,
                                       QString::fromStdString(*useMime));
    }
    anyOk = true;
  }

  // Update artHash for all target tracks AND sibling CUE virtual tracks sharing
  // any modified container file.
  std::vector<core::Track> updatedTracks;
  if (!containerToHash.empty()) {
    const auto allTracks = m_library.getDatabasePort().getAllTracks();
    for (auto t : allTracks) {
      const std::string basePath =
          adapters::TagLibMetadataAdapter::stripCueSuffix(t.filePath);
      auto it = containerToHash.find(basePath);
      if (it == containerToHash.end()) {
        continue;
      }
      if (!t.artHash.empty()) {
        invalidateKeys.append(QString::fromStdString(t.artHash));
      }
      invalidateKeys.append(QString::fromStdString(t.filePath));
      invalidateKeys.append(QString::fromStdString(basePath));
      invalidateKeys.append(
          QStringLiteral("alb_%1_%2").arg(
              QString::fromStdString(t.album),
              QString::fromStdString(t.albumArtist.empty() ? t.artist
                                                           : t.albumArtist)));
      t.artHash = it->second;
      updatedTracks.push_back(t);
    }
    if (!updatedTracks.empty()) {
      m_library.getDatabasePort().saveTracks(updatedTracks);
    }
  }

  if (m_albumArtProvider) {
    m_albumArtProvider->clearCache();
    invalidateKeys.removeDuplicates();
    m_albumArtProvider->invalidateKeys(invalidateKeys);
    // Re-store the new artwork hash(es) after invalidation in case old == new
    for (const auto &[container, newHash] : containerToHash) {
      const std::string mime = containerToMime[container];
      const auto &bytesVec =
          (mime == mp4SafeMime && !mp4SafeData.empty()) ? mp4SafeData : origData;
      m_albumArtProvider->storeArtwork(
          QString::fromStdString(newHash),
          QByteArray(reinterpret_cast<const char *>(bytesVec.data()),
                     static_cast<qsizetype>(bytesVec.size())),
          QString::fromStdString(mime));
    }
  }

  if (!updatedTracks.empty()) {
    refreshNowPlayingIfAffected(updatedTracks);
  }
  ++m_artRevision;
  emit artRevisionChanged();
  m_trackModel->loadAllTracks();
  m_albumModel->reload();
  emit ratingsChanged();
  emit playbackChanged();

  if (!firstError.isEmpty()) {
    setLastTagEditorError(firstError);
    return false;
  }
  return anyOk;
}

bool QtBridge::replaceCoverArtFromFile(const QStringList &trackIds,
                                       const QString &imageFilePath) {
  setLastTagEditorError(QString());
  QString cleanPath = imageFilePath;
  if (cleanPath.startsWith("file://")) {
    cleanPath = QUrl(cleanPath).toLocalFile();
  }
  QFile file(cleanPath);
  if (!file.open(QIODevice::ReadOnly)) {
    setLastTagEditorError(
        QStringLiteral("Failed to open image file: %1").arg(file.errorString()));
    return false;
  }
  const QByteArray bytes = file.readAll();
  file.close();
  if (bytes.isEmpty()) {
    setLastTagEditorError(QStringLiteral("Selected image file is empty."));
    return false;
  }

  const std::string mime = adapters::TagLibMetadataAdapter::detectMimeType(
      reinterpret_cast<const uint8_t *>(bytes.constData()),
      static_cast<size_t>(bytes.size()));
  return applyCoverArtBytes(trackIds, bytes, QString::fromStdString(mime));
}

bool QtBridge::removeCoverArtFromTracks(const QStringList &trackIds) {
  setLastTagEditorError(QString());
  auto *tagLib = dynamic_cast<adapters::TagLibMetadataAdapter *>(
      &m_library.getMetadataExtractor());
  if (!tagLib) {
    setLastTagEditorError(QStringLiteral("Metadata adapter unavailable."));
    return false;
  }

  std::set<std::string> processedContainers;
  std::set<std::string> clearedContainers;
  QString firstError;
  bool anyOk = false;

  for (const auto &id : trackIds) {
    auto trk = m_library.getTrackById(id.toStdString());
    if (!trk || trk->filePath.empty()) {
      continue;
    }
    const std::string containerPath =
        adapters::TagLibMetadataAdapter::stripCueSuffix(trk->filePath);
    if (processedContainers.count(containerPath) > 0) {
      continue;
    }
    processedContainers.insert(containerPath);

    std::string err;
    if (!tagLib->removeCoverArt(containerPath, &err)) {
      if (firstError.isEmpty()) {
        firstError = err.empty()
                         ? QStringLiteral("Failed to remove artwork.")
                         : QString::fromStdString(err);
      }
      continue;
    }
    clearedContainers.insert(containerPath);
    anyOk = true;
  }

  std::vector<core::Track> updatedTracks;
  QStringList invalidateKeys;
  if (!clearedContainers.empty()) {
    const auto allTracks = m_library.getDatabasePort().getAllTracks();
    for (auto t : allTracks) {
      const std::string basePath =
          adapters::TagLibMetadataAdapter::stripCueSuffix(t.filePath);
      if (clearedContainers.count(basePath) == 0) {
        continue;
      }
      if (!t.artHash.empty()) {
        invalidateKeys.append(QString::fromStdString(t.artHash));
      }
      invalidateKeys.append(QString::fromStdString(t.filePath));
      invalidateKeys.append(QString::fromStdString(basePath));
      invalidateKeys.append(
          QStringLiteral("alb_%1_%2").arg(
              QString::fromStdString(t.album),
              QString::fromStdString(t.albumArtist.empty() ? t.artist
                                                           : t.albumArtist)));
      t.artHash.clear();
      updatedTracks.push_back(t);
    }
    if (!updatedTracks.empty()) {
      m_library.getDatabasePort().saveTracks(updatedTracks);
    }
  }

  if (m_albumArtProvider) {
    m_albumArtProvider->clearCache();
    invalidateKeys.removeDuplicates();
    m_albumArtProvider->invalidateKeys(invalidateKeys);
  }
  if (!updatedTracks.empty()) {
    refreshNowPlayingIfAffected(updatedTracks);
  }
  ++m_artRevision;
  emit artRevisionChanged();
  m_trackModel->loadAllTracks();
  m_albumModel->reload();
  emit ratingsChanged();
  emit playbackChanged();

  if (!firstError.isEmpty()) {
    setLastTagEditorError(firstError);
    return false;
  }
  return anyOk;
}

void QtBridge::searchCoverArtArchive(const QString &artist,
                                     const QString &album,
                                     const QString &title) {
  if (!m_coverArtArchiveService) {
    emit coverArtSearchFailed(QStringLiteral("Cover art search service unavailable."));
    return;
  }
  m_coverArtArchiveService->searchReleases(artist, album, title);
}

void QtBridge::downloadCoverArtArchive(const QString &mbid) {
  if (!m_coverArtArchiveService) {
    emit coverArtArchiveDownloadFailed(
        mbid, QStringLiteral("Cover art search service unavailable."));
    return;
  }
  m_coverArtArchiveService->downloadFullArtwork(mbid);
}

void QtBridge::cancelCoverArtArchiveSearch() {
  if (m_coverArtArchiveService) {
    m_coverArtArchiveService->cancel();
  }
}

bool QtBridge::applyCoverArtArchiveToTracks(const QStringList &trackIds,
                                            const QString &mbid) {
  if (m_pendingArchiveMbid != mbid || m_pendingArchiveBytes.isEmpty()) {
    setLastTagEditorError(
        QStringLiteral("Selected cover art has not finished downloading yet."));
    return false;
  }
  return applyCoverArtBytes(trackIds, m_pendingArchiveBytes,
                            m_pendingArchiveMime);
}

void QtBridge::setTracksRating(const QStringList &trackIds, int rating) {
  int clamped = std::clamp(rating, 0, 5);
  auto *tagLib = dynamic_cast<adapters::TagLibMetadataAdapter *>(
      &m_library.getMetadataExtractor());

  for (const auto &id : trackIds) {
    m_library.updateTrackRating(id.toStdString(),
                                static_cast<uint8_t>(clamped));
    if (m_syncRatingsToTags && tagLib) {
      auto trk = m_library.getTrackById(id.toStdString());
      if (trk && !trk->filePath.empty()) {
        tagLib->writeRating(trk->filePath, clamped);
      }
    }
  }

  auto cur = m_player.getCurrentTrack();
  if (cur.has_value() && trackIds.contains(QString::fromStdString(cur->id))) {
    m_currentTrackRating = clamped;
    emit currentTrackRatingChanged();
  }

  m_trackModel->loadAllTracks();
  emit ratingsChanged();
}

int QtBridge::getTrackRating(const QString &trackId) const {
  auto trk = m_library.getTrackById(trackId.toStdString());
  return trk ? static_cast<int>(trk->rating) : 0;
}

void QtBridge::toggleTracksFavorite(const QStringList &trackIds) {
  for (const auto &id : trackIds) {
    auto trk = m_library.getTrackById(id.toStdString());
    if (trk) {
      bool newFav = !trk->isFavorite;
      m_library.updateTrackFavorite(id.toStdString(), newFav);
      auto cur = m_player.getCurrentTrack();
      if (cur.has_value() && cur->id == trk->id) {
        m_currentTrackFavorite = newFav;
        emit currentTrackRatingChanged();
      }
    }
  }

  m_trackModel->loadAllTracks();
  emit ratingsChanged();
}

bool QtBridge::isTrackFavorite(const QString &trackId) const {
  auto trk = m_library.getTrackById(trackId.toStdString());
  return trk ? trk->isFavorite : false;
}

int QtBridge::currentTrackRating() const { return m_currentTrackRating; }

bool QtBridge::currentTrackFavorite() const { return m_currentTrackFavorite; }

void QtBridge::setCurrentTrackRating(int rating) {
  auto cur = m_player.getCurrentTrack();
  if (cur.has_value()) {
    setTracksRating({QString::fromStdString(cur->id)}, rating);
  }
}

void QtBridge::toggleCurrentTrackFavorite() {
  auto cur = m_player.getCurrentTrack();
  if (cur.has_value()) {
    toggleTracksFavorite({QString::fromStdString(cur->id)});
  }
}

void QtBridge::setSyncRatingsToTags(bool sync) {
  if (m_syncRatingsToTags != sync) {
    m_syncRatingsToTags = sync;
    saveSettings();
    emit syncRatingsToTagsChanged();
  }
}

void QtBridge::addMonitoredFolder(const QString &folderPath) {
  QString local = folderPath;
  QUrl u = QUrl::fromUserInput(folderPath);
  if (u.isLocalFile())
    local = u.toLocalFile();
  else if (local.startsWith("file://"))
    local = local.mid(7);

  if (!local.isEmpty() && !m_monitoredFolders.contains(local)) {
    m_monitoredFolders.append(local);
    saveSettings();
    scanDirectory(local);
  }
}

void QtBridge::removeMonitoredFolder(int index) {
  if (index >= 0 && index < m_monitoredFolders.size()) {
    m_monitoredFolders.removeAt(index);
    saveSettings();
  }
}

void QtBridge::removeMonitoredFolderPath(const QString &folderPath) {
  QString local = folderPath;
  QUrl u = QUrl::fromUserInput(folderPath);
  if (u.isLocalFile())
    local = u.toLocalFile();
  else if (local.startsWith("file://"))
    local = local.mid(7);

  for (int i = 0; i < m_monitoredFolders.size(); ++i) {
    if (m_monitoredFolders[i] == local || m_monitoredFolders[i] == folderPath) {
      removeMonitoredFolder(i);
      return;
    }
  }
}

void QtBridge::rescanMonitoredFolder(const QString &folderPath) {
  QString local = folderPath;
  QUrl u = QUrl::fromUserInput(folderPath);
  if (u.isLocalFile())
    local = u.toLocalFile();
  else if (local.startsWith("file://"))
    local = local.mid(7);

  scanDirectory(local.isEmpty() ? folderPath : local);
}

void QtBridge::rescanAllMonitoredFolders() {
  for (const QString &folder : m_monitoredFolders) {
    scanDirectory(folder);
  }
}

void QtBridge::incrementalQuickScan() {
  if (m_isScanning.exchange(true))
    return;
  m_scanScanned = 0;
  m_scanTotal = 0;
  m_scanStatusText = "Quick scan in progress...";
  emit scanningChanged();

  std::vector<std::string> paths;
  for (const auto &folder : m_monitoredFolders) {
    paths.push_back(folder.toStdString());
  }

  std::thread([this, paths]() {
    size_t totalAdded = 0;
    for (const auto &path : paths) {
      totalAdded += m_library.incrementalQuickScan(
          path, [this](size_t scanned, size_t total) {
            QMetaObject::invokeMethod(
                this,
                [this, scanned, total]() {
                  m_scanScanned = static_cast<int>(scanned);
                  m_scanTotal = static_cast<int>(total);
                  m_scanStatusText = QString("Quick scanned %1 / %2 files...")
                                         .arg(scanned)
                                         .arg(total);
                  emit scanningChanged();
                },
                Qt::QueuedConnection);
          });
    }

    QMetaObject::invokeMethod(
        this,
        [this, totalAdded]() {
          m_albumModel->reload();
          m_trackModel->loadAllTracks();
          refreshLibraryStats();
          m_isScanning = false;
          m_scanStatusText = QString("Quick scan complete: %1 new tracks added")
                                 .arg(totalAdded);
          emit scanningChanged();
          emit scanFinished(static_cast<int>(totalAdded));
        },
        Qt::QueuedConnection);
  }).detach();
}

void QtBridge::setGaplessPlayback(bool enable) {
  if (m_gaplessPlayback != enable) {
    m_gaplessPlayback = enable;
    m_player.setGaplessEnabled(enable);
    saveSettings();
  }
}

void QtBridge::setCrossfadeEnabled(bool enable) {
  if (m_crossfadeEnabled != enable) {
    m_crossfadeEnabled = enable;
    m_player.setCrossfadeEnabled(enable);
    saveSettings();
  }
}

void QtBridge::setCrossfadeDurationSec(qreal sec) {
  if (!qFuzzyCompare(m_crossfadeDurationSec, sec)) {
    m_crossfadeDurationSec = sec;
    m_player.setCrossfadeDurationSec(static_cast<float>(sec));
    saveSettings();
  }
}

void QtBridge::setCrossfadeCurve(const QString &curve) {
  if (m_crossfadeCurve != curve) {
    m_crossfadeCurve = curve;
    int c = 0;
    if (curve.contains("Linear", Qt::CaseInsensitive))
      c = 1;
    else if (curve.contains("Logarithmic", Qt::CaseInsensitive))
      c = 2;
    m_player.setCrossfadeCurve(c);
    saveSettings();
  }
}

void QtBridge::setReplayGainMode(const QString &mode) {
  if (m_replayGainMode != mode) {
    m_replayGainMode = mode;
    int m = 3;
    if (mode == "Disabled")
      m = 0;
    else if (mode.contains("Track", Qt::CaseInsensitive))
      m = 1;
    else if (mode.contains("Album", Qt::CaseInsensitive))
      m = 2;
    m_player.setReplayGainMode(m);
    saveSettings();
  }
}

void QtBridge::setReplayGainPreampDb(int db) {
  if (m_replayGainPreampDb != db) {
    m_replayGainPreampDb = db;
    m_player.setReplayGainPreamp(
        static_cast<float>(m_replayGainPreampDb),
        static_cast<float>(m_replayGainPreampWithoutGainDb));
    saveSettings();
  }
}

void QtBridge::setReplayGainPreampWithoutGainDb(int db) {
  if (m_replayGainPreampWithoutGainDb != db) {
    m_replayGainPreampWithoutGainDb = db;
    m_player.setReplayGainPreamp(
        static_cast<float>(m_replayGainPreampDb),
        static_cast<float>(m_replayGainPreampWithoutGainDb));
    saveSettings();
  }
}

void QtBridge::setTruePeakLimiter(bool enable) {
  if (m_truePeakLimiter != enable) {
    m_truePeakLimiter = enable;
    m_player.setTruePeakLimiterEnabled(enable);
    saveSettings();
  }
}

void QtBridge::setShortSeekStepSec(int sec) {
  if (m_shortSeekStepSec != sec) {
    m_shortSeekStepSec = sec;
    saveSettings();
  }
}

void QtBridge::setLongSeekStepSec(int sec) {
  if (m_longSeekStepSec != sec) {
    m_longSeekStepSec = sec;
    saveSettings();
  }
}

void QtBridge::setStopAfterCurrentTrack(bool enable) {
  if (m_stopAfterCurrentTrack != enable) {
    m_stopAfterCurrentTrack = enable;
    saveSettings();
  }
}

void QtBridge::setDoubleClickAction(const QString &action) {
  if (m_doubleClickAction != action) {
    m_doubleClickAction = action;
    saveSettings();
  }
}

void QtBridge::setMiddleClickAction(const QString &action) {
  if (m_middleClickAction != action) {
    m_middleClickAction = action;
    saveSettings();
  }
}

void QtBridge::setQueueAutoFillMode(const QString &mode) {
  if (m_queueAutoFillMode != mode) {
    m_queueAutoFillMode = mode;
    saveSettings();
  }
}

void QtBridge::setHistoryRetentionLimit(int limit) {
  if (m_historyRetentionLimit != limit) {
    m_historyRetentionLimit = limit;
    m_player.setHistoryLimit(static_cast<size_t>(limit));
    saveSettings();
  }
}

void QtBridge::clearPlaybackHistory() {
  m_player.clearHistory();
  refreshHistory();
  emit queueChanged();
}

void QtBridge::setFilesystemWatcher(bool enable) {
  if (m_filesystemWatcher != enable) {
    m_filesystemWatcher = enable;
    saveSettings();
  }
}

void QtBridge::setAutoScanOnStartup(bool enable) {
  if (m_autoScanOnStartup != enable) {
    m_autoScanOnStartup = enable;
    saveSettings();
  }
}

QStringList QtBridge::availableFormatFilterGroups() const {
  QStringList list;
  const auto groups = adapters::SupportedAudioFormats::allFormatFilterGroups();
  list.reserve(static_cast<qsizetype>(groups.size()));
  for (const auto &g : groups) {
    list.append(QString::fromStdString(g));
  }
  return list;
}

QStringList QtBridge::audioFileNameFilters() const {
  QStringList patterns;
  const auto exts =
      adapters::SupportedAudioFormats::allSupportedExtensions(false);
  patterns.reserve(static_cast<qsizetype>(exts.size()));
  for (const auto &ext : exts) {
    patterns.append(QStringLiteral("*.") + QString::fromStdString(ext));
  }
  return {QStringLiteral("Audio files (") + patterns.join(QLatin1Char(' ')) +
              QStringLiteral(")"),
          QStringLiteral("All files (*)")};
}

void QtBridge::syncMetadataFilterGroups() {
  if (auto *adapter = dynamic_cast<adapters::TagLibMetadataAdapter *>(
          &m_library.getMetadataExtractor())) {
    std::vector<std::string> groups;
    if (m_formatFilters.isEmpty()) {
      groups.push_back("__none__");
    } else {
      groups.reserve(static_cast<size_t>(m_formatFilters.size()));
      for (const QString &f : m_formatFilters) {
        groups.push_back(f.toStdString());
      }
    }
    adapter->setAllowedFilterGroups(groups);
  }
}

void QtBridge::setFormatFilters(const QStringList &formats) {
  if (m_formatFilters != formats) {
    m_formatFilters = formats;
    syncMetadataFilterGroups();
    saveSettings();
    emit librarySettingsChanged();
  }
}

void QtBridge::setFormatFilterEnabled(const QString &format, bool enabled) {
  if (enabled && !m_formatFilters.contains(format, Qt::CaseInsensitive)) {
    m_formatFilters.append(format);
    syncMetadataFilterGroups();
    saveSettings();
    emit librarySettingsChanged();
  } else if (!enabled &&
             m_formatFilters.contains(format, Qt::CaseInsensitive)) {
    m_formatFilters.removeAll(format);
    syncMetadataFilterGroups();
    saveSettings();
    emit librarySettingsChanged();
  }
}

bool QtBridge::isFormatFilterEnabled(const QString &format) const {
  for (const QString &f : m_formatFilters) {
    if (f.compare(format, Qt::CaseInsensitive) == 0)
      return true;
  }
  return false;
}

void QtBridge::setExcludeFolders(const QString &patterns) {
  if (m_excludeFolders != patterns) {
    m_excludeFolders = patterns;
    saveSettings();
  }
}

void QtBridge::setArtworkPriority(const QString &priority) {
  if (m_artworkPriority != priority) {
    m_artworkPriority = priority;
    m_library.getMetadataExtractor().setArtworkPriority(
        m_artworkPriority != "External Folder Art First");
    saveSettings();
  }
}

void QtBridge::setGroupAlbumsByTitle(bool enabled) {
  if (m_groupAlbumsByTitle != enabled) {
    m_groupAlbumsByTitle = enabled;
    m_library.getDatabasePort().setGroupAlbumsByTitle(enabled);
    saveSettings();
    emit librarySettingsChanged();
    emit libraryStatsChanged();
    m_albumModel->reload();
  }
}

void QtBridge::optimizeDatabase() {
  m_library.optimizeDatabase();
  m_scanStatusText = "Database optimized (VACUUM & REINDEX complete)";
  emit scanningChanged();
}

void QtBridge::exportDatabaseBackup(const QString &targetFilePath) {
  QString src =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/picaudio_library.db";
  QString dest = targetFilePath;
  QUrl u = QUrl::fromUserInput(targetFilePath);
  if (u.isLocalFile())
    dest = u.toLocalFile();
  if (QFile::exists(dest))
    QFile::remove(dest);
  QFile::copy(src, dest);
}

void QtBridge::setLanguage(const QString &lang) {
  if (m_language != lang) {
    m_language = lang;
    saveSettings();
    applyLanguage(m_language);
    emit settingsChanged();
  }
}

QStringList QtBridge::availableLanguages() const {
  return {QStringLiteral("System Default"), QStringLiteral("English"),
          QStringLiteral("Deutsch"),        QStringLiteral("Español"),
          QStringLiteral("Français"),       QStringLiteral("日本語")};
}

void QtBridge::setQmlEngine(QQmlApplicationEngine *engine) {
  m_qmlEngine = engine;
  if (m_language != QStringLiteral("System Default")) {
    applyLanguage(m_language);
  }
}

void QtBridge::applyLanguage(const QString &lang) {
  if (!m_qmlEngine) {
    return;
  }
  if (!m_translator) {
    m_translator = new QTranslator(this);
    QCoreApplication::installTranslator(m_translator);
  }

  QString langCode;
  if (lang == QStringLiteral("English")) {
    langCode = QStringLiteral("en");
  } else if (lang == QStringLiteral("Deutsch")) {
    langCode = QStringLiteral("de");
  } else if (lang == QStringLiteral("Español")) {
    langCode = QStringLiteral("es");
  } else if (lang == QStringLiteral("Français")) {
    langCode = QStringLiteral("fr");
  } else if (lang == QStringLiteral("日本語")) {
    langCode = QStringLiteral("ja");
  } else {
    langCode = QLocale::system().name().left(2);
  }

  if (m_translator->load(QStringLiteral(":/i18n/picaudio_") + langCode)) {
    m_qmlEngine->retranslate();
  } else if (langCode != QStringLiteral("en")) {
    if (m_translator->load(QStringLiteral(":/i18n/picaudio_en"))) {
      m_qmlEngine->retranslate();
    }
  }
}

void QtBridge::setStartupAction(const QString &action) {
  if (m_startupAction != action) {
    m_startupAction = action;
    saveSettings();
  }
}

void QtBridge::setCloseAction(const QString &action) {
  if (m_closeAction != action) {
    m_closeAction = action;
    saveSettings();
  }
}

void QtBridge::setMinimizeAction(const QString &action) {
  if (m_minimizeAction != action) {
    m_minimizeAction = action;
    saveSettings();
  }
}

void QtBridge::setSingleInstance(bool enable) {
  if (m_singleInstance != enable) {
    m_singleInstance = enable;
    saveSettings();
  }
}

void QtBridge::setUpdateCheckInterval(const QString &interval) {
  if (m_updateCheckInterval != interval) {
    m_updateCheckInterval = interval;
    saveSettings();
  }
}

void QtBridge::setShowNotifications(bool enable) {
  if (m_showNotifications != enable) {
    m_showNotifications = enable;
    saveSettings();
  }
}

void QtBridge::setNotificationDurationSec(int sec) {
  if (m_notificationDurationSec != sec) {
    m_notificationDurationSec = sec;
    saveSettings();
  }
}

void QtBridge::setSuppressNotificationsWhenFocused(bool enable) {
  if (m_suppressNotificationsWhenFocused != enable) {
    m_suppressNotificationsWhenFocused = enable;
    saveSettings();
  }
}

void QtBridge::setFontFamily(const QString &font) {
  if (m_fontFamily != font) {
    m_fontFamily = font;
    saveSettings();
  }
}

void QtBridge::setBaseFontSize(int size) {
  if (m_baseFontSize != size) {
    m_baseFontSize = size;
    saveSettings();
  }
}

void QtBridge::setWaveformSeekbar(bool enable) {
  if (m_waveformSeekbar != enable) {
    m_waveformSeekbar = enable;
    saveSettings();
  }
}

void QtBridge::setTableRowHeight(int height) {
  if (m_tableRowHeight != height) {
    m_tableRowHeight = height;
    saveSettings();
  }
}

void QtBridge::setTableAlternatingRows(bool enable) {
  if (m_tableAlternatingRows != enable) {
    m_tableAlternatingRows = enable;
    saveSettings();
  }
}

void QtBridge::setArtThumbnailQuality(const QString &quality) {
  if (m_artThumbnailQuality != quality) {
    m_artThumbnailQuality = quality;
    saveSettings();
  }
}

void QtBridge::setArtCacheLimitMb(int limitMb) {
  if (m_artCacheLimitMb != limitMb) {
    m_artCacheLimitMb = limitMb;
    saveSettings();
  }
}

void QtBridge::setShowStatusBar(bool enable) {
  if (m_showStatusBar != enable) {
    m_showStatusBar = enable;
    saveSettings();
  }
}

void QtBridge::setAudioBackend(const QString &backend) {
  if (m_audioBackend != backend) {
    m_audioBackend = backend;
    m_player.setAudioBackend(backend.toStdString());
    refreshAudioDevices();
    emit audioSettingsChanged();
    saveSettings();
  }
}

void QtBridge::setCurrentAudioDevice(const QString &device) {
  if (m_currentAudioDevice != device) {
    m_currentAudioDevice = device;
    m_player.setAudioDevice(device.toStdString());
    emit audioSettingsChanged();
    saveSettings();
  }
}

void QtBridge::setBitPerfectExclusive(bool exclusive) {
  if (m_bitPerfectExclusive != exclusive) {
    m_bitPerfectExclusive = exclusive;
    m_player.setBitPerfectExclusive(exclusive);
    emit audioSettingsChanged();
    saveSettings();
  }
}

void QtBridge::setBufferLatencyMs(int ms) {
  if (m_bufferLatencyMs != ms) {
    m_bufferLatencyMs = ms;
    m_player.setBufferLatencyMs(static_cast<uint32_t>(ms));
    emit audioSettingsChanged();
    saveSettings();
  }
}

void QtBridge::setResamplerQuality(const QString &quality) {
  if (m_resamplerQuality != quality) {
    m_resamplerQuality = quality;
    saveSettings();
  }
}

void QtBridge::setDitherMode(const QString &mode) {
  if (m_ditherMode != mode) {
    m_ditherMode = mode;
    int d = 1;
    if (mode.contains("None", Qt::CaseInsensitive))
      d = 0;
    else if (mode.contains("High-Pass", Qt::CaseInsensitive))
      d = 2;
    m_player.setDitherMode(d);
    saveSettings();
  }
}

void QtBridge::setChannelProcessing(const QString &mode) {
  if (m_channelProcessing != mode) {
    m_channelProcessing = mode;
    if (mode == "Stereo Passthrough") {
      m_player.setOutputChannelCount(2);
      m_player.setChannelMatrixPreset(0);
    } else if (mode == "Downmix Surround to Stereo") {
      m_player.setOutputChannelCount(2);
      m_player.setChannelMatrixPreset(1);
    } else if (mode == "Mono Downmix") {
      m_player.setOutputChannelCount(1);
      m_player.setChannelMatrixPreset(2);
    } else if (mode == "Upmix Stereo to 5.1") {
      m_player.setOutputChannelCount(6);
      m_player.setChannelMatrixPreset(3);
    } else if (mode == "Cinema Surround Upmix (7.1)") {
      m_player.setOutputChannelCount(8);
      m_player.setChannelMatrixPreset(4);
    }
    emit channelProcessingChanged();
    emit channelMatrixChanged();
    emit audioSettingsChanged();
    saveSettings();
  }
}

int QtBridge::outputChannels() const {
  return static_cast<int>(m_player.getOutputChannelCount());
}

void QtBridge::setOutputChannels(int channels) {
  int clamped = std::clamp(channels, 1, 8);
  if (clamped != outputChannels()) {
    m_player.setOutputChannelCount(static_cast<uint8_t>(clamped));
    emit channelProcessingChanged();
    emit channelMatrixChanged();
    emit audioSettingsChanged();
    saveSettings();
  }
}

QVariantList QtBridge::channelMatrix() const {
  QVariantList rows;
  for (size_t o = 0; o < 8; ++o) {
    QVariantList cols;
    for (size_t i = 0; i < 8; ++i) {
      cols.append(
          static_cast<double>(m_player.getChannelMatrixCoefficient(o, i)));
    }
    rows.append(QVariant::fromValue(cols));
  }
  return rows;
}

QVariantList QtBridge::channelLevels() const {
  QVariantList list;
  auto levels = m_player.getChannelLevels();
  for (size_t i = 0; i < 8; ++i) {
    if (i < levels.size()) {
      list.append(static_cast<double>(levels[i]));
    } else {
      list.append(0.0);
    }
  }
  return list;
}

void QtBridge::setChannelMatrixCell(int outChannel, int inChannel,
                                    double gain) {
  if (outChannel >= 0 && outChannel < 8 && inChannel >= 0 && inChannel < 8) {
    m_player.setChannelMatrixCoefficient(static_cast<size_t>(outChannel),
                                         static_cast<size_t>(inChannel),
                                         static_cast<float>(gain));
    m_channelProcessing = "Custom Channel Matrix";
    emit channelMatrixChanged();
    emit channelProcessingChanged();
    emit audioSettingsChanged();
    saveSettings();
  }
}

double QtBridge::getChannelMatrixCell(int outChannel, int inChannel) const {
  if (outChannel >= 0 && outChannel < 8 && inChannel >= 0 && inChannel < 8) {
    return static_cast<double>(m_player.getChannelMatrixCoefficient(
        static_cast<size_t>(outChannel), static_cast<size_t>(inChannel)));
  }
  return 0.0;
}

void QtBridge::setChannelMatrixPreset(int preset) {
  m_player.setChannelMatrixPreset(preset);
  if (preset == 0) {
    m_channelProcessing = "Stereo Passthrough";
  } else if (preset == 1) {
    m_channelProcessing = "Downmix Surround to Stereo";
  } else if (preset == 2) {
    m_channelProcessing = "Mono Downmix";
  } else if (preset == 3) {
    m_channelProcessing = "Upmix Stereo to 5.1";
  } else if (preset == 4) {
    m_channelProcessing = "Cinema Surround Upmix (7.1)";
  } else {
    m_channelProcessing = "Custom Channel Matrix";
  }
  emit channelMatrixChanged();
  emit channelProcessingChanged();
  emit audioSettingsChanged();
  saveSettings();
}

int QtBridge::getChannelMatrixPreset() const {
  return m_player.getChannelMatrixPreset();
}

void QtBridge::normalizeChannelMatrix() {
  m_player.normalizeChannelMatrix();
  emit channelMatrixChanged();
  saveSettings();
}

void QtBridge::resetChannelMatrixToIdentity() {
  m_player.setChannelMatrixPreset(0);
  m_channelProcessing = "Stereo Passthrough";
  emit channelMatrixChanged();
  emit channelProcessingChanged();
  emit audioSettingsChanged();
  saveSettings();
}

QString QtBridge::serializeChannelMatrix() const {
  return QString::fromStdString(m_player.getSerializedChannelMatrix());
}

bool QtBridge::loadSerializedChannelMatrix(const QString &json) {
  bool ok = m_player.setSerializedChannelMatrix(json.toStdString());
  if (ok) {
    m_channelProcessing = "Custom Channel Matrix";
    emit channelMatrixChanged();
    emit channelProcessingChanged();
    emit audioSettingsChanged();
    saveSettings();
  }
  return ok;
}

QString QtBridge::channelName(int index) const {
  static const QString names[8] = {"FL", "FR", "FC", "LFE",
                                   "RL", "RR", "SL", "SR"};
  if (index >= 0 && index < 8)
    return names[index];
  return "";
}

QString QtBridge::channelFullName(int index) const {
  static const QString fullNames[8] = {
      "Front Left", "Front Right", "Front Center", "Subwoofer (LFE)",
      "Rear Left",  "Rear Right",  "Side Left",    "Side Right"};
  if (index >= 0 && index < 8)
    return fullNames[index];
  return "";
}

void QtBridge::openChannelMatrix() { emit openChannelMatrixRequested(); }

void QtBridge::clearArtCache() {
  if (m_albumArtProvider) {
    m_albumArtProvider->clearCache();
  }
  QString coversDir =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/covers";
  QDir dir(coversDir);
  if (dir.exists()) {
    dir.removeRecursively();
    dir.mkpath(".");
  }
  ++m_artRevision;
  emit artRevisionChanged();
  emit playbackChanged();
}

void QtBridge::checkForUpdates() {
  // Trigger or schedule update check logic
}

void QtBridge::refreshAudioDevices() {
  QStringList devices;
  devices.append("System Default Output");

  auto hwDevices =
      m_player.getAvailableAudioDevices(m_audioBackend.toStdString());
  for (const auto &dev : hwDevices) {
    QString label = QString::fromStdString(dev.name);
    if (!label.isEmpty() && !devices.contains(label)) {
      devices.append(label);
    }
  }

  const auto outputs = QMediaDevices::audioOutputs();
  for (const auto &dev : outputs) {
    QString desc = dev.description();
    if (!desc.isEmpty() && !devices.contains(desc)) {
      devices.append(desc);
    }
  }
  m_availableAudioDevices = devices;
  emit audioDevicesChanged();
}

void QtBridge::initDefaultHotkeys() {
  m_hotkeys = {
      {"play_pause", "Playback", "Play / Pause playback", "Space", "Space"},
      {"stop", "Playback", "Stop playback", "Ctrl+.", "Ctrl+."},
      {"stop_after_current", "Playback", "Stop after current track",
       "Shift+Space", "Shift+Space"},
      {"next_track", "Playback", "Next track", "Ctrl+Right", "Ctrl+Right"},
      {"prev_track", "Playback", "Previous track (Reversible History)",
       "Ctrl+Left", "Ctrl+Left"},
      {"seek_forward_short", "Playback", "Seek forward (Short)", "Right",
       "Right"},
      {"seek_backward_short", "Playback", "Seek backward (Short)", "Left",
       "Left"},
      {"seek_forward_long", "Playback", "Seek forward (Long)", "Shift+Right",
       "Shift+Right"},
      {"seek_backward_long", "Playback", "Seek backward (Long)", "Shift+Left",
       "Shift+Left"},
      {"seek_beginning", "Playback", "Seek to Beginning of Track", "Home",
       "Home"},
      {"seek_end", "Playback", "Seek to End of Track", "End", "End"},
      {"volume_up", "Playback", "Volume up (+5%)", "Ctrl+Up", "Ctrl+Up"},
      {"volume_down", "Playback", "Volume down (-5%)", "Ctrl+Down",
       "Ctrl+Down"},
      {"toggle_mute", "Playback", "Mute / Unmute audio", "Ctrl+M", "Ctrl+M"},
      {"cycle_repeat", "Playback", "Cycle Repeat mode", "Ctrl+R", "Ctrl+R"},
      {"cycle_shuffle", "Playback", "Cycle Shuffle mode", "Ctrl+S", "Ctrl+S"},
      {"set_loop_a", "Playback", "Set A-B Loop Point A", "[", "["},
      {"set_loop_b", "Playback", "Set A-B Loop Point B", "]", "]"},
      {"clear_loop", "Playback", "Clear A-B Loop", "\\", "\\"},

      {"open_file", "File & Library", "Open Audio File...", "Ctrl+O", "Ctrl+O"},
      {"open_folder", "File & Library", "Open Folder / Directory...",
       "Ctrl+Shift+O", "Ctrl+Shift+O"},
      {"open_url", "File & Library", "Open URL / Network Stream...", "Ctrl+U",
       "Ctrl+U"},
      {"export_view", "File & Library", "Export Active View / Playlist...",
       "Ctrl+E", "Ctrl+E"},
      {"rescan_all", "File & Library", "Rescan All Monitored Folders", "F5",
       "F5"},
      {"quick_scan", "File & Library", "Incremental Quick Scan", "Ctrl+F5",
       "Ctrl+F5"},
      {"create_playlist", "File & Library", "Create New Playlist", "Ctrl+N",
       "Ctrl+N"},
      {"create_smart_playlist", "File & Library", "Create Smart Playlist",
       "Ctrl+Shift+N", "Ctrl+Shift+N"},
      {"minimize_tray", "File & Library", "Minimize to System Tray", "Ctrl+W",
       "Ctrl+W"},
      {"exit_app", "File & Library", "Exit Application", "Ctrl+Q", "Ctrl+Q"},

      {"undo", "Edit & Selection", "Undo Recent Operation", "Ctrl+Z", "Ctrl+Z"},
      {"redo", "Edit & Selection", "Redo Operation", "Ctrl+Y", "Ctrl+Y"},
      {"select_all", "Edit & Selection", "Select All Items in View", "Ctrl+A",
       "Ctrl+A"},
      {"invert_selection", "Edit & Selection", "Invert Selection",
       "Ctrl+Shift+A", "Ctrl+Shift+A"},
      {"clear_selection", "Edit & Selection", "Clear Selection", "Escape",
       "Escape"},
      {"edit_tags", "Edit & Selection", "Edit Track Tags...", "Ctrl+T",
       "Ctrl+T"},
      {"delete_selected", "Edit & Selection", "Delete / Remove Selected",
       "Delete", "Delete"},

      {"toggle_explorer", "View & Navigation", "Toggle Left Library Explorer",
       "Ctrl+1", "Ctrl+1"},
      {"toggle_filter_browser", "View & Navigation",
       "Toggle 3-Column Filter Browser", "Ctrl+2", "Ctrl+2"},
      {"toggle_inspector", "View & Navigation",
       "Toggle Right Audio Specs Inspector", "Ctrl+3", "Ctrl+3"},
      {"toggle_queue", "View & Navigation", "Toggle Up Next Play Queue Panel",
       "Ctrl+4", "Ctrl+4"},
      {"toggle_equalizer", "View & Navigation",
       "Toggle Parametric Equalizer Overlay", "Ctrl+5", "Ctrl+5"},
      {"equalizer_dsp", "View & Navigation", "Open DSP & Parametric Equalizer",
       "Ctrl+Shift+E", "Ctrl+Shift+E"},
      {"focus_search", "View & Navigation", "Focus Instant Search input",
       "Ctrl+F", "Ctrl+F"},
      {"clear_filter_escape", "View & Navigation",
       "Clear filter / Restore View", "Shift+Escape", "Shift+Escape"},
      {"view_track_table", "View & Navigation", "Track Table View", "Alt+1",
       "Alt+1"},
      {"view_album_grid", "View & Navigation", "Album Grid View", "Alt+2",
       "Alt+2"},
      {"view_album_expanded", "View & Navigation", "Album Expanded View",
       "Alt+3", "Alt+3"},
      {"view_history", "View & Navigation", "Listening History View", "Alt+4",
       "Alt+4"},
      {"toggle_mini_player", "View & Navigation", "Toggle Mini-Player Mode",
       "Ctrl+Shift+M", "Ctrl+Shift+M"},
      {"toggle_fullscreen", "View & Navigation", "Toggle Fullscreen Window",
       "F11", "F11"},
      {"zoom_in", "View & Navigation", "Zoom In Global UI Scale", "Ctrl++",
       "Ctrl++"},
      {"zoom_out", "View & Navigation", "Zoom Out Global UI Scale", "Ctrl+-",
       "Ctrl+-"},
      {"zoom_reset", "View & Navigation", "Reset Zoom Scale (100%)", "Ctrl+0",
       "Ctrl+0"},

      {"open_preferences", "Tools & Help", "Open Preferences Dialog", "Ctrl+,",
       "Ctrl+,"},
      {"help_docs", "Tools & Help", "Documentation & User Manual", "F1", "F1"},
      {"help_shortcuts", "Tools & Help", "Keyboard Shortcuts Cheat Sheet",
       "Ctrl+/", "Ctrl+/"},
      {"clear_queue", "Library & Editing", "Clear Playback Queue",
       "Ctrl+Shift+Del", "Ctrl+Shift+Del"},
      {"shuffle_queue", "Library & Editing", "Shuffle Playback Queue",
       "Ctrl+Shift+S", "Ctrl+Shift+S"}};
}

QVariantList QtBridge::hotkeysModel() const {
  QVariantList list;
  list.reserve(static_cast<qsizetype>(m_hotkeys.size()));
  for (const auto &entry : m_hotkeys) {
    QVariantMap map;
    map["id"] = entry.id;
    map["category"] = entry.category;
    map["actionName"] = entry.actionName;
    map["defaultSequence"] = entry.defaultSequence;
    map["currentSequence"] = entry.currentSequence;
    list.append(map);
  }
  return list;
}

void QtBridge::setGlobalMediaKeysEnabled(bool enable) {
  if (m_globalMediaKeysEnabled != enable) {
    m_globalMediaKeysEnabled = enable;
    saveSettings();
    emit hotkeysChanged();
  }
}

void QtBridge::setHotkey(const QString &actionId, const QString &keySequence) {
  for (auto &entry : m_hotkeys) {
    if (entry.id == actionId) {
      if (entry.currentSequence != keySequence) {
        entry.currentSequence = keySequence;
        saveSettings();
        emit hotkeysChanged();
      }
      return;
    }
  }
}

void QtBridge::restoreDefaultHotkeys() {
  for (auto &entry : m_hotkeys) {
    entry.currentSequence = entry.defaultSequence;
  }
  saveSettings();
  emit hotkeysChanged();
}

QString QtBridge::checkHotkeyConflict(const QString &actionId,
                                      const QString &keySequence) const {
  QString clean = keySequence.trimmed();
  if (clean.isEmpty()) {
    return "";
  }
  QKeySequence candidate(clean);
  if (candidate.isEmpty()) {
    return "";
  }

  for (const auto &entry : m_hotkeys) {
    if (entry.id != actionId && !entry.currentSequence.isEmpty()) {
      QKeySequence existing(entry.currentSequence);
      if (candidate == existing ||
          entry.currentSequence.compare(clean, Qt::CaseInsensitive) == 0) {
        return entry.actionName;
      }
    }
  }
  return "";
}

QString QtBridge::getHotkeySequence(const QString &actionId) const {
  for (const auto &entry : m_hotkeys) {
    if (entry.id == actionId) {
      return entry.currentSequence;
    }
  }
  return QString();
}

bool QtBridge::exportHotkeys(const QString &filePath) const {
  QString localPath = filePath;
  if (localPath.startsWith(QStringLiteral("file://"))) {
    localPath = QUrl(filePath).toLocalFile();
  }
  QJsonObject rootObj;
  rootObj[QStringLiteral("version")] = 1;
  rootObj[QStringLiteral("application")] = QStringLiteral("PicAudio");
  QJsonObject keymapObj;
  for (const auto &entry : m_hotkeys) {
    keymapObj[entry.id] = entry.currentSequence;
  }
  rootObj[QStringLiteral("keymaps")] = keymapObj;

  QJsonDocument doc(rootObj);
  QFile file(localPath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    return false;
  }
  file.write(doc.toJson(QJsonDocument::Indented));
  file.close();
  return true;
}

bool QtBridge::importHotkeys(const QString &filePath) {
  QString localPath = filePath;
  if (localPath.startsWith(QStringLiteral("file://"))) {
    localPath = QUrl(filePath).toLocalFile();
  }
  QFile file(localPath);
  if (!file.open(QIODevice::ReadOnly)) {
    return false;
  }
  QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
  file.close();
  if (!doc.isObject()) {
    return false;
  }
  QJsonObject rootObj = doc.object();
  QJsonObject keymapObj = rootObj[QStringLiteral("keymaps")].toObject();
  if (keymapObj.isEmpty()) {
    return false;
  }
  bool changed = false;
  for (auto &entry : m_hotkeys) {
    if (keymapObj.contains(entry.id)) {
      QString newSeq = keymapObj.value(entry.id).toString();
      if (entry.currentSequence != newSeq) {
        entry.currentSequence = newSeq;
        changed = true;
      }
    }
  }
  if (changed) {
    saveSettings();
    emit hotkeysChanged();
  }
  return true;
}

void QtBridge::showToast(const QString &message, const QString &type) {
  emit toastRequested(message, type);
}

void QtBridge::setScrobbleThresholdPercent(int percent) {
  if (m_scrobbleThresholdPercent != percent) {
    m_scrobbleThresholdPercent = percent;
    saveSettings();
    emit metadataSettingsChanged();
  }
}

void QtBridge::setScrobbleThresholdTimeSec(int sec) {
  if (m_scrobbleThresholdTimeSec != sec) {
    m_scrobbleThresholdTimeSec = sec;
    saveSettings();
    emit metadataSettingsChanged();
  }
}

void QtBridge::setLyricsProviderOrder(const QString &order) {
  if (m_lyricsProviderOrder != order) {
    m_lyricsProviderOrder = order;
    saveSettings();
    emit metadataSettingsChanged();
  }
}

void QtBridge::setAutoFetchLyrics(bool enable) {
  if (m_autoFetchLyrics != enable) {
    m_autoFetchLyrics = enable;
    saveSettings();
    emit metadataSettingsChanged();
  }
}

void QtBridge::setFetchArtistImagesOnline(bool enabled) {
  if (m_fetchArtistImagesOnline != enabled) {
    m_fetchArtistImagesOnline = enabled;
    if (m_artistImageManager) {
      m_artistImageManager->setOnlineFetchingEnabled(enabled);
    }
    saveSettings();
    emit fetchArtistImagesOnlineChanged();
    emit metadataSettingsChanged();
  }
}

adapters::ArtistImageManager *QtBridge::artistImageManager() const {
  return m_artistImageManager.get();
}

void QtBridge::clearArtistImageCache() {
  if (m_artistImageManager) {
    m_artistImageManager->clearCache();
  }
  showToast("Artist image cache cleared.", "info");
}

QStringList QtBridge::registeredArtistImageServices() const {
  if (m_artistImageManager) {
    return m_artistImageManager->registeredServiceNames();
  }
  return {};
}

void QtBridge::requestArtistImage(const QString &artistName) {
  if (m_artistImageManager) {
    m_artistImageManager->requestArtistImage(artistName);
  }
}

void QtBridge::setLoggingVerbosity(const QString &level) {
  if (m_loggingVerbosity != level) {
    m_loggingVerbosity = level;
    saveSettings();
    emit diagnosticsSettingsChanged();
  }
}

void QtBridge::openLogDirectory() {
  QString logDir =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/logs";
  QDir().mkpath(logDir);
  QDesktopServices::openUrl(QUrl::fromLocalFile(logDir));
}

void QtBridge::exportDiagnosticsReport(const QString &targetFilePath) {
  QString dest = targetFilePath;
  QUrl u = QUrl::fromUserInput(targetFilePath);
  if (u.isLocalFile()) {
    dest = u.toLocalFile();
  }

  QFile file(dest);
  if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
    QTextStream out(&file);
    out << "PicAudio Player - Diagnostics Report\n";
    out << "==========================================\n\n";
    out << "OS: " << QSysInfo::prettyProductName() << " ("
        << QSysInfo::currentCpuArchitecture() << ")\n";
    out << "Kernel: " << QSysInfo::kernelType() << " "
        << QSysInfo::kernelVersion() << "\n";
    out << "Qt Version: " << QT_VERSION_STR << "\n\n";

    out << "[Audio Pipeline]\n";
    out << "Backend: " << m_audioBackend << "\n";
    out << "Device: " << m_currentAudioDevice << "\n";
    out << "Bit-Perfect Exclusive: "
        << (m_bitPerfectExclusive ? "Enabled" : "Disabled") << "\n";
    out << "Buffer Latency: " << m_bufferLatencyMs << " ms\n";
    out << "Resampler Quality: " << m_resamplerQuality << "\n";
    out << "Dither Mode: " << m_ditherMode << "\n";
    out << "Channel Processing: " << m_channelProcessing << "\n\n";

    out << "[Library & Storage]\n";
    out << "Indexed Tracks: " << totalTracks() << "\n";
    out << "Indexed Albums: " << totalAlbums() << "\n";
    out << "Total Library Duration: " << totalDurationStr() << "\n";
    out << "Monitored Folders Count: " << m_monitoredFolders.size() << "\n";
    for (const auto &folder : m_monitoredFolders) {
      out << "  - " << folder << "\n";
    }
    out << "Filesystem Watcher: "
        << (m_filesystemWatcher ? "Active" : "Disabled") << "\n";
    out << "Auto-scan on Startup: "
        << (m_autoScanOnStartup ? "Enabled" : "Disabled") << "\n\n";

    out << "[Metadata & Lyrics]\n";
    out << "Scrobble Threshold: " << m_scrobbleThresholdPercent << "% / "
        << m_scrobbleThresholdTimeSec << "s\n";
    out << "Lyrics Provider Order: " << m_lyricsProviderOrder << "\n";
    out << "Auto-fetch Lyrics: " << (m_autoFetchLyrics ? "Enabled" : "Disabled")
        << "\n\n";

    out << "[Diagnostics & Logging]\n";
    out << "Logging Verbosity: " << m_loggingVerbosity << "\n\n";

    out << "[Hotkeys & Accelerators]\n";
    out << "Global Media Keys: "
        << (m_globalMediaKeysEnabled ? "Enabled" : "Disabled") << "\n";
    for (const auto &hk : m_hotkeys) {
      out << "  - [" << hk.category << "] " << hk.actionName << ": "
          << hk.currentSequence << " (Default: " << hk.defaultSequence << ")\n";
    }
    file.close();
  }
}

void QtBridge::openAudioDiagnostics() { emit audioDiagnosticsRequested(); }

QString QtBridge::checkDatabaseIntegrity() {
  bool ok = m_library.optimizeDatabase();
  if (ok) {
    return QString(
        "Integrity check passed: Database schema, tables, and indices are "
        "valid and healthy.");
  }
  return QString(
      "Integrity check warning: SQLite database reported warnings during "
      "verification.");
}

void QtBridge::resetAllSettingsToDefaults() {
  QSettings s("PicAudio", "PicAudio");
  s.clear();

  // Playback & DSP defaults
  m_gaplessPlayback = true;
  m_crossfadeEnabled = false;
  m_crossfadeDurationSec = 2.0;
  m_crossfadeCurve = "Equal Power (Constant Volume)";
  m_replayGainMode = "Smart Gain (Auto Track/Album)";
  m_replayGainPreampDb = 0;
  m_replayGainPreampWithoutGainDb = -6;
  m_truePeakLimiter = true;
  m_shortSeekStepSec = 5;
  m_longSeekStepSec = 30;
  m_stopAfterCurrentTrack = false;

  // Queue defaults
  m_doubleClickAction = "Play Now";
  m_middleClickAction = "Queue Last";
  m_queueAutoFillMode = "Loop Context";
  m_historyRetentionLimit = 200;
  m_player.setHistoryLimit(200);

  // Library defaults
  m_monitoredFolders.clear();
  m_filesystemWatcher = true;
  m_autoScanOnStartup = false;
  m_formatFilters = availableFormatFilterGroups();
  syncMetadataFilterGroups();
  m_excludeFolders =
      ".*, node_modules, temp, @eaDir, System Volume Information";
  m_artworkPriority = "Embedded Tags First";
  m_groupAlbumsByTitle = true;
  m_library.getDatabasePort().setGroupAlbumsByTitle(true);

  // General defaults
  m_language = "System Default";
  m_startupAction = "Restore Session";
  m_closeAction = "Exit Application";
  m_minimizeAction = "Minimize to Taskbar";
  m_singleInstance = true;
  m_updateCheckInterval = "Weekly";
  m_showNotifications = true;
  m_notificationDurationSec = 4;
  m_suppressNotificationsWhenFocused = true;

  // Appearance defaults
  m_fontFamily = "Inter, sans-serif";
  m_baseFontSize = 11;
  m_waveformSeekbar = true;
  m_tableRowHeight = 32;
  m_tableAlternatingRows = false;
  m_artThumbnailQuality = "Smooth (High Quality)";
  m_artCacheLimitMb = 1024;
  m_showStatusBar = true;

  if (m_themeLoader) {
    m_themeLoader->setThemeId("dark-studio");
    m_themeLoader->setUiScale(1.15);
    m_themeLoader->setDensityPreset("Comfortable");
  }

  // Audio Output defaults
  m_audioBackend = "Linux PipeWire Lock-Free Client";
  m_currentAudioDevice = "System Default Output";
  m_bitPerfectExclusive = true;
  m_bufferLatencyMs = 50;
  m_resamplerQuality = "SoX Resampler High Quality";
  m_ditherMode = "Flat TPDF (Triangular)";
  m_channelProcessing = "Stereo Passthrough";

  // Hotkeys defaults
  m_globalMediaKeysEnabled = true;
  for (auto &hk : m_hotkeys) {
    hk.currentSequence = hk.defaultSequence;
  }

  // Metadata & Play Threshold defaults
  m_scrobbleThresholdPercent = 50;
  m_scrobbleThresholdTimeSec = 240;
  m_lyricsProviderOrder = "Local .lrc sidecar first";
  m_autoFetchLyrics = true;

  // Diagnostics defaults
  m_loggingVerbosity = "Info";

  saveSettings();

  emit settingsChanged();
  emit playbackSettingsChanged();
  emit queueSettingsChanged();
  emit librarySettingsChanged();
  emit audioSettingsChanged();
  emit hotkeysChanged();
  emit metadataSettingsChanged();
  emit diagnosticsSettingsChanged();
}

void QtBridge::initTableColumns() {
  m_columns = {
      {"trackNumber", "Track #", "#", true, 36, 36, true},
      {"title", "Title", "TITLE", true, 200, 200, true},
      {"artist", "Artist", "ARTIST", true, 130, 130, true},
      {"album", "Album", "ALBUM", true, 130, 130, true},
      {"albumArtist", "Album Artist", "ALBUM ARTIST", false, 120, 120, false},
      {"genre", "Genre", "GENRE", true, 90, 90, true},
      {"year", "Year", "YEAR", true, 46, 46, true},
      {"codec", "Format / Codec", "FORMAT", true, 72, 72, true},
      {"bitrate", "Bitrate", "BITRATE", true, 64, 64, true},
      {"sampleRate", "Sample Rate", "SAMPLE RATE", false, 80, 80, false},
      {"bitDepth", "Bit Depth", "BIT DEPTH", false, 60, 60, false},
      {"playCount", "Play Count", "PLAYS", false, 52, 52, false},
      {"rating", "Rating", "RATING", false, 72, 72, false},
      {"dateAdded", "Date Added", "DATE ADDED", false, 90, 90, false},
      {"filePath", "File Path", "FILE PATH", false, 180, 180, false},
      {"fileSize", "File Size", "SIZE", false, 64, 64, false},
      {"duration", "Duration", "TIME", true, 50, 50, true}};
}

QVariantMap QtBridge::tableColumns() const {
  QVariantMap map;
  for (const auto &col : m_columns) {
    QVariantMap item;
    item["key"] = col.key;
    item["title"] = col.title;
    item["header"] = col.header;
    item["visible"] = col.visible;
    item["width"] = col.width;
    map[col.key] = item;
  }
  return map;
}

QStringList QtBridge::tableColumnKeys() const {
  QStringList keys;
  keys.reserve(static_cast<qsizetype>(m_columns.size()));
  for (const auto &col : m_columns) {
    keys.append(col.key);
  }
  return keys;
}

bool QtBridge::isColumnVisible(const QString &colKey) const {
  for (const auto &col : m_columns) {
    if (col.key == colKey)
      return col.visible;
  }
  return false;
}

int QtBridge::getColumnWidth(const QString &colKey) const {
  for (const auto &col : m_columns) {
    if (col.key == colKey)
      return col.width;
  }
  return 100;
}

void QtBridge::setColumnVisible(const QString &colKey, bool visible) {
  bool changed = false;
  for (auto &col : m_columns) {
    if (col.key == colKey && col.visible != visible) {
      col.visible = visible;
      changed = true;
      break;
    }
  }
  if (changed) {
    saveColumnSettings();
    emit tableColumnsChanged();
  }
}

void QtBridge::toggleColumnVisible(const QString &colKey) {
  for (auto &col : m_columns) {
    if (col.key == colKey) {
      col.visible = !col.visible;
      saveColumnSettings();
      emit tableColumnsChanged();
      break;
    }
  }
}

void QtBridge::setColumnWidth(const QString &colKey, int width) {
  for (auto &col : m_columns) {
    if (col.key == colKey) {
      col.width = std::max(20, width);
      saveColumnSettings();
      emit tableColumnsChanged();
      break;
    }
  }
}

void QtBridge::autoSizeColumn(const QString &colKey) {
  auto tracks = m_trackModel ? m_trackModel->tracks() : m_library.getTracks();
  for (auto &col : m_columns) {
    if (col.key == colKey) {
      int optimalWidth = col.defaultWidth;
      size_t maxLen = col.header.length();
      for (const auto &t : tracks) {
        if (colKey == "title")
          maxLen = std::max(maxLen, t.title.length());
        else if (colKey == "artist")
          maxLen = std::max(maxLen, t.artist.length());
        else if (colKey == "album")
          maxLen = std::max(maxLen, t.album.length());
        else if (colKey == "albumArtist")
          maxLen = std::max(maxLen, t.albumArtist.length());
        else if (colKey == "genre")
          maxLen = std::max(maxLen, t.genre.length());
        else if (colKey == "filePath")
          maxLen = std::max(maxLen, t.filePath.length());
      }
      if (colKey == "title")
        optimalWidth = std::clamp(static_cast<int>(maxLen * 7 + 24), 120, 360);
      else if (colKey == "artist" || colKey == "album" ||
               colKey == "albumArtist")
        optimalWidth = std::clamp(static_cast<int>(maxLen * 7 + 24), 80, 260);
      else if (colKey == "genre")
        optimalWidth = std::clamp(static_cast<int>(maxLen * 7 + 20), 70, 160);
      else if (colKey == "filePath")
        optimalWidth = std::clamp(static_cast<int>(maxLen * 6 + 20), 140, 400);

      col.width = optimalWidth;
      break;
    }
  }
  saveColumnSettings();
  emit tableColumnsChanged();
}

void QtBridge::autoSizeAllColumns() {
  auto tracks = m_trackModel ? m_trackModel->tracks() : m_library.getTracks();
  for (auto &col : m_columns) {
    if (!col.visible)
      continue;
    int optimalWidth = col.defaultWidth;
    size_t maxLen = col.header.length();
    for (const auto &t : tracks) {
      if (col.key == "title")
        maxLen = std::max(maxLen, t.title.length());
      else if (col.key == "artist")
        maxLen = std::max(maxLen, t.artist.length());
      else if (col.key == "album")
        maxLen = std::max(maxLen, t.album.length());
      else if (col.key == "albumArtist")
        maxLen = std::max(maxLen, t.albumArtist.length());
      else if (col.key == "genre")
        maxLen = std::max(maxLen, t.genre.length());
      else if (col.key == "filePath")
        maxLen = std::max(maxLen, t.filePath.length());
    }
    if (col.key == "title")
      optimalWidth = std::clamp(static_cast<int>(maxLen * 7 + 24), 120, 360);
    else if (col.key == "artist" || col.key == "album" ||
             col.key == "albumArtist")
      optimalWidth = std::clamp(static_cast<int>(maxLen * 7 + 24), 80, 260);
    else if (col.key == "genre")
      optimalWidth = std::clamp(static_cast<int>(maxLen * 7 + 20), 70, 160);
    else if (col.key == "filePath")
      optimalWidth = std::clamp(static_cast<int>(maxLen * 6 + 20), 140, 400);

    col.width = optimalWidth;
  }
  saveColumnSettings();
  emit tableColumnsChanged();
}

void QtBridge::resetTableColumns() {
  initTableColumns();
  if (m_trackModel) {
    m_trackModel->clearSort();
  }
  saveColumnSettings();
  emit tableColumnsChanged();
}

void QtBridge::moveColumn(int fromIndex, int toIndex) {
  if (fromIndex >= 0 && fromIndex < static_cast<int>(m_columns.size()) &&
      toIndex >= 0 && toIndex < static_cast<int>(m_columns.size()) &&
      fromIndex != toIndex) {
    auto col = m_columns[static_cast<size_t>(fromIndex)];
    m_columns.erase(m_columns.begin() + fromIndex);
    m_columns.insert(m_columns.begin() + toIndex, col);
    saveColumnSettings();
    emit tableColumnsChanged();
  }
}

void QtBridge::setColumnOrder(const QStringList &orderKeys) {
  if (orderKeys.isEmpty())
    return;
  std::vector<ColumnMeta> reordered;
  reordered.reserve(m_columns.size());
  for (const auto &key : orderKeys) {
    for (const auto &col : m_columns) {
      if (col.key == key) {
        reordered.push_back(col);
        break;
      }
    }
  }
  for (const auto &col : m_columns) {
    bool found = false;
    for (const auto &r : reordered) {
      if (r.key == col.key) {
        found = true;
        break;
      }
    }
    if (!found) {
      reordered.push_back(col);
    }
  }
  m_columns = std::move(reordered);
  saveColumnSettings();
  emit tableColumnsChanged();
}

QStringList QtBridge::tableColumnOrder() const { return tableColumnKeys(); }

void QtBridge::loadColumnSettings() {
  QSettings s("PicAudio", "PicAudio");
  s.beginGroup("table_columns");

  QStringList savedOrder = s.value("order").toStringList();
  if (!savedOrder.isEmpty()) {
    std::vector<ColumnMeta> reordered;
    reordered.reserve(m_columns.size());
    for (const auto &k : savedOrder) {
      for (const auto &col : m_columns) {
        if (col.key == k) {
          reordered.push_back(col);
          break;
        }
      }
    }
    for (const auto &col : m_columns) {
      bool found = false;
      for (const auto &r : reordered) {
        if (r.key == col.key) {
          found = true;
          break;
        }
      }
      if (!found) {
        reordered.push_back(col);
      }
    }
    m_columns = std::move(reordered);
  }

  for (auto &col : m_columns) {
    if (s.contains(col.key + "/visible")) {
      col.visible = s.value(col.key + "/visible").toBool();
    }
    if (s.contains(col.key + "/width")) {
      col.width = s.value(col.key + "/width").toInt();
    }
  }

  QString sortCol = s.value("sort/column", "").toString();
  bool sortAsc = s.value("sort/ascending", true).toBool();
  if (!sortCol.isEmpty() && m_trackModel) {
    m_trackModel->sortBy(sortCol, sortAsc);
  }

  s.endGroup();
}

void QtBridge::saveColumnSettings() {
  QSettings s("PicAudio", "PicAudio");
  s.beginGroup("table_columns");
  s.setValue("order", tableColumnOrder());
  for (const auto &col : m_columns) {
    s.setValue(col.key + "/visible", col.visible);
    s.setValue(col.key + "/width", col.width);
  }
  if (m_trackModel) {
    s.setValue("sort/column", m_trackModel->sortColumn());
    s.setValue("sort/ascending", m_trackModel->sortAscending());
  }
  s.endGroup();
  s.sync();
}

void QtBridge::saveWindowGeometry(int x, int y, int width, int height,
                                  bool isMaximized) {
  QSettings s("PicAudio", "PicAudio");
  s.beginGroup("window_geometry");
  s.setValue("x", x);
  s.setValue("y", y);
  s.setValue("width", width);
  s.setValue("height", height);
  s.setValue("maximized", isMaximized);
  s.endGroup();
  s.sync();
}

QVariantMap QtBridge::loadWindowGeometry(int defaultWidth, int defaultHeight) {
  QSettings s("PicAudio", "PicAudio");
  s.beginGroup("window_geometry");
  bool hasSaved = s.contains("width") && s.contains("height");
  int x = s.value("x", 0).toInt();
  int y = s.value("y", 0).toInt();
  int w = s.value("width", defaultWidth).toInt();
  int h = s.value("height", defaultHeight).toInt();
  bool isMaximized = s.value("maximized", false).toBool();
  s.endGroup();

  if (w < 400)
    w = defaultWidth;
  if (h < 300)
    h = defaultHeight;

  QRect savedRect(x, y, w, h);
  const auto screens = QGuiApplication::screens();
  bool intersectsActiveScreen = screens.isEmpty();
  for (const auto *screen : screens) {
    if (!screen)
      continue;
    QRect avail = screen->availableGeometry();
    QRect inter = avail.intersected(savedRect);
    if (inter.width() >= 100 && inter.height() >= 100) {
      intersectsActiveScreen = true;
      break;
    }
  }

  if (!hasSaved || !intersectsActiveScreen) {
    QScreen *primary = QGuiApplication::primaryScreen();
    QRect avail =
        primary ? primary->availableGeometry() : QRect(0, 0, 1920, 1080);
    w = std::min(w, avail.width());
    h = std::min(h, avail.height());
    x = avail.x() + (avail.width() - w) / 2;
    y = avail.y() + (avail.height() - h) / 2;
  }

  QVariantMap res;
  res["x"] = x;
  res["y"] = y;
  res["width"] = w;
  res["height"] = h;
  res["maximized"] = isMaximized;
  res["valid"] = hasSaved;
  return res;
}

void QtBridge::setLeftPanelWidth(int width) {
  int clamped = std::clamp(width, 140, 450);
  if (m_leftPanelWidth != clamped) {
    m_leftPanelWidth = clamped;
    saveViewLayoutSettings();
    emit viewLayoutChanged();
  }
}

void QtBridge::setShowLeftPanel(bool show) {
  if (m_showLeftPanel != show) {
    m_showLeftPanel = show;
    saveViewLayoutSettings();
    emit viewLayoutChanged();
  }
}

void QtBridge::setRightPanelWidth(int width) {
  int clamped = std::clamp(width, 180, 500);
  if (m_rightPanelWidth != clamped) {
    m_rightPanelWidth = clamped;
    saveViewLayoutSettings();
    emit viewLayoutChanged();
  }
}

void QtBridge::setShowRightPanel(bool show) {
  if (m_showRightPanel != show) {
    m_showRightPanel = show;
    saveViewLayoutSettings();
    emit viewLayoutChanged();
  }
}

void QtBridge::setColumnBrowserHeight(int height) {
  int clamped = std::clamp(height, 70, 350);
  if (m_columnBrowserHeight != clamped) {
    m_columnBrowserHeight = clamped;
    saveViewLayoutSettings();
    emit viewLayoutChanged();
  }
}

void QtBridge::setShowColumnBrowser(bool show) {
  if (m_showColumnBrowser != show) {
    m_showColumnBrowser = show;
    saveViewLayoutSettings();
    emit viewLayoutChanged();
  }
}

void QtBridge::setActiveWorkspaceViewMode(int mode) {
  if (m_activeWorkspaceViewMode != mode) {
    m_activeWorkspaceViewMode = mode;
    saveViewLayoutSettings();
    emit viewLayoutChanged();
  }
}

void QtBridge::setActiveNavSection(int nav) {
  if (m_activeNavSection != nav) {
    m_activeNavSection = nav;
    saveViewLayoutSettings();
    emit viewLayoutChanged();
  }
}

void QtBridge::setActivePlaylistName(const QString &name) {
  if (m_activePlaylistName != name) {
    m_activePlaylistName = name;
    saveViewLayoutSettings();
    emit viewLayoutChanged();
  }
}

void QtBridge::loadViewLayoutSettings() {
  QSettings s("PicAudio", "PicAudio");
  s.beginGroup("view_layout");
  m_leftPanelWidth = s.value("leftPanelWidth", 210).toInt();
  m_showLeftPanel = s.value("showLeftPanel", true).toBool();
  m_rightPanelWidth = s.value("rightPanelWidth", 270).toInt();
  m_showRightPanel = s.value("showRightPanel", true).toBool();
  m_columnBrowserHeight = s.value("columnBrowserHeight", 121).toInt();
  m_showColumnBrowser = s.value("showColumnBrowser", false).toBool();
  m_activeWorkspaceViewMode = s.value("activeWorkspaceViewMode", 1).toInt();
  m_activeNavSection = s.value("activeNavSection", 0).toInt();
  m_activePlaylistName = s.value("activePlaylistName", "").toString();
  s.endGroup();
}

void QtBridge::saveViewLayoutSettings() {
  QSettings s("PicAudio", "PicAudio");
  s.beginGroup("view_layout");
  s.setValue("leftPanelWidth", m_leftPanelWidth);
  s.setValue("showLeftPanel", m_showLeftPanel);
  s.setValue("rightPanelWidth", m_rightPanelWidth);
  s.setValue("showRightPanel", m_showRightPanel);
  s.setValue("columnBrowserHeight", m_columnBrowserHeight);
  s.setValue("showColumnBrowser", m_showColumnBrowser);
  s.setValue("activeWorkspaceViewMode", m_activeWorkspaceViewMode);
  s.setValue("activeNavSection", m_activeNavSection);
  s.setValue("activePlaylistName", m_activePlaylistName);
  s.endGroup();
  s.sync();
}

void QtBridge::savePlaybackSession() {
  QSettings s("PicAudio", "PicAudio");
  s.beginGroup("session");

  auto currentTrackOpt = m_player.getCurrentTrack();
  if (currentTrackOpt.has_value()) {
    s.setValue("has_session", true);
    s.setValue("track_id", QString::fromStdString(currentTrackOpt->id));
    s.setValue("track_path", QString::fromStdString(currentTrackOpt->filePath));
    s.setValue("track_title", QString::fromStdString(currentTrackOpt->title));
    s.setValue("track_artist", QString::fromStdString(currentTrackOpt->artist));
    s.setValue("track_album", QString::fromStdString(currentTrackOpt->album));
    s.setValue("position_ms", static_cast<qint64>(m_player.getPositionMs()));
  } else {
    s.setValue("has_session", false);
  }

  float volToSave =
      m_isMuted ? (m_prevVolume > 0.0f ? m_prevVolume : 0.8f) : m_volume;
  s.setValue("volume", volToSave);
  s.setValue("muted", m_isMuted);
  s.setValue("shuffle_mode", static_cast<int>(m_player.getShuffleMode()));
  s.setValue("repeat_mode", static_cast<int>(m_player.getRepeatMode()));

  // Up Next Queue serialization
  const auto &upNext = m_player.getQueueService().getUpNext();
  QJsonArray upNextArr;
  for (const auto &t : upNext) {
    QJsonObject obj;
    obj["id"] = QString::fromStdString(t.id);
    obj["filePath"] = QString::fromStdString(t.filePath);
    obj["title"] = QString::fromStdString(t.title);
    obj["artist"] = QString::fromStdString(t.artist);
    obj["album"] = QString::fromStdString(t.album);
    obj["durationMs"] = static_cast<qint64>(t.durationMs);
    upNextArr.append(obj);
  }
  s.setValue("up_next", QString::fromUtf8(QJsonDocument(upNextArr).toJson(
                            QJsonDocument::Compact)));

  // Main Stream serialization
  const auto &mainStream = m_player.getQueueService().getMainStream();
  QJsonArray mainStreamArr;
  for (const auto &t : mainStream) {
    QJsonObject obj;
    obj["id"] = QString::fromStdString(t.id);
    obj["filePath"] = QString::fromStdString(t.filePath);
    obj["title"] = QString::fromStdString(t.title);
    obj["artist"] = QString::fromStdString(t.artist);
    obj["album"] = QString::fromStdString(t.album);
    obj["durationMs"] = static_cast<qint64>(t.durationMs);
    mainStreamArr.append(obj);
  }
  s.setValue("main_stream",
             QString::fromUtf8(
                 QJsonDocument(mainStreamArr).toJson(QJsonDocument::Compact)));
  s.setValue("main_stream_index",
             static_cast<int>(m_player.getQueueService().getMainStreamIndex()));

  // History stack serialization
  const auto &history = m_player.getQueueService().getHistory();
  QJsonArray historyArr;
  for (const auto &t : history) {
    QJsonObject obj;
    obj["id"] = QString::fromStdString(t.id);
    obj["filePath"] = QString::fromStdString(t.filePath);
    obj["title"] = QString::fromStdString(t.title);
    obj["artist"] = QString::fromStdString(t.artist);
    obj["album"] = QString::fromStdString(t.album);
    obj["durationMs"] = static_cast<qint64>(t.durationMs);
    historyArr.append(obj);
  }
  s.setValue("history",
             QString::fromUtf8(
                 QJsonDocument(historyArr).toJson(QJsonDocument::Compact)));

  s.endGroup();
  s.sync();
}

void QtBridge::restorePlaybackSession() {
  if (m_startupAction == "Open Empty") {
    return;
  }

  QSettings s("PicAudio", "PicAudio");
  s.beginGroup("session");

  if (!s.value("has_session", false).toBool()) {
    s.endGroup();
    return;
  }

  float vol = s.value("volume", 0.8f).toFloat();
  bool muted = s.value("muted", false).toBool();
  int sMode = s.value("shuffle_mode", 0).toInt();
  int rMode = s.value("repeat_mode", 0).toInt();

  if (muted) {
    m_prevVolume = vol;
    setVolume(0.0f);
    m_isMuted = true;
  } else {
    setVolume(vol);
    m_isMuted = false;
  }
  setShuffleMode(sMode);
  setRepeatMode(rMode);

  QString trackId = s.value("track_id").toString();
  QString trackPath = s.value("track_path").toString();
  qint64 posMs = s.value("position_ms", 0).toLongLong();

  std::optional<core::Track> currentTrack;
  if (!trackId.isEmpty()) {
    currentTrack = m_library.getTrackById(trackId.toStdString());
  }
  if (!currentTrack.has_value() && !trackPath.isEmpty()) {
    currentTrack =
        m_library.getDatabasePort().getTrackByPath(trackPath.toStdString());
  }
  if (!currentTrack.has_value() && !trackPath.isEmpty()) {
    core::Track t;
    t.id = trackId.toStdString();
    t.filePath = trackPath.toStdString();
    t.title = s.value("track_title").toString().toStdString();
    t.artist = s.value("track_artist").toString().toStdString();
    t.album = s.value("track_album").toString().toStdString();
    currentTrack = t;
  }

  // Parse up_next
  std::vector<core::Track> upNext;
  QString upNextJson = s.value("up_next").toString();
  if (!upNextJson.isEmpty()) {
    auto doc = QJsonDocument::fromJson(upNextJson.toUtf8());
    for (const auto &val : doc.array()) {
      auto obj = val.toObject();
      std::string id = obj["id"].toString().toStdString();
      auto opt = m_library.getTrackById(id);
      if (opt.has_value()) {
        upNext.push_back(*opt);
      } else {
        core::Track t;
        t.id = id;
        t.filePath = obj["filePath"].toString().toStdString();
        t.title = obj["title"].toString().toStdString();
        t.artist = obj["artist"].toString().toStdString();
        t.album = obj["album"].toString().toStdString();
        t.durationMs = static_cast<uint64_t>(obj["durationMs"].toInteger());
        upNext.push_back(t);
      }
    }
  }

  // Parse main_stream
  std::vector<core::Track> mainStream;
  QString mainStreamJson = s.value("main_stream").toString();
  if (!mainStreamJson.isEmpty()) {
    auto doc = QJsonDocument::fromJson(mainStreamJson.toUtf8());
    for (const auto &val : doc.array()) {
      auto obj = val.toObject();
      std::string id = obj["id"].toString().toStdString();
      auto opt = m_library.getTrackById(id);
      if (opt.has_value()) {
        mainStream.push_back(*opt);
      } else {
        core::Track t;
        t.id = id;
        t.filePath = obj["filePath"].toString().toStdString();
        t.title = obj["title"].toString().toStdString();
        t.artist = obj["artist"].toString().toStdString();
        t.album = obj["album"].toString().toStdString();
        t.durationMs = static_cast<uint64_t>(obj["durationMs"].toInteger());
        mainStream.push_back(t);
      }
    }
  }
  size_t mainStreamIndex =
      static_cast<size_t>(s.value("main_stream_index", 0).toInt());

  // Parse history
  std::vector<core::Track> history;
  QString historyJson = s.value("history").toString();
  if (!historyJson.isEmpty()) {
    auto doc = QJsonDocument::fromJson(historyJson.toUtf8());
    for (const auto &val : doc.array()) {
      auto obj = val.toObject();
      std::string id = obj["id"].toString().toStdString();
      auto opt = m_library.getTrackById(id);
      if (opt.has_value()) {
        history.push_back(*opt);
      } else {
        core::Track t;
        t.id = id;
        t.filePath = obj["filePath"].toString().toStdString();
        t.title = obj["title"].toString().toStdString();
        t.artist = obj["artist"].toString().toStdString();
        t.album = obj["album"].toString().toStdString();
        t.durationMs = static_cast<uint64_t>(obj["durationMs"].toInteger());
        history.push_back(t);
      }
    }
  }

  s.endGroup();

  bool autoResume = (m_startupAction == "Play Immediately");
  m_player.restoreSession(currentTrack, static_cast<uint64_t>(posMs), upNext,
                          mainStream, mainStreamIndex, history, autoResume);

  if (currentTrack.has_value()) {
    updatePlaybackState(*currentTrack);
    m_positionMs = posMs;
    m_positionStr = formatTime(m_positionMs);
    emit positionChanged();
  }
  syncQueueModel();
  emit queueChanged();
}

void QtBridge::loadLyricsForTrack(const QString &filePath) {
  if (filePath.isEmpty()) {
    m_hasLyrics = false;
    m_isLyricsSynchronized = false;
    m_currentLyrics = "";
    m_lyricsList.clear();
    m_currentLyricsLines.clear();
    m_activeLyricIndex = -1;
    emit lyricsChanged();
    emit activeLyricIndexChanged();
    return;
  }

  QString cleanPath = filePath;
  int cueIdx = cleanPath.indexOf("#cue:");
  if (cueIdx >= 0) {
    cleanPath = cleanPath.left(cueIdx);
  }

  QFileInfo fileInfo(cleanPath);
  QString basePath = fileInfo.path() + "/" + fileInfo.completeBaseName();

  // Try sidecar .lrc or .txt first
  QString lrcPath = basePath + ".lrc";
  if (QFile::exists(lrcPath)) {
    QFile file(lrcPath);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
      QString content = QString::fromUtf8(file.readAll());
      parseLrcContent(content);
      return;
    }
  }

  QString txtPath = basePath + ".txt";
  if (QFile::exists(txtPath)) {
    QFile file(txtPath);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
      QString content = QString::fromUtf8(file.readAll());
      parseLrcContent(content);
      return;
    }
  }

  // Try embedded metadata tags
  std::string embeddedLyrics =
      m_library.getMetadataExtractor().extractLyrics(filePath.toStdString());
  if (!embeddedLyrics.empty()) {
    parseLrcContent(QString::fromUtf8(embeddedLyrics.c_str()));
    return;
  }

  // Clear lyrics while checking async plugin providers
  m_hasLyrics = false;
  m_isLyricsSynchronized = false;
  m_currentLyrics = "";
  m_lyricsList.clear();
  m_currentLyricsLines.clear();
  m_activeLyricIndex = -1;
  emit lyricsChanged();
  emit activeLyricIndexChanged();

  const uint64_t reqGen = ++m_lyricsRequestGen;
  if (m_pluginManager) {
    const std::string artist = m_currentArtist.toStdString();
    const std::string title = m_currentTrackTitle.toStdString();
    const std::string album = m_currentAlbum.toStdString();
    const std::string file = filePath.toStdString();
    const uint64_t durMs = static_cast<uint64_t>(std::max<qint64>(0, m_durationMs));
    adapters::PluginManager *pm = m_pluginManager;
    std::thread([this, pm, reqGen, artist, title, album, file, durMs]() {
      PicAudioTrackInfo info{};
      info.struct_size = sizeof(PicAudioTrackInfo);
      info.title = title.c_str();
      info.artist = artist.c_str();
      info.album = album.c_str();
      info.file_path = file.c_str();
      info.duration_ms = durMs;
      std::string pluginLyrics = pm->routeFetchLyrics(info);
      if (pluginLyrics.empty()) {
        return;
      }
      QMetaObject::invokeMethod(
          this,
          [this, reqGen, pluginLyrics = std::move(pluginLyrics)]() {
            if (reqGen != m_lyricsRequestGen) {
              return; // Stale result from a previous track
            }
            parseLrcContent(QString::fromUtf8(pluginLyrics.c_str()));
          },
          Qt::QueuedConnection);
    }).detach();
  }
}

void QtBridge::parseLrcContent(const QString &content) {
  m_lyricsList.clear();
  m_currentLyricsLines.clear();
  m_currentLyrics = content;

  if (content.trimmed().isEmpty()) {
    m_hasLyrics = false;
    m_isLyricsSynchronized = false;
    m_activeLyricIndex = -1;
    emit lyricsChanged();
    emit activeLyricIndexChanged();
    return;
  }

  static const QRegularExpression timeRegex(
      R"(\[(\d{1,2}):(\d{2})(?:\.(\d{1,3}))?\])");

  QStringList rawLines = content.split('\n');
  bool hasAnyTimestamp = false;

  for (const QString &rawLine : rawLines) {
    QString trimmed = rawLine.trimmed();
    if (trimmed.isEmpty())
      continue;

    // Skip LRC metadata tags like [ar:Artist], [ti:Title], [al:Album]
    if (trimmed.startsWith("[ar:") || trimmed.startsWith("[ti:") ||
        trimmed.startsWith("[al:") || trimmed.startsWith("[by:") ||
        trimmed.startsWith("[length:") || trimmed.startsWith("[re:") ||
        trimmed.startsWith("[ve:") || trimmed.startsWith("[offset:")) {
      continue;
    }

    auto matchIterator = timeRegex.globalMatch(trimmed);
    if (matchIterator.hasNext()) {
      hasAnyTimestamp = true;
      int lastTimestampEnd = 0;
      QList<qint64> timestamps;
      while (matchIterator.hasNext()) {
        auto match = matchIterator.next();
        qint64 min = match.captured(1).toLongLong();
        qint64 sec = match.captured(2).toLongLong();
        qint64 ms = 0;
        if (!match.captured(3).isEmpty()) {
          QString msStr = match.captured(3);
          if (msStr.length() == 1) {
            ms = msStr.toLongLong() * 100;
          } else if (msStr.length() == 2) {
            ms = msStr.toLongLong() * 10;
          } else {
            ms = msStr.toLongLong();
          }
        }
        timestamps.append((min * 60 + sec) * 1000 + ms);
        lastTimestampEnd = match.capturedEnd();
      }
      QString text = trimmed.mid(lastTimestampEnd).trimmed();
      for (qint64 t : timestamps) {
        LyricLine line;
        line.timeMs = t;
        line.timeStr = formatTime(t);
        line.text = text;
        m_lyricsList.append(line);
      }
    } else {
      LyricLine line;
      line.timeMs = -1;
      line.timeStr = "";
      line.text = trimmed;
      m_lyricsList.append(line);
    }
  }

  if (hasAnyTimestamp) {
    std::sort(m_lyricsList.begin(), m_lyricsList.end(),
              [](const LyricLine &a, const LyricLine &b) {
                return a.timeMs < b.timeMs;
              });
    m_isLyricsSynchronized = true;
  } else {
    m_isLyricsSynchronized = false;
  }

  m_hasLyrics = !m_lyricsList.isEmpty();

  for (const auto &line : m_lyricsList) {
    QVariantMap map;
    map["timeMs"] = line.timeMs;
    map["timeStr"] = line.timeStr;
    map["text"] = line.text;
    m_currentLyricsLines.append(map);
  }

  updateActiveLyricIndex();
  emit lyricsChanged();
}

void QtBridge::updateActiveLyricIndex() {
  if (!m_isLyricsSynchronized || m_lyricsList.isEmpty()) {
    if (m_activeLyricIndex != -1) {
      m_activeLyricIndex = -1;
      emit activeLyricIndexChanged();
    }
    return;
  }

  int newIndex = -1;
  for (int i = 0; i < m_lyricsList.size(); ++i) {
    if (m_lyricsList[i].timeMs <= m_positionMs) {
      newIndex = i;
    } else {
      break;
    }
  }

  if (newIndex != m_activeLyricIndex) {
    m_activeLyricIndex = newIndex;
    emit activeLyricIndexChanged();
  }
}

void QtBridge::seekToLyric(int lineIndex) {
  if (lineIndex >= 0 && lineIndex < m_lyricsList.size()) {
    if (m_lyricsList[lineIndex].timeMs >= 0) {
      seek(m_lyricsList[lineIndex].timeMs);
    }
  }
}

void QtBridge::reloadLyrics() {
  if (!m_currentFilePath.isEmpty()) {
    loadLyricsForTrack(m_currentFilePath);
  }
}

void QtBridge::setPluginManager(adapters::PluginManager *manager) {
  m_pluginManager = manager;
  if (m_pluginManager) {
    connect(m_pluginManager, &adapters::PluginManager::pluginsChanged, this,
            [this]() {
              syncPluginPanelsToLayout();
              emit pluginsChanged();
            },
            Qt::QueuedConnection);
    connect(m_pluginManager, &adapters::PluginManager::pluginPanelUpdated, this,
            &QtBridge::pluginPanelUpdated, Qt::QueuedConnection);
    syncPluginPanelsToLayout();
  }
}

void QtBridge::syncPluginPanelsToLayout() {
  if (!m_layoutModel) {
    return;
  }
  QVariantList list;
  if (m_pluginManager) {
    const auto panels = m_pluginManager->getAllPluginPanels();
    for (const auto &p : panels) {
      QVariantMap m;
      m[QStringLiteral("elementId")] = p.elementId;
      m[QStringLiteral("pluginId")] = p.pluginId;
      m[QStringLiteral("panelId")] = p.panelId;
      m[QStringLiteral("title")] = p.title;
      m[QStringLiteral("description")] = p.description;
      m[QStringLiteral("defaultZoneId")] = p.defaultZoneId;
      m[QStringLiteral("preferredRefreshMs")] =
          static_cast<int>(p.preferredRefreshMs);
      list.append(m);
    }
  }
  m_layoutModel->syncPluginElements(list);
}

QVariantList QtBridge::renderPluginPanel(const QString &pluginId,
                                         const QString &panelId) const {
  QVariantList out;
  if (!m_pluginManager) {
    return out;
  }
  const auto nodes = m_pluginManager->renderPluginPanel(pluginId, panelId);
  out.reserve(nodes.size());
  for (const auto &n : nodes) {
    QVariantMap m;
    m[QStringLiteral("type")] = static_cast<int>(n.type);
    m[QStringLiteral("parentIndex")] = static_cast<int>(n.parentIndex);
    m[QStringLiteral("flags")] = static_cast<uint>(n.flags);
    m[QStringLiteral("id")] = n.id;
    m[QStringLiteral("label")] = n.label;
    m[QStringLiteral("value")] = n.value;
    m[QStringLiteral("tooltip")] = n.tooltip;
    m[QStringLiteral("intValue")] = static_cast<int>(n.intValue);
    m[QStringLiteral("floatValue")] = static_cast<double>(n.floatValue);
    out.append(m);
  }
  return out;
}

int QtBridge::getPluginPanelRefreshMs(const QString &pluginId,
                                      const QString &panelId) const {
  if (!m_pluginManager) {
    return 0;
  }
  return static_cast<int>(
      m_pluginManager->getPluginPanelRefreshMs(pluginId, panelId));
}

void QtBridge::dispatchPluginPanelEvent(const QString &pluginId,
                                        const QString &panelId, int eventType,
                                        const QString &controlId, int intValue,
                                        const QString &strValue) {
  if (!m_pluginManager) {
    return;
  }
  m_pluginManager->dispatchPluginPanelEvent(
      pluginId, panelId, static_cast<PicAudioPanelEventType>(eventType),
      controlId, intValue, strValue);
}

QVariantList QtBridge::getDiscoveredPlugins() const {
  QVariantList list;
  if (!m_pluginManager) {
    return list;
  }

  const auto plugins = m_pluginManager->getDiscoveredPlugins();
  for (const auto &p : plugins) {
    QVariantMap map;
    map[QStringLiteral("id")] = p.id;
    map[QStringLiteral("name")] = p.name;
    map[QStringLiteral("version")] = p.version;
    map[QStringLiteral("author")] = p.author;
    map[QStringLiteral("description")] = p.description;
    map[QStringLiteral("homepage")] = p.homepage;
    map[QStringLiteral("targetApiVersion")] = p.targetApiVersion;
    map[QStringLiteral("capabilities")] = p.capabilities;
    map[QStringLiteral("directory")] = p.directory;
    map[QStringLiteral("dataDir")] = p.dataDirectory;
    map[QStringLiteral("configDir")] = p.configDirectory;
    map[QStringLiteral("libraryPath")] = p.libraryPath;
    map[QStringLiteral("hasSettings")] = p.hasSettings;
    map[QStringLiteral("hasWindow")] = p.hasWindow;
    map[QStringLiteral("windowVisible")] = p.windowVisible;
    map[QStringLiteral("enabled")] = p.enabled;
    map[QStringLiteral("loaded")] = p.loaded;
    map[QStringLiteral("isPendingRemoval")] = p.isPendingRemoval;
    map[QStringLiteral("loadError")] = p.loadError;
    map[QStringLiteral("isCompatible")] =
        p.loadError.isEmpty() ||
        !p.loadError.contains(QStringLiteral("Incompatible"));

    QVariantList actionsList;
    for (const auto &act : p.customActions) {
      QVariantMap actMap;
      actMap[QStringLiteral("id")] = act.id;
      actMap[QStringLiteral("label")] = act.label;
      actMap[QStringLiteral("tooltip")] = act.tooltip;
      actMap[QStringLiteral("iconName")] = act.iconName;
      actMap[QStringLiteral("isPrimary")] = act.isPrimary;
      actionsList.append(actMap);
    }
    map[QStringLiteral("customActions")] = actionsList;

    list.append(map);
  }
  return list;
}

bool QtBridge::setPluginEnabled(const QString &pluginId, bool enabled) {
  if (!m_pluginManager) {
    return false;
  }
  const bool changed = m_pluginManager->setPluginEnabled(pluginId, enabled);
  if (changed) {
    emit pluginsChanged();
    showToast(enabled ? tr("Plugin enabled: %1").arg(pluginId)
                      : tr("Plugin disabled: %1").arg(pluginId),
              QStringLiteral("info"));
  }
  return changed;
}

void QtBridge::openPluginsDirectory() {
  if (m_pluginManager) {
    QDesktopServices::openUrl(
        QUrl::fromLocalFile(m_pluginManager->getPrimaryPluginDirectory()));
  }
}

void QtBridge::scanPlugins() {
  if (m_pluginManager) {
    m_pluginManager->scanAndLoadPlugins();
    emit pluginsChanged();
    showToast(tr("Rescanned plugins directory"), QStringLiteral("success"));
  }
}

bool QtBridge::installPlugin(const QString &filePath) {
  if (!m_pluginManager) {
    showToast(tr("Plugin manager is not initialized."),
              QStringLiteral("error"));
    return false;
  }

  QString cleanPath = filePath.trimmed();
  const QUrl url(cleanPath);
  if (url.isValid() &&
      (url.isLocalFile() || cleanPath.startsWith(QLatin1String("file:")))) {
    cleanPath = url.toLocalFile();
  }

  adapters::PluginInstallResult result;
  const bool ok = m_pluginManager->installPluginBundle(cleanPath, result);
  emit pluginsChanged();

  if (ok) {
    showToast(
        result.message.isEmpty()
            ? tr("Plugin '%1' installed successfully.").arg(result.pluginName)
            : result.message,
        QStringLiteral("success"));
  } else {
    showToast(result.message.isEmpty() ? tr("Failed to install plugin bundle.")
                                       : result.message,
              QStringLiteral("error"));
  }
  return ok;
}

bool QtBridge::removePlugin(const QString &pluginId) {
  if (!m_pluginManager) {
    return false;
  }
  QString err;
  const bool ok = m_pluginManager->removePlugin(pluginId, err);
  emit pluginsChanged();
  if (ok) {
    if (err.isEmpty()) {
      showToast(tr("Plugin '%1' removed successfully.").arg(pluginId),
                QStringLiteral("info"));
    } else {
      showToast(err, QStringLiteral("warning"));
    }
  } else {
    showToast(err.isEmpty() ? tr("Failed to remove plugin '%1'.").arg(pluginId)
                            : err,
              QStringLiteral("error"));
  }
  return ok;
}

bool QtBridge::isPluginPendingRemoval(const QString &pluginId) const {
  return m_pluginManager && m_pluginManager->isPluginPendingRemoval(pluginId);
}

QStringList QtBridge::getPendingRemovalPlugins() const {
  return m_pluginManager ? m_pluginManager->getPendingRemovals()
                         : QStringList{};
}

QVariantMap QtBridge::getPluginDetails(const QString &pluginId) const {
  if (!m_pluginManager) {
    return {};
  }
  for (const auto &p : m_pluginManager->getDiscoveredPlugins()) {
    if (p.id == pluginId) {
      QVariantMap map;
      map[QStringLiteral("id")] = p.id;
      map[QStringLiteral("name")] = p.name;
      map[QStringLiteral("version")] = p.version;
      map[QStringLiteral("author")] = p.author;
      map[QStringLiteral("description")] = p.description;
      map[QStringLiteral("homepage")] = p.homepage;
      map[QStringLiteral("targetApiVersion")] = p.targetApiVersion;
      map[QStringLiteral("capabilities")] = p.capabilities;
      map[QStringLiteral("directory")] = p.directory;
      map[QStringLiteral("dataDir")] = p.dataDirectory;
      map[QStringLiteral("configDir")] = p.configDirectory;
      map[QStringLiteral("libraryPath")] = p.libraryPath;
      map[QStringLiteral("hasSettings")] = p.hasSettings;
      map[QStringLiteral("hasWindow")] = p.hasWindow;
      map[QStringLiteral("windowVisible")] = p.windowVisible;
      map[QStringLiteral("enabled")] = p.enabled;
      map[QStringLiteral("loaded")] = p.loaded;
      map[QStringLiteral("isPendingRemoval")] = p.isPendingRemoval;
      map[QStringLiteral("loadError")] = p.loadError;
      map[QStringLiteral("isCompatible")] =
          p.loadError.isEmpty() ||
          !p.loadError.contains(QStringLiteral("Incompatible"));

      QVariantList actionsList;
      for (const auto &act : p.customActions) {
        QVariantMap actMap;
        actMap[QStringLiteral("id")] = act.id;
        actMap[QStringLiteral("label")] = act.label;
        actMap[QStringLiteral("tooltip")] = act.tooltip;
        actMap[QStringLiteral("iconName")] = act.iconName;
        actMap[QStringLiteral("isPrimary")] = act.isPrimary;
        actionsList.append(actMap);
      }
      map[QStringLiteral("customActions")] = actionsList;

      return map;
    }
  }
  return {};
}

bool QtBridge::triggerPluginAction(const QString &pluginId,
                                   const QString &actionId) {
  if (!m_pluginManager) {
    return false;
  }
  return m_pluginManager->triggerPluginAction(pluginId, actionId);
}

bool QtBridge::showPluginWindow(const QString &pluginId) {
  if (!m_pluginManager) {
    return false;
  }
  return m_pluginManager->showPluginWindow(pluginId);
}

bool QtBridge::hidePluginWindow(const QString &pluginId) {
  if (!m_pluginManager) {
    return false;
  }
  return m_pluginManager->hidePluginWindow(pluginId);
}

bool QtBridge::isPluginWindowVisible(const QString &pluginId) const {
  if (!m_pluginManager) {
    return false;
  }
  return m_pluginManager->isPluginWindowVisible(pluginId);
}

QVariantList QtBridge::getPluginSettings(const QString &pluginId) const {
  QVariantList list;
  if (!m_pluginManager) {
    return list;
  }
  const auto fields = m_pluginManager->getPluginSettings(pluginId);
  for (const auto &f : fields) {
    QVariantMap m;
    m[QStringLiteral("key")] = f.key;
    m[QStringLiteral("label")] = f.label;
    m[QStringLiteral("description")] = f.description;
    m[QStringLiteral("defaultValue")] = f.defaultValue;
    m[QStringLiteral("optionsCsv")] = f.optionsCsv;
    m[QStringLiteral("minVal")] = f.minVal;
    m[QStringLiteral("maxVal")] = f.maxVal;
    m[QStringLiteral("type")] = static_cast<int>(f.type);
    m[QStringLiteral("value")] = f.currentValue;
    list.append(m);
  }
  return list;
}

bool QtBridge::setPluginSetting(const QString &pluginId, const QString &key,
                                const QString &value) {
  if (!m_pluginManager) {
    return false;
  }
  return m_pluginManager->setPluginSetting(pluginId, key, value);
}

bool QtBridge::isEqEnabled() const { return m_player.isEqEnabled(); }

void QtBridge::setEqEnabled(bool enabled) {
  if (isEqEnabled() != enabled) {
    m_player.setEqEnabled(enabled);
    emit eqEnabledChanged();
    scheduleDspAndEqSettingsSave();
  }
}

qreal QtBridge::eqPreampDb() const {
  return static_cast<qreal>(m_player.getEqPreampGain());
}

void QtBridge::setEqPreampDb(qreal gainDb) {
  m_player.setEqPreampGain(static_cast<float>(gainDb));
  emit eqPreampDbChanged();
  scheduleDspAndEqSettingsSave();
}

QVariantList QtBridge::eqBandGains() const {
  auto gains = m_player.getEqBandGains();
  QVariantList list;
  for (float g : gains) {
    list.append(static_cast<qreal>(g));
  }
  return list;
}

void QtBridge::setEqBandGain(int bandIndex, qreal gainDb) {
  if (bandIndex >= 0 &&
      bandIndex < static_cast<int>(m_player.getEqBandCount())) {
    m_player.setEqBandGain(static_cast<size_t>(bandIndex),
                           static_cast<float>(gainDb));
    emit eqPresetChanged();
    emit eqBandGainsChanged();
    scheduleDspAndEqSettingsSave();
  }
}

int QtBridge::eqBandCount() const {
  return static_cast<int>(m_player.getEqBandCount());
}

void QtBridge::setEqBandCount(int count) {
  if (count != 10 && count != 15 && count != 31) {
    count = 10;
  }
  if (count != static_cast<int>(m_player.getEqBandCount())) {
    m_player.setEqBandCount(static_cast<size_t>(count));
    emit eqBandCountChanged();
    emit eqBandGainsChanged();
    emit eqPresetChanged();
    scheduleDspAndEqSettingsSave();
  }
}

QVariantList QtBridge::eqBandLabels() const {
  auto labels = m_player.getEqBandFrequencyLabels();
  QVariantList list;
  for (const auto &lbl : labels) {
    list.append(QString::fromStdString(lbl));
  }
  return list;
}

QString QtBridge::eqPreset() const {
  return QString::fromStdString(m_player.getEqPreset());
}

void QtBridge::setEqPreset(const QString &preset) {
  m_player.setEqPreset(preset.toStdString());
  emit eqPresetChanged();
  emit eqBandGainsChanged();
  emit eqPreampDbChanged();
  scheduleDspAndEqSettingsSave();
}

void QtBridge::resetEq() {
  m_player.resetEq();
  emit eqPresetChanged();
  emit eqPreampDbChanged();
  emit eqBandGainsChanged();
  scheduleDspAndEqSettingsSave();
}

int QtBridge::eqMode() const { return m_player.getEqMode(); }

void QtBridge::setEqMode(int mode) {
  if (eqMode() != mode) {
    m_player.setEqMode(mode);
    emit eqModeChanged();
    scheduleDspAndEqSettingsSave();
  }
}

QVariantList QtBridge::peqBands() const {
  auto bands = m_player.getPeqBands();
  QVariantList list;
  for (const auto &b : bands) {
    QVariantMap map;
    map[QStringLiteral("type")] = static_cast<int>(b.type);
    map[QStringLiteral("frequency")] = static_cast<double>(b.frequency);
    map[QStringLiteral("gainDb")] = static_cast<double>(b.gainDb);
    map[QStringLiteral("q")] = static_cast<double>(b.q);
    map[QStringLiteral("enabled")] = b.enabled;
    list.append(map);
  }
  return list;
}

void QtBridge::setPeqBand(int index, int type, qreal freq, qreal gain, qreal q,
                          bool enabled) {
  auto bands = m_player.getPeqBands();
  if (index >= 0 && index < static_cast<int>(bands.size())) {
    bands[index].type = static_cast<core::EqFilterType>(type);
    bands[index].frequency = static_cast<float>(freq);
    bands[index].gainDb = static_cast<float>(gain);
    bands[index].q = static_cast<float>(q);
    bands[index].enabled = enabled;
    m_player.setPeqBands(bands);
    emit peqBandsChanged();
    scheduleDspAndEqSettingsSave();
  }
}

void QtBridge::addPeqBand(int type, qreal freq, qreal gain, qreal q) {
  auto bands = m_player.getPeqBands();
  if (bands.size() < 32) {
    core::PeqFilterBand b;
    b.type = static_cast<core::EqFilterType>(type);
    b.frequency = static_cast<float>(freq);
    b.gainDb = static_cast<float>(gain);
    b.q = static_cast<float>(q);
    b.enabled = true;
    bands.push_back(b);
    m_player.setPeqBands(bands);
    emit peqBandsChanged();
    scheduleDspAndEqSettingsSave();
  }
}

void QtBridge::removePeqBand(int index) {
  auto bands = m_player.getPeqBands();
  if (index >= 0 && index < static_cast<int>(bands.size())) {
    bands.erase(bands.begin() + index);
    m_player.setPeqBands(bands);
    emit peqBandsChanged();
    scheduleDspAndEqSettingsSave();
  }
}

void QtBridge::resetPeq() {
  std::vector<core::PeqFilterBand> defaults;
  defaults.push_back({core::EqFilterType::LowShelf, 80.0f, 0.0f, 0.71f, true});
  defaults.push_back({core::EqFilterType::Peaking, 250.0f, 0.0f, 1.414f, true});
  defaults.push_back(
      {core::EqFilterType::Peaking, 1000.0f, 0.0f, 1.414f, true});
  defaults.push_back(
      {core::EqFilterType::Peaking, 4000.0f, 0.0f, 1.414f, true});
  defaults.push_back(
      {core::EqFilterType::HighShelf, 10000.0f, 0.0f, 0.71f, true});
  m_player.setPeqBands(defaults);
  setEqPreampDb(0.0);
  emit peqBandsChanged();
  scheduleDspAndEqSettingsSave();
}

QVariantList QtBridge::calculateResponseCurve(int numPoints) const {
  if (numPoints <= 0) {
    numPoints = 128;
  }
  std::vector<float> freqs;
  freqs.reserve(numPoints);
  const double minF = 20.0;
  const double maxF = 20000.0;
  const double logMin = std::log10(minF);
  const double logMax = std::log10(maxF);

  for (int i = 0; i < numPoints; ++i) {
    double t = static_cast<double>(i) / (numPoints - 1);
    double f = std::pow(10.0, logMin + t * (logMax - logMin));
    freqs.push_back(static_cast<float>(f));
  }

  auto bands = m_player.getPeqBands();
  std::vector<PicAudioEngine::PeqFilterSpec> specs;
  specs.reserve(bands.size());
  for (const auto &b : bands) {
    PicAudioEngine::PeqFilterSpec s;
    s.type = static_cast<PicAudioEngine::PeqFilterType>(b.type);
    s.frequency = b.frequency;
    s.gainDb = b.gainDb;
    s.q = b.q;
    s.enabled = b.enabled;
    specs.push_back(s);
  }

  auto resp = PicAudioEngine::EqualizerDsp::calculateResponse(
      specs, static_cast<float>(eqPreampDb()), freqs, 44100);

  QVariantList list;
  list.reserve(numPoints);
  for (size_t i = 0; i < resp.size(); ++i) {
    QVariantMap pt;
    pt[QStringLiteral("f")] = static_cast<double>(freqs[i]);
    pt[QStringLiteral("db")] = static_cast<double>(resp[i]);
    list.append(pt);
  }
  return list;
}

bool QtBridge::importEqFile(const QString &filePath) {
  auto parsed = adapters::EqFileParser::parseFile(filePath.toStdString());
  if (!parsed.success) {
    emit toastRequested("Failed to import EQ: " +
                            QString::fromStdString(parsed.errorMessage),
                        QStringLiteral("error"));
    return false;
  }

  setEqPreampDb(parsed.preampDb);
  if (parsed.mode == 1) {
    setEqMode(1);
    m_player.setPeqBands(parsed.peqBands);
    emit peqBandsChanged();
  } else {
    setEqMode(0);
    setEqBandCount(static_cast<int>(parsed.graphicBandCount));
    m_player.setEqBandGains(parsed.graphicGains);
    emit eqBandGainsChanged();
  }
  emit toastRequested(
      QStringLiteral("Equalizer configuration imported successfully"),
      QStringLiteral("success"));
  return true;
}

bool QtBridge::importEqText(const QString &content) {
  auto parsed = adapters::EqFileParser::parse(content.toStdString());
  if (!parsed.success) {
    emit toastRequested("Failed to import EQ: " +
                            QString::fromStdString(parsed.errorMessage),
                        QStringLiteral("error"));
    return false;
  }

  setEqPreampDb(parsed.preampDb);
  if (parsed.mode == 1) {
    setEqMode(1);
    m_player.setPeqBands(parsed.peqBands);
    emit peqBandsChanged();
  } else {
    setEqMode(0);
    setEqBandCount(static_cast<int>(parsed.graphicBandCount));
    m_player.setEqBandGains(parsed.graphicGains);
    emit eqBandGainsChanged();
  }
  emit toastRequested(
      QStringLiteral("Equalizer configuration loaded successfully"),
      QStringLiteral("success"));
  return true;
}

QString QtBridge::exportEqText() const {
  return QString::fromStdString(adapters::EqFileParser::exportEqualizerApo(
      m_player.getPeqBands(), static_cast<float>(eqPreampDb()),
      "PicAudio Custom Profile"));
}

bool QtBridge::exportEqFile(const QString &filePath) const {
  QString content = exportEqText();
  QFile file(filePath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
    return false;
  }
  QTextStream out(&file);
  out << content;
  return true;
}

QVariantList QtBridge::searchAutoEq(const QString &query) const {
  auto profiles = adapters::AutoEqDatabase::instance().search(query);
  QVariantList list;
  for (const auto &p : profiles) {
    QVariantMap map;
    map[QStringLiteral("id")] = p.id;
    map[QStringLiteral("model")] = p.model;
    map[QStringLiteral("source")] = p.source;
    map[QStringLiteral("target")] = p.target;
    map[QStringLiteral("formFactor")] = p.formFactor;
    map[QStringLiteral("preampDb")] = static_cast<double>(p.preampDb);
    map[QStringLiteral("filterCount")] = static_cast<int>(p.filters.size());
    list.append(map);
  }
  return list;
}

bool QtBridge::applyAutoEqProfile(const QString &profileId) {
  auto opt = adapters::AutoEqDatabase::instance().getProfile(profileId);
  if (!opt.has_value()) {
    emit toastRequested(QStringLiteral("AutoEq profile not found"),
                        QStringLiteral("error"));
    return false;
  }

  const auto &p = *opt;
  setEqMode(1); // Switch to PEQ mode
  setEqPreampDb(p.preampDb);
  m_player.setPeqBands(p.filters);
  m_player.setEqPreset((p.model + " (" + p.source + ")").toStdString());
  emit eqPresetChanged();
  emit peqBandsChanged();
  scheduleDspAndEqSettingsSave();
  emit toastRequested(QStringLiteral("Applied EQ profile for ") + p.model,
                      QStringLiteral("success"));
  return true;
}

void QtBridge::fetchOnlineAutoEq(const QString &url, const QString &model,
                                 const QString &source) {
  adapters::AutoEqDatabase::instance().fetchOnlineProfile(
      url, model, source, [this, model](bool success, const auto &profile) {
        if (success) {
          applyAutoEqProfile(profile.id);
          emit onlineAutoEqLoaded(true, QStringLiteral("Fetched profile for ") +
                                            model);
        } else {
          emit onlineAutoEqLoaded(
              false, QStringLiteral("Failed to fetch online profile"));
        }
      });
}

QString QtBridge::autoEqAttribution() const {
  return adapters::AutoEqDatabase::attributionText();
}

bool QtBridge::isDspMasterEnabled() const {
  return m_player.isDspMasterEnabled();
}

void QtBridge::setDspMasterEnabled(bool enabled) {
  m_player.setDspMasterEnabled(enabled);
  emit dspMasterEnabledChanged();
  scheduleDspAndEqSettingsSave();
}

int QtBridge::dspRoutingOrder() const { return m_player.getDspRoutingOrder(); }

void QtBridge::setDspRoutingOrder(int order) {
  m_player.setDspRoutingOrder(order);
  emit dspRoutingOrderChanged();
  scheduleDspAndEqSettingsSave();
}

QVariantList QtBridge::discoveredDspPlugins() const { return QVariantList{}; }

QString QtBridge::primaryDspDirectory() const { return QString(); }

void QtBridge::openDspDirectory() {}

void QtBridge::scanDspPlugins() {}

bool QtBridge::setDspPluginEnabled(const QString &pluginId, bool enabled) {
  Q_UNUSED(pluginId);
  Q_UNUSED(enabled);
  return false;
}

void QtBridge::setAllDspPluginsEnabled(bool enabled) { Q_UNUSED(enabled); }

bool QtBridge::showDspPluginWindow(const QString &pluginId) {
  Q_UNUSED(pluginId);
  return false;
}

bool QtBridge::hideDspPluginWindow(const QString &pluginId) {
  Q_UNUSED(pluginId);
  return false;
}

bool QtBridge::isDspPluginWindowVisible(const QString &pluginId) const {
  Q_UNUSED(pluginId);
  return false;
}

void QtBridge::loadDspAndEqSettings() {
  QSettings s("PicAudio", "PicAudio");
  s.beginGroup("audio_dsp");
  bool eqEn = s.value("eqEnabled", true).toBool();
  m_player.setEqEnabled(eqEn);

  int mode = s.value("eqMode", 0).toInt();
  m_player.setEqMode(mode);

  int bandCount = s.value("eqBandCount", 10).toInt();
  if (bandCount == 10 || bandCount == 15 || bandCount == 31) {
    m_player.setEqBandCount(static_cast<size_t>(bandCount));
  }

  float pre = s.value("eqPreampDb", 0.0f).toFloat();
  m_player.setEqPreampGain(pre);

  QString preset = s.value("eqPreset", "Flat").toString();

  QVariant bandVar = s.value("eqBands");
  if (preset == QStringLiteral("Custom") && bandVar.isValid()) {
    QVariantList bandList = bandVar.toList();
    std::vector<float> gains;
    for (const auto &v : bandList) {
      gains.push_back(v.toFloat());
    }
    if (!gains.empty()) {
      m_player.setEqBandGains(gains);
    }
  } else {
    m_player.setEqPreset(preset.toStdString());
  }

  QString peqJson = s.value("peqBands").toString();
  if (!peqJson.isEmpty()) {
    QJsonDocument doc = QJsonDocument::fromJson(peqJson.toUtf8());
    if (doc.isArray()) {
      std::vector<core::PeqFilterBand> bands;
      for (const auto &v : doc.array()) {
        if (v.isObject()) {
          QJsonObject o = v.toObject();
          core::PeqFilterBand b;
          b.type = static_cast<core::EqFilterType>(o.value("type").toInt(0));
          b.frequency = static_cast<float>(o.value("freq").toDouble(1000.0));
          b.gainDb = static_cast<float>(o.value("gain").toDouble(0.0));
          b.q = static_cast<float>(o.value("q").toDouble(1.414));
          b.enabled = o.value("enabled").toBool(true);
          bands.push_back(b);
        }
      }
      m_player.setPeqBands(bands);
    }
  } else {
    std::vector<core::PeqFilterBand> defaults;
    defaults.push_back(
        {core::EqFilterType::LowShelf, 80.0f, 0.0f, 0.71f, true});
    defaults.push_back(
        {core::EqFilterType::Peaking, 250.0f, 0.0f, 1.414f, true});
    defaults.push_back(
        {core::EqFilterType::Peaking, 1000.0f, 0.0f, 1.414f, true});
    defaults.push_back(
        {core::EqFilterType::Peaking, 4000.0f, 0.0f, 1.414f, true});
    defaults.push_back(
        {core::EqFilterType::HighShelf, 10000.0f, 0.0f, 0.71f, true});
    m_player.setPeqBands(defaults);
  }

  bool dspEn = s.value("dspMasterEnabled", true).toBool();
  setDspMasterEnabled(dspEn);

  int order = s.value("dspRoutingOrder", 0).toInt();
  setDspRoutingOrder(order);
  s.endGroup();

  emit eqEnabledChanged();
  emit eqModeChanged();
  emit eqBandCountChanged();
  emit eqPreampDbChanged();
  emit eqPresetChanged();
  emit eqBandGainsChanged();
  emit peqBandsChanged();
}

void QtBridge::scheduleDspAndEqSettingsSave() {
  if (m_dspSettingsSaveTimer) {
    m_dspSettingsSaveTimer->start(350);
  } else {
    flushDspAndEqSettings();
  }
}

void QtBridge::flushDspAndEqSettings() {
  if (m_dspSettingsSaveTimer && m_dspSettingsSaveTimer->isActive()) {
    m_dspSettingsSaveTimer->stop();
  }
  saveDspAndEqSettings();
}

void QtBridge::saveDspAndEqSettings() {
  QSettings s("PicAudio", "PicAudio");
  s.beginGroup("audio_dsp");
  s.setValue("eqEnabled", isEqEnabled());
  s.setValue("eqMode", eqMode());
  s.setValue("eqBandCount", eqBandCount());
  s.setValue("eqPreampDb", static_cast<double>(eqPreampDb()));
  s.setValue("eqPreset", eqPreset());
  s.setValue("eqBands", eqBandGains());

  QJsonArray peqArray;
  for (const auto &b : m_player.getPeqBands()) {
    QJsonObject obj;
    obj[QStringLiteral("type")] = static_cast<int>(b.type);
    obj[QStringLiteral("freq")] = static_cast<double>(b.frequency);
    obj[QStringLiteral("gain")] = static_cast<double>(b.gainDb);
    obj[QStringLiteral("q")] = static_cast<double>(b.q);
    obj[QStringLiteral("enabled")] = b.enabled;
    peqArray.append(obj);
  }
  s.setValue("peqBands", QString::fromUtf8(QJsonDocument(peqArray).toJson(
                             QJsonDocument::Compact)));

  s.setValue("dspMasterEnabled", isDspMasterEnabled());
  s.setValue("dspRoutingOrder", dspRoutingOrder());
  s.endGroup();
  s.sync();
}

bool QtBridge::moveTrackInPlaylist(const QString &playlistName, int fromIndex,
                                   int toIndex) {
  QString cleanName = playlistName.trimmed();
  if (cleanName.isEmpty() || fromIndex < 0 || toIndex < 0 ||
      fromIndex == toIndex)
    return false;

  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QString filePath = dirPath + "/" + cleanName + ".m3u8";
  if (!QFile::exists(filePath))
    filePath = dirPath + "/" + cleanName + ".m3u";
  if (!QFile::exists(filePath))
    filePath = dirPath + "/" + cleanName + ".pls";
  if (!QFile::exists(filePath))
    filePath = dirPath + "/" + cleanName + ".xspf";
  if (!QFile::exists(filePath))
    return false;

  auto playlistOpt =
      core::PlaylistService::importPlaylist(filePath.toStdString());
  if (!playlistOpt)
    return false;

  if (core::PlaylistService::moveItem(*playlistOpt,
                                      static_cast<size_t>(fromIndex),
                                      static_cast<size_t>(toIndex))) {
    auto fmt = core::PlaylistService::detectFormat(filePath.toStdString());
    if (core::PlaylistService::exportPlaylist(*playlistOpt,
                                              filePath.toStdString(), fmt)) {
      openPlaylist(cleanName);
      emit playlistsChanged();
      return true;
    }
  }
  return false;
}

QVariantList QtBridge::getBuiltInSmartPlaylists() const {
  QVariantList list;

  QVariantMap p1;
  p1["name"] = "Recently Added";
  p1["description"] = "Tracks added in the last 30 days";
  p1["matchAll"] = true;
  QVariantList r1;
  QVariantMap c1;
  c1["field"] = "dateAdded";
  c1["operator"] = ">=";
  c1["value"] = "30d";
  r1.append(c1);
  p1["rules"] = r1;
  p1["orderBy"] = "date_added DESC";
  p1["limit"] = 0;
  list.append(p1);

  QVariantMap p2;
  p2["name"] = "Top Rated";
  p2["description"] = "Tracks rated 4 or 5 stars";
  p2["matchAll"] = true;
  QVariantList r2;
  QVariantMap c2;
  c2["field"] = "rating";
  c2["operator"] = ">=";
  c2["value"] = "4";
  r2.append(c2);
  p2["rules"] = r2;
  p2["orderBy"] = "rating DESC, play_count DESC";
  p2["limit"] = 0;
  list.append(p2);

  QVariantMap p3;
  p3["name"] = "Most Played";
  p3["description"] = "Frequently played tracks";
  p3["matchAll"] = true;
  QVariantList r3;
  QVariantMap c3;
  c3["field"] = "playCount";
  c3["operator"] = ">";
  c3["value"] = "0";
  r3.append(c3);
  p3["rules"] = r3;
  p3["orderBy"] = "play_count DESC";
  p3["limit"] = 0;
  list.append(p3);

  QVariantMap p4;
  p4["name"] = "Hi-Res Audio";
  p4["description"] = "24-bit, 88.2kHz+ or DSD tracks";
  p4["matchAll"] = false;
  QVariantList r4;
  QVariantMap c4a, c4b, c4c;
  c4a["field"] = "bitDepth";
  c4a["operator"] = ">=";
  c4a["value"] = "24";
  c4b["field"] = "sampleRate";
  c4b["operator"] = ">=";
  c4b["value"] = "88200";
  c4c["field"] = "codec";
  c4c["operator"] = "=";
  c4c["value"] = "DSD";
  r4.append(c4a);
  r4.append(c4b);
  r4.append(c4c);
  p4["rules"] = r4;
  p4["orderBy"] = "sample_rate DESC";
  p4["limit"] = 0;
  list.append(p4);

  QVariantMap p5;
  p5["name"] = "Favorites";
  p5["description"] = "Hearted favorite tracks";
  p5["matchAll"] = true;
  QVariantList r5;
  QVariantMap c5;
  c5["field"] = "isFavorite";
  c5["operator"] = "isTrue";
  c5["value"] = "1";
  r5.append(c5);
  p5["rules"] = r5;
  p5["orderBy"] = "title ASC";
  p5["limit"] = 0;
  list.append(p5);

  return list;
}

void QtBridge::populateDefaultSmartPlaylists() {
  QString dirPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/playlists";
  QDir().mkpath(dirPath);

  auto defaults = getBuiltInSmartPlaylists();
  for (const auto &item : defaults) {
    QVariantMap map = item.toMap();
    QString name = map["name"].toString();
    QString filePath = dirPath + "/" + name + ".smart.json";
    bool shouldWrite = !QFile::exists(filePath);

    // If an existing default file has outdated/frozen settings, refresh it
    if (!shouldWrite) {
      QFile existing(filePath);
      if (existing.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QJsonDocument doc = QJsonDocument::fromJson(existing.readAll());
        existing.close();
        if (doc.isObject()) {
          QJsonObject obj = doc.object();
          if (name == "Hi-Res Audio" &&
              (obj.value("limit").toInt() == 100 ||
               obj.value("matchAll").toBool(false) == true)) {
            shouldWrite = true;
          } else if (name == "Recently Added") {
            QJsonArray rules = obj.value("rules").toArray();
            if (!rules.isEmpty() &&
                rules.at(0).toObject().value("value").toString().toLongLong() >
                    1000000) {
              shouldWrite = true;
            }
          }
        }
      }
    }

    if (shouldWrite) {
      QJsonObject obj = QJsonObject::fromVariantMap(map);
      QJsonDocument doc(obj);
      QFile file(filePath);
      if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        file.write(doc.toJson());
        file.close();
      }
    }
  }
}

QVariantList QtBridge::getDirectoryNodes(const QString &folderPath) const {
  QVariantList result;
  QString path = folderPath.trimmed();
  if (path.isEmpty()) {
    QString musicPath =
        QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (!musicPath.isEmpty() && QDir(musicPath).exists()) {
      QVariantMap node;
      node["path"] = musicPath;
      node["name"] = QFileInfo(musicPath).fileName();
      node["isDir"] = true;
      node["hasChildren"] = !QDir(musicPath)
                                 .entryList(QDir::Dirs | QDir::NoDotAndDotDot)
                                 .isEmpty();
      result.append(node);
    }
    for (const auto &folder : m_monitoredFolders) {
      if (folder != musicPath && QDir(folder).exists()) {
        QVariantMap node;
        node["path"] = folder;
        node["name"] = QFileInfo(folder).fileName();
        node["isDir"] = true;
        node["hasChildren"] = !QDir(folder)
                                   .entryList(QDir::Dirs | QDir::NoDotAndDotDot)
                                   .isEmpty();
        result.append(node);
      }
    }
    return result;
  }

  QDir dir(path);
  if (!dir.exists())
    return result;

  QFileInfoList dirEntries = dir.entryInfoList(
      QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
  for (const auto &fi : dirEntries) {
    QVariantMap node;
    node["path"] = fi.absoluteFilePath();
    node["name"] = fi.fileName();
    node["isDir"] = true;
    QDir subDir(fi.absoluteFilePath());
    node["hasChildren"] =
        !subDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty();
    int count = 0;
    const QFileInfoList subFiles = subDir.entryInfoList(QDir::Files);
    for (const auto &sfi : subFiles) {
      if (adapters::SupportedAudioFormats::isExtensionSupported(
              sfi.suffix().toStdString())) {
        ++count;
      }
    }
    node["audioCount"] = count;
    result.append(node);
  }
  return result;
}

void QtBridge::playPhysicalFolder(const QString &folderPath, bool enqueue) {
  QString clean = folderPath;
  if (clean.startsWith("file://"))
    clean = QUrl(clean).toLocalFile();
  QDir dir(clean);
  if (!dir.exists())
    return;

  QDirIterator it(clean, QDir::Files | QDir::NoSymLinks,
                  QDirIterator::Subdirectories);
  std::vector<core::Track> tracks;
  while (it.hasNext()) {
    QString fPath = it.next();
    const QString ext = QStringLiteral(".") + it.fileInfo().suffix().toLower();
    if (!adapters::SupportedAudioFormats::isExtensionSupported(
            ext.toStdString())) {
      continue;
    }
    auto trkOpt =
        m_library.getDatabasePort().getTrackByPath(fPath.toStdString());
    if (!trkOpt) {
      trkOpt = m_library.getMetadataExtractor().extract(fPath.toStdString());
      if (trkOpt) {
        m_library.getDatabasePort().saveTrack(*trkOpt);
      }
    }
    if (trkOpt) {
      tracks.push_back(*trkOpt);
    }
  }

  if (tracks.empty())
    return;

  if (enqueue) {
    m_player.queueLast(tracks);
    syncQueueModel();
  } else {
    m_player.playQueue(tracks, 0);
    updatePlaybackState(tracks[0]);
    syncQueueModel();
  }
}

QVariantList QtBridge::scanMissingTracks() {
  QVariantList list;
  auto missing = m_library.getMissingTracks();
  for (const auto &t : missing) {
    QVariantMap map;
    map["id"] = QString::fromStdString(t.id);
    map["title"] = QString::fromStdString(t.title);
    map["artist"] = QString::fromStdString(t.artist);
    map["album"] = QString::fromStdString(t.album);
    map["filePath"] = QString::fromStdString(t.filePath);
    map["codec"] = QString::fromStdString(t.codec);
    map["durationFormatted"] = QString::fromStdString(t.durationFormatted());
    list.append(map);
  }
  return list;
}

int QtBridge::relocateMissingFolder(const QString &oldPrefix,
                                    const QString &newPrefix) {
  QString cleanOld = oldPrefix;
  if (cleanOld.startsWith("file://"))
    cleanOld = QUrl(cleanOld).toLocalFile();
  QString cleanNew = newPrefix;
  if (cleanNew.startsWith("file://"))
    cleanNew = QUrl(cleanNew).toLocalFile();

  size_t updated =
      m_library.relocateTracks(cleanOld.toStdString(), cleanNew.toStdString());
  if (updated > 0) {
    m_albumModel->reload();
    m_trackModel->loadAllTracks();
    refreshLibraryStats();
    syncQueueModel();
  }
  return static_cast<int>(updated);
}

QVariantMap QtBridge::checkLibraryHealth() {
  QVariantMap result;
  auto allTracks = m_library.getTracks();
  result["totalTracks"] = static_cast<int>(allTracks.size());

  auto missingTracks = m_library.getMissingTracks();
  result["missingTracksCount"] = static_cast<int>(missingTracks.size());

  int untaggedCount = 0;
  int unratedCount = 0;
  int neverPlayedCount = 0;
  std::unordered_set<std::string> seenKeys;
  int duplicateCount = 0;

  for (const auto &t : allTracks) {
    if (t.artist.empty() || t.album.empty() || t.title.empty()) {
      untaggedCount++;
    }
    if (t.rating == 0) {
      unratedCount++;
    }
    if (t.playCount == 0) {
      neverPlayedCount++;
    }
    std::string key = t.title + "|" + t.artist;
    if (seenKeys.find(key) != seenKeys.end()) {
      duplicateCount++;
    } else {
      seenKeys.insert(key);
    }
  }

  result["untaggedTracksCount"] = untaggedCount;
  result["unratedTracksCount"] = unratedCount;
  result["neverPlayedTracksCount"] = neverPlayedCount;
  result["duplicateTracksCount"] = duplicateCount;

  QString dbPath =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/picaudio.db";
  QFileInfo dbFi(dbPath);
  result["databaseSizeBytes"] =
      dbFi.exists() ? static_cast<qint64>(dbFi.size()) : 0;
  result["databaseSizeFormatted"] =
      formatBytes(dbFi.exists() ? static_cast<uint64_t>(dbFi.size()) : 0);

  return result;
}

void QtBridge::setupFilesystemWatcher() {
  if (m_libraryWatcher)
    return;

  m_libraryWatcher = new QFileSystemWatcher(this);
  m_watcherDebounceTimer = new QTimer(this);
  m_watcherDebounceTimer->setSingleShot(true);
  m_watcherDebounceTimer->setInterval(1500);

  connect(m_watcherDebounceTimer, &QTimer::timeout, this, [this]() {
    if (m_filesystemWatcher) {
      incrementalQuickScan();
    }
  });

  connect(m_libraryWatcher, &QFileSystemWatcher::directoryChanged, this,
          &QtBridge::onWatchedDirectoryChanged);
  connect(m_libraryWatcher, &QFileSystemWatcher::fileChanged, this,
          &QtBridge::onWatchedDirectoryChanged);

  updateWatchedFolders();
}

void QtBridge::updateWatchedFolders() {
  if (!m_libraryWatcher)
    return;

  QStringList existingDirs = m_libraryWatcher->directories();
  if (!existingDirs.isEmpty()) {
    m_libraryWatcher->removePaths(existingDirs);
  }
  QStringList existingFiles = m_libraryWatcher->files();
  if (!existingFiles.isEmpty()) {
    m_libraryWatcher->removePaths(existingFiles);
  }

  if (!m_filesystemWatcher)
    return;

  for (const auto &folder : m_monitoredFolders) {
    if (QDir(folder).exists()) {
      m_libraryWatcher->addPath(folder);
      QDirIterator it(folder, QDir::Dirs | QDir::NoDotAndDotDot,
                      QDirIterator::Subdirectories);
      int count = 0;
      while (it.hasNext() && count < 100) {
        QString sub = it.next();
        m_libraryWatcher->addPath(sub);
        count++;
      }
    }
  }
}

void QtBridge::onWatchedDirectoryChanged(const QString &path) {
  Q_UNUSED(path);
  if (!m_filesystemWatcher)
    return;
  if (m_watcherDebounceTimer) {
    m_watcherDebounceTimer->start();
  }
}
