#include "PluginManager.hpp"
#include "audio/BitPerfectAudioAdapter.hpp"
#include "theming/ThemeLoader.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QProcessEnvironment>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>
#include <cstring>

namespace adapters {

namespace {

size_t copyUtf8ToBuffer(const QString &value, char *outBuf, size_t maxLen) {
  const QByteArray utf8 = value.toUtf8();
  const size_t needed = static_cast<size_t>(utf8.size());
  if (!outBuf || maxLen == 0) {
    return needed;
  }
  const size_t copyLen = std::min(needed, maxLen - 1);
  if (copyLen > 0) {
    std::memcpy(outBuf, utf8.constData(), copyLen);
  }
  outBuf[copyLen] = '\0';
  return copyLen;
}

template <typename VtableT>
const VtableT *checkedVtable(const void *raw) {
  if (!raw) {
    return nullptr;
  }
  const auto *vt = static_cast<const VtableT *>(raw);
  if (vt->struct_size < sizeof(uint32_t)) {
    return nullptr;
  }
  return vt;
}

} // namespace

PluginManager::PluginManager(QObject *parent) : QObject(parent) {
  QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
  m_activeVisualizerId =
      s.value(QStringLiteral("plugins/activeVisualizerId"), QString())
          .toString();
}

PluginManager::~PluginManager() { unloadAllPlugins(); }

void PluginManager::setAppDataDirectory(const QString &appDataDir) {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  m_appDataDir = appDataDir.trimmed();
}

QString PluginManager::getPrimaryPluginDirectory() const {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  if (!m_appDataDir.isEmpty()) {
    return m_appDataDir + QStringLiteral("/plugins");
  }
  const QString envDataDir =
      QProcessEnvironment::systemEnvironment().value(
          QStringLiteral("PICAUDIO_DATA_DIR"));
  if (!envDataDir.trimmed().isEmpty()) {
    return envDataDir.trimmed() + QStringLiteral("/plugins");
  }
  return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
         QStringLiteral("/plugins");
}

void PluginManager::initialize(const QStringList &extraSearchPaths) {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  m_searchPaths.clear();

  for (const auto &path : extraSearchPaths) {
    if (!path.trimmed().isEmpty() && !m_searchPaths.contains(path)) {
      m_searchPaths.append(path);
    }
  }

  const auto envPath = QProcessEnvironment::systemEnvironment().value(
      QStringLiteral("PICAUDIO_PLUGIN_DIR"));
  if (!envPath.trimmed().isEmpty() && !m_searchPaths.contains(envPath)) {
    m_searchPaths.append(envPath);
  }

  const QString primaryDir = getPrimaryPluginDirectory();
  if (!m_searchPaths.contains(primaryDir)) {
    m_searchPaths.append(primaryDir);
  }

  const QString appDirPlugins =
      QCoreApplication::applicationDirPath() + QStringLiteral("/plugins");
  if (!m_searchPaths.contains(appDirPlugins)) {
    m_searchPaths.append(appDirPlugins);
  }

  const QString localSharePicAudio =
      QDir::homePath() + QStringLiteral("/.local/share/PicAudio/plugins");
  if (!m_searchPaths.contains(localSharePicAudio)) {
    m_searchPaths.append(localSharePicAudio);
  }

  QDir().mkpath(primaryDir);
  PluginInstaller::processPendingRemovals(primaryDir);
}

QStringList PluginManager::getPluginDirectories() const {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  return m_searchPaths;
}

bool PluginManager::validateApiVersion(const QString &targetVersion,
                                       QString &outError) {
  const QStringList parts = targetVersion.split(QLatin1Char('.'));
  if (parts.isEmpty()) {
    outError = QStringLiteral("Malformed targetApiVersion string.");
    return false;
  }

  bool ok = false;
  const int major = parts[0].toInt(&ok);
  if (!ok) {
    outError = QStringLiteral("Invalid API major version number.");
    return false;
  }

  if (major != PICAUDIO_PLUGIN_API_VERSION_MAJOR) {
    outError = QStringLiteral("Incompatible SDK API major version: plugin "
                              "targets v%1, host supports v%2")
                   .arg(major)
                   .arg(PICAUDIO_PLUGIN_API_VERSION_MAJOR);
    return false;
  }

  return true;
}

bool PluginManager::parseManifest(const QString &manifestPath,
                                  PluginInfo &info) {
  QFile file(manifestPath);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    info.loadError = QStringLiteral("Failed to open plugin.json: %1")
                         .arg(file.errorString());
    return false;
  }

  QJsonParseError parseError;
  const QJsonDocument doc =
      QJsonDocument::fromJson(file.readAll(), &parseError);
  if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
    info.loadError =
        QStringLiteral("JSON syntax error: %1").arg(parseError.errorString());
    return false;
  }

  const QJsonObject obj = doc.object();
  info.id = obj.value(QStringLiteral("id")).toString().trimmed();
  info.name = obj.value(QStringLiteral("name")).toString().trimmed();
  info.version = obj.value(QStringLiteral("version")).toString().trimmed();
  info.author = obj.value(QStringLiteral("author")).toString().trimmed();
  info.description =
      obj.value(QStringLiteral("description")).toString().trimmed();
  info.homepage = obj.value(QStringLiteral("homepage")).toString().trimmed();
  info.targetApiVersion =
      obj.value(QStringLiteral("targetApiVersion")).toString().trimmed();
  info.entryPoint =
      obj.value(QStringLiteral("entryPoint")).toString().trimmed();
  info.minHostVersion =
      obj.value(QStringLiteral("minHostVersion")).toString().trimmed();

  if (info.id.isEmpty() || info.name.isEmpty() || info.version.isEmpty() ||
      info.targetApiVersion.isEmpty()) {
    info.loadError = QStringLiteral("Missing required manifest fields (id, "
                                    "name, version, targetApiVersion)");
    return false;
  }

  if (!info.entryPoint.isEmpty() &&
      !PluginInstaller::isSafeRelativePath(info.entryPoint)) {
    info.loadError =
        QStringLiteral("Unsafe entryPoint path in plugin.json: %1")
            .arg(info.entryPoint);
    return false;
  }

  info.capabilities.clear();
  const QJsonArray caps = obj.value(QStringLiteral("capabilities")).toArray();
  for (const auto &capVal : caps) {
    const QString cap = capVal.toString().trimmed().toLower();
    if (!cap.isEmpty() && !info.capabilities.contains(cap)) {
      info.capabilities.append(cap);
    }
  }

  info.customActions.clear();
  if (obj.contains(QStringLiteral("actions")) &&
      obj.value(QStringLiteral("actions")).isArray()) {
    const QJsonArray actionsArr =
        obj.value(QStringLiteral("actions")).toArray();
    for (const auto &actVal : actionsArr) {
      if (!actVal.isObject()) {
        continue;
      }
      const QJsonObject actObj = actVal.toObject();
      PluginCustomAction act;
      act.id = actObj.value(QStringLiteral("id")).toString().trimmed();
      act.label = actObj.value(QStringLiteral("label")).toString().trimmed();
      act.tooltip =
          actObj.value(QStringLiteral("tooltip")).toString().trimmed();
      act.iconName =
          actObj.value(QStringLiteral("iconName")).toString().trimmed();
      act.isPrimary = actObj.value(QStringLiteral("isPrimary")).toBool(false);
      if (!act.id.isEmpty() && !act.label.isEmpty()) {
        info.customActions.append(act);
      }
    }
  }

  QString apiErr;
  if (!validateApiVersion(info.targetApiVersion, apiErr)) {
    info.loadError = apiErr;
    return false;
  }

  return true;
}

