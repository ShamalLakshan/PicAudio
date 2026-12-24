#pragma once

#include "PluginInstaller.hpp"
#include <picaudio/plugin/picaudio_plugin.h>

#include <QLibrary>
#include <QImage>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace adapters {

class ThemeLoader;
class BitPerfectAudioEngine;

/**
 * @brief Descriptor for a custom action button displayed on a plugin's card.
 */
struct PluginCustomAction {
  QString id;
  QString label;
  QString tooltip;
  QString iconName;
  bool isPrimary{false};
};

/**
 * @brief Descriptor for a declarative plugin configuration field.
 */
struct PluginSettingSchemaField {
  QString key;
  QString label;
  QString description;
  QString defaultValue;
  QString optionsCsv;
  int minVal{0};
  int maxVal{0};
  PicAudioSettingType type{PICAUDIO_SETTING_STRING};
  QString currentValue;
};

/**
 * @brief Descriptor for a dockable panel exported by a plugin (API v2.2).
 */
struct PluginPanelDescriptor {
  QString pluginId;
  QString panelId;
  QString elementId; // "plugin:<pluginId>:<panelId>"
  QString title;
  QString description;
  QString defaultZoneId;
  uint32_t preferredRefreshMs{0};
};

/**
 * @brief Owned snapshot of a flat declarative panel UI node.
 */
struct PluginPanelNode {
  PicAudioPanelNodeType type{PICAUDIO_PANEL_NODE_TEXT};
  int32_t parentIndex{-1};
  uint32_t flags{0};
  QString id;
  QString label;
  QString value;
  QString tooltip;
  int32_t intValue{0};
  float floatValue{0.0f};
};

/**
 * @brief Descriptor for plugin metadata parsed from plugin.json and descriptor.
 */
struct PluginInfo {
  QString id;
  QString name;
  QString version;
  QString author;
  QString description;
  QString homepage;
  QString targetApiVersion;
  QStringList capabilities;
  QString entryPoint;
  QString minHostVersion;
  QString directory;
  QString dataDirectory;
  QString configDirectory;
  QString libraryPath;
  QVector<PluginCustomAction> customActions;
  QVector<PluginPanelDescriptor> panels;
  bool hasSettings{false};
  bool hasWindow{false};
  bool windowVisible{false};
  bool enabled{true};
  bool loaded{false};
  bool isPendingRemoval{false};
  QString loadError;
};

/**
 * @brief Host callbacks bridging PicAudioHostApi playback queries/commands.
 */
struct PluginPlaybackCallbacks {
  std::function<PicAudioPlaybackState()> getState;
  std::function<bool(PicAudioTrackInfo *, char *, size_t)> getCurrentTrack;
  std::function<uint64_t()> getPositionMs;
  std::function<uint64_t()> getDurationMs;
  std::function<float()> getVolume;
  std::function<void(float)> setVolume;
  std::function<void(PicAudioPlaybackCommand, uint64_t)> controlPlayback;
  std::function<size_t(uint8_t *, size_t, char *, size_t)> getTrackArtwork;
  std::function<size_t()> getQueueCount;
  std::function<bool(size_t, PicAudioTrackInfo *, char *, size_t)> getQueueItem;
  std::function<void(size_t)> playQueueIndex;
  std::function<void(uint32_t *, uint32_t *, uint8_t *)> getPlaybackModes;
  std::function<void(uint32_t)> setRepeatMode;
  std::function<void(uint32_t)> setShuffleMode;
  std::function<void(bool)> setMuted;
};

/**
 * @brief Dynamic loader and runtime manager for PicAudio C ABI v2 plugins.
 */
class PluginManager : public QObject {
  Q_OBJECT

public:
  explicit PluginManager(QObject *parent = nullptr);
  ~PluginManager() override;

  /**
   * @brief Configure the base application data directory (respects portable mode).
   */
  void setAppDataDirectory(const QString &appDataDir);

  /**
   * @brief Initialize plugin search directories and process pending removals.
   * @param extraSearchPaths Additional directory paths to scan first.
   */
  void initialize(const QStringList &extraSearchPaths = {});

  /**
   * @brief Scan configured directories and load all enabled valid plugins.
   */
  void scanAndLoadPlugins();

  /**
   * @brief Unload all active plugins and release dynamic libraries.
   */
  void unloadAllPlugins();

  /**
   * @brief Retrieve metadata snapshots for all discovered plugins.
   */
  [[nodiscard]] QVector<PluginInfo> getDiscoveredPlugins() const;

  /**
   * @brief Enable or disable a specific plugin by id.
   */
  bool setPluginEnabled(const QString &id, bool enabled);

  /**
   * @brief Return list of scanned plugin directories.
   */
  [[nodiscard]] QStringList getPluginDirectories() const;

  /**
   * @brief Primary writable user plugin directory.
   */
  [[nodiscard]] QString getPrimaryPluginDirectory() const;

  /**
   * @brief Install a plugin bundle archive (.paplugin or .zip).
   */
  bool installPluginBundle(const QString &bundleFilePath,
                           PluginInstallResult &outResult);

