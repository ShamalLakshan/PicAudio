#pragma once

#include <QAudioDevice>
#include <QMediaDevices>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "core/services/LibraryService.hpp"
#include "core/services/PlayerService.hpp"
#include "core/services/QueueService.hpp"
#include "core/services/TabService.hpp"
#include "models/AlbumListModel.hpp"
#include "models/LayoutModel.hpp"
#include "models/TabListModel.hpp"
#include "models/TrackListModel.hpp"
#include "models/ViewRegistryModel.hpp"
#include "theming/ThemeLoader.hpp"

class AlbumArtImageProvider;

namespace adapters {
class PluginManager;
class WaveformExtractor;
class ArtistImageManager;
class CoverArtArchiveService;
} // namespace adapters

/**
 * @brief Hotkey configuration entry mapping an action to key sequence.
 */
struct HotkeyEntry {
  QString id;
  QString category;
  QString actionName;
  QString defaultSequence;
  QString currentSequence;
};

/**
 * @brief Bridge exposing player services, library data, and theme tokens to
 * QML.
 */
class QtBridge : public QObject {
  Q_OBJECT

  // Models
  Q_PROPERTY(AlbumListModel *albumModel READ albumModel CONSTANT)
  Q_PROPERTY(TrackListModel *trackModel READ trackModel CONSTANT)
  Q_PROPERTY(
      TrackListModel *albumDetailTrackModel READ albumDetailTrackModel CONSTANT)
  Q_PROPERTY(TrackListModel *queueTrackModel READ queueTrackModel CONSTANT)
  Q_PROPERTY(TrackListModel *historyTrackModel READ historyTrackModel CONSTANT)
  Q_PROPERTY(TabListModel *tabModel READ tabModel CONSTANT)
  Q_PROPERTY(LayoutModel *layoutModel READ layoutModel CONSTANT)
  Q_PROPERTY(ViewRegistryModel *viewRegistry READ viewRegistry CONSTANT)

  // Theming
  Q_PROPERTY(adapters::ThemeLoader *theme READ theme CONSTANT)

  // Current Playing Track State
  Q_PROPERTY(
      QString currentTrackTitle READ currentTrackTitle NOTIFY playbackChanged)
  Q_PROPERTY(QString currentArtist READ currentArtist NOTIFY playbackChanged)
  Q_PROPERTY(QString currentAlbum READ currentAlbum NOTIFY playbackChanged)
  Q_PROPERTY(QString currentYear READ currentYear NOTIFY playbackChanged)
  Q_PROPERTY(QString currentGenre READ currentGenre NOTIFY playbackChanged)
  Q_PROPERTY(QString currentCodec READ currentCodec NOTIFY playbackChanged)
  Q_PROPERTY(
      QString currentAudioSpecs READ currentAudioSpecs NOTIFY playbackChanged)
  Q_PROPERTY(QString currentArtHash READ currentArtHash NOTIFY playbackChanged)
  Q_PROPERTY(QString currentArtUrl READ currentArtUrl NOTIFY playbackChanged)
  Q_PROPERTY(
      QString currentFilePath READ currentFilePath NOTIFY playbackChanged)
  Q_PROPERTY(
      QString currentFileSizeStr READ currentFileSizeStr NOTIFY playbackChanged)
  Q_PROPERTY(int currentBitrate READ currentBitrate NOTIFY playbackChanged)
  Q_PROPERTY(
      int currentSampleRate READ currentSampleRate NOTIFY playbackChanged)
  Q_PROPERTY(int currentBitDepth READ currentBitDepth NOTIFY playbackChanged)
  Q_PROPERTY(int currentChannels READ currentChannels NOTIFY playbackChanged)
  Q_PROPERTY(bool isPlaying READ isPlaying NOTIFY playbackChanged)
  Q_PROPERTY(qint64 positionMs READ positionMs NOTIFY positionChanged)
  Q_PROPERTY(qint64 durationMs READ durationMs NOTIFY playbackChanged)
  Q_PROPERTY(QString positionStr READ positionStr NOTIFY positionChanged)
  Q_PROPERTY(QString durationStr READ durationStr NOTIFY playbackChanged)
  Q_PROPERTY(float volume READ volume WRITE setVolume NOTIFY volumeChanged)
  Q_PROPERTY(bool isMuted READ isMuted NOTIFY volumeChanged)
  Q_PROPERTY(bool volumeLocked READ volumeLocked WRITE setVolumeLocked NOTIFY
                 volumeLockedChanged)
  Q_PROPERTY(bool showRemainingTime READ showRemainingTime WRITE
                 setShowRemainingTime NOTIFY showRemainingTimeChanged)

  // Lyrics State
  Q_PROPERTY(QString currentLyrics READ currentLyrics NOTIFY lyricsChanged)
  Q_PROPERTY(bool hasLyrics READ hasLyrics NOTIFY lyricsChanged)
  Q_PROPERTY(
      bool isLyricsSynchronized READ isLyricsSynchronized NOTIFY lyricsChanged)
  Q_PROPERTY(QVariantList currentLyricsLines READ currentLyricsLines NOTIFY
                 lyricsChanged)
  Q_PROPERTY(
      int activeLyricIndex READ activeLyricIndex NOTIFY activeLyricIndexChanged)

  // Real-Time Audio Visualizer Data (Issue #66)
  Q_PROPERTY(QVariantList visualizerBands READ visualizerBands NOTIFY
                 visualizerDataChanged)
  Q_PROPERTY(QVariantList visualizerPeaks READ visualizerPeaks NOTIFY
                 visualizerDataChanged)
  Q_PROPERTY(QVariantList visualizerWaveform READ visualizerWaveform NOTIFY
                 visualizerDataChanged)
  Q_PROPERTY(
      float visualizerLevel READ visualizerLevel NOTIFY visualizerDataChanged)
  Q_PROPERTY(int visualizerStyle READ visualizerStyle WRITE setVisualizerStyle
                 NOTIFY visualizerStyleChanged)
  Q_PROPERTY(QString activeVisualizerId READ activeVisualizerId WRITE
                 setActiveVisualizerId NOTIFY pluginsChanged)
  Q_PROPERTY(QString activeVisualizerName READ activeVisualizerName NOTIFY
                 pluginsChanged)
  Q_PROPERTY(bool hasActiveVisualizerPlugin READ hasActiveVisualizerPlugin
                 NOTIFY pluginsChanged)

  // Queue & Playback Modes
  Q_PROPERTY(int repeatMode READ repeatMode WRITE setRepeatMode NOTIFY
                 playbackModeChanged)
  Q_PROPERTY(int shuffleMode READ shuffleMode WRITE setShuffleMode NOTIFY
                 playbackModeChanged)
  Q_PROPERTY(
      int queueRemainingCount READ queueRemainingCount NOTIFY queueChanged)
  Q_PROPERTY(QString queueRemainingDurationStr READ queueRemainingDurationStr
                 NOTIFY queueChanged)
  Q_PROPERTY(int upNextCount READ upNextCount NOTIFY queueChanged)
  Q_PROPERTY(QStringList availablePlaylists READ availablePlaylists NOTIFY
                 playlistsChanged)
  Q_PROPERTY(
      QVariantMap tableColumns READ tableColumns NOTIFY tableColumnsChanged)
  Q_PROPERTY(QStringList tableColumnKeys READ tableColumnKeys NOTIFY
                 tableColumnsChanged)
  Q_PROPERTY(QStringList tableColumnOrder READ tableColumnOrder WRITE
                 setColumnOrder NOTIFY tableColumnsChanged)

  // View Layout & Panel Persistence (Issue #14)
  Q_PROPERTY(int leftPanelWidth READ leftPanelWidth WRITE setLeftPanelWidth
                 NOTIFY viewLayoutChanged)
  Q_PROPERTY(bool showLeftPanel READ showLeftPanel WRITE setShowLeftPanel NOTIFY
                 viewLayoutChanged)
  Q_PROPERTY(int rightPanelWidth READ rightPanelWidth WRITE setRightPanelWidth
                 NOTIFY viewLayoutChanged)
  Q_PROPERTY(bool showRightPanel READ showRightPanel WRITE setShowRightPanel
                 NOTIFY viewLayoutChanged)
  Q_PROPERTY(int columnBrowserHeight READ columnBrowserHeight WRITE
                 setColumnBrowserHeight NOTIFY viewLayoutChanged)
  Q_PROPERTY(bool showColumnBrowser READ showColumnBrowser WRITE
                 setShowColumnBrowser NOTIFY viewLayoutChanged)
  Q_PROPERTY(int activeWorkspaceViewMode READ activeWorkspaceViewMode WRITE
                 setActiveWorkspaceViewMode NOTIFY viewLayoutChanged)
  Q_PROPERTY(int activeNavSection READ activeNavSection WRITE
                 setActiveNavSection NOTIFY viewLayoutChanged)
  Q_PROPERTY(QString activePlaylistName READ activePlaylistName WRITE
                 setActivePlaylistName NOTIFY viewLayoutChanged)
  Q_PROPERTY(bool hiResOnly READ hiResOnly WRITE setHiResOnly NOTIFY
                 hiResFilterChanged)

  // Library Statistics
  Q_PROPERTY(int totalAlbums READ totalAlbums NOTIFY libraryStatsChanged)
  Q_PROPERTY(int totalTracks READ totalTracks NOTIFY libraryStatsChanged)
  Q_PROPERTY(
      QString totalDurationStr READ totalDurationStr NOTIFY libraryStatsChanged)
  Q_PROPERTY(QString totalLibrarySizeStr READ totalLibrarySizeStr NOTIFY
                 libraryStatsChanged)
  Q_PROPERTY(QStringList genresList READ genresList NOTIFY libraryStatsChanged)
  Q_PROPERTY(
      QStringList artistsList READ artistsList NOTIFY libraryStatsChanged)
  Q_PROPERTY(int totalUntaggedTracks READ totalUntaggedTracks NOTIFY
                 libraryStatsChanged)
  Q_PROPERTY(
      bool hasUntaggedTracks READ hasUntaggedTracks NOTIFY libraryStatsChanged)

  // Scanning State
  Q_PROPERTY(bool isScanning READ isScanning NOTIFY scanningChanged)
  Q_PROPERTY(QString scanStatusText READ scanStatusText NOTIFY scanningChanged)
  Q_PROPERTY(int scanScanned READ scanScanned NOTIFY scanningChanged)
  Q_PROPERTY(int scanTotal READ scanTotal NOTIFY scanningChanged)