void PluginManager::buildHostApi(LoadedPluginRecord &record) {
  const QString baseDataDir =
      m_appDataDir.isEmpty()
          ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
          : m_appDataDir;
  const QString baseConfigDir =
      QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);

  const QString dataDir =
      baseDataDir + QStringLiteral("/plugin_data/") + record.info.id;
  const QString configDir =
      baseConfigDir + QStringLiteral("/plugins/") + record.info.id;
  QDir().mkpath(dataDir);
  QDir().mkpath(configDir);

  record.info.dataDirectory = dataDir;
  record.info.configDirectory = configDir;

  record.hostContext = std::make_unique<HostContext>();
  record.hostContext->manager = this;
  record.hostContext->pluginId = record.info.id;
  record.hostContext->dataDir = dataDir;
  record.hostContext->configDir = configDir;

  PicAudioHostApi api{};
  api.struct_size = sizeof(PicAudioHostApi);
  api.api_version = PICAUDIO_PLUGIN_API_VERSION;
  static const QByteArray hostVer =
      QCoreApplication::applicationVersion().isEmpty()
          ? QByteArray("0.1.0")
          : QCoreApplication::applicationVersion().toUtf8();
  static const QByteArray platTag = PluginInstaller::currentPlatformTag().toUtf8();
  api.host_version = hostVer.constData();
  api.platform_tag = platTag.constData();
  api.host_context = record.hostContext.get();

  api.log = &PluginManager::hostLog;
  api.get_data_dir = &PluginManager::hostGetDataDir;
  api.get_config_dir = &PluginManager::hostGetConfigDir;
  api.get_setting = &PluginManager::hostGetSetting;
  api.set_setting = &PluginManager::hostSetSetting;
  api.remove_setting = &PluginManager::hostRemoveSetting;
  api.invoke_on_main_thread = &PluginManager::hostInvokeOnMainThread;
  api.navigate_to_view = &PluginManager::hostNavigateToView;
  api.show_toast = &PluginManager::hostShowToast;
  api.refresh_plugins_ui = &PluginManager::hostRefreshPluginsUi;
  api.get_theme_token = &PluginManager::hostGetThemeToken;
  api.set_theme_overrides = &PluginManager::hostSetThemeOverrides;
  api.clear_theme_overrides = &PluginManager::hostClearThemeOverrides;
  api.get_playback_state = &PluginManager::hostGetPlaybackState;
  api.get_current_track = &PluginManager::hostGetCurrentTrack;
  api.get_position_ms = &PluginManager::hostGetPositionMs;
  api.get_duration_ms = &PluginManager::hostGetDurationMs;
  api.get_volume = &PluginManager::hostGetVolume;
  api.set_volume = &PluginManager::hostSetVolume;
  api.control_playback = &PluginManager::hostControlPlayback;
  api.open_url = &PluginManager::hostOpenUrl;
  api.get_track_artwork = &PluginManager::hostGetTrackArtwork;
  api.get_queue_count = &PluginManager::hostGetQueueCount;
  api.get_queue_item = &PluginManager::hostGetQueueItem;
  api.play_queue_index = &PluginManager::hostPlayQueueIndex;
  api.get_playback_modes = &PluginManager::hostGetPlaybackModes;
  api.set_repeat_mode = &PluginManager::hostSetRepeatMode;
  api.set_shuffle_mode = &PluginManager::hostSetShuffleMode;
  api.set_muted = &PluginManager::hostSetMuted;

  record.hostApi = api;
}

void PluginManager::queryCapabilityInterfaces(LoadedPluginRecord &record) {
  if (!record.descriptor || !record.descriptor->get_interface ||
      !record.handle) {
    return;
  }

  const uint32_t caps = record.descriptor->info.capabilities;
  auto getIf = [&](uint32_t flag) -> const void * {
    return record.descriptor->get_interface(record.handle, flag);
  };

  if (caps & PICAUDIO_CAP_PLAYBACK_EVENTS) {
    record.playbackVtable =
        checkedVtable<PicAudioPlaybackEventsVtable>(getIf(PICAUDIO_CAP_PLAYBACK_EVENTS));
  }
  if (caps & PICAUDIO_CAP_LYRICS) {
    record.lyricsVtable =
        checkedVtable<PicAudioLyricsVtable>(getIf(PICAUDIO_CAP_LYRICS));
  }
  if (caps & PICAUDIO_CAP_SCROBBLER) {
    record.scrobblerVtable =
        checkedVtable<PicAudioScrobblerVtable>(getIf(PICAUDIO_CAP_SCROBBLER));
  }
  if (caps & PICAUDIO_CAP_METADATA_ENRICHER) {
    record.metadataVtable =
        checkedVtable<PicAudioMetadataVtable>(getIf(PICAUDIO_CAP_METADATA_ENRICHER));
  }
  if (caps & PICAUDIO_CAP_LIBRARY_EVENTS) {
    record.libraryEventsVtable =
        checkedVtable<PicAudioLibraryEventsVtable>(getIf(PICAUDIO_CAP_LIBRARY_EVENTS));
  }
  if (caps & PICAUDIO_CAP_DSP) {
    record.dspVtable =
        checkedVtable<PicAudioDspVtable>(getIf(PICAUDIO_CAP_DSP));
    if (record.dspVtable && m_audioEngine) {
      if (m_audioEngine->registerPluginDsp(record.handle, record.dspVtable) &&
          record.dspVtable->dsp_id) {
        record.registeredDspId = QString::fromUtf8(record.dspVtable->dsp_id);
      }
    }
  }
  if (caps & PICAUDIO_CAP_VISUALIZER) {
    record.visualizerVtable =
        checkedVtable<PicAudioVisualizerVtable>(getIf(PICAUDIO_CAP_VISUALIZER));
  }
  if (caps & PICAUDIO_CAP_THEME) {
    record.themeVtable =
        checkedVtable<PicAudioThemeVtable>(getIf(PICAUDIO_CAP_THEME));
    if (record.themeVtable && record.themeVtable->get_theme_overrides) {
      PicAudioColorToken buf[64]{};
      const size_t n =
          record.themeVtable->get_theme_overrides(record.handle, buf, 64);
      if (n > 0) {
        QMap<QString, QString> overrides;
        for (size_t i = 0; i < std::min<size_t>(n, 64); ++i) {
          if (buf[i].key && buf[i].hex_color) {
            overrides.insert(QString::fromUtf8(buf[i].key),
                             QString::fromUtf8(buf[i].hex_color));
          }
        }
        setPluginThemeOverridesInternal(record.info.id, overrides);
      }
    }
  }
  if (caps & PICAUDIO_CAP_UI) {
    record.uiVtable = checkedVtable<PicAudioUiVtable>(getIf(PICAUDIO_CAP_UI));
    refreshPluginUiMetadata(record);
  }
  if (caps & PICAUDIO_CAP_CODEC) {
    record.codecVtable =
        checkedVtable<PicAudioCodecVtable>(getIf(PICAUDIO_CAP_CODEC));
    if (record.codecVtable && m_audioEngine) {
      const QString codecId =
          record.codecVtable->codec_name && record.codecVtable->codec_name[0]
              ? QString::fromUtf8(record.codecVtable->codec_name)
              : record.info.id;
      if (m_audioEngine->registerPluginCodec(codecId.toStdString(),
                                             record.handle,
                                             record.codecVtable)) {
        record.registeredCodecId = codecId;
      }
    }
  }
  if (caps & PICAUDIO_CAP_SETTINGS) {
    record.settingsVtable =
        checkedVtable<PicAudioSettingsVtable>(getIf(PICAUDIO_CAP_SETTINGS));
    record.info.hasSettings =
        (record.settingsVtable && record.settingsVtable->get_fields &&
         record.settingsVtable->get_fields(record.handle, nullptr, 0) > 0);
  }
}

