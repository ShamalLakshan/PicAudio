find_package(Qt6 REQUIRED COMPONENTS Quick QuickControls2 Multimedia Widgets Network)
find_package(Qt6 OPTIONAL_COMPONENTS DBus)

# SQLite3 discovery
find_package(SQLite3 QUIET)
if(SQLite3_FOUND)
    if(TARGET SQLite3::SQLite3)
        set(SQLITE_LIBRARIES SQLite3::SQLite3)
    else()
        set(SQLITE_LIBRARIES SQLite::SQLite3)
    endif()
    set(SQLITE_INCLUDE_DIRS ${SQLite3_INCLUDE_DIRS})
else()
    find_package(unofficial-sqlite3 CONFIG QUIET)
    if(unofficial-sqlite3_FOUND)
        set(SQLITE_LIBRARIES unofficial-sqlite3::sqlite3)
    else()
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(SQLITE REQUIRED IMPORTED_TARGET sqlite3)
            set(SQLITE_LIBRARIES PkgConfig::SQLITE)
        else()
            message(FATAL_ERROR "SQLite3 could not be found.")
        endif()
    endif()
endif()

# TagLib discovery
find_package(TagLib CONFIG QUIET)
if(TagLib_FOUND OR TAGLIB_FOUND)
    if(TARGET TagLib::tag)
        set(TAGLIB_LIBRARIES TagLib::tag)
    elseif(TARGET TagLib::TagLib)
        set(TAGLIB_LIBRARIES TagLib::TagLib)
    endif()
    set(TAGLIB_INCLUDE_DIRS ${TagLib_INCLUDE_DIRS})
else()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(TAGLIB QUIET IMPORTED_TARGET taglib)
        if(TARGET PkgConfig::TAGLIB)
            set(TAGLIB_LIBRARIES PkgConfig::TAGLIB)
        endif()
    endif()
    if(NOT TAGLIB_FOUND)
        find_path(TAGLIB_INCLUDE_DIRS NAMES taglib/tag.h)
        find_library(TAGLIB_LIBRARIES NAMES tag taglib)
        if(TAGLIB_INCLUDE_DIRS AND TAGLIB_LIBRARIES)
            set(TAGLIB_FOUND TRUE)
        else()
            message(FATAL_ERROR "TagLib could not be found.")
        endif()
    endif()
endif()

# ALSA and PipeWire discovery
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(ALSA QUIET IMPORTED_TARGET alsa)
    pkg_check_modules(PIPEWIRE QUIET IMPORTED_TARGET libpipewire-0.3)
    if(TARGET PkgConfig::ALSA)
        set(ALSA_LIBRARIES PkgConfig::ALSA)
    endif()
    if(TARGET PkgConfig::PIPEWIRE)
        set(PIPEWIRE_LIBRARIES PkgConfig::PIPEWIRE)
    endif()
endif()

# LibArchive for plugin bundles
find_package(LibArchive REQUIRED)

if(ALSA_FOUND)
    add_compile_definitions(PICAUDIO_ENABLE_ALSA)
endif()

if(PIPEWIRE_FOUND)
    add_compile_definitions(PICAUDIO_ENABLE_PIPEWIRE)
endif()

if(COMMAND qt_policy)
    if(QT_KNOWN_POLICY_QTP0001)
        qt_policy(SET QTP0001 NEW)
    endif()
    if(QT_KNOWN_POLICY_QTP0004)
        qt_policy(SET QTP0004 NEW)
    endif()
endif()

if(Qt6DBus_FOUND)
    add_compile_definitions(PICAUDIO_ENABLE_DBUS)
endif()

add_subdirectory(audio/engine)