  // Selected Album Details
  Q_PROPERTY(QString selectedAlbumTitle READ selectedAlbumTitle NOTIFY
                 selectedAlbumChanged)
  Q_PROPERTY(QString selectedAlbumArtist READ selectedAlbumArtist NOTIFY
                 selectedAlbumChanged)
  Q_PROPERTY(QString selectedAlbumYear READ selectedAlbumYear NOTIFY
                 selectedAlbumChanged)
  Q_PROPERTY(QString selectedAlbumGenre READ selectedAlbumGenre NOTIFY
                 selectedAlbumChanged)
  Q_PROPERTY(QString selectedAlbumQuality READ selectedAlbumQuality NOTIFY
                 selectedAlbumChanged)
  Q_PROPERTY(QString selectedAlbumDuration READ selectedAlbumDuration NOTIFY
                 selectedAlbumChanged)
  Q_PROPERTY(int selectedAlbumTrackCount READ selectedAlbumTrackCount NOTIFY
                 selectedAlbumChanged)
  Q_PROPERTY(QString selectedAlbumArtHash READ selectedAlbumArtHash NOTIFY
                 selectedAlbumChanged)

  // Settings (Playback & DSP)
  Q_PROPERTY(bool gaplessPlayback READ gaplessPlayback WRITE setGaplessPlayback
                 NOTIFY playbackSettingsChanged)
  Q_PROPERTY(bool crossfadeEnabled READ crossfadeEnabled WRITE
                 setCrossfadeEnabled NOTIFY playbackSettingsChanged)
  Q_PROPERTY(qreal crossfadeDurationSec READ crossfadeDurationSec WRITE
                 setCrossfadeDurationSec NOTIFY playbackSettingsChanged)
  Q_PROPERTY(QString crossfadeCurve READ crossfadeCurve WRITE setCrossfadeCurve
                 NOTIFY playbackSettingsChanged)
  Q_PROPERTY(QString replayGainMode READ replayGainMode WRITE setReplayGainMode
                 NOTIFY playbackSettingsChanged)
  Q_PROPERTY(int replayGainPreampDb READ replayGainPreampDb WRITE
                 setReplayGainPreampDb NOTIFY playbackSettingsChanged)
  Q_PROPERTY(
      int replayGainPreampWithoutGainDb READ replayGainPreampWithoutGainDb WRITE
          setReplayGainPreampWithoutGainDb NOTIFY playbackSettingsChanged)
  Q_PROPERTY(bool truePeakLimiter READ truePeakLimiter WRITE setTruePeakLimiter
                 NOTIFY playbackSettingsChanged)
  Q_PROPERTY(int shortSeekStepSec READ shortSeekStepSec WRITE
                 setShortSeekStepSec NOTIFY playbackSettingsChanged)
  Q_PROPERTY(int longSeekStepSec READ longSeekStepSec WRITE setLongSeekStepSec
                 NOTIFY playbackSettingsChanged)
  Q_PROPERTY(bool stopAfterCurrentTrack READ stopAfterCurrentTrack WRITE
                 setStopAfterCurrentTrack NOTIFY playbackSettingsChanged)
  Q_PROPERTY(qreal playbackRate READ playbackRate WRITE setPlaybackRate NOTIFY
                 playbackRateChanged)
  Q_PROPERTY(qint64 loopPointA READ loopPointA NOTIFY loopPointsChanged)
  Q_PROPERTY(qint64 loopPointB READ loopPointB NOTIFY loopPointsChanged)
  Q_PROPERTY(bool isLoopActive READ isLoopActive NOTIFY loopPointsChanged)
  Q_PROPERTY(
      bool isSleepTimerActive READ isSleepTimerActive NOTIFY sleepTimerChanged)
  Q_PROPERTY(int sleepTimerRemainingSec READ sleepTimerRemainingSec NOTIFY
                 sleepTimerChanged)
  Q_PROPERTY(bool sleepStopAfterTrack READ sleepStopAfterTrack WRITE
                 setSleepStopAfterTrack NOTIFY sleepTimerChanged)
  Q_PROPERTY(bool sleepSmoothFadeOut READ sleepSmoothFadeOut WRITE
                 setSleepSmoothFadeOut NOTIFY sleepTimerChanged)
  Q_PROPERTY(
      QVariantList waveformPeaks READ waveformPeaks NOTIFY waveformPeaksChanged)
  Q_PROPERTY(QVariantMap audioPipelineDiagnostics READ audioPipelineDiagnostics
                 NOTIFY audioSettingsChanged)

  // Settings (Queue Ergonomics)
  Q_PROPERTY(QString doubleClickAction READ doubleClickAction WRITE
                 setDoubleClickAction NOTIFY queueSettingsChanged)
  Q_PROPERTY(QString middleClickAction READ middleClickAction WRITE
                 setMiddleClickAction NOTIFY queueSettingsChanged)
  Q_PROPERTY(QString queueAutoFillMode READ queueAutoFillMode WRITE
                 setQueueAutoFillMode NOTIFY queueSettingsChanged)
  Q_PROPERTY(int historyRetentionLimit READ historyRetentionLimit WRITE
                 setHistoryRetentionLimit NOTIFY queueSettingsChanged)

  // Settings (Library, Monitored Folders & Formats)
  Q_PROPERTY(QStringList monitoredFolders READ monitoredFolders NOTIFY
                 librarySettingsChanged)
  Q_PROPERTY(bool filesystemWatcher READ filesystemWatcher WRITE
                 setFilesystemWatcher NOTIFY librarySettingsChanged)
  Q_PROPERTY(bool syncRatingsToTags READ syncRatingsToTags WRITE
                 setSyncRatingsToTags NOTIFY syncRatingsToTagsChanged)
  Q_PROPERTY(bool coverArtArchiveEnabled READ coverArtArchiveEnabled WRITE
                 setCoverArtArchiveEnabled NOTIFY coverArtArchiveEnabledChanged)
  Q_PROPERTY(QString lastTagEditorError READ lastTagEditorError NOTIFY
                 lastTagEditorErrorChanged)
  Q_PROPERTY(int artRevision READ artRevision NOTIFY artRevisionChanged)
  Q_PROPERTY(int currentTrackRating READ currentTrackRating NOTIFY
                 currentTrackRatingChanged)
  Q_PROPERTY(bool currentTrackFavorite READ currentTrackFavorite NOTIFY
                 currentTrackRatingChanged)
  Q_PROPERTY(bool autoScanOnStartup READ autoScanOnStartup WRITE
                 setAutoScanOnStartup NOTIFY librarySettingsChanged)
  Q_PROPERTY(QStringList formatFilters READ formatFilters WRITE setFormatFilters
                 NOTIFY librarySettingsChanged)
  Q_PROPERTY(QStringList availableFormatFilterGroups READ
                 availableFormatFilterGroups CONSTANT)
  Q_PROPERTY(QStringList audioFileNameFilters READ audioFileNameFilters CONSTANT)
  Q_PROPERTY(QString excludeFolders READ excludeFolders WRITE setExcludeFolders
                 NOTIFY librarySettingsChanged)
  Q_PROPERTY(QString artworkPriority READ artworkPriority WRITE
                 setArtworkPriority NOTIFY librarySettingsChanged)
  Q_PROPERTY(bool groupAlbumsByTitle READ groupAlbumsByTitle WRITE
                 setGroupAlbumsByTitle NOTIFY librarySettingsChanged)

  // Settings (General)
  Q_PROPERTY(
      QString language READ language WRITE setLanguage NOTIFY settingsChanged)
  Q_PROPERTY(QString startupAction READ startupAction WRITE setStartupAction
                 NOTIFY settingsChanged)
  Q_PROPERTY(QString closeAction READ closeAction WRITE setCloseAction NOTIFY
                 settingsChanged)
  Q_PROPERTY(QString minimizeAction READ minimizeAction WRITE setMinimizeAction
                 NOTIFY settingsChanged)
  Q_PROPERTY(bool singleInstance READ singleInstance WRITE setSingleInstance
                 NOTIFY settingsChanged)
  Q_PROPERTY(QString updateCheckInterval READ updateCheckInterval WRITE
                 setUpdateCheckInterval NOTIFY settingsChanged)
  Q_PROPERTY(bool showNotifications READ showNotifications WRITE
                 setShowNotifications NOTIFY settingsChanged)
  Q_PROPERTY(int notificationDurationSec READ notificationDurationSec WRITE
                 setNotificationDurationSec NOTIFY settingsChanged)
  Q_PROPERTY(bool suppressNotificationsWhenFocused READ
                 suppressNotificationsWhenFocused WRITE
                     setSuppressNotificationsWhenFocused NOTIFY settingsChanged)