void PluginManager::refreshPluginUiMetadata(LoadedPluginRecord &record) {
  if (!record.uiVtable || !record.handle) {
    record.info.hasWindow = false;
    record.info.windowVisible = false;
    return;
  }

  record.info.hasWindow =
      record.uiVtable->has_window &&
      record.uiVtable->has_window(record.handle) != 0;
  record.info.windowVisible =
      record.uiVtable->is_window_visible &&
      record.uiVtable->is_window_visible(record.handle) != 0;

  if (!record.uiVtable->get_custom_actions) {
    return;
  }

  const size_t count =
      record.uiVtable->get_custom_actions(record.handle, nullptr, 0);
  if (count == 0) {
    return;
  }

  std::vector<PicAudioCustomAction> actions(count);
  for (auto &a : actions) {
    a.struct_size = sizeof(PicAudioCustomAction);
  }
  const size_t populated = record.uiVtable->get_custom_actions(
      record.handle, actions.data(), actions.size());

  for (size_t i = 0; i < std::min(populated, actions.size()); ++i) {
    if (!actions[i].id || !actions[i].label) {
      continue;
    }
    PluginCustomAction act;
    act.id = QString::fromUtf8(actions[i].id);
    act.label = QString::fromUtf8(actions[i].label);
    act.tooltip = actions[i].tooltip ? QString::fromUtf8(actions[i].tooltip)
                                     : QString();
    act.iconName = actions[i].icon_name
                       ? QString::fromUtf8(actions[i].icon_name)
                       : QString();
    act.isPrimary = (actions[i].is_primary != 0);

    auto it = std::find_if(
        record.info.customActions.begin(), record.info.customActions.end(),
        [&](const PluginCustomAction &existing) {
          return existing.id == act.id;
        });
    if (it != record.info.customActions.end()) {
      *it = act;
    } else {
      record.info.customActions.append(act);
    }
  }
}

void PluginManager::discoverInDirectory(const QString &dirPath) {
  QDir dir(dirPath);
  if (!dir.exists()) {
    return;
  }

  const QFileInfoList entries =
      dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable);
  for (const auto &entry : entries) {
    const QString subDirPath = entry.absoluteFilePath();
    const QString manifestPath = subDirPath + QStringLiteral("/plugin.json");
    if (!QFile::exists(manifestPath)) {
      continue;
    }

    PluginInfo info;
    info.directory = subDirPath;

    const bool parsed = parseManifest(manifestPath, info);
    if (!parsed && info.id.isEmpty()) {
      continue;
    }

    auto existingIt = std::find_if(
        m_plugins.begin(), m_plugins.end(),
        [&](const std::shared_ptr<LoadedPluginRecord> &r) {
          return r && r->info.id == info.id;
        });
    if (existingIt != m_plugins.end()) {
      continue;
    }

    QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
    const QString settingKey =
        QStringLiteral("plugins/%1/enabled").arg(info.id);
    info.enabled = s.value(settingKey, true).toBool();
    info.libraryPath =
        PluginInstaller::findPluginBinary(subDirPath, info.entryPoint, info.id);
    info.isPendingRemoval = PluginInstaller::isPendingRemoval(info.id);

    auto record = std::make_shared<LoadedPluginRecord>();
    record->info = info;

    if (record->info.isPendingRemoval) {
      record->info.enabled = false;
      record->info.loadError = QStringLiteral("Pending removal on restart.");
    } else if (!parsed) {
      record->info.enabled = false;
    } else if (info.libraryPath.isEmpty() || !QFile::exists(info.libraryPath)) {
      record->info.loadError =
          QStringLiteral("Dynamic library file not found in plugin folder.");
    } else if (record->info.enabled) {
      loadPluginFromRecord(*record);
    }

    m_plugins.push_back(std::move(record));
  }
}

