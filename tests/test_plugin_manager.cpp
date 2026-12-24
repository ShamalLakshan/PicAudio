#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <gtest/gtest.h>

#include "audio/BitPerfectAudioAdapter.hpp"
#include "models/LayoutModel.hpp"
#include "plugin/PluginManager.hpp"
#include "theming/ThemeLoader.hpp"
#include <picaudio/plugin/picaudio_plugin.h>

#include <archive.h>
#include <archive_entry.h>

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

bool writeTextFile(const QString &path, const QByteArray &content) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
    return false;
  }
  f.write(content);
  return true;
}

bool createZipBundle(const QString &archivePath,
                     const QMap<QString, QByteArray> &files) {
  archive *a = archive_write_new();
  if (!a)
    return false;
  archive_write_set_format_zip(a);
  if (archive_write_open_filename(a, QFile::encodeName(archivePath).constData()) !=
      ARCHIVE_OK) {
    archive_write_free(a);
    return false;
  }
  for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
    archive_entry *entry = archive_entry_new();
    archive_entry_set_pathname(entry, it.key().toUtf8().constData());
    archive_entry_set_size(entry, it.value().size());
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0644);
    archive_write_header(a, entry);
    archive_write_data(a, it.value().constData(),
                       static_cast<size_t>(it.value().size()));
    archive_entry_free(entry);
  }
  archive_write_close(a);
  archive_write_free(a);
  return true;
}

QString stageTestPluginDir(const QString &baseDir) {
  const QString buildRoot = QStringLiteral(PICAUDIO_BUILD_DIR) + "/test_plugins";
  const QString dstRoot = baseDir + "/plugins";

  // Headless pure-C plugin
  const QString headlessSrc =
      buildRoot + "/test_headless/test_headless_plugin.so";
  const QString headlessDst = dstRoot + "/test_headless";
  QDir().mkpath(headlessDst);
  QFile::copy(headlessSrc, headlessDst + "/test_headless_plugin.so");
  writeTextFile(
      headlessDst + "/plugin.json",
      R"({
        "id": "com.test.headless",
        "name": "Test Headless Plugin",
        "version": "1.0.0",
        "author": "PicAudio Tests",
        "description": "Pure C headless plugin.",
        "targetApiVersion": "2.0.0",
        "entryPoint": "test_headless_plugin.so",
        "capabilities": ["playback_events", "lyrics", "scrobbler", "metadata_enricher", "library_events", "dsp", "codec"]
      })");

  // UI popup & Theme pure-C plugin
  const QString uiSrc = buildRoot + "/test_ui_theme/test_ui_theme_plugin.so";
  const QString uiDst = dstRoot + "/test_ui_theme";
  QDir().mkpath(uiDst);
  QFile::copy(uiSrc, uiDst + "/test_ui_theme_plugin.so");
  writeTextFile(
      uiDst + "/plugin.json",
      R"({
        "id": "com.test.ui_theme",
        "name": "Test UI & Theme Plugin",
        "version": "1.0.0",
        "author": "PicAudio Tests",
        "description": "Pure C UI popup and theme plugin.",
        "targetApiVersion": "2.0.0",
        "entryPoint": "test_ui_theme_plugin.so",
        "capabilities": ["ui", "theme"]
      })");

  // Dockable Panel pure-C plugin (API v2.2)
  const QString panelSrc = buildRoot + "/test_panel/test_panel_plugin.so";
  const QString panelDst = dstRoot + "/test_panel";
  QDir().mkpath(panelDst);
  QFile::copy(panelSrc, panelDst + "/test_panel_plugin.so");
  writeTextFile(
      panelDst + "/plugin.json",
      R"({
        "id": "com.test.panel",
        "name": "Test Panel Plugin",
        "version": "1.0.0",
        "author": "PicAudio Tests",
        "description": "Pure C ABI v2.2 dockable panel test plugin.",
        "targetApiVersion": "2.2.0",
        "entryPoint": "test_panel_plugin.so",
        "capabilities": ["panel"]
      })");

  return dstRoot;
}

} // namespace

class PluginManagerTest : public ::testing::Test {
protected:
  void SetUp() override {
    m_tempDir = std::make_unique<QTemporaryDir>();
    ASSERT_TRUE(m_tempDir->isValid());
  }

  void TearDown() override { m_tempDir.reset(); }