  // Settings (Appearance)
  Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY
                 settingsChanged)
  Q_PROPERTY(int baseFontSize READ baseFontSize WRITE setBaseFontSize NOTIFY
                 settingsChanged)
  Q_PROPERTY(bool waveformSeekbar READ waveformSeekbar WRITE setWaveformSeekbar
                 NOTIFY settingsChanged)
  Q_PROPERTY(int tableRowHeight READ tableRowHeight WRITE setTableRowHeight
                 NOTIFY settingsChanged)
  Q_PROPERTY(bool tableAlternatingRows READ tableAlternatingRows WRITE
                 setTableAlternatingRows NOTIFY settingsChanged)
  Q_PROPERTY(QString artThumbnailQuality READ artThumbnailQuality WRITE
                 setArtThumbnailQuality NOTIFY settingsChanged)
  Q_PROPERTY(int artCacheLimitMb READ artCacheLimitMb WRITE setArtCacheLimitMb
                 NOTIFY settingsChanged)
  Q_PROPERTY(bool showStatusBar READ showStatusBar WRITE setShowStatusBar NOTIFY
                 settingsChanged)

  // Settings (Audio Output & Hardware Pipeline)
  Q_PROPERTY(QString audioBackend READ audioBackend WRITE setAudioBackend NOTIFY
                 audioSettingsChanged)
  Q_PROPERTY(QStringList availableAudioDevices READ availableAudioDevices NOTIFY
                 audioDevicesChanged)
  Q_PROPERTY(QString currentAudioDevice READ currentAudioDevice WRITE
                 setCurrentAudioDevice NOTIFY audioSettingsChanged)
  Q_PROPERTY(bool bitPerfectExclusive READ bitPerfectExclusive WRITE
                 setBitPerfectExclusive NOTIFY audioSettingsChanged)
  Q_PROPERTY(int bufferLatencyMs READ bufferLatencyMs WRITE setBufferLatencyMs
                 NOTIFY audioSettingsChanged)
  Q_PROPERTY(QString resamplerQuality READ resamplerQuality WRITE
                 setResamplerQuality NOTIFY audioSettingsChanged)
  Q_PROPERTY(QString ditherMode READ ditherMode WRITE setDitherMode NOTIFY
                 audioSettingsChanged)
  Q_PROPERTY(QString channelProcessing READ channelProcessing WRITE
                 setChannelProcessing NOTIFY audioSettingsChanged)
  Q_PROPERTY(int outputChannels READ outputChannels WRITE setOutputChannels
                 NOTIFY channelProcessingChanged)
  Q_PROPERTY(
      QVariantList channelMatrix READ channelMatrix NOTIFY channelMatrixChanged)
  Q_PROPERTY(
      QVariantList channelLevels READ channelLevels NOTIFY channelLevelsChanged)

  // Settings (Equalizer & External DSP Plugins)
  Q_PROPERTY(bool eqEnabled READ isEqEnabled WRITE setEqEnabled NOTIFY
                 eqEnabledChanged)
  Q_PROPERTY(int eqMode READ eqMode WRITE setEqMode NOTIFY eqModeChanged)
  Q_PROPERTY(qreal eqPreampDb READ eqPreampDb WRITE setEqPreampDb NOTIFY
                 eqPreampDbChanged)
  Q_PROPERTY(
      QVariantList eqBandGains READ eqBandGains NOTIFY eqBandGainsChanged)
  Q_PROPERTY(
      QString eqPreset READ eqPreset WRITE setEqPreset NOTIFY eqPresetChanged)
  Q_PROPERTY(int eqBandCount READ eqBandCount WRITE setEqBandCount NOTIFY
                 eqBandCountChanged)
  Q_PROPERTY(
      QVariantList eqBandLabels READ eqBandLabels NOTIFY eqBandCountChanged)
  Q_PROPERTY(QVariantList peqBands READ peqBands NOTIFY peqBandsChanged)
  Q_PROPERTY(bool dspMasterEnabled READ isDspMasterEnabled WRITE
                 setDspMasterEnabled NOTIFY dspMasterEnabledChanged)
  Q_PROPERTY(int dspRoutingOrder READ dspRoutingOrder WRITE setDspRoutingOrder
                 NOTIFY dspRoutingOrderChanged)
  Q_PROPERTY(QVariantList discoveredDspPlugins READ discoveredDspPlugins NOTIFY
                 dspPluginsChanged)
  Q_PROPERTY(QString primaryDspDirectory READ primaryDspDirectory CONSTANT)

  // Settings (Hotkeys & Accelerators)
  Q_PROPERTY(bool globalMediaKeysEnabled READ globalMediaKeysEnabled WRITE
                 setGlobalMediaKeysEnabled NOTIFY hotkeysChanged)
  Q_PROPERTY(QVariantList hotkeysModel READ hotkeysModel NOTIFY hotkeysChanged)

  // Settings (Metadata & Playback Thresholds)
  Q_PROPERTY(int scrobbleThresholdPercent READ scrobbleThresholdPercent WRITE
                 setScrobbleThresholdPercent NOTIFY metadataSettingsChanged)
  Q_PROPERTY(int scrobbleThresholdTimeSec READ scrobbleThresholdTimeSec WRITE
                 setScrobbleThresholdTimeSec NOTIFY metadataSettingsChanged)
  Q_PROPERTY(QString lyricsProviderOrder READ lyricsProviderOrder WRITE
                 setLyricsProviderOrder NOTIFY metadataSettingsChanged)
  Q_PROPERTY(bool autoFetchLyrics READ autoFetchLyrics WRITE setAutoFetchLyrics
                 NOTIFY metadataSettingsChanged)
  Q_PROPERTY(
      bool fetchArtistImagesOnline READ fetchArtistImagesOnline WRITE
          setFetchArtistImagesOnline NOTIFY fetchArtistImagesOnlineChanged)

  // Settings (Diagnostics & Advanced)
  Q_PROPERTY(QString loggingVerbosity READ loggingVerbosity WRITE
                 setLoggingVerbosity NOTIFY diagnosticsSettingsChanged)

  // Undo / Redo
  Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoRedoChanged)
  Q_PROPERTY(bool canRedo READ canRedo NOTIFY undoRedoChanged)
  Q_PROPERTY(QString undoActionName READ undoActionName NOTIFY undoRedoChanged)
  Q_PROPERTY(QString redoActionName READ redoActionName NOTIFY undoRedoChanged)