bool PluginManager::loadPluginFromRecord(LoadedPluginRecord &record) {
  if (record.info.libraryPath.isEmpty() ||
      !QFile::exists(record.info.libraryPath)) {
    record.info.loadError = QStringLiteral("Plugin library file missing.");
    record.info.loaded = false;
    return false;
  }

  auto lib = std::make_unique<QLibrary>(record.info.libraryPath);
  if (!lib->load()) {
    record.info.loadError =
        QStringLiteral("Dynamic load failed: %1").arg(lib->errorString());
    record.info.loaded = false;
    return false;
  }

  auto entryFunc = reinterpret_cast<PicAudioPluginEntryFunc>(
      lib->resolve(PICAUDIO_PLUGIN_ENTRY_SYMBOL));
  if (!entryFunc) {
    record.info.loadError = QStringLiteral(
        "Failed to resolve 'picaudio_plugin_entry' C ABI symbol.");
    lib->unload();
    record.info.loaded = false;
    return false;
  }

  const PicAudioPluginDescriptor *desc = entryFunc();
  if (!desc || desc->struct_size < sizeof(PicAudioPluginDescriptor) ||
      !desc->create) {
    record.info.loadError =
        QStringLiteral("Invalid or incomplete PicAudioPluginDescriptor.");
    lib->unload();
    record.info.loaded = false;
    return false;
  }

  const uint32_t descMajor = (desc->api_version >> 16) & 0xFFu;
  if (descMajor != PICAUDIO_PLUGIN_API_VERSION_MAJOR) {
    record.info.loadError =
        QStringLiteral("Incompatible C ABI major version: plugin targets v%1, "
                       "host supports v%2")
            .arg(descMajor)
            .arg(PICAUDIO_PLUGIN_API_VERSION_MAJOR);
    lib->unload();
    record.info.loaded = false;
    return false;
  }

  buildHostApi(record);

  PicAudioPluginHandle handle = desc->create(&record.hostApi);
  if (!handle) {
    record.info.loadError =
        QStringLiteral("Plugin create() failed and returned null.");
    lib->unload();
    record.info.loaded = false;
    return false;
  }

  record.library = std::move(lib);
  record.descriptor = desc;
  record.handle = handle;
  record.info.loaded = true;
  record.info.loadError.clear();

  // Sync authoritative capability flags if manifest omitted any
  const uint32_t caps = desc->info.capabilities;
  auto ensureCap = [&](uint32_t flag, const char *name) {
    const QString qName = QString::fromLatin1(name);
    if ((caps & flag) && !record.info.capabilities.contains(qName)) {
      record.info.capabilities.append(qName);
    }
  };
  ensureCap(PICAUDIO_CAP_PLAYBACK_EVENTS, "playback_events");
  ensureCap(PICAUDIO_CAP_LYRICS, "lyrics");
  ensureCap(PICAUDIO_CAP_SCROBBLER, "scrobbler");
  ensureCap(PICAUDIO_CAP_METADATA_ENRICHER, "metadata_enricher");
  ensureCap(PICAUDIO_CAP_LIBRARY_EVENTS, "library_events");
  ensureCap(PICAUDIO_CAP_DSP, "dsp");
  ensureCap(PICAUDIO_CAP_VISUALIZER, "visualizer");
  ensureCap(PICAUDIO_CAP_THEME, "theme");
  ensureCap(PICAUDIO_CAP_UI, "ui");
  ensureCap(PICAUDIO_CAP_CODEC, "codec");
  ensureCap(PICAUDIO_CAP_SETTINGS, "settings");

  queryCapabilityInterfaces(record);

  if (desc->start) {
    desc->start(handle);
    record.started = true;
  }

  return true;
}

void PluginManager::unloadPluginRecord(LoadedPluginRecord &record) {
  if (!record.registeredDspId.isEmpty() && m_audioEngine) {
    m_audioEngine->unregisterPluginDsp(record.registeredDspId.toStdString());
    record.registeredDspId.clear();
  }
  if (!record.registeredCodecId.isEmpty() && m_audioEngine) {
    m_audioEngine->unregisterPluginCodec(
        record.registeredCodecId.toStdString());
    record.registeredCodecId.clear();
  }

  if (record.themeVtable) {
    clearPluginThemeOverridesInternal(record.info.id);
  }

  if (record.handle && record.descriptor) {
    if (record.started && record.descriptor->stop) {
      record.descriptor->stop(record.handle);
      record.started = false;
    }
    if (record.descriptor->destroy) {
      record.descriptor->destroy(record.handle);
    }
    record.handle = nullptr;
  }

  record.descriptor = nullptr;
  record.playbackVtable = nullptr;
  record.lyricsVtable = nullptr;
  record.scrobblerVtable = nullptr;
  record.metadataVtable = nullptr;
  record.libraryEventsVtable = nullptr;
  record.dspVtable = nullptr;
  record.visualizerVtable = nullptr;
  record.themeVtable = nullptr;
  record.uiVtable = nullptr;
  record.codecVtable = nullptr;
  record.settingsVtable = nullptr;
  record.hostContext.reset();
  record.info.hasSettings = false;
  record.info.hasWindow = false;
  record.info.windowVisible = false;

  if (record.library) {
    record.library->unload();
    record.library.reset();
  }

  record.info.loaded = false;
}

void PluginManager::unloadAllPlugins() {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  for (auto &record : m_plugins) {
    if (record) {
      unloadPluginRecord(*record);
    }
  }
  m_plugins.clear();
  m_themeOverridesByPlugin.clear();
}

void PluginManager::scanAndLoadPlugins() {
  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    for (const auto &path : m_searchPaths) {
      discoverInDirectory(path);
    }
  }
  emit pluginsChanged();
}

std::vector<std::shared_ptr<PluginManager::LoadedPluginRecord>>
PluginManager::snapshotLoadedPlugins() const {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  std::vector<std::shared_ptr<LoadedPluginRecord>> snap;
  snap.reserve(m_plugins.size());
  for (const auto &r : m_plugins) {
    if (r && r->info.loaded && r->info.enabled) {
      snap.push_back(r);
    }
  }
  return snap;
}

std::shared_ptr<PluginManager::LoadedPluginRecord>
PluginManager::findPluginRecord(const QString &pluginId) const {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  for (const auto &r : m_plugins) {
    if (r && r->info.id == pluginId) {
      return r;
    }
  }
  return nullptr;
}

QVector<PluginInfo> PluginManager::getDiscoveredPlugins() const {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  QVector<PluginInfo> result;
  result.reserve(static_cast<qsizetype>(m_plugins.size()));
  for (const auto &record : m_plugins) {
    if (!record) {
      continue;
    }
    PluginInfo info = record->info;
    if (record->info.loaded && record->uiVtable &&
        record->uiVtable->is_window_visible) {
      info.windowVisible =
          record->uiVtable->is_window_visible(record->handle) != 0;
    }
    if (PluginInstaller::isPendingRemoval(info.id)) {
      info.isPendingRemoval = true;
    }
    result.append(info);
  }
  return result;
}

bool PluginManager::setPluginEnabled(const QString &id, bool enabled) {
  bool changed = false;
  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    for (auto &record : m_plugins) {
      if (record && record->info.id == id) {
        if (record->info.enabled == enabled) {
          return true;
        }
        record->info.enabled = enabled;
        QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
        s.setValue(QStringLiteral("plugins/%1/enabled").arg(id), enabled);

        if (enabled && !record->info.loaded) {
          loadPluginFromRecord(*record);
        } else if (!enabled && record->info.loaded) {
          unloadPluginRecord(*record);
        }
        changed = true;
        break;
      }
    }
  }

  if (changed) {
    emit pluginsChanged();
    return true;
  }
  return false;
}

void PluginManager::setThemeLoader(ThemeLoader *themeLoader) {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  m_themeLoader = themeLoader;
  if (m_themeLoader) {
    rebuildMergedThemeOverrides();
  }
}