# UI, Theming, Data, Audio & Desktop Adapters
qt_add_library(ui_adapter STATIC
    ui_qt/QtBridge.hpp
    ui_qt/QtBridge.cpp
    ui_qt/theming/ThemeLoader.hpp
    ui_qt/theming/ThemeLoader.cpp
    ui_qt/models/AlbumListModel.hpp
    ui_qt/models/AlbumListModel.cpp
    ui_qt/models/TrackListModel.hpp
    ui_qt/models/TrackListModel.cpp
    ui_qt/models/TabListModel.hpp
    ui_qt/models/TabListModel.cpp
    ui_qt/models/LayoutModel.hpp
    ui_qt/models/LayoutModel.cpp
    ui_qt/models/ViewRegistryModel.hpp
    ui_qt/models/ViewRegistryModel.cpp
    ui_qt/providers/AlbumArtImageProvider.hpp
    ui_qt/providers/AlbumArtImageProvider.cpp
    ui_qt/providers/CoverArtArchiveService.hpp
    ui_qt/providers/CoverArtArchiveService.cpp
    ui_qt/providers/IArtistImageService.hpp
    ui_qt/providers/DeezerArtistImageService.hpp
    ui_qt/providers/DeezerArtistImageService.cpp
    ui_qt/providers/ArtistImageManager.hpp
    ui_qt/providers/ArtistImageManager.cpp
    ui_qt/providers/ArtistArtImageProvider.hpp
    ui_qt/providers/ArtistArtImageProvider.cpp
    metadata/TagLibMetadataAdapter.hpp
    metadata/TagLibMetadataAdapter.cpp
    storage/SqliteDatabaseAdapter.hpp
    storage/SqliteDatabaseAdapter.cpp
    audio/LockFreeRingBuffer.hpp
    audio/AudioThreadPriority.hpp
    audio/AudioThreadPriority.cpp
    audio/IAudioSink.hpp
    audio/alsa/AlsaAudioSink.hpp
    audio/alsa/AlsaAudioSink.cpp
    audio/pipewire/PipeWireAudioSink.hpp
    audio/pipewire/PipeWireAudioSink.cpp
    audio/wasapi/WasapiAudioSink.hpp
    audio/wasapi/WasapiAudioSink.cpp
    audio/coreaudio/CoreAudioSink.hpp
    audio/coreaudio/CoreAudioSink.cpp
    audio/decoders/IAudioDecoder.hpp
    audio/decoders/WavAudioDecoder.hpp
    audio/decoders/WavAudioDecoder.cpp
    audio/decoders/FlacAudioDecoder.hpp
    audio/decoders/FlacAudioDecoder.cpp
    audio/decoders/DsdAudioDecoder.hpp
    audio/decoders/DsdAudioDecoder.cpp
    audio/decoders/AudioDecoderFactory.hpp
    audio/decoders/AudioDecoderFactory.cpp
    audio/dsp/ChannelMatrixProcessor.hpp
    audio/dsp/ChannelMatrixProcessor.cpp
    audio/dsp/ParametricEqualizer.hpp
    audio/dsp/ParametricEqualizer.cpp
    audio/dsp/EqFileParser.hpp
    audio/dsp/EqFileParser.cpp
    audio/dsp/AutoEqDatabase.hpp
    audio/dsp/AutoEqDatabase.cpp
    audio/dsp/LoudnessAndDitherProcessor.hpp
    audio/dsp/LoudnessAndDitherProcessor.cpp
    audio/dsp/CrossfadeEngine.hpp
    audio/dsp/CrossfadeEngine.cpp
    audio/CueSheetParser.hpp
    audio/CueSheetParser.cpp
    audio/SupportedAudioFormats.hpp
    audio/SupportedAudioFormats.cpp
    audio/WaveformExtractor.hpp
    audio/WaveformExtractor.cpp
    audio/BitPerfectAudioAdapter.hpp
    audio/BitPerfectAudioAdapter.cpp
    desktop/PlatformMediaControls.hpp
    desktop/MprisAdapter.hpp
    desktop/MprisAdapter.cpp
    desktop/WindowsMediaControls.hpp
    desktop/WindowsMediaControls.cpp
    desktop/MacMediaControls.hpp
    desktop/MacMediaControls.cpp
    desktop/DesktopTrayAdapter.hpp
    desktop/DesktopTrayAdapter.cpp
    desktop/DesktopNotificationAdapter.hpp
    desktop/DesktopNotificationAdapter.cpp
    desktop/SingleInstanceManager.hpp
    desktop/SingleInstanceManager.cpp
    desktop/GlobalMediaKeysHook.hpp
    desktop/GlobalMediaKeysHook.cpp
    desktop/DesktopIntegrationManager.hpp
    desktop/DesktopIntegrationManager.cpp
    plugin/PluginInstaller.hpp
    plugin/PluginInstaller.cpp
    plugin/PluginManager.hpp
    plugin/PluginManager.cpp
    ui_qt/providers/PluginCanvasItem.hpp
    ui_qt/providers/PluginCanvasItem.cpp
    ${CMAKE_SOURCE_DIR}/themes/themes.qrc
    ${CMAKE_SOURCE_DIR}/deploy/icons.qrc
    ${CMAKE_SOURCE_DIR}/i18n/i18n.qrc
    ${CMAKE_SOURCE_DIR}/assets/autoeq/autoeq.qrc
)