  std::unique_ptr<QTemporaryDir> m_tempDir;
};

TEST_F(PluginManagerTest, RespectsPortableAppDataDirectory) {
  adapters::PluginManager manager;
  const QString portableDir = m_tempDir->path() + "/portable_data";
  manager.setAppDataDirectory(portableDir);
  manager.initialize();

  EXPECT_EQ(manager.getPrimaryPluginDirectory(), portableDir + "/plugins");
  EXPECT_TRUE(QDir(portableDir + "/plugins").exists());
}

TEST_F(PluginManagerTest, RejectsInvalidAndIncompatibleManifests) {
  adapters::PluginManager manager;
  writeTextFile(m_tempDir->path() + "/bad/plugin.json",
                "{\"invalid_json\": true}");
  writeTextFile(
      m_tempDir->path() + "/future/plugin.json",
      R"({
        "id": "com.test.future",
        "name": "Future",
        "version": "1.0.0",
        "author": "Test",
        "description": "Wrong API",
        "targetApiVersion": "99.0.0",
        "capabilities": ["scrobbler"]
      })");
  writeTextFile(
      m_tempDir->path() + "/traversal/plugin.json",
      R"({
        "id": "com.test.traversal",
        "name": "Evil",
        "version": "1.0.0",
        "author": "Test",
        "description": "Traversal",
        "targetApiVersion": "2.0.0",
        "entryPoint": "../../../etc/passwd",
        "capabilities": ["ui"]
      })");

  manager.setAppDataDirectory(m_tempDir->path() + "/data");
  manager.initialize({m_tempDir->path()});
  manager.scanAndLoadPlugins();

  const auto plugins = manager.getDiscoveredPlugins();
  ASSERT_EQ(plugins.size(), 2);
  for (const auto &p : plugins) {
    EXPECT_FALSE(p.loaded);
    EXPECT_FALSE(p.enabled);
    EXPECT_FALSE(p.loadError.isEmpty());
  }
}

TEST_F(PluginManagerTest, LoadsPureCHeadlessCapabilitiesAndHostApi) {
  const QString pluginsDir = stageTestPluginDir(m_tempDir->path());
  auto engine = std::make_shared<adapters::BitPerfectAudioEngine>();
  ASSERT_TRUE(engine->initialize(48000, 2));

  adapters::PluginManager manager;
  manager.setAppDataDirectory(m_tempDir->path() + "/app_data");
  manager.setAudioEngine(engine.get());
  manager.initialize({pluginsDir});
  manager.scanAndLoadPlugins();

  const auto plugins = manager.getDiscoveredPlugins();
  bool foundHeadless = false;
  for (const auto &p : plugins) {
    if (p.id == "com.test.headless") {
      foundHeadless = true;
      EXPECT_TRUE(p.loaded) << p.loadError.toStdString();
      EXPECT_FALSE(p.hasWindow);
      EXPECT_TRUE(QDir(p.dataDirectory).exists());
      EXPECT_TRUE(QDir(p.configDirectory).exists());
      EXPECT_TRUE(p.capabilities.contains("codec"));
      EXPECT_TRUE(p.capabilities.contains("dsp"));
      EXPECT_TRUE(p.capabilities.contains("scrobbler"));
    }
  }
  ASSERT_TRUE(foundHeadless);

  PicAudioTrackInfo track{};
  track.struct_size = sizeof(PicAudioTrackInfo);
  track.id = "trk1";
  track.title = "Night Drive";
  track.artist = "Test Artist";
  track.album = "Test Album";
  track.duration_ms = 180000;

  // Verify playback events, scrobbling, lyrics, metadata enricher, library events
  manager.routeTrackStarted(track);
  manager.routeTrackSeeked(12345);
  manager.routeTrackScrobbled(track, 1700000000);
  manager.routeTrackIndexed(track);
  manager.routeScanCompleted(42);

  const std::string lyrics = manager.routeFetchLyrics(track);
  EXPECT_NE(lyrics.find("Night Drive"), std::string::npos);
  EXPECT_NE(lyrics.find("Test Album"), std::string::npos);

  PicAudioMetadataOutput enriched{};
  EXPECT_TRUE(manager.routeEnrichMetadata(track, enriched));
  EXPECT_STREQ(enriched.genre, "Enriched Test Genre");
  EXPECT_EQ(enriched.year, 2026u);

  QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
  EXPECT_EQ(s.value("plugin_settings/com.test.headless/last_seek_ms").toString(),
            "12345");
  EXPECT_EQ(
      s.value("plugin_settings/com.test.headless/last_scan_total").toString(),
      "42");
  EXPECT_TRUE(s.value("plugin_settings/com.test.headless/last_scrobble")
                  .toString()
                  .contains("1700000000"));

  manager.unloadAllPlugins();
  engine->stop();
}