void PluginManager::setAudioEngine(BitPerfectAudioEngine *audioEngine) {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  m_audioEngine = audioEngine;
  if (!m_audioEngine) {
    return;
  }

  // Register any DSP/codec plugins loaded before audioEngine was attached
  for (auto &record : m_plugins) {
    if (!record || !record->info.loaded || !record->info.enabled) {
      continue;
    }
    if (record->dspVtable && record->registeredDspId.isEmpty()) {
      if (m_audioEngine->registerPluginDsp(record->handle, record->dspVtable) &&
          record->dspVtable->dsp_id) {
        record->registeredDspId = QString::fromUtf8(record->dspVtable->dsp_id);
      }
    }
    if (record->codecVtable && record->registeredCodecId.isEmpty()) {
      const QString codecId =
          record->codecVtable->codec_name && record->codecVtable->codec_name[0]
              ? QString::fromUtf8(record->codecVtable->codec_name)
              : record->info.id;
      if (m_audioEngine->registerPluginCodec(codecId.toStdString(),
                                             record->handle,
                                             record->codecVtable)) {
        record->registeredCodecId = codecId;
      }
    }
  }
}

void PluginManager::setPlaybackCallbacks(PluginPlaybackCallbacks callbacks) {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  m_playbackCallbacks = std::move(callbacks);
}

void PluginManager::setNavigateCallback(std::function<void(int)> cb) {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  m_navigateCallback = std::move(cb);
}

void PluginManager::setToastCallback(
    std::function<void(const QString &, const QString &)> cb) {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  m_toastCallback = std::move(cb);
}

void PluginManager::setOpenUrlCallback(std::function<bool(const QString &)> cb) {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  m_openUrlCallback = std::move(cb);
}

QVector<PluginSettingSchemaField>
PluginManager::getPluginSettings(const QString &pluginId) const {
  auto record = findPluginRecord(pluginId);
  if (!record || !record->info.loaded || !record->settingsVtable ||
      !record->settingsVtable->get_fields) {
    return {};
  }

  const size_t count =
      record->settingsVtable->get_fields(record->handle, nullptr, 0);
  if (count == 0) {
    return {};
  }

  std::vector<PicAudioSettingField> raw(count);
  for (auto &f : raw) {
    f.struct_size = sizeof(PicAudioSettingField);
  }
  const size_t populated = record->settingsVtable->get_fields(
      record->handle, raw.data(), raw.size());

  QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
  QVector<PluginSettingSchemaField> out;
  out.reserve(static_cast<qsizetype>(std::min(populated, raw.size())));
  for (size_t i = 0; i < std::min(populated, raw.size()); ++i) {
    if (!raw[i].key || raw[i].key[0] == '\0') {
      continue;
    }
    PluginSettingSchemaField field;
    field.key = QString::fromUtf8(raw[i].key);
    field.label =
        raw[i].label ? QString::fromUtf8(raw[i].label) : field.key;
    field.description = raw[i].description
                            ? QString::fromUtf8(raw[i].description)
                            : QString();
    field.defaultValue = raw[i].default_value
                             ? QString::fromUtf8(raw[i].default_value)
                             : QString();
    field.optionsCsv = raw[i].options_csv
                           ? QString::fromUtf8(raw[i].options_csv)
                           : QString();
    field.minVal = raw[i].min_val;
    field.maxVal = raw[i].max_val;
    field.type = raw[i].type;

    if (field.type == PICAUDIO_SETTING_READONLY) {
      field.currentValue = field.defaultValue;
    } else {
      const QString fullKey =
          QStringLiteral("plugin_settings/%1/%2").arg(pluginId, field.key);
      field.currentValue =
          s.contains(fullKey) ? s.value(fullKey).toString() : field.defaultValue;
    }
    out.append(field);
  }
  return out;
}

bool PluginManager::setPluginSetting(const QString &pluginId,
                                     const QString &key, const QString &value) {
  auto record = findPluginRecord(pluginId);
  if (!record || !record->info.loaded || key.isEmpty()) {
    return false;
  }

  QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
  const QString fullKey =
      QStringLiteral("plugin_settings/%1/%2").arg(pluginId, key);
  s.setValue(fullKey, value);

  if (record->settingsVtable && record->settingsVtable->on_setting_changed) {
    const QByteArray keyUtf8 = key.toUtf8();
    const QByteArray valUtf8 = value.toUtf8();
    record->settingsVtable->on_setting_changed(record->handle,
                                               keyUtf8.constData(),
                                               valUtf8.constData());
  }
  emit pluginsChanged();
  return true;
}

QString PluginManager::activeVisualizerId() const {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  return m_activeVisualizerId;
}

void PluginManager::setActiveVisualizerId(const QString &pluginId) {
  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    m_activeVisualizerId = pluginId.trimmed();
    QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
    s.setValue(QStringLiteral("plugins/activeVisualizerId"),
               m_activeVisualizerId);
  }
  emit pluginsChanged();
}

QVector<PluginInfo> PluginManager::getVisualizerPlugins() const {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  QVector<PluginInfo> list;
  for (const auto &r : m_plugins) {
    if (r && r->info.loaded && r->info.enabled && r->visualizerVtable) {
      list.append(r->info);
    }
  }
  return list;
}

// --- Capability Routing ---

void PluginManager::routeAudioBuffer(const float *buffer, size_t frames,
                                     uint32_t sampleRate, uint8_t channels) {
  if (!buffer || frames == 0 || channels == 0) {
    return;
  }
  std::unique_lock<std::recursive_mutex> lock(m_mutex, std::try_to_lock);
  if (!lock.owns_lock()) {
    return;
  }
  const QString activeId = m_activeVisualizerId;
  std::vector<std::shared_ptr<LoadedPluginRecord>> targets;
  for (const auto &r : m_plugins) {
    if (r && r->info.loaded && r->info.enabled && r->visualizerVtable &&
        r->visualizerVtable->process_audio_buffer) {
      if (activeId.isEmpty() || r->info.id == activeId) {
        targets.push_back(r);
      }
    }
  }
  lock.unlock();

  for (const auto &r : targets) {
    if (!r->visualizerVtable->is_enabled ||
        r->visualizerVtable->is_enabled(r->handle) != 0) {
      r->visualizerVtable->process_audio_buffer(r->handle, buffer, frames,
                                                sampleRate, channels);
    }
  }
}

size_t PluginManager::getFrequencyBands(float *outBands, size_t maxBands) {
  if (!outBands || maxBands == 0) {
    return 0;
  }

  std::shared_ptr<LoadedPluginRecord> selected;
  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (m_activeVisualizerId.isEmpty()) {
      return 0; // Built-in visualizer selected
    }
    for (const auto &r : m_plugins) {
      if (r && r->info.loaded && r->info.enabled && r->visualizerVtable &&
          r->visualizerVtable->get_frequency_bands &&
          r->info.id == m_activeVisualizerId) {
        selected = r;
        break;
      }
    }
  }

  if (!selected) {
    return 0;
  }
  if (selected->visualizerVtable->is_enabled &&
      selected->visualizerVtable->is_enabled(selected->handle) == 0) {
    return 0;
  }
  return selected->visualizerVtable->get_frequency_bands(selected->handle,
                                                         outBands, maxBands);
}

