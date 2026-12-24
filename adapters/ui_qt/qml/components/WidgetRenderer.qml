import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ".."
import "../views"
import "../navigation"
import "../statusbar"

Item {
    id: widgetRoot

    property string elementId: ""
    property string elementName: ""
    property string zoneId: ""
    property bool isHorizontalZone: false
    property bool isPluginElement: false
    property string pluginId: ""
    property string panelId: ""
    property var panelCallbacks: null

    readonly property color accentColor: Theme.accent

    clip: true

    Loader {
        id: contentLoader
        anchors.fill: parent
        sourceComponent: {
            var id = widgetRoot.elementId;
            if (widgetRoot.isPluginElement || id.indexOf("plugin:") === 0) return pluginPanelComp;
            if (id === "navigator") return navigatorComp;
            if (id === "library_explorer") return libraryExplorerComp;
            if (id === "thumbnail_browser") return thumbnailBrowserComp;
            if (id === "playing_tracks") return queueComp;
            if (id === "track_info") return trackInfoComp;
            if (id === "album_cover") return albumCoverComp;
            if (id === "lyrics") return lyricsComp;
            if (id === "artist_bio") return artistBioComp;
            if (id === "artist_picture") return artistPictureComp;
            if (id === "spectrum_visualizer") return spectrumComp;
            if (id === "wavebar") return wavebarComp;
            if (id === "now_playing_bar") return nowPlayingBarComp;
            if (id === "sidebar_player") return sidebarPlayerComp;
            if (id === "search_box") return searchBoxComp;
            if (id === "command_toolbar") return commandToolbarComp;
            if (id === "tabs_bar") return tabsBarComp;
            if (id === "status_bar") return statusBarComp;
            if (id === "player_controls") return nowPlayingBarComp;
            return genericComp;
        }
    }

    Component {
        id: navigatorComp
        LeftSidebar {
            hostedInDockZone: true
            activeNavSection: widgetRoot.panelCallbacks ? widgetRoot.panelCallbacks.activeNavSection() : 0
            activePlaylistName: widgetRoot.panelCallbacks ? widgetRoot.panelCallbacks.activePlaylistName() : ""
            onNavSectionSelected: (nav, mode) => {
                if (widgetRoot.panelCallbacks && widgetRoot.panelCallbacks.onNavSectionSelected) {
                    widgetRoot.panelCallbacks.onNavSectionSelected(nav, mode);
                }
            }
            onPlaylistSelected: (name) => {
                if (widgetRoot.panelCallbacks && widgetRoot.panelCallbacks.onPlaylistSelected) {
                    widgetRoot.panelCallbacks.onPlaylistSelected(name);
                }
            }
            onRequestSwitchToNowPlaying: {
                if (widgetRoot.panelCallbacks && widgetRoot.panelCallbacks.onSwitchToNowPlaying) {
                    widgetRoot.panelCallbacks.onSwitchToNowPlaying();
                }
            }
            onRequestShowColumnBrowser: (show) => {
                if (widgetRoot.panelCallbacks && widgetRoot.panelCallbacks.onShowColumnBrowser) {
                    widgetRoot.panelCallbacks.onShowColumnBrowser(show);
                }
            }
            onRequestAddMusicFolder: {
                if (widgetRoot.panelCallbacks && widgetRoot.panelCallbacks.onAddMusicFolder) {
                    widgetRoot.panelCallbacks.onAddMusicFolder();
                }
            }
            onRequestFolderContextMenu: (path) => {
                if (widgetRoot.panelCallbacks && widgetRoot.panelCallbacks.onFolderContextMenu) {
                    widgetRoot.panelCallbacks.onFolderContextMenu(path);
                }
            }
            onRequestPlaylistContextMenu: (name, isSmart) => {
                if (widgetRoot.panelCallbacks && widgetRoot.panelCallbacks.onPlaylistContextMenu) {
                    widgetRoot.panelCallbacks.onPlaylistContextMenu(name, isSmart);
                }
            }
            onRequestExplorerContextMenu: {
                if (widgetRoot.panelCallbacks && widgetRoot.panelCallbacks.onExplorerContextMenu) {
                    widgetRoot.panelCallbacks.onExplorerContextMenu();
                }
            }
        }
    }

    Component {
        id: libraryExplorerComp
        LibraryExplorerView {
            anchors.fill: parent
        }
    }

    Component {
        id: thumbnailBrowserComp
        ThumbnailBrowserView {
            anchors.fill: parent
        }
    }

    Component {
        id: queueComp
        QueueView {
            anchors.fill: parent
        }
    }

    Component {
        id: spectrumComp
        WaveVisualizer {
            anchors.fill: parent
            anchors.margins: 4
            syncStyleWithBridge: false
            visualizerStyle: 1
        }
    }

    Component {
        id: wavebarComp
        WaveVisualizer {
            anchors.fill: parent
            anchors.margins: 4
            syncStyleWithBridge: false
            visualizerStyle: 0
        }
    }

    Component {
        id: albumCoverComp
        Rectangle {
            color: Theme.surface
            clip: true

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Math.round(Theme.spacingMedium * Theme.uiScale)
                spacing: Math.round(Theme.spacingSmall * Theme.uiScale)

                Item { Layout.fillHeight: true }

                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: Math.max(80, Math.min(parent.width - 16, parent.height - 70))
                    Layout.preferredHeight: Layout.preferredWidth
                    color: Theme.background
                    border.color: Theme.panelBorder
                    border.width: 1
                    radius: Theme.cornerRadiusSmall
                    clip: true

                    Image {
                        anchors.fill: parent
                        source: bridge.currentArtUrl
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                    }

                    Text {
                        anchors.centerIn: parent
                        visible: !bridge.currentArtUrl || bridge.currentArtUrl.length === 0
                        text: qsTr("No Artwork")
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontSizeSmall
                    }
                }

                Text {
                    Layout.fillWidth: true
                    text: bridge.currentTrackTitle.length > 0 ? bridge.currentTrackTitle : qsTr("Nothing Playing")
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontSizeBase
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }

                Text {
                    Layout.fillWidth: true
                    text: bridge.currentArtist
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSizeSmall
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    visible: text.length > 0
                }

                Item { Layout.fillHeight: true }
            }
        }
    }

    Component {
        id: trackInfoComp
        Rectangle {
            color: Theme.surface
            clip: true

            ScrollView {
                id: infoScroll
                anchors.fill: parent
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentWidth: availableWidth

                ColumnLayout {
                    width: infoScroll.availableWidth
                    spacing: Math.round(Theme.spacingSmall * Theme.uiScale)

                    Item { height: 6; width: 1 }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: Math.round(12 * Theme.uiScale)
                        Layout.rightMargin: Math.round(12 * Theme.uiScale)
                        spacing: 2

                        Text {
                            text: bridge.currentTrackTitle.length > 0 ? bridge.currentTrackTitle : qsTr("No Track Loaded")
                            font.pixelSize: Theme.fontSizeBase
                            font.bold: true
                            color: Theme.textPrimary
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }

                        Text {
                            text: bridge.currentArtist
                            font.pixelSize: Theme.fontSizeSmall
                            font.bold: true
                            color: Theme.accent
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                            visible: text.length > 0
                        }

                        Text {
                            text: bridge.currentAlbum + (bridge.currentYear.length > 0 ? " (" + bridge.currentYear + ")" : "")
                            font.pixelSize: Theme.fontSizeSmall
                            color: Theme.textMuted
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                            visible: text.length > 0
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: Math.round(12 * Theme.uiScale)
                        Layout.rightMargin: Math.round(12 * Theme.uiScale)
                        spacing: 8

                        Row {
                            spacing: 2
                            Repeater {
                                model: 5
                                Text {
                                    property int starIndex: index + 1
                                    text: starIndex <= bridge.currentTrackRating ? "★" : "☆"
                                    font.pixelSize: Math.round(14 * Theme.uiScale)
                                    color: starIndex <= bridge.currentTrackRating ? Theme.accent : Theme.textMuted

                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            var newRating = (bridge.currentTrackRating === starIndex) ? 0 : starIndex;
                                            bridge.setCurrentTrackRating(newRating);
                                        }
                                    }
                                }
                            }
                        }

                        Rectangle {
                            Layout.preferredWidth: Math.round(24 * Theme.uiScale)
                            Layout.preferredHeight: Math.round(24 * Theme.uiScale)
                            radius: Layout.preferredWidth / 2
                            color: "transparent"
                            border.color: bridge.currentTrackFavorite ? Theme.accent : Theme.panelBorder
                            border.width: 1

                            Text {
                                anchors.centerIn: parent
                                text: bridge.currentTrackFavorite ? "♥" : "♡"
                                font.pixelSize: Math.round(12 * Theme.uiScale)
                                color: bridge.currentTrackFavorite ? Theme.accent : Theme.textMuted
                            }

                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: bridge.toggleCurrentTrackFavorite()
                            }
                        }

                        Item { Layout.fillWidth: true }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.leftMargin: Math.round(12 * Theme.uiScale)
                        Layout.rightMargin: Math.round(12 * Theme.uiScale)
                        Layout.preferredHeight: specGrid.implicitHeight + 16
                        color: Theme.surfaceElevated
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall

                        GridLayout {
                            id: specGrid
                            anchors.fill: parent
                            anchors.margins: 8
                            columns: 2
                            rowSpacing: 4
                            columnSpacing: 8

                            Text { text: qsTr("Format:"); font.pixelSize: Theme.fontSizeSmall - 1; font.bold: true; color: Theme.textMuted }
                            Text { text: bridge.currentCodec.length > 0 ? bridge.currentCodec : "—"; font.pixelSize: Theme.fontSizeSmall - 1; color: Theme.textPrimary; elide: Text.ElideRight; Layout.fillWidth: true }

                            Text { text: qsTr("Bit Depth:"); font.pixelSize: Theme.fontSizeSmall - 1; font.bold: true; color: Theme.textMuted }
                            Text { text: bridge.currentBitDepth > 0 ? bridge.currentBitDepth + "-bit" : "—"; font.pixelSize: Theme.fontSizeSmall - 1; color: Theme.accent; elide: Text.ElideRight; Layout.fillWidth: true }

                            Text { text: qsTr("Sample Rate:"); font.pixelSize: Theme.fontSizeSmall - 1; font.bold: true; color: Theme.textMuted }
                            Text { text: bridge.currentSampleRate > 0 ? bridge.currentSampleRate + " Hz" : "—"; font.pixelSize: Theme.fontSizeSmall - 1; color: Theme.accent; elide: Text.ElideRight; Layout.fillWidth: true }

                            Text { text: qsTr("Bitrate:"); font.pixelSize: Theme.fontSizeSmall - 1; font.bold: true; color: Theme.textMuted }
                            Text { text: bridge.currentBitrate > 0 ? bridge.currentBitrate + " kbps" : "—"; font.pixelSize: Theme.fontSizeSmall - 1; color: Theme.textPrimary; elide: Text.ElideRight; Layout.fillWidth: true }

                            Text { text: qsTr("Channels:"); font.pixelSize: Theme.fontSizeSmall - 1; font.bold: true; color: Theme.textMuted }
                            Text { text: bridge.currentChannels === 2 ? "Stereo" : (bridge.currentChannels === 1 ? "Mono" : (bridge.currentChannels > 2 ? bridge.currentChannels + " Ch" : "—")); font.pixelSize: Theme.fontSizeSmall - 1; color: Theme.textPrimary; elide: Text.ElideRight; Layout.fillWidth: true }

                            Text { text: qsTr("File Size:"); font.pixelSize: Theme.fontSizeSmall - 1; font.bold: true; color: Theme.textMuted }
                            Text { text: bridge.currentFileSizeStr.length > 0 ? bridge.currentFileSizeStr : "—"; font.pixelSize: Theme.fontSizeSmall - 1; color: Theme.textPrimary; elide: Text.ElideRight; Layout.fillWidth: true }
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        Layout.leftMargin: Math.round(12 * Theme.uiScale)
                        Layout.rightMargin: Math.round(12 * Theme.uiScale)
                        text: bridge.currentFilePath.length > 0 ? bridge.currentFilePath : ""
                        font.pixelSize: Theme.fontSizeSmall - 1
                        color: Theme.textMuted
                        wrapMode: Text.WrapAnywhere
                        visible: text.length > 0
                    }

                    Item { height: 8; width: 1 }
                }
            }
        }
    }

    Component {
        id: lyricsComp
        Rectangle {
            color: Theme.surface
            clip: true

            ColumnLayout {
                anchors.fill: parent
                spacing: 0

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.round(28 * Theme.uiScale)
                    color: Theme.surfaceElevated
                    border.color: Theme.panelBorder
                    border.width: 1

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        Text {
                            text: qsTr("LYRICS")
                            font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                            font.bold: true
                            color: Theme.textMuted
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                        }
                        Text {
                            text: bridge.isLyricsSynchronized ? qsTr("Synced") : (bridge.hasLyrics ? qsTr("Plain") : "")
                            font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                            color: Theme.accent
                        }
                    }
                }

                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true

                    ListView {
                        id: lyricsList
                        anchors.fill: parent
                        anchors.margins: 10
                        clip: true
                        model: bridge.currentLyricsLines
                        visible: bridge.currentLyricsLines && bridge.currentLyricsLines.length > 0
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                        ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AlwaysOff }
                        spacing: 6

                        onCountChanged: currentIndex = Math.max(0, bridge.activeLyricIndex)

                        Connections {
                            target: bridge
                            function onActiveLyricIndexChanged() {
                                if (bridge.activeLyricIndex >= 0 && bridge.activeLyricIndex < lyricsList.count) {
                                    lyricsList.positionViewAtIndex(bridge.activeLyricIndex, ListView.Center);
                                }
                            }
                        }

                        delegate: Text {
                            required property var modelData
                            required property int index
                            width: lyricsList.width
                            text: typeof modelData === "string" ? modelData : (modelData.text || "")
                            color: index === bridge.activeLyricIndex ? Theme.accent : Theme.textPrimary
                            font.pixelSize: index === bridge.activeLyricIndex ? Theme.fontSizeBase : Theme.fontSizeSmall
                            font.bold: index === bridge.activeLyricIndex
                            wrapMode: Text.WordWrap
                            horizontalAlignment: Text.AlignHCenter
                        }
                    }

                    ScrollView {
                        id: plainLyricsScroll
                        anchors.fill: parent
                        clip: true
                        visible: (!bridge.currentLyricsLines || bridge.currentLyricsLines.length === 0) && bridge.hasLyrics
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                        contentWidth: availableWidth

                        Text {
                            width: plainLyricsScroll.availableWidth - 20
                            x: 10
                            y: 10
                            text: bridge.currentLyrics
                            color: Theme.textPrimary
                            font.pixelSize: Theme.fontSizeSmall
                            wrapMode: Text.WordWrap
                        }
                    }

                    Text {
                        anchors.centerIn: parent
                        width: parent.width - 24
                        visible: !bridge.hasLyrics && (!bridge.currentLyricsLines || bridge.currentLyricsLines.length === 0)
                        text: qsTr("No lyrics available for this track")
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontSizeSmall
                        wrapMode: Text.WordWrap
                        horizontalAlignment: Text.AlignHCenter
                    }
                }
            }
        }
    }

    Component {
        id: artistBioComp
        Rectangle {
            color: Theme.surface
            clip: true

            ScrollView {
                id: bioScroll
                anchors.fill: parent
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                contentWidth: availableWidth

                ColumnLayout {
                    width: bioScroll.availableWidth - 24
                    x: 12
                    y: 12
                    spacing: Math.round(Theme.spacingSmall * Theme.uiScale)

                    Text {
                        text: qsTr("ARTIST")
                        font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                        font.bold: true
                        color: Theme.textMuted
                    }

                    Text {
                        text: bridge.currentArtist.length > 0 ? bridge.currentArtist : qsTr("No Artist Playing")
                        font.pixelSize: Theme.fontSizeLarge
                        font.bold: true
                        color: Theme.textPrimary
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    Text {
                        text: {
                            var parts = [];
                            if (bridge.currentAlbum.length > 0) parts.push(bridge.currentAlbum);
                            if (bridge.currentGenre.length > 0) parts.push(bridge.currentGenre);
                            if (bridge.currentYear.length > 0) parts.push(bridge.currentYear);
                            return parts.join(" • ");
                        }
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.textSecondary
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                        visible: text.length > 0
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        height: 1
                        color: Theme.panelBorder
                    }

                    Text {
                        text: qsTr("Biography details are not available for this artist yet.")
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.textMuted
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
            }
        }
    }

    Component {
        id: artistPictureComp
        Rectangle {
            color: Theme.surface
            clip: true

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 6

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: Theme.background
                    border.color: Theme.panelBorder
                    border.width: 1
                    radius: Theme.cornerRadiusSmall
                    clip: true

                    Image {
                        anchors.fill: parent
                        source: bridge.currentArtUrl
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                    }

                    Text {
                        anchors.centerIn: parent
                        visible: !bridge.currentArtUrl || bridge.currentArtUrl.length === 0
                        text: qsTr("No Artist Image")
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontSizeSmall
                    }
                }

                Text {
                    Layout.fillWidth: true
                    text: bridge.currentArtist.length > 0 ? bridge.currentArtist : qsTr("No Artist")
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontSizeSmall
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }
            }
        }
    }

    Component {
        id: nowPlayingBarComp
        Rectangle {
            color: Theme.surface
            border.color: Theme.panelBorder
            border.width: 0
            clip: true

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 10

                Rectangle {
                    Layout.preferredWidth: Math.min(48, Math.max(28, parent.height - 12))
                    Layout.preferredHeight: Layout.preferredWidth
                    color: Theme.background
                    border.color: Theme.panelBorder
                    border.width: 1
                    radius: 3
                    clip: true

                    Image {
                        anchors.fill: parent
                        source: bridge.currentArtUrl
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 60
                    spacing: 1

                    Text {
                        Layout.fillWidth: true
                        text: bridge.currentTrackTitle.length > 0 ? bridge.currentTrackTitle : qsTr("Nothing Playing")
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontSizeSmall
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }

                    Text {
                        Layout.fillWidth: true
                        text: bridge.currentArtist
                        color: Theme.textSecondary
                        font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                        elide: Text.ElideRight
                        visible: text.length > 0
                    }
                }

                RowLayout {
                    spacing: 4

                    Button {
                        text: "⏮"
                        implicitWidth: 28
                        implicitHeight: 28
                        onClicked: bridge.previousTrack()
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                    }

                    Button {
                        text: bridge.isPlaying ? "⏸" : "▶"
                        implicitWidth: 32
                        implicitHeight: 28
                        onClicked: bridge.togglePlayPause()
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                    }

                    Button {
                        text: "⏭"
                        implicitWidth: 28
                        implicitHeight: 28
                        onClicked: bridge.nextTrack()
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                    }
                }

                Text {
                    text: bridge.positionStr + " / " + bridge.durationStr
                    color: Theme.textMuted
                    font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                    visible: parent.width > 340
                }
            }
        }
    }

    Component {
        id: sidebarPlayerComp
        Rectangle {
            color: Theme.surface
            clip: true

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8

                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: Math.max(64, Math.min(180, parent.width - 20))
                    Layout.preferredHeight: Layout.preferredWidth
                    color: Theme.background
                    border.color: Theme.panelBorder
                    border.width: 1
                    radius: Theme.cornerRadiusSmall
                    clip: true

                    Image {
                        anchors.fill: parent
                        source: bridge.currentArtUrl
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                    }
                }

                Text {
                    Layout.fillWidth: true
                    text: bridge.currentTrackTitle.length > 0 ? bridge.currentTrackTitle : qsTr("Nothing Playing")
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontSizeSmall
                    font.bold: true
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }

                Text {
                    Layout.fillWidth: true
                    text: bridge.currentArtist
                    color: Theme.textSecondary
                    font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    visible: text.length > 0
                }

                StyledSlider {
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(1, bridge.durationMs)
                    value: bridge.positionMs
                    onMoved: bridge.seek(Math.round(value))
                }

                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 8

                    Button {
                        text: "⏮"
                        implicitWidth: 32
                        implicitHeight: 28
                        onClicked: bridge.previousTrack()
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                    }

                    Button {
                        text: bridge.isPlaying ? "⏸" : "▶"
                        implicitWidth: 38
                        implicitHeight: 32
                        onClicked: bridge.togglePlayPause()
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                    }

                    Button {
                        text: "⏭"
                        implicitWidth: 32
                        implicitHeight: 28
                        onClicked: bridge.nextTrack()
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                    }
                }

                Item { Layout.fillHeight: true }
            }
        }
    }

    Component {
        id: searchBoxComp
        Rectangle {
            color: Theme.surface
            clip: true

            RowLayout {
                anchors.fill: parent
                anchors.margins: 8
                spacing: 6

                TextField {
                    Layout.fillWidth: true
                    placeholderText: qsTr("Search library...")
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontSizeSmall
                    background: Rectangle {
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall
                    }
                    onTextChanged: bridge.search(text)
                }
            }
        }
    }

    Component {
        id: commandToolbarComp
        Rectangle {
            color: Theme.surface
            clip: true

            RowLayout {
                anchors.centerIn: parent
                spacing: 6

                Button {
                    text: qsTr("Add Folder")
                    onClicked: {
                        if (widgetRoot.panelCallbacks && widgetRoot.panelCallbacks.onAddMusicFolder) {
                            widgetRoot.panelCallbacks.onAddMusicFolder();
                        }
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                }

                Button {
                    text: qsTr("Layout")
                    onClicked: {
                        if (widgetRoot.panelCallbacks && widgetRoot.panelCallbacks.onOpenArrangePanels) {
                            widgetRoot.panelCallbacks.onOpenArrangePanels();
                        }
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                }

                Button {
                    text: qsTr("Settings")
                    onClicked: {
                        if (widgetRoot.panelCallbacks && widgetRoot.panelCallbacks.onOpenPreferences) {
                            widgetRoot.panelCallbacks.onOpenPreferences();
                        }
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                }
            }
        }
    }

    Component {
        id: tabsBarComp
        TabsBar {
            anchors.fill: parent
        }
    }

    Component {
        id: statusBarComp
        StatusBar {
            anchors.fill: parent
        }
    }

    Component {
        id: pluginPanelComp
        PluginPanelView {
            anchors.fill: parent
            pluginId: {
                if (widgetRoot.pluginId && widgetRoot.pluginId.length > 0) return widgetRoot.pluginId;
                var parts = widgetRoot.elementId.split(":");
                return parts.length >= 3 ? parts[1] : "";
            }
            panelId: {
                if (widgetRoot.panelId && widgetRoot.panelId.length > 0) return widgetRoot.panelId;
                var parts = widgetRoot.elementId.split(":");
                return parts.length >= 3 ? parts.slice(2).join(":") : "";
            }
            panelTitle: widgetRoot.elementName
        }
    }

    Component {
        id: genericComp
        Rectangle {
            color: Theme.surface
            border.color: Theme.panelBorder
            border.width: 1
            clip: true

            ColumnLayout {
                anchors.centerIn: parent
                width: Math.max(80, parent.width - 24)
                spacing: 4

                Text {
                    Layout.fillWidth: true
                    text: widgetRoot.elementName.length > 0 ? widgetRoot.elementName : widgetRoot.elementId
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontSizeSmall
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }

                Text {
                    Layout.fillWidth: true
                    text: qsTr("Shown in the Main View area.")
                    color: Theme.textMuted
                    font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    visible: widgetRoot.elementId === "main_files_view" ||
                             widgetRoot.elementId === "column_browser" ||
                             widgetRoot.elementId === "jump_bar"
                }
            }
        }
    }
}