public:
  explicit QtBridge(core::PlayerService &player, core::LibraryService &library,
                    adapters::ThemeLoader *themeLoader = nullptr,
                    QObject *parent = nullptr);
  ~QtBridge() override;

  [[nodiscard]] AlbumListModel *albumModel() const { return m_albumModel; }
  [[nodiscard]] TrackListModel *trackModel() const { return m_trackModel; }
  [[nodiscard]] TrackListModel *albumDetailTrackModel() const {
    return m_albumDetailTrackModel;
  }
  [[nodiscard]] TrackListModel *queueTrackModel() const {
    return m_queueTrackModel;
  }
  [[nodiscard]] TrackListModel *historyTrackModel() const {
    return m_historyTrackModel;
  }
  [[nodiscard]] TabListModel *tabModel() const { return m_tabModel; }
  [[nodiscard]] LayoutModel *layoutModel() const { return m_layoutModel; }
  [[nodiscard]] ViewRegistryModel *viewRegistry() const {
    return m_viewRegistryModel;
  }
  [[nodiscard]] bool canUndo() const { return !m_undoStack.empty(); }
  [[nodiscard]] bool canRedo() const { return !m_redoStack.empty(); }
  [[nodiscard]] QString undoActionName() const;
  [[nodiscard]] QString redoActionName() const;
  [[nodiscard]] adapters::ThemeLoader *theme() const { return m_themeLoader; }

  [[nodiscard]] QString currentTrackTitle() const {
    return m_currentTrackTitle;
  }
  [[nodiscard]] QString currentArtist() const { return m_currentArtist; }
  [[nodiscard]] QString currentAlbum() const { return m_currentAlbum; }
  [[nodiscard]] QString currentYear() const { return m_currentYear; }
  [[nodiscard]] QString currentGenre() const { return m_currentGenre; }
  [[nodiscard]] QString currentCodec() const { return m_currentCodec; }
  [[nodiscard]] QString currentAudioSpecs() const {
    return m_currentAudioSpecs;
  }
  [[nodiscard]] QString currentArtHash() const { return m_currentArtHash; }
  [[nodiscard]] QString currentArtUrl() const;
  [[nodiscard]] QString currentFilePath() const { return m_currentFilePath; }
  [[nodiscard]] QString currentFileSizeStr() const {
    return m_currentFileSizeStr;
  }
  [[nodiscard]] int currentBitrate() const { return m_currentBitrate; }
  [[nodiscard]] int currentSampleRate() const { return m_currentSampleRate; }
  [[nodiscard]] int currentBitDepth() const { return m_currentBitDepth; }
  [[nodiscard]] int currentChannels() const { return m_currentChannels; }
  [[nodiscard]] bool isPlaying() const { return m_isPlaying; }
  [[nodiscard]] qint64 positionMs() const { return m_positionMs; }
  [[nodiscard]] qint64 durationMs() const { return m_durationMs; }
  [[nodiscard]] QString positionStr() const { return m_positionStr; }
  [[nodiscard]] QString durationStr() const { return m_durationStr; }
  [[nodiscard]] float volume() const { return m_volume; }
  [[nodiscard]] bool isMuted() const { return m_isMuted; }
  [[nodiscard]] bool volumeLocked() const { return m_volumeLocked; }
  [[nodiscard]] bool showRemainingTime() const { return m_showRemainingTime; }
  [[nodiscard]] Q_INVOKABLE QString formatDuration(qint64 ms) const;

  [[nodiscard]] QString currentLyrics() const { return m_currentLyrics; }
  [[nodiscard]] bool hasLyrics() const { return m_hasLyrics; }
  [[nodiscard]] bool isLyricsSynchronized() const {
    return m_isLyricsSynchronized;
  }
  [[nodiscard]] QVariantList currentLyricsLines() const {
    return m_currentLyricsLines;
  }
  [[nodiscard]] int activeLyricIndex() const { return m_activeLyricIndex; }

  [[nodiscard]] QVariantList visualizerBands() const {
    return m_visualizerBands;
  }
  [[nodiscard]] QVariantList visualizerPeaks() const {
    return m_visualizerPeaks;
  }
  [[nodiscard]] QVariantList visualizerWaveform() const {
    return m_visualizerWaveform;
  }
  [[nodiscard]] float visualizerLevel() const { return m_visualizerLevel; }
  [[nodiscard]] int visualizerStyle() const;
  Q_INVOKABLE void setVisualizerStyle(int style);
  [[nodiscard]] QString activeVisualizerId() const;
  Q_INVOKABLE void setActiveVisualizerId(const QString &pluginId);
  [[nodiscard]] Q_INVOKABLE QVariantList getAvailableVisualizers() const;
  [[nodiscard]] QString activeVisualizerName() const;
  [[nodiscard]] bool hasActiveVisualizerPlugin() const;
  Q_INVOKABLE void openVisualizerView();
  Q_INVOKABLE void openVisualizerWindow();

  [[nodiscard]] int repeatMode() const;
  [[nodiscard]] int shuffleMode() const;
  [[nodiscard]] int queueRemainingCount() const;
  [[nodiscard]] QString queueRemainingDurationStr() const;
  [[nodiscard]] int upNextCount() const;
  [[nodiscard]] QStringList availablePlaylists() const;

  [[nodiscard]] int totalAlbums() const;
  [[nodiscard]] int totalTracks() const;
  [[nodiscard]] QString totalDurationStr() const;
  [[nodiscard]] QString totalLibrarySizeStr() const;
  [[nodiscard]] QStringList genresList() const { return m_genresList; }
  [[nodiscard]] QStringList artistsList() const { return m_artistsList; }
  [[nodiscard]] int totalUntaggedTracks() const {
    return m_totalUntaggedTracks;
  }
  [[nodiscard]] bool hasUntaggedTracks() const {
    return m_totalUntaggedTracks > 0;
  }

  [[nodiscard]] bool isScanning() const { return m_isScanning; }
  [[nodiscard]] QString scanStatusText() const { return m_scanStatusText; }
  [[nodiscard]] int scanScanned() const { return m_scanScanned; }
  [[nodiscard]] int scanTotal() const { return m_scanTotal; }

  [[nodiscard]] QString selectedAlbumTitle() const {
    return m_selectedAlbumTitle;
  }
  [[nodiscard]] QString selectedAlbumArtist() const {
    return m_selectedAlbumArtist;
  }
  [[nodiscard]] QString selectedAlbumYear() const {
    return m_selectedAlbumYear;
  }
  [[nodiscard]] QString selectedAlbumGenre() const {
    return m_selectedAlbumGenre;
  }
  [[nodiscard]] QString selectedAlbumQuality() const {
    return m_selectedAlbumQuality;
  }
  [[nodiscard]] QString selectedAlbumDuration() const {
    return m_selectedAlbumDuration;
  }
  [[nodiscard]] int selectedAlbumTrackCount() const {
    return m_selectedAlbumTrackCount;
  }
  [[nodiscard]] QString selectedAlbumArtHash() const {
    return m_selectedAlbumArtHash;
  }

  // Playback & DSP Settings Getters
  [[nodiscard]] bool gaplessPlayback() const { return m_gaplessPlayback; }
  [[nodiscard]] bool crossfadeEnabled() const { return m_crossfadeEnabled; }
  [[nodiscard]] qreal crossfadeDurationSec() const {
    return m_crossfadeDurationSec;
  }
  [[nodiscard]] QString crossfadeCurve() const { return m_crossfadeCurve; }
  [[nodiscard]] QString replayGainMode() const { return m_replayGainMode; }
  [[nodiscard]] int replayGainPreampDb() const { return m_replayGainPreampDb; }
  [[nodiscard]] int replayGainPreampWithoutGainDb() const {
    return m_replayGainPreampWithoutGainDb;
  }
  [[nodiscard]] bool truePeakLimiter() const { return m_truePeakLimiter; }
  [[nodiscard]] int shortSeekStepSec() const { return m_shortSeekStepSec; }
  [[nodiscard]] int longSeekStepSec() const { return m_longSeekStepSec; }
  [[nodiscard]] bool stopAfterCurrentTrack() const {
    return m_stopAfterCurrentTrack;
  }

  // Queue Ergonomics Settings Getters
  [[nodiscard]] QString doubleClickAction() const {
    return m_doubleClickAction;
  }
  [[nodiscard]] QString middleClickAction() const {
    return m_middleClickAction;
  }
  [[nodiscard]] QString queueAutoFillMode() const {
    return m_queueAutoFillMode;
  }
  [[nodiscard]] int historyRetentionLimit() const {
    return m_historyRetentionLimit;
  }

  // Library & Formats Settings Getters
  [[nodiscard]] QStringList monitoredFolders() const {
    return m_monitoredFolders;
  }
  [[nodiscard]] bool filesystemWatcher() const { return m_filesystemWatcher; }
  [[nodiscard]] bool autoScanOnStartup() const { return m_autoScanOnStartup; }
  [[nodiscard]] QStringList formatFilters() const { return m_formatFilters; }
  [[nodiscard]] QStringList availableFormatFilterGroups() const;
  [[nodiscard]] QStringList audioFileNameFilters() const;
  [[nodiscard]] QString excludeFolders() const { return m_excludeFolders; }
  [[nodiscard]] QString artworkPriority() const { return m_artworkPriority; }
  [[nodiscard]] bool groupAlbumsByTitle() const { return m_groupAlbumsByTitle; }

  // General Settings Getters
  [[nodiscard]] QString language() const { return m_language; }
  [[nodiscard]] QString startupAction() const { return m_startupAction; }
  [[nodiscard]] QString closeAction() const { return m_closeAction; }
  [[nodiscard]] QString minimizeAction() const { return m_minimizeAction; }
  [[nodiscard]] bool singleInstance() const { return m_singleInstance; }
  [[nodiscard]] QString updateCheckInterval() const {
    return m_updateCheckInterval;
  }
  [[nodiscard]] bool showNotifications() const { return m_showNotifications; }
  [[nodiscard]] int notificationDurationSec() const {
    return m_notificationDurationSec;
  }
  [[nodiscard]] bool suppressNotificationsWhenFocused() const {
    return m_suppressNotificationsWhenFocused;
  }

  // Appearance Settings Getters
  [[nodiscard]] QString fontFamily() const { return m_fontFamily; }
  [[nodiscard]] int baseFontSize() const { return m_baseFontSize; }
  [[nodiscard]] bool waveformSeekbar() const { return m_waveformSeekbar; }
  [[nodiscard]] int tableRowHeight() const { return m_tableRowHeight; }
  [[nodiscard]] bool tableAlternatingRows() const {
    return m_tableAlternatingRows;
  }
  [[nodiscard]] QString artThumbnailQuality() const {
    return m_artThumbnailQuality;
  }
  [[nodiscard]] int artCacheLimitMb() const { return m_artCacheLimitMb; }
  [[nodiscard]] bool showStatusBar() const { return m_showStatusBar; }

  // Audio Output Settings Getters
  [[nodiscard]] QString audioBackend() const { return m_audioBackend; }
  [[nodiscard]] QStringList availableAudioDevices() const {
    return m_availableAudioDevices;
  }
  [[nodiscard]] QString currentAudioDevice() const {
    return m_currentAudioDevice;
  }
  [[nodiscard]] bool bitPerfectExclusive() const {
    return m_bitPerfectExclusive;
  }
  [[nodiscard]] int bufferLatencyMs() const { return m_bufferLatencyMs; }
  [[nodiscard]] QString resamplerQuality() const { return m_resamplerQuality; }
  [[nodiscard]] QString ditherMode() const { return m_ditherMode; }
  [[nodiscard]] QString channelProcessing() const {
    return m_channelProcessing;
  }
  [[nodiscard]] int outputChannels() const;
  void setOutputChannels(int channels);
  [[nodiscard]] QVariantList channelMatrix() const;
  [[nodiscard]] QVariantList channelLevels() const;

  Q_INVOKABLE void setChannelMatrixCell(int outChannel, int inChannel,
                                        double gain);
  Q_INVOKABLE double getChannelMatrixCell(int outChannel, int inChannel) const;
  Q_INVOKABLE void setChannelMatrixPreset(int preset);
  Q_INVOKABLE int getChannelMatrixPreset() const;
  Q_INVOKABLE void normalizeChannelMatrix();
  Q_INVOKABLE void resetChannelMatrixToIdentity();
  Q_INVOKABLE QString serializeChannelMatrix() const;
  Q_INVOKABLE bool loadSerializedChannelMatrix(const QString &json);
  Q_INVOKABLE QString channelName(int index) const;
  Q_INVOKABLE QString channelFullName(int index) const;
  Q_INVOKABLE void openChannelMatrix();

  // Hotkeys Settings Getters
  [[nodiscard]] bool globalMediaKeysEnabled() const {
    return m_globalMediaKeysEnabled;
  }
  [[nodiscard]] QVariantList hotkeysModel() const;

  // Metadata & Play Threshold Settings Getters
  [[nodiscard]] int scrobbleThresholdPercent() const {
    return m_scrobbleThresholdPercent;
  }
  [[nodiscard]] int scrobbleThresholdTimeSec() const {
    return m_scrobbleThresholdTimeSec;
  }
  [[nodiscard]] QString lyricsProviderOrder() const {
    return m_lyricsProviderOrder;
  }
  [[nodiscard]] bool autoFetchLyrics() const { return m_autoFetchLyrics; }
  [[nodiscard]] bool fetchArtistImagesOnline() const {
    return m_fetchArtistImagesOnline;
  }
  void setFetchArtistImagesOnline(bool enabled);
  [[nodiscard]] adapters::ArtistImageManager *artistImageManager() const;
  Q_INVOKABLE void clearArtistImageCache();
  Q_INVOKABLE QStringList registeredArtistImageServices() const;
  Q_INVOKABLE void requestArtistImage(const QString &artistName);

  // Diagnostics Settings Getters
  [[nodiscard]] QString loggingVerbosity() const { return m_loggingVerbosity; }

  // QML-invokable actions
  Q_INVOKABLE void scanDirectory(const QString &folderPath);
  Q_INVOKABLE int purgeMissingTracks();
  Q_INVOKABLE void clearLibrary();
  Q_INVOKABLE void search(const QString &query);
  Q_INVOKABLE void filterByLetter(const QString &letter);
  Q_INVOKABLE void filterByGenre(const QString &genre);
  Q_INVOKABLE void filterByArtist(const QString &artist);
  Q_INVOKABLE void filterByAlbum(const QString &album);
  [[nodiscard]] bool hiResOnly() const;
  Q_INVOKABLE void setHiResOnly(bool enable);
  Q_INVOKABLE void toggleHiResFilter();
  Q_INVOKABLE void resetFilters();
  Q_INVOKABLE void showAllTracks();
  Q_INVOKABLE void applyTabSource(const QString &sourceId);
  Q_INVOKABLE void applyLayoutPreset(const QString &presetId);
  Q_INVOKABLE void openAlbumDetails(const QString &albumTitle,
                                    const QString &albumArtist);
  Q_INVOKABLE void openArtistDetails(const QString &artist);
  Q_INVOKABLE void playArtistNow(const QString &artist);
  [[nodiscard]] Q_INVOKABLE int
  getArtistTrackCount(const QString &artist) const;
  [[nodiscard]] Q_INVOKABLE int
  getArtistAlbumCount(const QString &artist) const;
  Q_INVOKABLE void selectAlbum(const QString &albumTitle,
                               const QString &albumArtist) {
    openAlbumDetails(albumTitle, albumArtist);
  }
  Q_INVOKABLE void openUntaggedTracks();
  Q_INVOKABLE void playUntaggedTracks();
  Q_INVOKABLE void queueUntaggedTracks();
  Q_INVOKABLE void playAlbum(const QString &albumTitle,
                             const QString &albumArtist);
  Q_INVOKABLE void playTrack(const QString &trackId);
  Q_INVOKABLE void playTrackNow(const QString &trackId) { playTrack(trackId); }
  Q_INVOKABLE void playTrackAtIndex(int index);
  Q_INVOKABLE void playTrackFromDetail(int index);
  Q_INVOKABLE void playQueueTrack(int index);
  Q_INVOKABLE void queueTrack(const QString &trackId);

  // Queue operations
  Q_INVOKABLE void playNow(const QString &trackId);
  Q_INVOKABLE void playSelectionNow(const QStringList &selectedIds);
  Q_INVOKABLE void playNext(const QString &trackId);
  Q_INVOKABLE void playTracksNext(const QStringList &trackIds);
  Q_INVOKABLE void queueLast(const QString &trackId);
  Q_INVOKABLE void queueTracksLast(const QStringList &trackIds);
  Q_INVOKABLE void playNextInAlbumShuffle(const QStringList &trackIds);
  Q_INVOKABLE void playAlbumNow(const QString &albumTitle,
                                const QString &albumArtist);
  Q_INVOKABLE void playAlbumNext(const QString &albumTitle,
                                 const QString &albumArtist);
  Q_INVOKABLE void queueAlbumLast(const QString &albumTitle,
                                  const QString &albumArtist);
  /**
   * @brief Adds all tracks belonging to an album into a target playlist.
   * @param albumTitle Title of the album.
   * @param albumArtist Primary artist of the album.
   * @param playlistName Name of the destination playlist.
   * @return True if tracks were appended successfully.
   */
  Q_INVOKABLE bool addAlbumToPlaylist(const QString &albumTitle,
                                      const QString &albumArtist,
                                      const QString &playlistName);

  /**
   * @brief Opens the filesystem directory containing the album tracks.
   * @param albumTitle Title of the album.
   * @param albumArtist Primary artist of the album.
   */
  Q_INVOKABLE void showAlbumInFileManager(const QString &albumTitle,
                                          const QString &albumArtist);

  /**
   * @brief Retrieves all track entities for an album formatted for QML.
   * @param albumTitle Title of the album.
   * @param albumArtist Primary artist of the album.
   * @return List of track metadata maps.
   */
  [[nodiscard]] Q_INVOKABLE QVariantList
  getAlbumTracks(const QString &albumTitle, const QString &albumArtist) const;

  /**
   * @brief Initiates online artwork search for the specified album.
   * @param albumTitle Title of the album.
   * @param albumArtist Primary artist of the album.
   */
  Q_INVOKABLE void searchAlbumArtworkOnline(const QString &albumTitle,
                                            const QString &albumArtist);

  /**
   * @brief Exports the cover artwork of an album to a target file path.
   * @param albumTitle Title of the album.
   * @param albumArtist Primary artist of the album.
   * @param targetFilePath Destination image path on disk.
   * @return True if artwork was successfully extracted and written.
   */
  Q_INVOKABLE bool exportAlbumArtwork(const QString &albumTitle,
                                      const QString &albumArtist,
                                      const QString &targetFilePath);

  Q_INVOKABLE void removeFromQueue(int index);
  Q_INVOKABLE void moveQueueItem(int fromIndex, int toIndex);
  Q_INVOKABLE void clearQueue();
  Q_INVOKABLE void shuffleRemainingQueue();

  /**
   * @brief Exports the current playback queue into a new static playlist.
   * @param playlistName Name of the new playlist to create.
   * @return True if saved successfully.
   */
  Q_INVOKABLE bool saveQueueAsPlaylist(const QString &playlistName);

  // Mode toggles
  Q_INVOKABLE void setRepeatMode(int mode);
  Q_INVOKABLE void cycleRepeatMode();
  Q_INVOKABLE void setShuffleMode(int mode);
  Q_INVOKABLE void cycleShuffleMode();

  // Transport controls
  Q_INVOKABLE void togglePlayPause();
  Q_INVOKABLE void stop();
  Q_INVOKABLE void nextTrack();
  Q_INVOKABLE void previousTrack();
  Q_INVOKABLE void seek(qint64 posMs);
  Q_INVOKABLE void seekRelative(qint64 offsetMs);
  Q_INVOKABLE void setVolume(float volume);
  Q_INVOKABLE void toggleMute();
  Q_INVOKABLE void playAll();
  Q_INVOKABLE void shuffleAll();

  // Utilities
  Q_INVOKABLE void showInFileManager(const QString &filePath);
  Q_INVOKABLE void copyToClipboard(const QString &text);
  Q_INVOKABLE void seekToLyric(int lineIndex);
  Q_INVOKABLE void reloadLyrics();

  // Desktop Menu & File Operations
  Q_INVOKABLE void openAudioFile(const QString &filePath);
  Q_INVOKABLE void openFolder(const QString &folderPath, bool enqueue = false);
  Q_INVOKABLE void openCueSheet(const QString &cueFilePath);
  Q_INVOKABLE void openNetworkStream(const QString &streamUrl,
                                     const QString &streamName = QString());
  Q_INVOKABLE bool exportActiveView(const QString &filePath,
                                    const QString &format = QString());

  // Drag and Drop Operations
  Q_INVOKABLE void handleDropOnTracks(const QList<QUrl> &urls,
                                      bool playImmediately = true);
  Q_INVOKABLE void handleDropOnQueue(const QList<QUrl> &urls);
  Q_INVOKABLE void
  handleDropOnPlaylist(const QList<QUrl> &urls,
                       const QString &targetPlaylist = QString());
  Q_INVOKABLE void handleDropOnExplorer(const QList<QUrl> &urls);
  [[nodiscard]] static QStringList
  extractAudioFilesFromUrls(const QList<QUrl> &urls);

  // Edit & Undo Operations
  Q_INVOKABLE void undo();
  Q_INVOKABLE void redo();
  void pushUndoCommand(const QString &name, std::function<void()> undoFn,
                       std::function<void()> redoFn);
  Q_INVOKABLE bool updateTrackTags(const QString &trackId,
                                   const QVariantMap &tags);
  Q_INVOKABLE bool updateMultipleTrackTags(const QStringList &trackIds,
                                           const QVariantMap &tags);
  Q_INVOKABLE void deleteSelectedTracks(const QStringList &trackIds);
  Q_INVOKABLE bool deleteFilesFromDisk(const QStringList &trackIds);
  Q_INVOKABLE void setTracksRating(const QStringList &trackIds, int rating);
  [[nodiscard]] Q_INVOKABLE int getTrackRating(const QString &trackId) const;
  Q_INVOKABLE void toggleTracksFavorite(const QStringList &trackIds);
  [[nodiscard]] Q_INVOKABLE bool isTrackFavorite(const QString &trackId) const;
  [[nodiscard]] int currentTrackRating() const;
  [[nodiscard]] bool currentTrackFavorite() const;
  [[nodiscard]] bool syncRatingsToTags() const { return m_syncRatingsToTags; }
  Q_INVOKABLE void setSyncRatingsToTags(bool sync);
  Q_INVOKABLE void setCurrentTrackRating(int rating);
  Q_INVOKABLE void toggleCurrentTrackFavorite();

  // Multi-Track Tag & Art Editor
  [[nodiscard]] Q_INVOKABLE QVariantMap
  getSharedTrackTags(const QStringList &trackIds) const;
  Q_INVOKABLE bool extractCoverArtToFile(const QString &trackId,
                                         const QString &targetFilePath);
  Q_INVOKABLE bool replaceCoverArtFromFile(const QStringList &trackIds,
                                           const QString &imageFilePath);
  Q_INVOKABLE bool pasteCoverArtFromClipboard(const QStringList &trackIds);
  [[nodiscard]] Q_INVOKABLE bool clipboardHasImage() const;
  Q_INVOKABLE bool removeCoverArtFromTracks(const QStringList &trackIds);
  [[nodiscard]] bool coverArtArchiveEnabled() const {
    return m_coverArtArchiveEnabled;
  }
  Q_INVOKABLE void setCoverArtArchiveEnabled(bool enabled);
  [[nodiscard]] QString lastTagEditorError() const {
    return m_lastTagEditorError;
  }
  [[nodiscard]] int artRevision() const { return m_artRevision; }
  Q_INVOKABLE void searchCoverArtArchive(const QString &artist,
                                         const QString &album,
                                         const QString &title = QString());
  Q_INVOKABLE void downloadCoverArtArchive(const QString &mbid);
  Q_INVOKABLE void cancelCoverArtArchiveSearch();
  Q_INVOKABLE bool applyCoverArtArchiveToTracks(const QStringList &trackIds,
                                                const QString &mbid);
  void setAlbumArtProvider(AlbumArtImageProvider *provider);

  // Static Playlists & Reordering (Phase 4 / Issue #46)
  Q_INVOKABLE bool moveTrackInPlaylist(const QString &playlistName,
                                       int fromIndex, int toIndex);

  // Smart Auto-Playlists (Phase 4 / Issue #47)
  [[nodiscard]] Q_INVOKABLE QVariantList getBuiltInSmartPlaylists() const;
  void populateDefaultSmartPlaylists();

  // Physical Folder Navigation (Phase 4 / Issue #51)
  [[nodiscard]] Q_INVOKABLE QVariantList
  getDirectoryNodes(const QString &folderPath) const;
  Q_INVOKABLE void playPhysicalFolder(const QString &folderPath,
                                      bool enqueue = false);

  // Missing File Relocation & Health Inspector (Phase 4 / Issue #54)
  [[nodiscard]] Q_INVOKABLE QVariantList scanMissingTracks();
  Q_INVOKABLE int relocateMissingFolder(const QString &oldPrefix,
                                        const QString &newPrefix);
  [[nodiscard]] Q_INVOKABLE QVariantMap checkLibraryHealth();

  // Listening History & Grouping (Phase 4 / Issue #49)
  [[nodiscard]] Q_INVOKABLE QVariantList getListeningHistoryGrouped() const;

  Q_INVOKABLE void refreshHistory();

  // Playback & DSP Settings
  Q_INVOKABLE void setGaplessPlayback(bool enable);
  Q_INVOKABLE void setCrossfadeEnabled(bool enable);
  Q_INVOKABLE void setCrossfadeDurationSec(qreal sec);
  Q_INVOKABLE void setCrossfadeCurve(const QString &curve);
  Q_INVOKABLE void setReplayGainMode(const QString &mode);
  Q_INVOKABLE void setReplayGainPreampDb(int db);
  Q_INVOKABLE void setReplayGainPreampWithoutGainDb(int db);
  Q_INVOKABLE void setTruePeakLimiter(bool enable);
  Q_INVOKABLE void setShortSeekStepSec(int sec);
  Q_INVOKABLE void setLongSeekStepSec(int sec);
  Q_INVOKABLE void setStopAfterCurrentTrack(bool enable);
  Q_INVOKABLE void toggleStopAfterCurrentTrack() {
    setStopAfterCurrentTrack(!m_stopAfterCurrentTrack);
  }
  Q_INVOKABLE void setPlaybackRate(qreal rate);
  [[nodiscard]] qreal playbackRate() const { return m_playbackRate; }
  Q_INVOKABLE void cyclePlaybackRate();
  Q_INVOKABLE void resetPlaybackRate() { setPlaybackRate(1.0); }
  Q_INVOKABLE void setLoopPointA();
  Q_INVOKABLE void setLoopPointB();
  Q_INVOKABLE void clearLoop();
  [[nodiscard]] qint64 loopPointA() const { return m_loopPointA; }
  [[nodiscard]] qint64 loopPointB() const { return m_loopPointB; }
  [[nodiscard]] bool isLoopActive() const {
    return m_loopPointA >= 0 && m_loopPointB > m_loopPointA;
  }
  Q_INVOKABLE void startSleepTimer(int minutes);
  Q_INVOKABLE void cancelSleepTimer();
  [[nodiscard]] bool isSleepTimerActive() const { return m_sleepTimerActive; }
  [[nodiscard]] int sleepTimerRemainingSec() const {
    return m_sleepTimerRemainingSec;
  }
  [[nodiscard]] bool sleepStopAfterTrack() const {
    return m_sleepStopAfterTrack;
  }
  Q_INVOKABLE void setSleepStopAfterTrack(bool enable);
  [[nodiscard]] bool sleepSmoothFadeOut() const { return m_sleepSmoothFadeOut; }
  Q_INVOKABLE void setSleepSmoothFadeOut(bool enable);

  [[nodiscard]] QVariantList waveformPeaks() const { return m_waveformPeaks; }
  Q_INVOKABLE void loadWaveform(const QString &filePath);

  // Queue Settings
  Q_INVOKABLE void setDoubleClickAction(const QString &action);
  Q_INVOKABLE void setMiddleClickAction(const QString &action);
  Q_INVOKABLE void setQueueAutoFillMode(const QString &mode);
  Q_INVOKABLE void setHistoryRetentionLimit(int limit);
  Q_INVOKABLE void clearPlaybackHistory();

  // Library & Folders Settings
  Q_INVOKABLE void addMonitoredFolder(const QString &folderPath);
  Q_INVOKABLE void removeMonitoredFolder(int index);
  Q_INVOKABLE void removeMonitoredFolderPath(const QString &folderPath);
  Q_INVOKABLE void rescanMonitoredFolder(const QString &folderPath);
  Q_INVOKABLE void rescanAllMonitoredFolders();
  Q_INVOKABLE void incrementalQuickScan();
  Q_INVOKABLE void setFilesystemWatcher(bool enable);
  Q_INVOKABLE void setAutoScanOnStartup(bool enable);
  Q_INVOKABLE void setFormatFilters(const QStringList &formats);
  Q_INVOKABLE void setFormatFilterEnabled(const QString &format, bool enabled);
  [[nodiscard]] Q_INVOKABLE bool
  isFormatFilterEnabled(const QString &format) const;
  Q_INVOKABLE void setExcludeFolders(const QString &patterns);
  Q_INVOKABLE void setArtworkPriority(const QString &priority);
  Q_INVOKABLE void setGroupAlbumsByTitle(bool enabled);
  Q_INVOKABLE void exportDatabaseBackup(const QString &targetFilePath);
  Q_INVOKABLE void optimizeDatabase();
  Q_INVOKABLE bool createPlaylist(const QString &name);
  Q_INVOKABLE bool createSmartPlaylist(const QString &name,
                                       const QString &rulesJson);
  Q_INVOKABLE bool importPlaylist(const QString &filePath);
  Q_INVOKABLE bool addTracksToPlaylist(const QString &playlistName,
                                       const QVariantList &tracks);
  Q_INVOKABLE bool removeTracksFromPlaylist(const QString &playlistName,
                                            const QVariantList &tracks);
  Q_INVOKABLE void openPlaylist(const QString &playlistName);
  Q_INVOKABLE void playPlaylist(const QString &playlistName);
  Q_INVOKABLE void playPlaylistNext(const QString &playlistName);
  Q_INVOKABLE void queuePlaylistLast(const QString &playlistName);
  Q_INVOKABLE bool renamePlaylist(const QString &oldName,
                                  const QString &newName);
  Q_INVOKABLE bool duplicatePlaylist(const QString &playlistName);
  Q_INVOKABLE bool exportPlaylistFile(const QString &playlistName,
                                      const QString &targetFilePath);
  Q_INVOKABLE bool deletePlaylist(const QString &playlistName);
  [[nodiscard]] Q_INVOKABLE bool
  isSmartPlaylist(const QString &playlistName) const;
  [[nodiscard]] Q_INVOKABLE QString
  getSmartPlaylistRules(const QString &playlistName) const;
  Q_INVOKABLE bool updateSmartPlaylistRules(const QString &playlistName,
                                            const QString &rulesJson);
  Q_INVOKABLE int deduplicateTracks();
  Q_INVOKABLE bool clearCoverArtCache() {
    clearArtCache();
    return true;
  }
  Q_INVOKABLE QString getLogFilePath() const;
  [[nodiscard]] QVariantMap audioPipelineDiagnostics() const;

  // Table Columns Management (Issue #11)
  [[nodiscard]] QVariantMap tableColumns() const;
  [[nodiscard]] QStringList tableColumnKeys() const;
  [[nodiscard]] Q_INVOKABLE bool isColumnVisible(const QString &colKey) const;
  [[nodiscard]] Q_INVOKABLE int getColumnWidth(const QString &colKey) const;
  Q_INVOKABLE void setColumnVisible(const QString &colKey, bool visible);
  Q_INVOKABLE void toggleColumnVisible(const QString &colKey);
  Q_INVOKABLE void setColumnWidth(const QString &colKey, int width);
  Q_INVOKABLE void autoSizeColumn(const QString &colKey);
  Q_INVOKABLE void autoSizeAllColumns();
  Q_INVOKABLE void resetTableColumns();
  Q_INVOKABLE void moveColumn(int fromIndex, int toIndex);
  Q_INVOKABLE void setColumnOrder(const QStringList &orderKeys);
  [[nodiscard]] Q_INVOKABLE QStringList tableColumnOrder() const;

  // Window Geometry & Layout (Issue #14)
  Q_INVOKABLE void saveWindowGeometry(int x, int y, int width, int height,
                                      bool isMaximized);
  [[nodiscard]] Q_INVOKABLE QVariantMap
  loadWindowGeometry(int defaultWidth = 1400, int defaultHeight = 840);

  [[nodiscard]] int leftPanelWidth() const { return m_leftPanelWidth; }
  Q_INVOKABLE void setLeftPanelWidth(int width);
  [[nodiscard]] bool showLeftPanel() const { return m_showLeftPanel; }
  Q_INVOKABLE void setShowLeftPanel(bool show);
  [[nodiscard]] int rightPanelWidth() const { return m_rightPanelWidth; }
  Q_INVOKABLE void setRightPanelWidth(int width);
  [[nodiscard]] bool showRightPanel() const { return m_showRightPanel; }
  Q_INVOKABLE void setShowRightPanel(bool show);
  [[nodiscard]] int columnBrowserHeight() const {
    return m_columnBrowserHeight;
  }
  Q_INVOKABLE void setColumnBrowserHeight(int height);
  [[nodiscard]] bool showColumnBrowser() const { return m_showColumnBrowser; }
  Q_INVOKABLE void setShowColumnBrowser(bool show);
  [[nodiscard]] int activeWorkspaceViewMode() const {
    return m_activeWorkspaceViewMode;
  }
  Q_INVOKABLE void setActiveWorkspaceViewMode(int mode);
  [[nodiscard]] int activeNavSection() const { return m_activeNavSection; }
  Q_INVOKABLE void setActiveNavSection(int nav);
  [[nodiscard]] QString activePlaylistName() const {
    return m_activePlaylistName;
  }
  Q_INVOKABLE void setActivePlaylistName(const QString &name);

  // Playback Session Restore (Issue #15)
  Q_INVOKABLE void savePlaybackSession();
  Q_INVOKABLE void restorePlaybackSession();

  // General Settings
  Q_INVOKABLE void setLanguage(const QString &lang);
  Q_INVOKABLE void setStartupAction(const QString &action);
  Q_INVOKABLE void setCloseAction(const QString &action);
  Q_INVOKABLE void setMinimizeAction(const QString &action);
  Q_INVOKABLE void setSingleInstance(bool enable);
  Q_INVOKABLE void setUpdateCheckInterval(const QString &interval);
  Q_INVOKABLE void setShowNotifications(bool enable);
  Q_INVOKABLE void setNotificationDurationSec(int sec);
  Q_INVOKABLE void setSuppressNotificationsWhenFocused(bool enable);

  // Appearance Settings
  Q_INVOKABLE void setFontFamily(const QString &font);
  Q_INVOKABLE void setBaseFontSize(int size);
  Q_INVOKABLE void setWaveformSeekbar(bool enable);
  Q_INVOKABLE void setTableRowHeight(int height);
  Q_INVOKABLE void setTableAlternatingRows(bool enable);
  Q_INVOKABLE void setArtThumbnailQuality(const QString &quality);
  Q_INVOKABLE void setArtCacheLimitMb(int limitMb);
  Q_INVOKABLE void setShowStatusBar(bool enable);

  // Audio Output Settings
  Q_INVOKABLE void setAudioBackend(const QString &backend);
  Q_INVOKABLE void setCurrentAudioDevice(const QString &device);
  Q_INVOKABLE void setBitPerfectExclusive(bool exclusive);
  Q_INVOKABLE void setBufferLatencyMs(int ms);
  Q_INVOKABLE void setResamplerQuality(const QString &quality);
  Q_INVOKABLE void setDitherMode(const QString &mode);
  Q_INVOKABLE void setChannelProcessing(const QString &mode);

  // Hotkeys & Accelerators Settings
  /**
   * @brief Sets whether global media keys hook is enabled.
   * @param enable True to capture media keys globally.
   */
  Q_INVOKABLE void setGlobalMediaKeysEnabled(bool enable);

  /**
   * @brief Rebinds a shortcut key sequence for a specific action.
   * @param actionId Unique action identifier.
   * @param keySequence New key sequence string.
   */
  Q_INVOKABLE void setHotkey(const QString &actionId,
                             const QString &keySequence);

  /**
   * @brief Restores all hotkeys and keyboard accelerators to default sequences.
   */
  Q_INVOKABLE void restoreDefaultHotkeys();

  /**
   * @brief Checks if a proposed key sequence conflicts with an existing hotkey.
   * @param actionId Action being edited (ignored during check).
   * @param keySequence Proposed shortcut key sequence.
   * @return Conflicting action name, or empty string if no conflict.
   */
  [[nodiscard]] Q_INVOKABLE QString checkHotkeyConflict(
      const QString &actionId, const QString &keySequence) const;

  /**
   * @brief Retrieves active key sequence bound to an action ID.
   * @param actionId Action identifier.
   * @return Key sequence string, or empty string.
   */
  [[nodiscard]] Q_INVOKABLE QString
  getHotkeySequence(const QString &actionId) const;

  /**
   * @brief Exports current hotkey configuration to a JSON keymap file.
   * @param filePath Target JSON file path.
   * @return True if exported successfully.
   */
  [[nodiscard]] Q_INVOKABLE bool exportHotkeys(const QString &filePath) const;

  /**
   * @brief Imports hotkey configuration from a JSON keymap file.
   * @param filePath Source JSON file path.
   * @return True if imported successfully.
   */
  Q_INVOKABLE bool importHotkeys(const QString &filePath);

  /**
   * @brief Dispatches an in-app non-blocking toast notification banner.
   * @param message Banner text to display.
   * @param type Notification variant ("info", "success", "warning", "error").
   */
  Q_INVOKABLE void showToast(const QString &message,
                             const QString &type = QStringLiteral("info"));

  // Internationalization & Locale
  [[nodiscard]] Q_INVOKABLE QStringList availableLanguages() const;
  void setQmlEngine(class QQmlApplicationEngine *engine);

  // Metadata & Play Threshold Settings
  /**
   * @brief Sets the scrobble threshold percentage (50% - 100%).
   * @param percent Track playback percentage before play/scrobble event fires.
   */
  Q_INVOKABLE void setScrobbleThresholdPercent(int percent);

  /**
   * @brief Sets the scrobble threshold duration in seconds (30s - 300s).
   * @param sec Maximum playback duration in seconds required before play/scrobble event fires.
   */
  Q_INVOKABLE void setScrobbleThresholdTimeSec(int sec);

  /**
   * @brief Sets the preferred priority order for synchronized lyrics lookup.
   * @param order Priority mode name.
   */
  Q_INVOKABLE void setLyricsProviderOrder(const QString &order);

  /**
   * @brief Sets whether missing lyrics are fetched automatically online.
   * @param enable True to auto-fetch missing lyrics.
   */
  Q_INVOKABLE void setAutoFetchLyrics(bool enable);

  // Diagnostics & Advanced Settings
  /**
   * @brief Sets the diagnostics logging verbosity level.
   * @param level Verbosity string ("Trace", "Debug", "Info", "Warning",
   * "Error").
   */
  Q_INVOKABLE void setLoggingVerbosity(const QString &level);

  /**
   * @brief Opens the system file manager to the application logs directory.
   */
  Q_INVOKABLE void openLogDirectory();

  /**
   * @brief Exports a comprehensive diagnostic report to the specified file
   * path.
   * @param targetFilePath Destination file path or file URL.
   */
  Q_INVOKABLE void exportDiagnosticsReport(const QString &targetFilePath);

  /**
   * @brief Emits a request to open the real-time audio stream diagnostics view.
   */
  Q_INVOKABLE void openAudioDiagnostics();

  /**
   * @brief Runs an SQLite database integrity check and returns verification
   * status.
   * @return Status message describing database health.
   */
  Q_INVOKABLE QString checkDatabaseIntegrity();

  /**
   * @brief Resets all user settings and preferences to factory default values.
   */
  Q_INVOKABLE void resetAllSettingsToDefaults();

  Q_INVOKABLE void setShowRemainingTime(bool enable);
  Q_INVOKABLE void setVolumeLocked(bool locked);

  // Maintenance Utilities
  Q_INVOKABLE void clearArtCache();
  Q_INVOKABLE void checkForUpdates();
  Q_INVOKABLE void refreshAudioDevices();

  // Dynamic Plugins & SDK Management
  void setPluginManager(adapters::PluginManager *manager);
  [[nodiscard]] adapters::PluginManager *pluginManager() const {
    return m_pluginManager;
  }

  [[nodiscard]] Q_INVOKABLE QVariantList getDiscoveredPlugins() const;
  Q_INVOKABLE bool setPluginEnabled(const QString &pluginId, bool enabled);
  Q_INVOKABLE void openPluginsDirectory();
  Q_INVOKABLE void scanPlugins();
  Q_INVOKABLE bool installPlugin(const QString &filePath);
  Q_INVOKABLE bool removePlugin(const QString &pluginId);
  [[nodiscard]] Q_INVOKABLE bool
  isPluginPendingRemoval(const QString &pluginId) const;
  [[nodiscard]] Q_INVOKABLE QStringList getPendingRemovalPlugins() const;
  [[nodiscard]] Q_INVOKABLE QVariantMap
  getPluginDetails(const QString &pluginId) const;
  Q_INVOKABLE bool triggerPluginAction(const QString &pluginId,
                                       const QString &actionId);
  Q_INVOKABLE bool showPluginWindow(const QString &pluginId);
  Q_INVOKABLE bool hidePluginWindow(const QString &pluginId);
  [[nodiscard]] Q_INVOKABLE bool
  isPluginWindowVisible(const QString &pluginId) const;
  [[nodiscard]] Q_INVOKABLE QVariantList
  getPluginSettings(const QString &pluginId) const;
  Q_INVOKABLE bool setPluginSetting(const QString &pluginId, const QString &key,
                                    const QString &value);
  [[nodiscard]] Q_INVOKABLE QVariantList
  renderPluginPanel(const QString &pluginId, const QString &panelId) const;
  [[nodiscard]] Q_INVOKABLE int
  getPluginPanelRefreshMs(const QString &pluginId,
                          const QString &panelId) const;
  Q_INVOKABLE void dispatchPluginPanelEvent(const QString &pluginId,
                                            const QString &panelId,
                                            int eventType,
                                            const QString &controlId = {},
                                            int intValue = 0,
                                            const QString &strValue = {});

  // Equalizer & DSP Management
  [[nodiscard]] bool isEqEnabled() const;
  Q_INVOKABLE void setEqEnabled(bool enabled);
  [[nodiscard]] qreal eqPreampDb() const;
  Q_INVOKABLE void setEqPreampDb(qreal gainDb);
  [[nodiscard]] QVariantList eqBandGains() const;
  Q_INVOKABLE void setEqBandGain(int bandIndex, qreal gainDb);
  [[nodiscard]] QString eqPreset() const;
  Q_INVOKABLE void setEqPreset(const QString &preset);
  Q_INVOKABLE void resetEq();
  [[nodiscard]] int eqBandCount() const;
  Q_INVOKABLE void setEqBandCount(int count);
  [[nodiscard]] QVariantList eqBandLabels() const;

  [[nodiscard]] int eqMode() const;
  Q_INVOKABLE void setEqMode(int mode);
  [[nodiscard]] QVariantList peqBands() const;
  Q_INVOKABLE void setPeqBand(int index, int type, qreal freq, qreal gain,
                              qreal q, bool enabled);
  Q_INVOKABLE void addPeqBand(int type = 0, qreal freq = 1000.0,
                              qreal gain = 0.0, qreal q = 1.414);
  Q_INVOKABLE void removePeqBand(int index);
  Q_INVOKABLE void resetPeq();
  Q_INVOKABLE QVariantList calculateResponseCurve(int numPoints = 128) const;
  Q_INVOKABLE bool importEqFile(const QString &filePath);
  Q_INVOKABLE bool importEqText(const QString &content);
  Q_INVOKABLE QString exportEqText() const;
  Q_INVOKABLE bool exportEqFile(const QString &filePath) const;
  Q_INVOKABLE QVariantList searchAutoEq(const QString &query) const;
  Q_INVOKABLE bool applyAutoEqProfile(const QString &profileId);
  Q_INVOKABLE void fetchOnlineAutoEq(const QString &url, const QString &model,
                                     const QString &source);
  Q_INVOKABLE QString autoEqAttribution() const;

  [[nodiscard]] bool isDspMasterEnabled() const;
  Q_INVOKABLE void setDspMasterEnabled(bool enabled);
  [[nodiscard]] int dspRoutingOrder() const;
  Q_INVOKABLE void setDspRoutingOrder(int order);
  [[nodiscard]] QVariantList discoveredDspPlugins() const;
  [[nodiscard]] QString primaryDspDirectory() const;
  Q_INVOKABLE void openDspDirectory();
  Q_INVOKABLE void scanDspPlugins();
  Q_INVOKABLE bool setDspPluginEnabled(const QString &pluginId, bool enabled);
  Q_INVOKABLE void setAllDspPluginsEnabled(bool enabled);
  Q_INVOKABLE bool showDspPluginWindow(const QString &pluginId);
  Q_INVOKABLE bool hideDspPluginWindow(const QString &pluginId);
  [[nodiscard]] Q_INVOKABLE bool
  isDspPluginWindowVisible(const QString &pluginId) const;
  [[nodiscard]] Q_INVOKABLE bool
  isDspPluginWindowOpen(const QString &pluginId) const {
    return isDspPluginWindowVisible(pluginId);
  }