void PluginManager::routeTrackStarted(const PicAudioTrackInfo &track) {
  const auto snap = snapshotLoadedPlugins();
  for (const auto &r : snap) {
    if (r->playbackVtable && r->playbackVtable->on_track_started) {
      r->playbackVtable->on_track_started(r->handle, &track);
    }
    if (r->scrobblerVtable && r->scrobblerVtable->on_now_playing) {
      r->scrobblerVtable->on_now_playing(r->handle, &track);
    }
  }
}

void PluginManager::routePlaybackStateChanged(PicAudioPlaybackState state) {
  const auto snap = snapshotLoadedPlugins();
  for (const auto &r : snap) {
    if (r->playbackVtable && r->playbackVtable->on_playback_state_changed) {
      r->playbackVtable->on_playback_state_changed(r->handle, state);
    }
  }
}

void PluginManager::routePositionChanged(uint64_t positionMs,
                                         uint64_t durationMs) {
  const auto snap = snapshotLoadedPlugins();
  for (const auto &r : snap) {
    if (r->playbackVtable && r->playbackVtable->on_position_changed) {
      r->playbackVtable->on_position_changed(r->handle, positionMs,
                                               durationMs);
    }
  }
}

void PluginManager::routeTrackSeeked(uint64_t positionMs) {
  const auto snap = snapshotLoadedPlugins();
  for (const auto &r : snap) {
    if (r->playbackVtable && r->playbackVtable->on_track_seeked) {
      r->playbackVtable->on_track_seeked(r->handle, positionMs);
    }
  }
}

std::string PluginManager::routeFetchLyrics(const PicAudioTrackInfo &track) {
  const auto snap = snapshotLoadedPlugins();
  std::vector<char> buffer(65536, 0);
  for (const auto &r : snap) {
    if (r->lyricsVtable && r->lyricsVtable->fetch_lyrics) {
      const size_t bytes = r->lyricsVtable->fetch_lyrics(
          r->handle, &track, buffer.data(), buffer.size());
      if (bytes > 0) {
        return std::string(buffer.data(), std::min(bytes, buffer.size() - 1));
      }
    }
  }
  return {};
}

void PluginManager::routeTrackScrobbled(const PicAudioTrackInfo &track,
                                        uint64_t timestampUnixSec) {
  const auto snap = snapshotLoadedPlugins();
  for (const auto &r : snap) {
    if (r->scrobblerVtable && r->scrobblerVtable->on_track_scrobbled) {
      r->scrobblerVtable->on_track_scrobbled(r->handle, &track,
                                             timestampUnixSec);
    }
  }
}

bool PluginManager::routeEnrichMetadata(const PicAudioTrackInfo &inTrack,
                                        PicAudioMetadataOutput &outMetadata) {
  const auto snap = snapshotLoadedPlugins();
  for (const auto &r : snap) {
    if (r->metadataVtable && r->metadataVtable->enrich_metadata) {
      outMetadata.struct_size = sizeof(PicAudioMetadataOutput);
      if (r->metadataVtable->enrich_metadata(r->handle, &inTrack,
                                             &outMetadata) != 0) {
        return true;
      }
    }
  }
  return false;
}

void PluginManager::routeTrackIndexed(const PicAudioTrackInfo &track) {
  const auto snap = snapshotLoadedPlugins();
  for (const auto &r : snap) {
    if (r->libraryEventsVtable && r->libraryEventsVtable->on_track_indexed) {
      r->libraryEventsVtable->on_track_indexed(r->handle, &track);
    }
  }
}

void PluginManager::routeScanCompleted(size_t totalTracks) {
  const auto snap = snapshotLoadedPlugins();
  for (const auto &r : snap) {
    if (r->libraryEventsVtable && r->libraryEventsVtable->on_scan_completed) {
      r->libraryEventsVtable->on_scan_completed(r->handle, totalTracks);
    }
  }
}

void PluginManager::routeBaseThemeChanged(const QString &themeId) {
  const auto snap = snapshotLoadedPlugins();
  const QByteArray utf8 = themeId.toUtf8();
  for (const auto &r : snap) {
    if (r->themeVtable && r->themeVtable->on_base_theme_changed) {
      r->themeVtable->on_base_theme_changed(r->handle, utf8.constData());
    }
  }
}

void PluginManager::setPluginThemeOverridesInternal(
    const QString &pluginId, const QMap<QString, QString> &overrides) {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  if (overrides.isEmpty()) {
    m_themeOverridesByPlugin.remove(pluginId);
  } else {
    m_themeOverridesByPlugin.insert(pluginId, overrides);
  }
  rebuildMergedThemeOverrides();
}

void PluginManager::clearPluginThemeOverridesInternal(const QString &pluginId) {
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  if (m_themeOverridesByPlugin.remove(pluginId) > 0) {
    rebuildMergedThemeOverrides();
  }
}

void PluginManager::rebuildMergedThemeOverrides() {
  if (!m_themeLoader) {
    return;
  }
  QMap<QString, QString> merged;
  for (auto it = m_themeOverridesByPlugin.constBegin();
       it != m_themeOverridesByPlugin.constEnd(); ++it) {
    for (auto tok = it.value().constBegin(); tok != it.value().constEnd();
         ++tok) {
      merged.insert(tok.key(), tok.value());
    }
  }

  ThemeLoader *loader = m_themeLoader;
  QMetaObject::invokeMethod(
      loader,
      [loader, merged]() { loader->setPluginColorOverrides(merged); },
      Qt::QueuedConnection);
}

// --- UI Actions & Popup Windows ---

bool PluginManager::triggerPluginAction(const QString &pluginId,
                                        const QString &actionId) {
  auto record = findPluginRecord(pluginId);
  if (!record || !record->info.loaded || !record->info.enabled ||
      !record->uiVtable || !record->uiVtable->trigger_action) {
    return false;
  }
  const QByteArray actUtf8 = actionId.toUtf8();
  return record->uiVtable->trigger_action(record->handle, actUtf8.constData()) !=
         0;
}

bool PluginManager::showPluginWindow(const QString &pluginId) {
  auto record = findPluginRecord(pluginId);
  if (!record || !record->info.loaded || !record->info.enabled ||
      !record->uiVtable || !record->uiVtable->show_window) {
    return false;
  }
  const bool ok = record->uiVtable->show_window(record->handle) != 0;
  if (ok) {
    emit pluginsChanged();
  }
  return ok;
}