install(DIRECTORY ${CMAKE_SOURCE_DIR}/themes/
    DESTINATION share/picaudio/themes
    FILES_MATCHING PATTERN "*.json"
)

if(UNIX AND NOT APPLE)
    install(FILES ${CMAKE_SOURCE_DIR}/deploy/linux/picaudio.desktop
        DESTINATION share/applications
    )
    install(FILES ${CMAKE_SOURCE_DIR}/deploy/linux/icons/picaudio.svg
        DESTINATION share/icons/hicolor/scalable/apps
    )
endif()

set(QT_QML_NO_CACHEGEN ON)

qt_add_qml_module(ui_adapter
    URI PlayerUI
    VERSION 1.0
    RESOURCE_PREFIX "/"
    OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/PlayerUI
    NO_CACHEGEN
    NO_LINT
    QML_FILES
        ui_qt/qml/Main.qml
        ui_qt/qml/VectorIcon.qml
        ui_qt/qml/components/Badge.qml
        ui_qt/qml/components/ContextMenu.qml
        ui_qt/qml/components/EqualizerOverlay.qml
        ui_qt/qml/components/MovableHeaderArea.qml
        ui_qt/qml/components/ResizeGrip.qml
        ui_qt/qml/components/StyledComboBox.qml
        ui_qt/qml/components/StyledSlider.qml
        ui_qt/qml/components/StyledCheckBox.qml
        ui_qt/qml/components/WaveVisualizer.qml
        ui_qt/qml/components/ToastBanner.qml
        ui_qt/qml/dialogs/PreferencesDialog.qml
        ui_qt/qml/dialogs/TagEditorDialog.qml
        ui_qt/qml/dialogs/OpenUrlDialog.qml
        ui_qt/qml/dialogs/ShortcutsDialog.qml
        ui_qt/qml/dialogs/DiagnosticsDialog.qml
        ui_qt/qml/dialogs/VisualizerDialog.qml
        ui_qt/qml/dialogs/ChannelMatrixDialog.qml
        ui_qt/qml/dialogs/AboutDialog.qml
        ui_qt/qml/dialogs/SleepTimerDialog.qml
        ui_qt/qml/dialogs/NewPlaylistDialog.qml
        ui_qt/qml/dialogs/RenamePlaylistDialog.qml
        ui_qt/qml/dialogs/DeleteConfirmDialog.qml
        ui_qt/qml/dialogs/LibraryHealthDialog.qml
        ui_qt/qml/dialogs/SmartPlaylistRuleDialog.qml
        ui_qt/qml/views/QueueView.qml
        ui_qt/qml/views/NowPlayingView.qml
        ui_qt/qml/views/HistoryView.qml
        ui_qt/qml/views/AlbumGridView.qml
        ui_qt/qml/views/AlbumDetailView.qml
        ui_qt/qml/views/ColumnBrowserView.qml
        ui_qt/qml/views/TrackTableView.qml
        ui_qt/qml/views/AlbumCoversGridView.qml
        ui_qt/qml/views/AlbumAndTracksView.qml
        ui_qt/qml/views/ArtistsGridView.qml
        ui_qt/qml/views/JukeboxView.qml
        ui_qt/qml/views/ThumbnailBrowserView.qml
        ui_qt/qml/views/LibraryExplorerView.qml
        ui_qt/qml/views/MainWorkspaceHost.qml
        ui_qt/qml/views/ViewSubToolbar.qml
        ui_qt/qml/menubar/AppMenuBar.qml
        ui_qt/qml/toolbar/TopToolbar.qml
        ui_qt/qml/navigation/LeftSidebar.qml
        ui_qt/qml/navigation/TabsBar.qml
        ui_qt/qml/components/DockZoneHost.qml
        ui_qt/qml/components/FloatingWindow.qml
        ui_qt/qml/components/JumpBar.qml
        ui_qt/qml/components/PluginPanelView.qml
        ui_qt/qml/components/WidgetRenderer.qml
        ui_qt/qml/dialogs/ArrangePanelsDialog.qml
        ui_qt/qml/dialogs/ViewConfigDialog.qml
        ui_qt/qml/dialogs/ConfirmDropDialog.qml
        ui_qt/qml/inspector/RightInspectorPanel.qml
        ui_qt/qml/player/PlayerDeck.qml
        ui_qt/qml/player/MiniPlayer.qml
        ui_qt/qml/statusbar/StatusBar.qml
)