signals:
  void hiResFilterChanged();
  void filtersReset();
  void playbackChanged();
  void positionChanged();
  void volumeChanged();
  void libraryStatsChanged();
  void scanningChanged();
  void selectedAlbumChanged();
  void scanFinished(int count);
  void playbackModeChanged();
  void queueChanged();
  void settingsChanged();
  void playbackSettingsChanged();
  void queueSettingsChanged();
  void librarySettingsChanged();
  void audioSettingsChanged();
  void audioDevicesChanged();
  void hotkeysChanged();
  void metadataSettingsChanged();
  void fetchArtistImagesOnlineChanged();
  void artistArtChanged(const QString &artistName);
  void diagnosticsSettingsChanged();
  void audioDiagnosticsRequested();
  void channelProcessingChanged();
  void channelMatrixChanged();
  void channelLevelsChanged();
  void openChannelMatrixRequested();
  void openVisualizerWindowRequested();
  void undoRedoChanged();
  void playbackRateChanged();
  void loopPointsChanged();
  void sleepTimerChanged();
  void playlistsChanged();
  void ratingsChanged();
  void currentTrackRatingChanged();
  void syncRatingsToTagsChanged();
  void coverArtArchiveEnabledChanged();
  void lastTagEditorErrorChanged();
  void artRevisionChanged();
  void coverArtSearchStarted();
  void coverArtSearchStatus(const QString &statusMessage);
  void coverArtSearchResultsReady(const QVariantList &results);
  void coverArtThumbnailReady(const QString &mbid, const QString &dataUrl);
  void coverArtSearchFailed(const QString &errorMessage);
  void coverArtArchiveReady(const QString &mbid, const QString &previewDataUrl);
  void coverArtArchiveDownloadFailed(const QString &mbid,
                                     const QString &errorMessage);
  void listeningHistoryChanged();
  void tableColumnsChanged();
  void viewLayoutChanged();
  void volumeLockedChanged();
  void showRemainingTimeChanged();
  void lyricsChanged();
  void activeLyricIndexChanged();
  void visualizerDataChanged();
  void visualizerStyleChanged();
  void toastRequested(const QString &message, const QString &type);
  void pluginsChanged();
  void pluginPanelUpdated(const QString &pluginId, const QString &panelId);
  void eqEnabledChanged();
  void eqPreampDbChanged();
  void eqBandGainsChanged();
  void eqPresetChanged();
  void eqBandCountChanged();
  void eqModeChanged();
  void peqBandsChanged();
  void onlineAutoEqLoaded(bool success, const QString &message);
  void dspMasterEnabledChanged();
  void dspRoutingOrderChanged();
  void dspPluginsChanged();
  void waveformPeaksChanged();