TEST_F(PluginManagerTest, LoadsPureCUiPopupAndThemeOverrideWithCleanup) {
  const QString pluginsDir = stageTestPluginDir(m_tempDir->path());
  adapters::ThemeLoader themeLoader;
  const QString originalAccent = themeLoader.accent();

  QString lastToast;
  adapters::PluginManager manager;
  manager.setAppDataDirectory(m_tempDir->path() + "/app_data");
  manager.setThemeLoader(&themeLoader);
  manager.setToastCallback(
      [&](const QString &msg, const QString &) { lastToast = msg; });
  manager.initialize({pluginsDir});
  manager.scanAndLoadPlugins();
  QCoreApplication::processEvents();

  // Dynamic theme override applied cleanly on GUI thread
  EXPECT_EQ(themeLoader.accent(), "#ff00aa");

  // UI popup window and dynamic custom actions
  bool foundUi = false;
  for (const auto &p : manager.getDiscoveredPlugins()) {
    if (p.id == "com.test.ui_theme") {
      foundUi = true;
      EXPECT_TRUE(p.loaded) << p.loadError.toStdString();
      EXPECT_TRUE(p.hasWindow);
      EXPECT_FALSE(p.windowVisible);
      ASSERT_EQ(p.customActions.size(), 1);
      EXPECT_EQ(p.customActions[0].id, "ping");
    }
  }
  ASSERT_TRUE(foundUi);

  EXPECT_TRUE(manager.triggerPluginAction("com.test.ui_theme", "ping"));
  EXPECT_EQ(lastToast, "pong");

  EXPECT_TRUE(manager.showPluginWindow("com.test.ui_theme"));
  EXPECT_TRUE(manager.isPluginWindowVisible("com.test.ui_theme"));
  EXPECT_TRUE(manager.hidePluginWindow("com.test.ui_theme"));
  EXPECT_FALSE(manager.isPluginWindowVisible("com.test.ui_theme"));

  // Disabling theme plugin restores base theme color automatically
  EXPECT_TRUE(manager.setPluginEnabled("com.test.ui_theme", false));
  QCoreApplication::processEvents();
  EXPECT_EQ(themeLoader.accent(), originalAccent);

  // Re-enable for clean state persistence
  QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
  s.remove("plugins/com.test.ui_theme/enabled");
  manager.unloadAllPlugins();
}

TEST_F(PluginManagerTest, InstallerRejectsUnsafeEntryPointAndWrongPlatform) {
  const QString destDir = m_tempDir->path() + "/installed";

  const QString traversalZip = m_tempDir->path() + "/traversal.paplugin";
  ASSERT_TRUE(createZipBundle(
      traversalZip,
      {{"plugin.json",
        R"({"id":"com.test.bad","name":"Bad","version":"1.0.0","targetApiVersion":"2.0.0","entryPoint":"../evil.so"})"},
       {"linux-x64/evil.so", "fake"}}));

  adapters::PluginInstallResult res;
  EXPECT_FALSE(adapters::PluginInstaller::installBundle(traversalZip, destDir, res));
  EXPECT_EQ(res.status, adapters::PluginInstallStatus::InvalidManifest);

  const QString wrongPlatformZip = m_tempDir->path() + "/wrong_os.paplugin";
  ASSERT_TRUE(createZipBundle(
      wrongPlatformZip,
      {{"plugin.json",
        R"({"id":"com.test.winonly","name":"WinOnly","version":"1.0.0","targetApiVersion":"2.0.0"})"},
#if defined(Q_OS_WIN)
       {"linux-x64/libwinonly.so", "fake"}
#else
       {"windows-x64/winonly.dll", "fake"}
#endif
      }));

  EXPECT_FALSE(
      adapters::PluginInstaller::installBundle(wrongPlatformZip, destDir, res));
  EXPECT_EQ(res.status, adapters::PluginInstallStatus::MissingLibraryBinary);
}

