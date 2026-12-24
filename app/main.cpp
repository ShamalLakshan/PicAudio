#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QUrl>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <memory>

#include "QtBridge.hpp"
#include "audio/BitPerfectAudioAdapter.hpp"
#include "core/services/LibraryService.hpp"
#include "core/services/PlayerService.hpp"
#include "desktop/DesktopIntegrationManager.hpp"
#include "metadata/TagLibMetadataAdapter.hpp"
#include "plugin/PluginManager.hpp"
#include "providers/AlbumArtImageProvider.hpp"
#include "providers/ArtistArtImageProvider.hpp"
#include "storage/SqliteDatabaseAdapter.hpp"
#include "theming/ThemeLoader.hpp"

int main(int argc, char *argv[]) {
  // Use Basic Qt Quick Controls style to prevent desktop platform styles (e.g.
  // KDE Breeze) from overriding application theme tokens on unstyled
  // components.
  QQuickStyle::setStyle(QStringLiteral("Basic"));

  QApplication app(argc, argv);
  app.setOrganizationName("PicAudio");
  app.setApplicationName("PicAudio");
  app.setWindowIcon(QIcon(":/icons/picaudio.png"));

  if (app.arguments().contains(QStringLiteral("--help")) ||
      app.arguments().contains(QStringLiteral("-h"))) {
    std::cout
        << "PicAudio - Lightweight high-fidelity music player\n\n"
        << "Usage: picaudio [OPTIONS] [FILES/FOLDERS...]\n\n"
        << "Options:\n"
        << "  --play             Resume or start playback\n"
        << "  --pause            Pause active playback\n"
        << "  --toggle           Toggle between play and pause\n"
        << "  --stop             Stop playback\n"
        << "  --next             Skip to next track in queue\n"
        << "  --prev, --previous Return to previous track\n"
        << "  --volume <0-100>   Set playback volume percentage\n"
        << "  --enqueue, -e      Append files or folders to queue "
           "without interrupting playback\n"
        << "  --raise, --show    Bring primary window to the foreground\n"
        << "  --check-qml        Validate QML components headless and exit\n"
        << "  --portable         Run in portable data mode\n"
        << "  --help, -h         Show this help message\n";
    return 0;
  }

  const bool checkQmlOnly =
      app.arguments().contains(QStringLiteral("--check-qml"));

  // Determine application data directory
  QString appDataDir;
#ifdef Q_OS_WIN
  const QString baseDir = QCoreApplication::applicationDirPath();
  const QString portableDir = baseDir + "/data";
  const bool isPortable =
      QFile::exists(baseDir + "/portable.dat") ||
      app.arguments().contains(QStringLiteral("--portable")) ||
      qEnvironmentVariableIsSet("PICAUDIO_PORTABLE");
  if (isPortable) {
    appDataDir = portableDir;
    QDir().mkpath(appDataDir);
    qputenv("PICAUDIO_PORTABLE", "1");
    qputenv("PICAUDIO_DATA_DIR", portableDir.toUtf8());
  } else {
    appDataDir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataDir);
  }
#else
  // On Linux/POSIX (including AppImage), follow standard XDG directory
  // specifications
  const bool isPortable =
      !qEnvironmentVariableIsSet("APPIMAGE") &&
      (QFile::exists(QCoreApplication::applicationDirPath() +
                     "/portable.dat") ||
       app.arguments().contains(QStringLiteral("--portable")) ||
       qEnvironmentVariableIsSet("PICAUDIO_PORTABLE"));
  if (isPortable) {
    const QString portableDir =
        QCoreApplication::applicationDirPath() + "/data";
    appDataDir = portableDir;
    QDir().mkpath(appDataDir);
  } else {
    appDataDir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataDir);
  }