bool PluginManager::hidePluginWindow(const QString &pluginId) {
  auto record = findPluginRecord(pluginId);
  if (!record || !record->info.loaded || !record->info.enabled ||
      !record->uiVtable || !record->uiVtable->hide_window) {
    return false;
  }
  const bool ok = record->uiVtable->hide_window(record->handle) != 0;
  if (ok) {
    emit pluginsChanged();
  }
  return ok;
}

bool PluginManager::isPluginWindowVisible(const QString &pluginId) const {
  auto record = findPluginRecord(pluginId);
  if (!record || !record->info.loaded || !record->info.enabled ||
      !record->uiVtable || !record->uiVtable->is_window_visible) {
    return false;
  }
  return record->uiVtable->is_window_visible(record->handle) != 0;
}

// --- Install & Remove ---

bool PluginManager::installPluginBundle(const QString &bundleFilePath,
                                        PluginInstallResult &outResult) {
  bool success = false;
  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    const QString primaryDir = getPrimaryPluginDirectory();

    // Inspect existing plugin matching bundle? We unload after install if new
    // plugin id was unknown before parsing, or unload before if id matches.
    const bool ok =
        PluginInstaller::installBundle(bundleFilePath, primaryDir, outResult);
    if (!ok) {
      return false;
    }

    auto it = std::find_if(
        m_plugins.begin(), m_plugins.end(),
        [&](const std::shared_ptr<LoadedPluginRecord> &r) {
          return r && r->info.id == outResult.pluginId;
        });
    if (it != m_plugins.end()) {
      unloadPluginRecord(**it);
      m_plugins.erase(it);
    }

    const QString pluginSubDir =
        primaryDir + QLatin1Char('/') + outResult.pluginId;
    const QString manifestPath = pluginSubDir + QStringLiteral("/plugin.json");
    if (QFile::exists(manifestPath)) {
      PluginInfo info;
      info.directory = pluginSubDir;
      if (parseManifest(manifestPath, info)) {
        QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
        const QString settingKey =
            QStringLiteral("plugins/%1/enabled").arg(info.id);
        info.enabled = s.value(settingKey, true).toBool();
        info.libraryPath = PluginInstaller::findPluginBinary(
            pluginSubDir, info.entryPoint, info.id);

        auto record = std::make_shared<LoadedPluginRecord>();
        record->info = info;
        if (info.libraryPath.isEmpty() || !QFile::exists(info.libraryPath)) {
          record->info.loadError = QStringLiteral(
              "Dynamic library file not found in plugin folder.");
        } else if (record->info.enabled) {
          loadPluginFromRecord(*record);
        }
        m_plugins.push_back(std::move(record));
      }
    }
    success = true;
  }

  if (success) {
    emit pluginsChanged();
  }
  return success;
}

bool PluginManager::removePlugin(const QString &pluginId, QString &outError) {
  bool ok = false;
  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    auto it = std::find_if(
        m_plugins.begin(), m_plugins.end(),
        [&](const std::shared_ptr<LoadedPluginRecord> &r) {
          return r && r->info.id == pluginId;
        });

    QString dirPath;
    if (it != m_plugins.end()) {
      dirPath = (*it)->info.directory;
      unloadPluginRecord(**it);
      m_plugins.erase(it);
    } else {
      dirPath = getPrimaryPluginDirectory() + QLatin1Char('/') + pluginId;
    }

    if (m_activeVisualizerId == pluginId) {
      m_activeVisualizerId.clear();
    }

    ok = PluginInstaller::removePlugin(pluginId, dirPath, outError);
  }

  emit pluginsChanged();
  return ok;
}

bool PluginManager::isPluginPendingRemoval(const QString &pluginId) const {
  return PluginInstaller::isPendingRemoval(pluginId);
}

QStringList PluginManager::getPendingRemovals() const {
  return PluginInstaller::getPendingRemovals();
}

// --- Static C ABI Host Trampolines ---

void PluginManager::hostLog(void *ctx, PicAudioLogLevel level,
                            const char *message) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !message) {
    return;
  }
  const QString line = QStringLiteral("[Plugin:%1] %2")
                           .arg(hc->pluginId, QString::fromUtf8(message));
  switch (level) {
  case PICAUDIO_LOG_DEBUG:
    qDebug().noquote() << line;
    break;
  case PICAUDIO_LOG_WARN:
    qWarning().noquote() << line;
    break;
  case PICAUDIO_LOG_ERROR:
    qCritical().noquote() << line;
    break;
  default:
    qInfo().noquote() << line;
    break;
  }
}

size_t PluginManager::hostGetDataDir(void *ctx, char *outBuf, size_t maxLen) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc) {
    return 0;
  }
  return copyUtf8ToBuffer(hc->dataDir, outBuf, maxLen);
}

size_t PluginManager::hostGetConfigDir(void *ctx, char *outBuf, size_t maxLen) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc) {
    return 0;
  }
  return copyUtf8ToBuffer(hc->configDir, outBuf, maxLen);
}

size_t PluginManager::hostGetSetting(void *ctx, const char *key, char *outBuf,
                                     size_t maxLen) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !key || key[0] == '\0') {
    return 0;
  }
  QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
  const QString fullKey = QStringLiteral("plugin_settings/%1/%2")
                              .arg(hc->pluginId, QString::fromUtf8(key));
  if (!s.contains(fullKey)) {
    return 0;
  }
  return copyUtf8ToBuffer(s.value(fullKey).toString(), outBuf, maxLen);
}

int PluginManager::hostSetSetting(void *ctx, const char *key,
                                  const char *value) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !key || key[0] == '\0') {
    return 0;
  }
  QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
  const QString fullKey = QStringLiteral("plugin_settings/%1/%2")
                              .arg(hc->pluginId, QString::fromUtf8(key));
  s.setValue(fullKey, value ? QString::fromUtf8(value) : QString());
  return 1;
}

int PluginManager::hostRemoveSetting(void *ctx, const char *key) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !key || key[0] == '\0') {
    return 0;
  }
  QSettings s(QStringLiteral("PicAudio"), QStringLiteral("PicAudio"));
  const QString fullKey = QStringLiteral("plugin_settings/%1/%2")
                              .arg(hc->pluginId, QString::fromUtf8(key));
  s.remove(fullKey);
  return 1;
}

void PluginManager::hostInvokeOnMainThread(void *ctx,
                                           PicAudioMainThreadCallback cb,
                                           void *userData) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager || !cb) {
    return;
  }
  QMetaObject::invokeMethod(
      hc->manager, [cb, userData]() { cb(userData); }, Qt::QueuedConnection);
}

void PluginManager::hostNavigateToView(void *ctx, int viewMode) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return;
  }
  std::function<void(int)> cb;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    cb = hc->manager->m_navigateCallback;
  }
  if (cb) {
    cb(viewMode);
  }
}