TEST_F(PluginManagerTest, LoadsOfficialPluginsAndTestsWebControlHttp) {
  const QString officialDir =
      qEnvironmentVariable("PICAUDIO_OFFICIAL_PLUGINS_DIR");
  if (officialDir.isEmpty() ||
      !QFile::exists(officialDir + "/web_control/web_control.so") ||
      !QFile::exists(officialDir + "/listenbrainz/listenbrainz.so") ||
      !QFile::exists(officialDir + "/lastfm/lastfm.so")) {
    GTEST_SKIP()
        << "External official plugins not specified (set PICAUDIO_OFFICIAL_PLUGINS_DIR)";
  }

  // Ensure isolated clean settings for test plugin IDs
  QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
  s.remove("plugin_settings/com.picaudio.web_control");
  s.remove("plugin_settings/com.picaudio.listenbrainz");
  s.remove("plugin_settings/com.picaudio.lastfm");
  s.setValue("plugin_settings/com.picaudio.web_control/port", "18923");
  s.setValue("plugin_settings/com.picaudio.web_control/bind_address",
             "127.0.0.1");

  int controlCalls = 0;
  float volumeSet = -1.0f;
  QString lastOpenedUrl;

  adapters::PluginManager manager;
  manager.setAppDataDirectory(m_tempDir->path() + "/app_data");
  manager.setOpenUrlCallback([&](const QString &url) {
    lastOpenedUrl = url;
    return true;
  });

  adapters::PluginPlaybackCallbacks cbs;
  cbs.getState = []() { return PICAUDIO_STATE_PLAYING; };
  cbs.getPositionMs = []() { return uint64_t{42000}; };
  cbs.getDurationMs = []() { return uint64_t{180000}; };
  cbs.getVolume = []() { return 0.75f; };
  cbs.setVolume = [&](float v) { volumeSet = v; };
  cbs.controlPlayback = [&](PicAudioPlaybackCommand, uint64_t) {
    ++controlCalls;
  };
  cbs.getQueueCount = []() { return size_t{1}; };
  cbs.getQueueItem = [](size_t idx, PicAudioTrackInfo *out, char *buf,
                        size_t len) {
    if (idx != 0 || !out || !buf || len < 64)
      return false;
    std::memset(out, 0, sizeof(*out));
    out->struct_size = sizeof(*out);
    std::memcpy(buf, "Next Song\0Artist\0", 17);
    out->title = buf;
    out->artist = buf + 10;
    out->duration_ms = 200000;
    return true;
  };
  cbs.getPlaybackModes = [](uint32_t *rep, uint32_t *shuf, uint8_t *muted) {
    if (rep)
      *rep = PICAUDIO_REPEAT_ALL;
    if (shuf)
      *shuf = PICAUDIO_SHUFFLE_TRACK;
    if (muted)
      *muted = 0;
  };
  manager.setPlaybackCallbacks(std::move(cbs));
  manager.initialize({officialDir});
  manager.scanAndLoadPlugins();

  bool foundLb = false, foundLfm = false, foundWc = false;
  for (const auto &p : manager.getDiscoveredPlugins()) {
    if (p.id == "com.picaudio.listenbrainz") {
      foundLb = p.loaded && p.hasSettings;
    } else if (p.id == "com.picaudio.lastfm") {
      foundLfm = p.loaded && p.hasSettings;
    } else if (p.id == "com.picaudio.web_control") {
      foundWc = p.loaded && p.hasSettings;
    }
  }
  EXPECT_TRUE(foundLb);
  EXPECT_TRUE(foundLfm);
  EXPECT_TRUE(foundWc);

  // Verify declarative settings schema returned
  const auto lbSettings = manager.getPluginSettings("com.picaudio.listenbrainz");
  EXPECT_GE(lbSettings.size(), 7);
  bool lbHasGuide = false, lbHasToken = false;
  for (const auto &f : lbSettings) {
    if (f.key == "setup_guide")
      lbHasGuide = true;
    if (f.key == "user_token")
      lbHasToken = true;
  }
  EXPECT_TRUE(lbHasGuide);
  EXPECT_TRUE(lbHasToken);
  bool lbHasGetTokenAction = false;
  for (const auto &p : manager.getDiscoveredPlugins()) {
    if (p.id == "com.picaudio.listenbrainz") {
      for (const auto &a : p.customActions) {
        if (a.id == "get_token")
          lbHasGetTokenAction = true;
      }
    }
  }
  EXPECT_TRUE(lbHasGetTokenAction);

  const auto lfmSettings = manager.getPluginSettings("com.picaudio.lastfm");
  EXPECT_GE(lfmSettings.size(), 7);
  const auto wcSettings = manager.getPluginSettings("com.picaudio.web_control");
  EXPECT_GE(wcSettings.size(), 7);

  // Verify web_control starts disabled with an auto-generated 6-digit PIN
  bool wcEnabledDefault = true;
  bool wcHasBindOptions = false;
  bool wcHasCustomIp = false;
  QString generatedPin;
  for (const auto &f : wcSettings) {
    if (f.key == "enabled") {
      wcEnabledDefault = (f.currentValue == "true" || f.currentValue == "1");
    } else if (f.key == "bind_address") {
      wcHasBindOptions = f.optionsCsv.contains("0.0.0.0") &&
                         f.optionsCsv.contains("127.0.0.1") &&
                         f.optionsCsv.contains("custom");
    } else if (f.key == "custom_bind_ip") {
      wcHasCustomIp = true;
    } else if (f.key == "auth_token") {
      generatedPin = f.currentValue;
    }
  }
  EXPECT_FALSE(wcEnabledDefault);
  EXPECT_TRUE(wcHasBindOptions);
  EXPECT_TRUE(wcHasCustomIp);
  EXPECT_EQ(generatedPin.size(), 6);
  for (QChar ch : generatedPin) {
    EXPECT_TRUE(ch.isDigit());
  }

  // Enable server with cleared PIN for unauthenticated route checks
  ASSERT_TRUE(manager.setPluginSetting("com.picaudio.web_control", "auth_token",
                                       ""));
  ASSERT_TRUE(
      manager.setPluginSetting("com.picaudio.web_control", "enabled", "true"));

#if !defined(_WIN32)
  auto sendHttp = [](const std::string &req) -> std::string {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
      return {};
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(18923);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
      ::close(fd);
      return {};
    }
    ::send(fd, req.data(), req.size(), 0);
    std::string resp;
    char buf[4096];
    ssize_t n;
    while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
      resp.append(buf, static_cast<size_t>(n));
    }
    ::close(fd);
    return resp;
  };

  const std::string statusResp =
      sendHttp("GET /api/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
  EXPECT_NE(statusResp.find("200 OK"), std::string::npos);
  EXPECT_NE(statusResp.find("\"positionMs\":42000"), std::string::npos);
  EXPECT_NE(statusResp.find("\"repeatMode\":1"), std::string::npos);

  const std::string queueResp =
      sendHttp("GET /api/queue HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
  EXPECT_NE(queueResp.find("Next Song"), std::string::npos);

  const std::string ctrlBody = "{\"action\":\"next\"}";
  const std::string ctrlResp =
      sendHttp("POST /api/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
               "Content-Length: " +
               std::to_string(ctrlBody.size()) + "\r\n\r\n" + ctrlBody);
  EXPECT_NE(ctrlResp.find("200 OK"), std::string::npos);
  EXPECT_EQ(controlCalls, 1);

  const std::string volBody = "{\"volume\":0.4}";
  const std::string volResp =
      sendHttp("POST /api/volume HTTP/1.1\r\nHost: 127.0.0.1\r\n"
               "Content-Length: " +
               std::to_string(volBody.size()) + "\r\n\r\n" + volBody);
  EXPECT_NE(volResp.find("200 OK"), std::string::npos);
  EXPECT_NEAR(volumeSet, 0.4f, 0.01f);

  // Enable PIN auth dynamically and verify 401, header auth, session login/logout, and lockout
  ASSERT_TRUE(manager.setPluginSetting("com.picaudio.web_control", "auth_token",
                                       "123456"));
  const std::string unauthResp =
      sendHttp("GET /api/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
  EXPECT_NE(unauthResp.find("401 Unauthorized"), std::string::npos);

  const std::string authResp =
      sendHttp("GET /api/status HTTP/1.1\r\nHost: 127.0.0.1\r\n"
               "X-PicAudio-Token: 123456\r\n\r\n");
  EXPECT_NE(authResp.find("200 OK"), std::string::npos);

  const std::string loginBody = "{\"pin\":\"123456\"}";
  const std::string loginResp =
      sendHttp("POST /api/auth HTTP/1.1\r\nHost: 127.0.0.1\r\n"
               "Content-Length: " +
               std::to_string(loginBody.size()) + "\r\n\r\n" + loginBody);
  EXPECT_NE(loginResp.find("200 OK"), std::string::npos);
  const size_t cookiePos = loginResp.find("picaudio_session=");
  ASSERT_NE(cookiePos, std::string::npos);
  const size_t cookieEnd = loginResp.find(';', cookiePos);
  const std::string cookiePair =
      loginResp.substr(cookiePos, cookieEnd - cookiePos);

  const std::string cookieStatus =
      sendHttp("GET /api/status HTTP/1.1\r\nHost: 127.0.0.1\r\nCookie: " +
               cookiePair + "\r\n\r\n");
  EXPECT_NE(cookieStatus.find("200 OK"), std::string::npos);

  const std::string logoutResp =
      sendHttp("POST /api/logout HTTP/1.1\r\nHost: 127.0.0.1\r\nCookie: " +
               cookiePair + "\r\n\r\n");
  EXPECT_NE(logoutResp.find("200 OK"), std::string::npos);

  const std::string afterLogout =
      sendHttp("GET /api/status HTTP/1.1\r\nHost: 127.0.0.1\r\nCookie: " +
               cookiePair + "\r\n\r\n");
  EXPECT_NE(afterLogout.find("401 Unauthorized"), std::string::npos);

  const std::string badBody = "{\"pin\":\"000000\"}";
  for (int i = 0; i < 4; ++i) {
    const std::string badResp =
        sendHttp("POST /api/auth HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                 "Content-Length: " +
                 std::to_string(badBody.size()) + "\r\n\r\n" + badBody);
    EXPECT_NE(badResp.find("401 Unauthorized"), std::string::npos);
  }
  const std::string lockoutResp =
      sendHttp("POST /api/auth HTTP/1.1\r\nHost: 127.0.0.1\r\n"
               "Content-Length: " +
               std::to_string(badBody.size()) + "\r\n\r\n" + badBody);
  EXPECT_NE(lockoutResp.find("429 Too Many Requests"), std::string::npos);

  // Disabling server closes listener cleanly
  ASSERT_TRUE(
      manager.setPluginSetting("com.picaudio.web_control", "enabled", "false"));
  const std::string disabledResp =
      sendHttp("GET /api/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
  EXPECT_TRUE(disabledResp.empty());
#endif

  manager.unloadAllPlugins();
  s.remove("plugin_settings/com.picaudio.web_control");
  s.remove("plugin_settings/com.picaudio.listenbrainz");
  s.remove("plugin_settings/com.picaudio.lastfm");
}

TEST_F(PluginManagerTest, LoadsPureCPanelPluginAndValidatesLocalPaths) {
  const QString pluginsDir = stageTestPluginDir(m_tempDir->path());
  const QString allowedPdf = m_tempDir->path() + "/booklet.pdf";
  const QString blockedScript = m_tempDir->path() + "/evil.sh";
  ASSERT_TRUE(writeTextFile(allowedPdf, "%PDF-1.4\n"));
  ASSERT_TRUE(writeTextFile(blockedScript, "#!/bin/sh\n"));

  QString openedPath;
  QString lastToast;
  QString lastUpdatedPlugin;
  QString lastUpdatedPanel;

  adapters::PluginManager manager;
  manager.setAppDataDirectory(m_tempDir->path() + "/app_data");
  manager.setToastCallback(
      [&](const QString &msg, const QString &) { lastToast = msg; });
  manager.setOpenLocalPathCallback([&](const QString &path) {
    openedPath = path;
    return true;
  });
  QObject::connect(&manager, &adapters::PluginManager::pluginPanelUpdated,
                   &manager, [&](const QString &pid, const QString &panelId) {
                     lastUpdatedPlugin = pid;
                     lastUpdatedPanel = panelId;
                   });

  manager.initialize({pluginsDir});
  manager.scanAndLoadPlugins();

  // Verify panel metadata and refresh clamp (>= 250ms)
  const auto panels = manager.getAllPluginPanels();
  ASSERT_EQ(panels.size(), 1);
  EXPECT_EQ(panels[0].pluginId, "com.test.panel");
  EXPECT_EQ(panels[0].panelId, "test_panel");
  EXPECT_EQ(panels[0].elementId, "plugin:com.test.panel:test_panel");
  EXPECT_EQ(panels[0].title, "Test Dock Panel");
  EXPECT_EQ(panels[0].preferredRefreshMs, 250u);

  // Verify flat node tree & acyclic parent_index guard (99 -> -1)
  auto nodes = manager.renderPluginPanel("com.test.panel", "test_panel");
  ASSERT_EQ(nodes.size(), 6);
  EXPECT_EQ(nodes[0].type, PICAUDIO_PANEL_NODE_TABS);
  EXPECT_EQ(nodes[1].type, PICAUDIO_PANEL_NODE_IMAGE);
  EXPECT_EQ(nodes[1].value, "picaudio://current_artwork");
  EXPECT_EQ(nodes[3].parentIndex, 2);
  EXPECT_EQ(nodes[5].parentIndex, -1);
  EXPECT_EQ(nodes[5].label, "Scans Tab");

  // Verify TAB_CHANGED event + queued notify_panel_updated
  manager.dispatchPluginPanelEvent("com.test.panel", "test_panel",
                                   PICAUDIO_PANEL_EVENT_TAB_CHANGED,
                                   "main_tabs", 1);
  QCoreApplication::processEvents();
  EXPECT_EQ(lastUpdatedPlugin, "com.test.panel");
  EXPECT_EQ(lastUpdatedPanel, "test_panel");

  nodes = manager.renderPluginPanel("com.test.panel", "test_panel");
  ASSERT_EQ(nodes.size(), 6);
  EXPECT_EQ(nodes[5].label, "Booklet Tab");

  // Verify optional CPU RGBA8888 canvas frame rendering (v2.2.0)
  const QImage canvasFrame = manager.renderPluginPanelFrame(
      "com.test.panel", "test_panel", "viz_canvas", 16, 8);
  ASSERT_FALSE(canvasFrame.isNull());
  EXPECT_EQ(canvasFrame.width(), 16);
  EXPECT_EQ(canvasFrame.height(), 8);
  const QColor px = canvasFrame.pixelColor(0, 0);
  EXPECT_EQ(px.red(), 0x12);
  EXPECT_EQ(px.green(), 0x34);
  EXPECT_EQ(px.blue(), 0x56);
  EXPECT_EQ(px.alpha(), 0xFF);

  // Verify open_local_path allowlist allows .pdf and blocks .sh / missing files
  manager.dispatchPluginPanelEvent("com.test.panel", "test_panel",
                                   PICAUDIO_PANEL_EVENT_CLICK, "open_file", 0,
                                   allowedPdf);
  EXPECT_EQ(openedPath, QFileInfo(allowedPdf).canonicalFilePath());

  openedPath.clear();
  manager.dispatchPluginPanelEvent("com.test.panel", "test_panel",
                                   PICAUDIO_PANEL_EVENT_CLICK, "open_blocked",
                                   0, blockedScript);
  EXPECT_TRUE(openedPath.isEmpty());
  EXPECT_FALSE(lastToast.isEmpty());

  // Verify LayoutModel dynamic registration preserves slot across disable/enable
  LayoutModel layout;
  QVariantMap desc;
  desc["elementId"] = panels[0].elementId;
  desc["pluginId"] = panels[0].pluginId;
  desc["panelId"] = panels[0].panelId;
  desc["title"] = panels[0].title;
  desc["description"] = panels[0].description;
  desc["defaultZoneId"] = panels[0].defaultZoneId;

  layout.syncPluginElements({desc});
  EXPECT_TRUE(layout.isElementAvailable(panels[0].elementId));
  layout.assignElement(panels[0].elementId, "rightSidebar");
  EXPECT_TRUE(layout.hasElement("rightSidebar", panels[0].elementId));

  // Unload / disable plugin: slot stays docked, marked unavailable
  layout.syncPluginElements({});
  EXPECT_TRUE(layout.hasElement("rightSidebar", panels[0].elementId));
  EXPECT_FALSE(layout.isElementAvailable(panels[0].elementId));

  // Reload plugin: slot becomes available again with metadata intact
  layout.syncPluginElements({desc});
  EXPECT_TRUE(layout.hasElement("rightSidebar", panels[0].elementId));
  EXPECT_TRUE(layout.isElementAvailable(panels[0].elementId));

  manager.unloadAllPlugins();
}