  /**
   * @brief Unload and delete a plugin folder (or stage removal on restart).
   */
  bool removePlugin(const QString &pluginId, QString &outError);

  [[nodiscard]] bool isPluginPendingRemoval(const QString &pluginId) const;
  [[nodiscard]] QStringList getPendingRemovals() const;

  // --- Host Service Wiring ---

  void setThemeLoader(ThemeLoader *themeLoader);
  void setAudioEngine(BitPerfectAudioEngine *audioEngine);
  void setPlaybackCallbacks(PluginPlaybackCallbacks callbacks);
  void setNavigateCallback(std::function<void(int)> cb);
  void setToastCallback(
      std::function<void(const QString &, const QString &)> cb);
  void setOpenUrlCallback(std::function<bool(const QString &)> cb);
  void setOpenLocalPathCallback(std::function<bool(const QString &)> cb);

  // --- Declarative Plugin Settings (PICAUDIO_CAP_SETTINGS) ---

  [[nodiscard]] QVector<PluginSettingSchemaField>
  getPluginSettings(const QString &pluginId) const;
  bool setPluginSetting(const QString &pluginId, const QString &key,
                        const QString &value);

  // --- Active Visualizer Provider Selection ---

  [[nodiscard]] QString activeVisualizerId() const;
  void setActiveVisualizerId(const QString &pluginId);
  [[nodiscard]] QVector<PluginInfo> getVisualizerPlugins() const;

  // --- Capability Routing Hooks ---

  void routeAudioBuffer(const float *buffer, size_t frames, uint32_t sampleRate,
                        uint8_t channels);
  size_t getFrequencyBands(float *outBands, size_t maxBands);

  void routeTrackStarted(const PicAudioTrackInfo &track);
  void routePlaybackStateChanged(PicAudioPlaybackState state);
  void routePositionChanged(uint64_t positionMs, uint64_t durationMs);
  void routeTrackSeeked(uint64_t positionMs);

  /**
   * @brief Query lyrics across enabled lyrics plugins. Safe to call off UI thread.
   */
  std::string routeFetchLyrics(const PicAudioTrackInfo &track);

  void routeTrackScrobbled(const PicAudioTrackInfo &track,
                           uint64_t timestampUnixSec);
  bool routeEnrichMetadata(const PicAudioTrackInfo &inTrack,
                           PicAudioMetadataOutput &outMetadata);
  void routeTrackIndexed(const PicAudioTrackInfo &track);
  void routeScanCompleted(size_t totalTracks);
  void routeBaseThemeChanged(const QString &themeId);

  // --- UI Plugin Popup Windows & Custom Actions ---

  bool triggerPluginAction(const QString &pluginId, const QString &actionId);
  bool showPluginWindow(const QString &pluginId);
  bool hidePluginWindow(const QString &pluginId);
  [[nodiscard]] bool isPluginWindowVisible(const QString &pluginId) const;

  // --- Declarative Dockable Panels (PICAUDIO_CAP_PANEL, API v2.2) ---

  [[nodiscard]] QVector<PluginPanelDescriptor> getAllPluginPanels() const;
  [[nodiscard]] QVector<PluginPanelNode>
  renderPluginPanel(const QString &pluginId, const QString &panelId) const;
  [[nodiscard]] uint32_t getPluginPanelRefreshMs(const QString &pluginId,
                                                 const QString &panelId) const;
  void dispatchPluginPanelEvent(const QString &pluginId, const QString &panelId,
                                PicAudioPanelEventType type,
                                const QString &controlId = {}, int intValue = 0,
                                const QString &strValue = {});
  [[nodiscard]] QImage renderPluginPanelFrame(const QString &pluginId,
                                              const QString &panelId,
                                              const QString &controlId,
                                              int width, int height) const;

signals:
  void pluginsChanged();
  void pluginPanelUpdated(const QString &pluginId, const QString &panelId);

private:
  struct HostContext {
    PluginManager *manager{nullptr};
    QString pluginId;
    QString dataDir;
    QString configDir;
  };

  struct LoadedPluginRecord {
    PluginInfo info;
    std::unique_ptr<QLibrary> library;
    const PicAudioPluginDescriptor *descriptor{nullptr};
    PicAudioPluginHandle handle{nullptr};
    std::unique_ptr<HostContext> hostContext;
    PicAudioHostApi hostApi{};
    bool started{false};

    // Cached C-ABI capability vtables
    const PicAudioPlaybackEventsVtable *playbackVtable{nullptr};
    const PicAudioLyricsVtable *lyricsVtable{nullptr};
    const PicAudioScrobblerVtable *scrobblerVtable{nullptr};
    const PicAudioMetadataVtable *metadataVtable{nullptr};
    const PicAudioLibraryEventsVtable *libraryEventsVtable{nullptr};
    const PicAudioDspVtable *dspVtable{nullptr};
    const PicAudioVisualizerVtable *visualizerVtable{nullptr};
    const PicAudioThemeVtable *themeVtable{nullptr};
    const PicAudioUiVtable *uiVtable{nullptr};
    const PicAudioCodecVtable *codecVtable{nullptr};
    const PicAudioSettingsVtable *settingsVtable{nullptr};
    const PicAudioPanelVtable *panelVtable{nullptr};
    QString registeredDspId;
    QString registeredCodecId;
  };