target_link_libraries(ui_adapter PUBLIC
    player_core
    picaudio_engine
    picaudio_sdk
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Multimedia
    Qt6::Network
    Qt6::Widgets
    $<$<BOOL:${Qt6DBus_FOUND}>:Qt6::DBus>
    $<$<BOOL:${ALSA_FOUND}>:${ALSA_LIBRARIES}>
    $<$<BOOL:${PIPEWIRE_FOUND}>:${PIPEWIRE_LIBRARIES}>
    ${SQLITE_LIBRARIES}
    ${TAGLIB_LIBRARIES}
    LibArchive::LibArchive
    ${CMAKE_DL_LIBS}
)

if(WIN32)
    target_compile_definitions(ui_adapter PUBLIC NOMINMAX)
    target_link_libraries(ui_adapter PUBLIC User32 Shell32 Ole32)
endif()

target_include_directories(ui_adapter PUBLIC 
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/ui_qt
    ${CMAKE_CURRENT_SOURCE_DIR}/ui_qt/theming
    ${CMAKE_CURRENT_SOURCE_DIR}/ui_qt/models
    ${CMAKE_CURRENT_SOURCE_DIR}/ui_qt/providers
    ${CMAKE_CURRENT_SOURCE_DIR}/metadata
    ${CMAKE_CURRENT_SOURCE_DIR}/storage
    ${CMAKE_CURRENT_SOURCE_DIR}/audio
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/engine
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/engine/include
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/engine/control
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/engine/decode
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/engine/dsp
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/engine/output
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/engine/pipeline
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/engine/outputs
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/engine/player
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/engine/playlist
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/engine/utils
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/dsp
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/wasapi
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/coreaudio
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/decoders
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/alsa
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/pipewire
    ${CMAKE_CURRENT_SOURCE_DIR}/desktop
    ${CMAKE_CURRENT_SOURCE_DIR}/plugin
    ${SQLITE_INCLUDE_DIRS}
    ${TAGLIB_INCLUDE_DIRS}
    ${ALSA_INCLUDE_DIRS}
    ${PIPEWIRE_INCLUDE_DIRS}
)