void PluginManager::hostShowToast(void *ctx, const char *message,
                                  const char *level) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager || !message) {
    return;
  }
  std::function<void(const QString &, const QString &)> cb;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    cb = hc->manager->m_toastCallback;
  }
  if (cb) {
    cb(QString::fromUtf8(message),
       level ? QString::fromUtf8(level) : QStringLiteral("info"));
  }
}

void PluginManager::hostRefreshPluginsUi(void *ctx) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return;
  }
  PluginManager *mgr = hc->manager;
  const QString pluginId = hc->pluginId;
  QMetaObject::invokeMethod(
      mgr,
      [mgr, pluginId]() {
        if (auto rec = mgr->findPluginRecord(pluginId)) {
          mgr->refreshPluginUiMetadata(*rec);
        }
        emit mgr->pluginsChanged();
      },
      Qt::QueuedConnection);
}

size_t PluginManager::hostGetThemeToken(void *ctx, const char *tokenKey,
                                        char *outBuf, size_t maxLen) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager || !tokenKey) {
    return 0;
  }
  std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
  if (!hc->manager->m_themeLoader) {
    return 0;
  }
  const QString val =
      hc->manager->m_themeLoader->getColorToken(QString::fromUtf8(tokenKey));
  return copyUtf8ToBuffer(val, outBuf, maxLen);
}

void PluginManager::hostSetThemeOverrides(void *ctx,
                                          const PicAudioColorToken *tokens,
                                          size_t count) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager || !tokens || count == 0) {
    return;
  }
  QMap<QString, QString> overrides;
  for (size_t i = 0; i < count; ++i) {
    if (tokens[i].key && tokens[i].hex_color) {
      overrides.insert(QString::fromUtf8(tokens[i].key),
                       QString::fromUtf8(tokens[i].hex_color));
    }
  }
  hc->manager->setPluginThemeOverridesInternal(hc->pluginId, overrides);
}

void PluginManager::hostClearThemeOverrides(void *ctx) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return;
  }
  hc->manager->clearPluginThemeOverridesInternal(hc->pluginId);
}

PicAudioPlaybackState PluginManager::hostGetPlaybackState(void *ctx) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return PICAUDIO_STATE_STOPPED;
  }
  std::function<PicAudioPlaybackState()> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.getState;
  }
  return fn ? fn() : PICAUDIO_STATE_STOPPED;
}

int PluginManager::hostGetCurrentTrack(void *ctx, PicAudioTrackInfo *outTrack,
                                       char *strBuf, size_t strBufLen) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager || !outTrack) {
    return 0;
  }
  std::function<bool(PicAudioTrackInfo *, char *, size_t)> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.getCurrentTrack;
  }
  return (fn && fn(outTrack, strBuf, strBufLen)) ? 1 : 0;
}

uint64_t PluginManager::hostGetPositionMs(void *ctx) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return 0;
  }
  std::function<uint64_t()> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.getPositionMs;
  }
  return fn ? fn() : 0;
}

uint64_t PluginManager::hostGetDurationMs(void *ctx) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return 0;
  }
  std::function<uint64_t()> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.getDurationMs;
  }
  return fn ? fn() : 0;
}

float PluginManager::hostGetVolume(void *ctx) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return 1.0f;
  }
  std::function<float()> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.getVolume;
  }
  return fn ? fn() : 1.0f;
}

void PluginManager::hostSetVolume(void *ctx, float volume) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return;
  }
  std::function<void(float)> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.setVolume;
  }
  if (fn) {
    fn(std::clamp(volume, 0.0f, 1.0f));
  }
}

void PluginManager::hostControlPlayback(void *ctx, PicAudioPlaybackCommand cmd,
                                        uint64_t argMs) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return;
  }
  std::function<void(PicAudioPlaybackCommand, uint64_t)> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.controlPlayback;
  }
  if (fn) {
    fn(cmd, argMs);
  }
}

int PluginManager::hostOpenUrl(void *ctx, const char *url) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager || !url) {
    return 0;
  }
  const QString qUrl = QString::fromUtf8(url).trimmed();
  if (!qUrl.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) &&
      !qUrl.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
    return 0;
  }
  std::function<bool(const QString &)> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_openUrlCallback;
  }
  return (fn && fn(qUrl)) ? 1 : 0;
}

size_t PluginManager::hostGetTrackArtwork(void *ctx, uint8_t *outBuf,
                                          size_t maxLen, char *outMime,
                                          size_t mimeMaxLen) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return 0;
  }
  std::function<size_t(uint8_t *, size_t, char *, size_t)> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.getTrackArtwork;
  }
  return fn ? fn(outBuf, maxLen, outMime, mimeMaxLen) : 0;
}

size_t PluginManager::hostGetQueueCount(void *ctx) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return 0;
  }
  std::function<size_t()> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.getQueueCount;
  }
  return fn ? fn() : 0;
}

int PluginManager::hostGetQueueItem(void *ctx, size_t index,
                                    PicAudioTrackInfo *outTrack, char *strBuf,
                                    size_t strBufLen) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager || !outTrack) {
    return 0;
  }
  std::function<bool(size_t, PicAudioTrackInfo *, char *, size_t)> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.getQueueItem;
  }
  return (fn && fn(index, outTrack, strBuf, strBufLen)) ? 1 : 0;
}

void PluginManager::hostPlayQueueIndex(void *ctx, size_t index) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return;
  }
  std::function<void(size_t)> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.playQueueIndex;
  }
  if (fn) {
    fn(index);
  }
}

void PluginManager::hostGetPlaybackModes(void *ctx, uint32_t *outRepeatMode,
                                         uint32_t *outShuffleMode,
                                         uint8_t *outMuted) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return;
  }
  std::function<void(uint32_t *, uint32_t *, uint8_t *)> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.getPlaybackModes;
  }
  if (fn) {
    fn(outRepeatMode, outShuffleMode, outMuted);
  }
}

void PluginManager::hostSetRepeatMode(void *ctx, uint32_t mode) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return;
  }
  std::function<void(uint32_t)> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.setRepeatMode;
  }
  if (fn) {
    fn(mode);
  }
}

void PluginManager::hostSetShuffleMode(void *ctx, uint32_t mode) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return;
  }
  std::function<void(uint32_t)> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.setShuffleMode;
  }
  if (fn) {
    fn(mode);
  }
}

void PluginManager::hostSetMuted(void *ctx, uint8_t muted) {
  auto *hc = static_cast<HostContext *>(ctx);
  if (!hc || !hc->manager) {
    return;
  }
  std::function<void(bool)> fn;
  {
    std::lock_guard<std::recursive_mutex> lock(hc->manager->m_mutex);
    fn = hc->manager->m_playbackCallbacks.setMuted;
  }
  if (fn) {
    fn(muted != 0);
  }
}

} // namespace adapters