  void buildHostApi(LoadedPluginRecord &record);
  void queryCapabilityInterfaces(LoadedPluginRecord &record);
  void refreshPluginUiMetadata(LoadedPluginRecord &record);
  void refreshPluginPanelsMetadata(LoadedPluginRecord &record);
  void rebuildMergedThemeOverrides();
  void setPluginThemeOverridesInternal(const QString &pluginId,
                                       const QMap<QString, QString> &overrides);
  void clearPluginThemeOverridesInternal(const QString &pluginId);

  void discoverInDirectory(const QString &dirPath);
  bool loadPluginFromRecord(LoadedPluginRecord &record);
  void unloadPluginRecord(LoadedPluginRecord &record);

  [[nodiscard]] std::vector<std::shared_ptr<LoadedPluginRecord>>
  snapshotLoadedPlugins() const;
  [[nodiscard]] std::shared_ptr<LoadedPluginRecord>
  findPluginRecord(const QString &pluginId) const;

  static bool parseManifest(const QString &manifestPath, PluginInfo &info);
  static bool validateApiVersion(const QString &targetVersion,
                                 QString &outError);

  // Static C ABI trampolines
  static void hostLog(void *ctx, PicAudioLogLevel level, const char *message);
  static size_t hostGetDataDir(void *ctx, char *outBuf, size_t maxLen);
  static size_t hostGetConfigDir(void *ctx, char *outBuf, size_t maxLen);
  static size_t hostGetSetting(void *ctx, const char *key, char *outBuf,
                               size_t maxLen);
  static int hostSetSetting(void *ctx, const char *key, const char *value);
  static int hostRemoveSetting(void *ctx, const char *key);
  static void hostInvokeOnMainThread(void *ctx, PicAudioMainThreadCallback cb,
                                     void *userData);
  static void hostNavigateToView(void *ctx, int viewMode);
  static void hostShowToast(void *ctx, const char *message, const char *level);
  static void hostRefreshPluginsUi(void *ctx);
  static size_t hostGetThemeToken(void *ctx, const char *tokenKey, char *outBuf,
                                  size_t maxLen);
  static void hostSetThemeOverrides(void *ctx, const PicAudioColorToken *tokens,
                                    size_t count);
  static void hostClearThemeOverrides(void *ctx);
  static PicAudioPlaybackState hostGetPlaybackState(void *ctx);
  static int hostGetCurrentTrack(void *ctx, PicAudioTrackInfo *outTrack,
                                 char *strBuf, size_t strBufLen);
  static uint64_t hostGetPositionMs(void *ctx);
  static uint64_t hostGetDurationMs(void *ctx);
  static float hostGetVolume(void *ctx);
  static void hostSetVolume(void *ctx, float volume);
  static void hostControlPlayback(void *ctx, PicAudioPlaybackCommand cmd,
                                  uint64_t argMs);
  static int hostOpenUrl(void *ctx, const char *url);
  static size_t hostGetTrackArtwork(void *ctx, uint8_t *outBuf, size_t maxLen,
                                    char *outMime, size_t mimeMaxLen);
  static size_t hostGetQueueCount(void *ctx);
  static int hostGetQueueItem(void *ctx, size_t index,
                              PicAudioTrackInfo *outTrack, char *strBuf,
                              size_t strBufLen);
  static void hostPlayQueueIndex(void *ctx, size_t index);
  static void hostGetPlaybackModes(void *ctx, uint32_t *outRepeatMode,
                                   uint32_t *outShuffleMode, uint8_t *outMuted);
  static void hostSetRepeatMode(void *ctx, uint32_t mode);
  static void hostSetShuffleMode(void *ctx, uint32_t mode);
  static void hostSetMuted(void *ctx, uint8_t muted);
  static void hostNotifyPanelUpdated(void *ctx, const char *panelId);
  static int hostOpenLocalPath(void *ctx, const char *utf8Path);

  [[nodiscard]] static bool isAllowedLocalPathExtension(const QString &path);

  mutable std::recursive_mutex m_mutex;
  QString m_appDataDir;
  QStringList m_searchPaths;
  std::vector<std::shared_ptr<LoadedPluginRecord>> m_plugins;
  QMap<QString, QMap<QString, QString>> m_themeOverridesByPlugin;
  QString m_activeVisualizerId; // Empty means built-in visualizer

  ThemeLoader *m_themeLoader{nullptr};
  BitPerfectAudioEngine *m_audioEngine{nullptr};
  PluginPlaybackCallbacks m_playbackCallbacks;
  std::function<void(int)> m_navigateCallback;
  std::function<void(const QString &, const QString &)> m_toastCallback;
  std::function<bool(const QString &)> m_openUrlCallback;
  std::function<bool(const QString &)> m_openLocalPathCallback;
};

} // namespace adapters