private:
  struct LyricLine {
    qint64 timeMs{-1};
    QString timeStr;
    QString text;
  };

  void setupPositionTimer();
  void setupVisualizerTimer();
  void updateVisualizerData();
  void updatePlaybackState(const core::Track &track);
  void loadLyricsForTrack(const QString &filePath);
  void parseLrcContent(const QString &content);
  void syncPluginPanelsToLayout();
  void updateActiveLyricIndex();
  void refreshLibraryStats();
  void syncQueueModel();
  void initDefaultHotkeys();
  void loadSettings();
  void saveSettings();
  static QString formatTime(qint64 ms);
  static QString formatBytes(uint64_t bytes);

  struct UndoCommand {
    QString name;
    std::function<void()> undoFn;
    std::function<void()> redoFn;
  };

  core::PlayerService &m_player;
  core::LibraryService &m_library;
  adapters::ThemeLoader *m_themeLoader{nullptr};

  AlbumListModel *m_albumModel{nullptr};
  TrackListModel *m_trackModel{nullptr};
  TrackListModel *m_albumDetailTrackModel{nullptr};
  TrackListModel *m_queueTrackModel{nullptr};
  TrackListModel *m_historyTrackModel{nullptr};
  std::unique_ptr<core::TabService> m_tabService;
  TabListModel *m_tabModel{nullptr};
  LayoutModel *m_layoutModel{nullptr};
  ViewRegistryModel *m_viewRegistryModel{nullptr};

  std::vector<UndoCommand> m_undoStack;
  std::vector<UndoCommand> m_redoStack;

  // Playback state
  QString m_currentTrackTitle{""};
  QString m_currentArtist{""};
  QString m_currentAlbum{""};
  QString m_currentYear{""};
  QString m_currentGenre{""};
  QString m_currentCodec{""};
  QString m_currentAudioSpecs{""};
  QString m_currentArtHash{""};
  QString m_currentFilePath{""};
  QString m_currentFileSizeStr{""};
  int m_currentBitrate{0};
  int m_currentSampleRate{0};
  int m_currentBitDepth{0};
  int m_currentChannels{0};
  bool m_isPlaying{false};
  qint64 m_positionMs{0};
  qint64 m_durationMs{0};
  QString m_positionStr{"00:00"};
  QString m_durationStr{"00:00"};
  float m_volume{0.8f};
  float m_prevVolume{0.8f};
  bool m_isMuted{false};
  bool m_volumeLocked{false};
  bool m_showRemainingTime{false};

  // Lyrics state
  QString m_currentLyrics{""};
  bool m_hasLyrics{false};
  bool m_isLyricsSynchronized{false};
  QVector<LyricLine> m_lyricsList;
  QVariantList m_currentLyricsLines;
  int m_activeLyricIndex{-1};

  // Scanning state
  std::atomic<bool> m_isScanning{false};
  QString m_scanStatusText{""};
  int m_scanScanned{0};
  int m_scanTotal{0};

  // Filter lists
  QStringList m_genresList;
  QStringList m_artistsList;
  int m_totalUntaggedTracks{0};
  std::unordered_map<std::string, int> m_artistTrackCounts;
  std::unordered_map<std::string, int> m_artistAlbumCounts;

  // Selected album info
  QString m_selectedAlbumTitle;
  QString m_selectedAlbumArtist;
  QString m_selectedAlbumYear;
  QString m_selectedAlbumGenre;
  QString m_selectedAlbumQuality;
  QString m_selectedAlbumDuration;
  int m_selectedAlbumTrackCount{0};
  QString m_selectedAlbumArtHash;

  // Playback & DSP Settings
  bool m_gaplessPlayback{true};
  bool m_crossfadeEnabled{false};
  qreal m_crossfadeDurationSec{2.0};
  QString m_crossfadeCurve{"Equal Power (Constant Volume)"};
  QString m_replayGainMode{"Smart Gain (Auto Track/Album)"};
  int m_replayGainPreampDb{0};
  int m_replayGainPreampWithoutGainDb{-6};
  bool m_truePeakLimiter{true};
  int m_shortSeekStepSec{5};
  int m_longSeekStepSec{30};
  bool m_stopAfterCurrentTrack{false};
  qreal m_playbackRate{1.0};
  qint64 m_loopPointA{-1};
  qint64 m_loopPointB{-1};
  bool m_sleepTimerActive{false};
  int m_sleepTimerRemainingSec{0};
  bool m_sleepStopAfterTrack{false};
  bool m_sleepSmoothFadeOut{false};
  float m_preFadeVolume{0.8f};
  QTimer *m_sleepTimer{nullptr};
  std::unique_ptr<adapters::WaveformExtractor> m_waveformExtractor;
  QVariantList m_waveformPeaks;

  // Queue Ergonomics Settings
  QString m_doubleClickAction{"Play Now"};
  QString m_middleClickAction{"Queue Last"};
  QString m_queueAutoFillMode{"Loop Context"};
  int m_historyRetentionLimit{200};

  void syncMetadataFilterGroups();

  // Library & Folders Settings
  QStringList m_monitoredFolders;
  bool m_filesystemWatcher{true};
  bool m_autoScanOnStartup{false};
  QStringList m_formatFilters;
  QString m_excludeFolders{
      ".*, node_modules, temp, @eaDir, System Volume Information"};
  QString m_artworkPriority{"Embedded Tags First"};
  bool m_groupAlbumsByTitle{true};

  // General Settings
  QString m_language{"System Default"};
  QString m_startupAction{"Restore Session"};
  QString m_closeAction{"Exit Application"};
  QString m_minimizeAction{"Minimize to Taskbar"};
  bool m_singleInstance{true};
  QString m_updateCheckInterval{"Weekly"};
  bool m_showNotifications{true};
  int m_notificationDurationSec{4};
  bool m_suppressNotificationsWhenFocused{true};

  // Appearance Settings
  QString m_fontFamily{"Inter, sans-serif"};
  int m_baseFontSize{11};
  bool m_waveformSeekbar{true};
  int m_tableRowHeight{32};
  bool m_tableAlternatingRows{false};
  QString m_artThumbnailQuality{"Smooth (High Quality)"};
  int m_artCacheLimitMb{1024};
  bool m_showStatusBar{true};

  // Audio Output & Pipeline Settings
  QString m_audioBackend{"Linux PipeWire Lock-Free Client"};
  QStringList m_availableAudioDevices{"System Default Output"};
  QString m_currentAudioDevice{"System Default Output"};
  bool m_bitPerfectExclusive{true};
  int m_bufferLatencyMs{50};
  QString m_resamplerQuality{"SoX Resampler High Quality"};
  QString m_ditherMode{"Flat TPDF (Triangular)"};
  QString m_channelProcessing{"Stereo Passthrough"};

  // Hotkeys Settings
  bool m_globalMediaKeysEnabled{true};
  std::vector<HotkeyEntry> m_hotkeys;

  // Metadata & Play Threshold Settings
  int m_scrobbleThresholdPercent{50};
  int m_scrobbleThresholdTimeSec{240};
  QString m_lyricsProviderOrder{"Local .lrc sidecar first"};
  bool m_autoFetchLyrics{true};
  bool m_fetchArtistImagesOnline{true};
  std::unique_ptr<adapters::ArtistImageManager> m_artistImageManager;

  // Diagnostics Settings
  QString m_loggingVerbosity{"Info"};

  // View Layout state (Issue #14)
  int m_leftPanelWidth{210};
  bool m_showLeftPanel{true};
  int m_rightPanelWidth{270};
  bool m_showRightPanel{true};
  int m_columnBrowserHeight{121};
  bool m_showColumnBrowser{false};
  int m_activeWorkspaceViewMode{1};
  int m_activeNavSection{0};
  QString m_activePlaylistName{""};

  void loadViewLayoutSettings();
  void saveViewLayoutSettings();
  void loadDspAndEqSettings();
  void saveDspAndEqSettings();
  void scheduleDspAndEqSettingsSave();
  void flushDspAndEqSettings();
  QTimer *m_dspSettingsSaveTimer{nullptr};

  struct ColumnMeta {
    QString key;
    QString title;
    QString header;
    bool visible;
    int width;
    int defaultWidth;
    bool defaultVisible;
  };

  void initTableColumns();
  void loadColumnSettings();
  void saveColumnSettings();

  std::vector<ColumnMeta> m_columns;

  QMediaDevices *m_mediaDevices{nullptr};
  QTimer *m_positionTimer{nullptr};
  QTimer *m_visualizerTimer{nullptr};
  QVariantList m_visualizerBands;
  QVariantList m_visualizerPeaks;
  QVariantList m_visualizerWaveform;
  std::vector<float> m_visualizerPeakState;
  float m_visualizerLevel{0.0f};
  uint64_t m_lyricsRequestGen{0};

  class QQmlApplicationEngine *m_qmlEngine{nullptr};
  class QTranslator *m_translator{nullptr};
  adapters::PluginManager *m_pluginManager{nullptr};
  void applyLanguage(const QString &lang);

  // Phase 4 State
  bool applyCoverArtBytes(const QStringList &trackIds, const QByteArray &data,
                          const QString &mimeType);
  void setLastTagEditorError(const QString &error);
  void refreshNowPlayingIfAffected(const std::vector<core::Track> &updated);

  bool m_syncRatingsToTags{false};
  bool m_coverArtArchiveEnabled{true};
  QString m_lastTagEditorError;
  int m_artRevision{0};
  AlbumArtImageProvider *m_albumArtProvider{nullptr};
  std::unique_ptr<adapters::CoverArtArchiveService> m_coverArtArchiveService;
  QString m_pendingArchiveMbid;
  QByteArray m_pendingArchiveBytes;
  QString m_pendingArchiveMime;
  int m_currentTrackRating{0};
  bool m_currentTrackFavorite{false};
  bool m_hasScrobbledCurrentTrack{false};
  qint64 m_currentTrackListenMs{0};
  QString m_lastTrackIdPlayed;

  // Real-Time Background Filesystem Watcher (Issue #50)
  class QFileSystemWatcher *m_libraryWatcher{nullptr};
  class QTimer *m_watcherDebounceTimer{nullptr};
  void setupFilesystemWatcher();
  void updateWatchedFolders();
  void onWatchedDirectoryChanged(const QString &path);
};