#endif
  QString dbPath = appDataDir + "/picaudio_library.db";

  auto dbAdapter = std::make_unique<adapters::SqliteDatabaseAdapter>();
  dbAdapter->initialize(dbPath.toStdString());

  // Metadata and audio adapters
  auto metadataAdapter = std::make_unique<adapters::TagLibMetadataAdapter>();
  auto audioEngine = std::make_shared<adapters::BitPerfectAudioAdapter>();
  audioEngine->initialize(96000, 2);

  // Core services
  core::LibraryService libraryService(*dbAdapter, *metadataAdapter);
  core::PlayerService playerService(audioEngine);

  // Theming engine
  auto themeLoader = std::make_unique<adapters::ThemeLoader>();

  // Bridge connecting core to QML
  QtBridge bridge(playerService, libraryService, themeLoader.get());

  // Dynamic Plugin Manager (C ABI v2)
  adapters::PluginManager pluginManager;
  pluginManager.setAppDataDirectory(appDataDir);
  pluginManager.setThemeLoader(themeLoader.get());
  pluginManager.setAudioEngine(audioEngine.get());

  auto packTrackInfo = [](const core::Track &t, PicAudioTrackInfo *outTrack,
                          char *strBuf, size_t strBufLen) {
    std::memset(outTrack, 0, sizeof(PicAudioTrackInfo));
    outTrack->struct_size = sizeof(PicAudioTrackInfo);
    size_t offset = 0;
    auto pushStr = [&](const std::string &s) -> const char * {
      if (!strBuf || strBufLen == 0 || offset >= strBufLen) {
        return "";
      }
      const size_t avail = strBufLen - offset - 1;
      const size_t len = std::min(avail, s.size());
      char *dest = strBuf + offset;
      if (len > 0) {
        std::memcpy(dest, s.data(), len);
      }
      dest[len] = '\0';
      offset += len + 1;
      return dest;
    };
    outTrack->id = pushStr(t.id);
    outTrack->title = pushStr(t.title);
    outTrack->artist = pushStr(t.artist);
    outTrack->album = pushStr(t.album);
    outTrack->album_artist = pushStr(t.albumArtist);
    outTrack->genre = pushStr(t.genre);
    outTrack->file_path = pushStr(t.filePath);
    outTrack->year = t.year;
    outTrack->track_number = t.trackNumber;
    outTrack->disc_number = t.discNumber;
    outTrack->sample_rate = t.sampleRate;
    outTrack->bitrate = t.bitrate;
    outTrack->bit_depth = t.bitDepth;
    outTrack->channels = static_cast<uint8_t>(t.channels);
    outTrack->duration_ms = t.durationMs;
  };

  auto detectImageMime = [](const uint8_t *data, size_t size) -> const char * {
    if (size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF)
      return "image/jpeg";
    if (size >= 8 && data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4E &&
        data[3] == 0x47)
      return "image/png";
    if (size >= 12 && data[0] == 'R' && data[1] == 'I' && data[2] == 'F' &&
        data[3] == 'F' && data[8] == 'W' && data[9] == 'E' && data[10] == 'B' &&
        data[11] == 'P')
      return "image/webp";
    if (size >= 6 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F')
      return "image/gif";
    if (size >= 2 && data[0] == 'B' && data[1] == 'M')
      return "image/bmp";
    return "application/octet-stream";
  };

  adapters::PluginPlaybackCallbacks playbackCbs;
  playbackCbs.getState = [&playerService]() -> PicAudioPlaybackState {
    switch (playerService.getState()) {
    case core::PlaybackState::Playing:
      return PICAUDIO_STATE_PLAYING;
    case core::PlaybackState::Paused:
      return PICAUDIO_STATE_PAUSED;
    default:
      return PICAUDIO_STATE_STOPPED;
    }
  };
  playbackCbs.getCurrentTrack = [&playerService, packTrackInfo](
                                    PicAudioTrackInfo *outTrack, char *strBuf,
                                    size_t strBufLen) -> bool {
    const auto cur = playerService.getCurrentTrack();
    if (!cur.has_value() || !outTrack) {
      return false;
    }
    packTrackInfo(*cur, outTrack, strBuf, strBufLen);
    return true;
  };
  playbackCbs.getTrackArtwork = [&playerService, &metadataAdapter, appDataDir,
                                 detectImageMime](uint8_t *outBuf,
                                                  size_t maxLen, char *outMime,
                                                  size_t mimeMaxLen) -> size_t {
    const auto cur = playerService.getCurrentTrack();
    if (!cur.has_value()) {
      return 0;
    }
    QByteArray rawData;
    if (!cur->artHash.empty()) {
      const QString hash = QString::fromStdString(cur->artHash);
      QString safeName = hash;
      safeName.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")),
                       QStringLiteral("_"));
      const QString cachedPath =
          appDataDir + QStringLiteral("/covers/") + safeName;
      QFile f(cachedPath);
      if (f.exists() && f.open(QIODevice::ReadOnly)) {
        rawData = f.readAll();
      }
    }
    if (rawData.isEmpty() && !cur->filePath.empty()) {
      if (auto art = metadataAdapter->extractArtwork(cur->filePath)) {
        rawData = QByteArray(reinterpret_cast<const char *>(art->data.data()),
                             static_cast<qsizetype>(art->data.size()));
      }
    }
    if (rawData.isEmpty()) {
      return 0;
    }
    const size_t total = static_cast<size_t>(rawData.size());
    if (outMime && mimeMaxLen > 0) {
      const char *mime =
          detectImageMime(reinterpret_cast<const uint8_t *>(rawData.constData()),
                          total);
      const size_t mimeLen = std::min(std::strlen(mime), mimeMaxLen - 1);
      std::memcpy(outMime, mime, mimeLen);
      outMime[mimeLen] = '\0';
    }
    if (!outBuf || maxLen == 0) {
      return total;
    }
    const size_t copyLen = std::min(total, maxLen);
    std::memcpy(outBuf, rawData.constData(), copyLen);
    return copyLen;
  };
  playbackCbs.getQueueCount = [&playerService]() -> size_t {
    return playerService.getQueueService().getUpcomingQueue().size();
  };
  playbackCbs.getQueueItem = [&playerService, packTrackInfo](
                                 size_t index, PicAudioTrackInfo *outTrack,
                                 char *strBuf, size_t strBufLen) -> bool {
    const auto upcoming = playerService.getQueueService().getUpcomingQueue();
    if (!outTrack || index >= upcoming.size()) {
      return false;
    }
    packTrackInfo(upcoming[index], outTrack, strBuf, strBufLen);
    return true;
  };
  playbackCbs.playQueueIndex = [&bridge](size_t index) {
    QMetaObject::invokeMethod(
        &bridge,
        [&bridge, index]() { bridge.playQueueTrack(static_cast<int>(index)); },
        Qt::QueuedConnection);
  };
  playbackCbs.getPlaybackModes = [&bridge](uint32_t *outRepeatMode,
                                           uint32_t *outShuffleMode,
                                           uint8_t *outMuted) {
    if (outRepeatMode) {
      *outRepeatMode = static_cast<uint32_t>(bridge.repeatMode());
    }
    if (outShuffleMode) {
      *outShuffleMode = static_cast<uint32_t>(bridge.shuffleMode());
    }
    if (outMuted) {
      *outMuted = bridge.isMuted() ? 1u : 0u;
    }
  };
  playbackCbs.setRepeatMode = [&bridge](uint32_t mode) {
    QMetaObject::invokeMethod(
        &bridge,
        [&bridge, mode]() { bridge.setRepeatMode(static_cast<int>(mode)); },
        Qt::QueuedConnection);
  };
  playbackCbs.setShuffleMode = [&bridge](uint32_t mode) {
    QMetaObject::invokeMethod(
        &bridge,
        [&bridge, mode]() { bridge.setShuffleMode(static_cast<int>(mode)); },
        Qt::QueuedConnection);
  };
  playbackCbs.setMuted = [&bridge](bool muted) {
    QMetaObject::invokeMethod(
        &bridge,
        [&bridge, muted]() {
          if (bridge.isMuted() != muted) {
            bridge.toggleMute();
          }
        },
        Qt::QueuedConnection);
  };
  playbackCbs.getPositionMs = [&playerService]() {
    return playerService.getPositionMs();
  };
  playbackCbs.getDurationMs = [&playerService]() {
    return playerService.getDurationMs();
  };
  playbackCbs.getVolume = [&playerService]() {
    return playerService.getVolume();
  };
  playbackCbs.setVolume = [&bridge](float vol) {
    QMetaObject::invokeMethod(
        &bridge, [&bridge, vol]() { bridge.setVolume(vol); },
        Qt::QueuedConnection);
  };
  playbackCbs.controlPlayback = [&bridge](PicAudioPlaybackCommand cmd,
                                          uint64_t argMs) {
    QMetaObject::invokeMethod(
        &bridge,
        [&bridge, cmd, argMs]() {
          switch (cmd) {
          case PICAUDIO_CMD_PLAY:
            if (!bridge.isPlaying())
              bridge.togglePlayPause();
            break;
          case PICAUDIO_CMD_PAUSE:
            if (bridge.isPlaying())
              bridge.togglePlayPause();
            break;
          case PICAUDIO_CMD_TOGGLE_PLAY_PAUSE:
            bridge.togglePlayPause();
            break;
          case PICAUDIO_CMD_STOP:
            bridge.stop();
            break;
          case PICAUDIO_CMD_NEXT:
            bridge.nextTrack();
            break;
          case PICAUDIO_CMD_PREVIOUS:
            bridge.previousTrack();
            break;
          case PICAUDIO_CMD_SEEK:
            bridge.seek(static_cast<qint64>(argMs));
            break;
          default:
            break;
          }
        },
        Qt::QueuedConnection);
  };
  pluginManager.setPlaybackCallbacks(std::move(playbackCbs));

  pluginManager.setNavigateCallback([&bridge](int view) {
    QMetaObject::invokeMethod(
        &bridge, [&bridge, view]() { bridge.setActiveWorkspaceViewMode(view); },
        Qt::QueuedConnection);
  });
  pluginManager.setToastCallback(
      [&bridge](const QString &msg, const QString &lvl) {
        QMetaObject::invokeMethod(
            &bridge, [&bridge, msg, lvl]() { bridge.showToast(msg, lvl); },
            Qt::QueuedConnection);
      });
  pluginManager.setOpenUrlCallback([&app](const QString &url) {
    QMetaObject::invokeMethod(
        &app, [url]() { QDesktopServices::openUrl(QUrl(url)); },
        Qt::QueuedConnection);
    return true;
  });
  pluginManager.setOpenLocalPathCallback([&app](const QString &filePath) {
    QMetaObject::invokeMethod(
        &app,
        [filePath]() {
          QDesktopServices::openUrl(QUrl::fromLocalFile(filePath));
        },
        Qt::QueuedConnection);
    return true;
  });
  pluginManager.initialize(
      {appDataDir + "/plugins",
       QCoreApplication::applicationDirPath() + "/plugins",
       QCoreApplication::applicationDirPath() + "/../plugins",
       QCoreApplication::applicationDirPath() + "/../lib/picaudio/plugins",
       QCoreApplication::applicationDirPath() + "/../lib64/picaudio/plugins"});
  pluginManager.scanAndLoadPlugins();
  bridge.setPluginManager(&pluginManager);

  // Notify theme plugins on base theme change
  QObject::connect(themeLoader.get(), &adapters::ThemeLoader::themeChanged,
                   [&pluginManager, themePtr = themeLoader.get()]() {
                     pluginManager.routeBaseThemeChanged(themePtr->themeId());
                   });

  // Audio visualizer hook routing to plugins
  audioEngine->setAudioBufferCallback(
      [&pluginManager](const float *buffer, size_t frames, uint32_t sampleRate,
                       uint8_t channels) {
        pluginManager.routeAudioBuffer(buffer, frames, sampleRate, channels);
      });

  // Desktop integration (Single-instance IPC, MPRIS, Tray, Notifications)
  adapters::DesktopIntegrationManager desktop(&bridge);
  if (!checkQmlOnly &&
      !desktop.initialize(app.arguments(), QDir::currentPath())) {
    // Secondary instance forwarded arguments to primary instance; exit cleanly
    return 0;
  }

  // Play next track when current one finishes
  audioEngine->setEndOfTrackCallback([&bridge]() {
    QMetaObject::invokeMethod(&bridge, "nextTrack", Qt::QueuedConnection);
  });

  // Restore playback session according to startup action preferences
  if (!checkQmlOnly) {
    bridge.restorePlaybackSession();
  }

  // QML engine and album art provider
  QString coversDir = appDataDir + "/covers";
  QQmlApplicationEngine engine;
  auto *albumArtProvider = new AlbumArtImageProvider(metadataAdapter.get(),
                                                     dbAdapter.get(), coversDir);
  engine.addImageProvider("albumart", albumArtProvider);
  bridge.setAlbumArtProvider(albumArtProvider);
  engine.addImageProvider("artistart", new adapters::ArtistArtImageProvider(
                                           bridge.artistImageManager()));
  engine.rootContext()->setContextProperty("Theme", themeLoader.get());
  engine.rootContext()->setContextProperty("bridge", &bridge);
  engine.rootContext()->setContextProperty("desktopIntegration", &desktop);
  bridge.setQmlEngine(&engine);

  // Connect QML quit signal to application quit
  QObject::connect(&engine, &QQmlApplicationEngine::quit, &app,
                   &QCoreApplication::quit);

  // Guarantee audio stop and session save on application termination
  QObject::connect(&app, &QCoreApplication::aboutToQuit,
                   [&bridge, &audioEngine, &pluginManager]() {
                     audioEngine->stop();
                     bridge.savePlaybackSession();
                     pluginManager.unloadAllPlugins();
                   });

  QUrl url(QStringLiteral("qrc:/PlayerUI/ui_qt/qml/Main.qml"));
  if (!QFile::exists(QStringLiteral(":/PlayerUI/ui_qt/qml/Main.qml")) &&
      QFile::exists(QStringLiteral(":/qt/qml/PlayerUI/ui_qt/qml/Main.qml"))) {
    url = QUrl(QStringLiteral("qrc:/qt/qml/PlayerUI/ui_qt/qml/Main.qml"));
  }
  QObject::connect(
      &engine, &QQmlApplicationEngine::objectCreated, &app,
      [&desktop, url, checkQmlOnly](QObject *obj, const QUrl &objUrl) {
        if (!obj && url == objUrl) {
          std::cerr << "PicAudio: Failed to load QML root component: "
                    << url.toString().toStdString() << std::endl;
          QCoreApplication::exit(1);
          return;
        }
        if (checkQmlOnly && url == objUrl) {
          std::cout << "PicAudio: QML validation succeeded." << std::endl;
          QCoreApplication::exit(0);
          return;
        }
        if (auto *win = qobject_cast<QQuickWindow *>(obj)) {
          desktop.setMainWindow(win);
        }
      },
      Qt::QueuedConnection);

  engine.load(url);

  return app.exec();
}
