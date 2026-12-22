import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import ".."
import "../components"

Dialog {
    id: root
    modal: true
    focus: true
    x: Math.round(((Overlay.overlay ? Overlay.overlay.width : (parent ? parent.width : 760)) - width) / 2)
    y: Math.round(((Overlay.overlay ? Overlay.overlay.height : (parent ? parent.height : 640)) - height) / 2)
    width: Math.min(760, Overlay.overlay ? Math.max(580, Overlay.overlay.width - 48) : 760)
    height: Math.min(680, Overlay.overlay ? Math.max(500, Overlay.overlay.height - 48) : 680)
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    property var targetTrack: null
    property var targetTracks: []
    property bool isBatch: targetTracks && targetTracks.length > 1
    property var sharedData: ({})
    property string artPreviewHash: ""
    property string artPreviewUrl: ""
    property int localArtRevision: 0

    // Inline feedback banner
    property string statusMessage: ""
    property bool statusIsError: false

    // Cover Art Archive lookup state
    property bool showCaaPanel: false
    property bool caaSearching: false
    property bool caaDownloading: false
    property string caaError: ""
    property var caaResults: []
    property var caaSelectedRelease: null
    property string caaSelectedPreviewUrl: ""

    // Dirty flags to only save fields edited by user
    property bool titleModified: false
    property bool artistModified: false
    property bool albumModified: false
    property bool albumArtistModified: false
    property bool genreModified: false
    property bool yearModified: false
    property bool discNumberModified: false
    property bool trackNumberModified: false
    property bool commentModified: false

    signal tagsSaved()

    background: Rectangle {
        color: Theme.surface
        border.color: Theme.panelBorder
        border.width: 1
        radius: Theme.cornerRadiusMedium
    }

    function getTargetIds() {
        var ids = [];
        if (root.isBatch) {
            for (var i = 0; i < root.targetTracks.length; ++i) {
                if (root.targetTracks[i].id) ids.push(root.targetTracks[i].id);
            }
        } else if (root.targetTrack && root.targetTrack.id) {
            ids.push(root.targetTrack.id);
        }
        return ids;
    }

    component TagInput: Rectangle {
        id: tagBox
        property alias text: inner.text
        property string placeholderText: ""
        property alias inputEnabled: inner.enabled
        property bool inputFocused: inner.activeFocus
        signal edited()

        Layout.fillWidth: true
        Layout.preferredHeight: 32
        color: Theme.background
        border.color: inner.activeFocus ? Theme.accent : Theme.panelBorder
        border.width: 1
        radius: Theme.cornerRadiusSmall
        clip: true

        TextInput {
            id: inner
            anchors.fill: parent
            anchors.margins: 6
            verticalAlignment: TextInput.AlignVCenter
            color: Theme.textPrimary
            font.pixelSize: Theme.fontSizeBase
            selectByMouse: true
            onTextEdited: tagBox.edited()
        }

        Text {
            visible: inner.text.length === 0 && tagBox.placeholderText.length > 0
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 6
            anchors.rightMargin: 6
            text: tagBox.placeholderText
            font.pixelSize: Theme.fontSizeSmall
            color: Theme.textMuted
            elide: Text.ElideRight
        }
    }

    function hasTextFieldFocus() {
        return titleInput.inputFocused || artistInput.inputFocused ||
               albumInput.inputFocused || albumArtistInput.inputFocused ||
               genreInput.inputFocused || yearInput.inputFocused ||
               trackNumberInput.inputFocused || discNumberInput.inputFocused ||
               commentInput.inputFocused || caaArtistInput.activeFocus ||
               caaAlbumInput.activeFocus;
    }

    function setStatus(msg, isErr) {
        root.statusMessage = msg || "";
        root.statusIsError = !!isErr;
    }

    function refreshArtPreview(ids) {
        root.sharedData = bridge.getSharedTrackTags(ids);
        root.artPreviewHash = root.sharedData.artHash || "";
        root.artPreviewUrl = root.sharedData.artUrl || "";
        root.localArtRevision = root.localArtRevision + 1;
    }

    function currentArtImageSource() {
        var rev = bridge.artRevision + root.localArtRevision;
        if (root.artPreviewHash && root.artPreviewHash.length > 0) {
            return "image://albumart/" + root.artPreviewHash + (rev > 0 ? ("?v=" + rev) : "");
        }
        if (root.artPreviewUrl && root.artPreviewUrl.length > 0) {
            return root.artPreviewUrl + (rev > 0 ? ("?v=" + rev) : "");
        }
        return "";
    }

    function resetDirtyFlags() {
        titleModified = false;
        artistModified = false;
        albumModified = false;
        albumArtistModified = false;
        genreModified = false;
        yearModified = false;
        discNumberModified = false;
        trackNumberModified = false;
        commentModified = false;
    }

    function handlePasteArtwork() {
        var ids = root.getTargetIds();
        if (ids.length === 0) return;
        if (bridge.pasteCoverArtFromClipboard(ids)) {
            root.refreshArtPreview(ids);
            root.setStatus("Artwork pasted and embedded.", false);
        } else {
            root.setStatus(bridge.lastTagEditorError || "Clipboard does not contain an image.", true);
        }
    }

    function startCaaSearch() {
        root.caaError = "";
        root.caaResults = [];
        root.caaSelectedRelease = null;
        root.caaSelectedPreviewUrl = "";
        bridge.searchCoverArtArchive(
            caaArtistInput.text.trim(),
            caaAlbumInput.text.trim(),
            root.isBatch ? "" : titleInput.text.trim()
        );
    }

    Shortcut {
        sequence: StandardKey.Paste
        enabled: root.visible && !root.hasTextFieldFocus()
        onActivated: root.handlePasteArtwork()
    }

    Connections {
        target: bridge
        function onCoverArtSearchStarted() {
            root.caaSearching = true;
            root.caaError = "";
        }
        function onCoverArtSearchStatus(statusMessage) {
            root.caaError = statusMessage || "";
        }
        function onCoverArtSearchResultsReady(results) {
            root.caaSearching = false;
            root.caaResults = results;
            if (!results || results.length === 0) {
                root.caaError = "No matching MusicBrainz releases found.";
            } else {
                root.caaError = "";
            }
        }
        function onCoverArtThumbnailReady(mbid, dataUrl) {
            var next = root.caaResults.slice();
            var changed = false;
            for (var i = 0; i < next.length; ++i) {
                if (next[i].mbid === mbid) {
                    var copy = Object.assign({}, next[i]);
                    copy.thumbnailUrl = dataUrl;
                    next[i] = copy;
                    changed = true;
                    break;
                }
            }
            if (changed) {
                root.caaResults = next;
            }
        }
        function onCoverArtSearchFailed(errorMessage) {
            root.caaSearching = false;
            root.caaError = errorMessage || "Search failed.";
        }
        function onCoverArtArchiveReady(mbid, previewDataUrl) {
            if (root.caaSelectedRelease && root.caaSelectedRelease.mbid === mbid) {
                root.caaDownloading = false;
                root.caaSelectedPreviewUrl = previewDataUrl;
            }
        }
        function onCoverArtArchiveDownloadFailed(mbid, errorMessage) {
            if (root.caaSelectedRelease && root.caaSelectedRelease.mbid === mbid) {
                root.caaDownloading = false;
                root.caaSelectedPreviewUrl = "";
                root.caaError = errorMessage || "Failed to download cover art.";
            }
        }
    }

    onAboutToShow: {
        var ovW = Overlay.overlay ? Overlay.overlay.width : (parent ? parent.width : 760);
        var ovH = Overlay.overlay ? Overlay.overlay.height : (parent ? parent.height : 640);
        if (x <= 0 || y <= 0 || x > ovW - 60 || y > ovH - 60) {
            x = Math.max(16, Math.round((ovW - width) / 2));
            y = Math.max(16, Math.round((ovH - height) / 2));
        }

        resetDirtyFlags();
        setStatus("", false);
        showCaaPanel = false;
        caaSearching = false;
        caaDownloading = false;
        caaError = "";
        caaResults = [];
        caaSelectedRelease = null;
        caaSelectedPreviewUrl = "";

        var ids = getTargetIds();
        refreshArtPreview(ids);

        if (root.isBatch) {
            titleInput.text = "";
            titleInput.placeholderText = "<keep individual track titles>";

            artistInput.text = sharedData.sameArtist ? (sharedData.artist || "") : "";
            artistInput.placeholderText = sharedData.sameArtist ? "" : "<multiple values>";

            albumInput.text = sharedData.sameAlbum ? (sharedData.album || "") : "";
            albumInput.placeholderText = sharedData.sameAlbum ? "" : "<multiple values>";

            albumArtistInput.text = sharedData.sameAlbumArtist ? (sharedData.albumArtist || "") : "";
            albumArtistInput.placeholderText = sharedData.sameAlbumArtist ? "" : "<multiple values>";

            genreInput.text = sharedData.sameGenre ? (sharedData.genre || "") : "";
            genreInput.placeholderText = sharedData.sameGenre ? "" : "<multiple values>";

            yearInput.text = sharedData.sameYear ? (sharedData.year || "") : "";
            yearInput.placeholderText = sharedData.sameYear ? "" : "<multiple values>";

            discNumberInput.text = sharedData.sameDiscNumber ? (sharedData.discNumber || "") : "";
            discNumberInput.placeholderText = sharedData.sameDiscNumber ? "" : "<keep>";

            trackNumberInput.text = "";
            trackNumberInput.placeholderText = "<keep>";

            commentInput.text = sharedData.sameComment ? (sharedData.comment || "") : "";
            commentInput.placeholderText = sharedData.sameComment ? "" : "<multiple values>";
        } else if (root.targetTrack) {
            titleInput.text = sharedData.title || root.targetTrack.title || "";
            titleInput.placeholderText = "";

            artistInput.text = sharedData.artist || root.targetTrack.artist || "";
            artistInput.placeholderText = "";

            albumInput.text = sharedData.album || root.targetTrack.album || "";
            albumInput.placeholderText = "";

            albumArtistInput.text = sharedData.albumArtist || root.targetTrack.albumArtist || "";
            albumArtistInput.placeholderText = "";

            genreInput.text = sharedData.genre || root.targetTrack.genre || "";
            genreInput.placeholderText = "";

            yearInput.text = sharedData.year || (root.targetTrack.year > 0 ? ("" + root.targetTrack.year) : "");
            yearInput.placeholderText = "";

            discNumberInput.text = sharedData.discNumber || (root.targetTrack.discNumber > 0 ? ("" + root.targetTrack.discNumber) : "");
            discNumberInput.placeholderText = "";

            trackNumberInput.text = sharedData.trackNumber || (root.targetTrack.trackNumber > 0 ? ("" + root.targetTrack.trackNumber) : "");
            trackNumberInput.placeholderText = "";

            commentInput.text = sharedData.comment || root.targetTrack.comment || "";
            commentInput.placeholderText = "";
        }

        caaArtistInput.text = albumArtistInput.text || artistInput.text || (root.targetTrack ? (root.targetTrack.albumArtist || root.targetTrack.artist || "") : "");
        caaAlbumInput.text = albumInput.text || (root.targetTrack ? (root.targetTrack.album || "") : "");
    }

    onClosed: {
        bridge.cancelCoverArtArchiveSearch();
    }

    FileDialog {
        id: replaceArtDialog
        title: "Select Artwork Image"
        fileMode: FileDialog.OpenFile
        nameFilters: ["Images (*.jpg *.jpeg *.png *.webp *.gif *.bmp)", "All files (*)"]
        onAccepted: {
            var ids = root.getTargetIds();
            if (ids.length > 0) {
                if (bridge.replaceCoverArtFromFile(ids, selectedFile.toString())) {
                    root.refreshArtPreview(ids);
                    root.setStatus("Artwork embedded successfully.", false);
                } else {
                    root.setStatus(bridge.lastTagEditorError || "Failed to embed artwork.", true);
                }
            }
        }
    }

    FileDialog {
        id: exportArtDialog
        title: "Export Cover Artwork"
        fileMode: FileDialog.SaveFile
        nameFilters: ["JPEG Image (*.jpg)", "PNG Image (*.png)", "WebP Image (*.webp)", "All files (*)"]
        onAccepted: {
            var ids = root.getTargetIds();
            if (ids.length > 0) {
                if (bridge.extractCoverArtToFile(ids[0], selectedFile.toString())) {
                    root.setStatus("Artwork exported.", false);
                } else {
                    root.setStatus(bridge.lastTagEditorError || "Failed to export artwork.", true);
                }
            }
        }
    }

    contentItem: Item {
        clip: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Dialog Header
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                color: Theme.surfaceElevated
                border.color: Theme.panelBorder
                border.width: 1

                MovableHeaderArea {
                    target: root
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.panelPadding
                    anchors.rightMargin: Theme.panelPadding
                    spacing: Theme.spacingMedium

                    VectorIcon {
                        name: "music"
                        width: 14
                        height: 14
                        color: Theme.accent
                    }

                    Text {
                        text: root.isBatch ? ("Edit Tags (" + root.targetTracks.length + " Tracks Selected)") : "Edit Track Tags & Artwork"
                        font.pixelSize: Theme.fontSizeLarge
                        font.bold: true
                        color: Theme.textPrimary
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }

                    Rectangle {
                        width: 24
                        height: 24
                        radius: Theme.cornerRadiusSmall
                        color: closeMouse.containsMouse ? Theme.selection : "transparent"

                        VectorIcon {
                            anchors.centerIn: parent
                            name: "clear"
                            width: 10
                            height: 10
                            color: closeMouse.containsMouse ? Theme.textPrimary : Theme.textMuted
                        }

                        MouseArea {
                            id: closeMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.close()
                        }
                    }
                }
            }

            // Form Fields Container
            ScrollView {
                id: formScrollView
                Layout.fillWidth: true
                Layout.fillHeight: true
                leftPadding: Theme.panelPadding
                rightPadding: Theme.panelPadding
                topPadding: Theme.spacingMedium
                bottomPadding: Theme.spacingMedium
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentWidth: availableWidth

                ColumnLayout {
                    width: Math.max(300, formScrollView.availableWidth - 12)
                    spacing: 12

                    // Status / error banner
                    Rectangle {
                        visible: root.statusMessage.length > 0
                        Layout.fillWidth: true
                        implicitHeight: statusText.implicitHeight + 14
                        radius: Theme.cornerRadiusSmall
                        color: Theme.surfaceElevated
                        border.color: root.statusIsError ? Theme.error : Theme.success
                        border.width: 1
                        clip: true

                        Text {
                            id: statusText
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: 10
                            text: root.statusMessage
                            font.pixelSize: Theme.fontSizeSmall
                            color: root.statusIsError ? Theme.error : Theme.success
                            wrapMode: Text.WordWrap
                        }
                    }

                    // Cover Art Card Row (supports file drop & paste)
                    Rectangle {
                        id: artCard
                        Layout.fillWidth: true
                        implicitHeight: artCardRow.implicitHeight + 20
                        color: Theme.surfaceElevated
                        border.color: artDropArea.containsDrag ? Theme.accent : Theme.panelBorder
                        border.width: artDropArea.containsDrag ? 2 : 1
                        radius: Theme.cornerRadiusSmall
                        clip: true

                        DropArea {
                            id: artDropArea
                            anchors.fill: parent
                            keys: ["text/uri-list"]
                            onDropped: function(drop) {
                                if (drop.hasUrls && drop.urls.length > 0) {
                                    var ids = root.getTargetIds();
                                    if (ids.length > 0) {
                                        if (bridge.replaceCoverArtFromFile(ids, drop.urls[0].toString())) {
                                            root.refreshArtPreview(ids);
                                            root.setStatus("Dropped artwork embedded.", false);
                                        } else {
                                            root.setStatus(bridge.lastTagEditorError || "Failed to embed dropped image.", true);
                                        }
                                    }
                                }
                            }
                        }

                        RowLayout {
                            id: artCardRow
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: 10
                            spacing: 14

                            Rectangle {
                                Layout.preferredWidth: 96
                                Layout.preferredHeight: 96
                                color: Theme.background
                                border.color: Theme.panelBorder
                                border.width: 1
                                radius: Theme.cornerRadiusSmall
                                clip: true

                                Image {
                                    id: artPreviewImg
                                    anchors.fill: parent
                                    cache: false
                                    source: root.currentArtImageSource()
                                    fillMode: Image.PreserveAspectCrop
                                }

                                Text {
                                    anchors.centerIn: parent
                                    visible: artPreviewImg.status !== Image.Ready
                                    text: "No Art"
                                    font.pixelSize: Theme.fontSizeSmall - 1
                                    color: Theme.textMuted
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Text {
                                    text: artDropArea.containsDrag ? "Drop image to embed" : "Cover Artwork"
                                    font.pixelSize: Theme.fontSizeSmall
                                    font.bold: true
                                    color: artDropArea.containsDrag ? Theme.accent : Theme.textPrimary
                                }

                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Rectangle {
                                        width: repArtText.implicitWidth + 18
                                        height: 28
                                        radius: Theme.cornerRadiusSmall
                                        color: repArtMouse.containsMouse ? Theme.selection : Theme.surface
                                        border.color: Theme.panelBorder
                                        Text { id: repArtText; anchors.centerIn: parent; text: "Replace Art..."; font.pixelSize: Theme.fontSizeSmall - 1; color: Theme.textPrimary }
                                        MouseArea {
                                            id: repArtMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: replaceArtDialog.open()
                                        }
                                    }

                                    Rectangle {
                                        width: pasteArtText.implicitWidth + 18
                                        height: 28
                                        radius: Theme.cornerRadiusSmall
                                        color: pasteArtMouse.containsMouse ? Theme.selection : Theme.surface
                                        border.color: Theme.panelBorder
                                        Text { id: pasteArtText; anchors.centerIn: parent; text: "Paste Image"; font.pixelSize: Theme.fontSizeSmall - 1; color: Theme.textPrimary }
                                        MouseArea {
                                            id: pasteArtMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: root.handlePasteArtwork()
                                        }
                                    }

                                    Rectangle {
                                        visible: bridge.coverArtArchiveEnabled
                                        width: findArtText.implicitWidth + 18
                                        height: 28
                                        radius: Theme.cornerRadiusSmall
                                        color: (root.showCaaPanel || findArtMouse.containsMouse) ? Theme.selection : Theme.surface
                                        border.color: root.showCaaPanel ? Theme.accent : Theme.panelBorder
                                        Text { id: findArtText; anchors.centerIn: parent; text: root.showCaaPanel ? "Hide Search" : "Find Cover Art..."; font.pixelSize: Theme.fontSizeSmall - 1; color: Theme.textPrimary }
                                        MouseArea {
                                            id: findArtMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                root.showCaaPanel = !root.showCaaPanel;
                                                if (root.showCaaPanel && root.caaResults.length === 0) {
                                                    if (!caaArtistInput.text) caaArtistInput.text = albumArtistInput.text || artistInput.text || "";
                                                    if (!caaAlbumInput.text) caaAlbumInput.text = albumInput.text || "";
                                                    if (caaArtistInput.text || caaAlbumInput.text) {
                                                        root.startCaaSearch();
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    Rectangle {
                                        width: expArtText.implicitWidth + 18
                                        height: 28
                                        radius: Theme.cornerRadiusSmall
                                        color: expArtMouse.containsMouse ? Theme.selection : Theme.surface
                                        border.color: Theme.panelBorder
                                        Text { id: expArtText; anchors.centerIn: parent; text: "Export Art..."; font.pixelSize: Theme.fontSizeSmall - 1; color: Theme.textSecondary }
                                        MouseArea {
                                            id: expArtMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: exportArtDialog.open()
                                        }
                                    }

                                    Rectangle {
                                        width: remArtText.implicitWidth + 18
                                        height: 28
                                        radius: Theme.cornerRadiusSmall
                                        color: remArtMouse.containsMouse ? Theme.selection : Theme.surface
                                        border.color: Theme.panelBorder
                                        Text { id: remArtText; anchors.centerIn: parent; text: "Remove Art"; font.pixelSize: Theme.fontSizeSmall - 1; color: Theme.error }
                                        MouseArea {
                                            id: remArtMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                var ids = root.getTargetIds();
                                                if (bridge.removeCoverArtFromTracks(ids)) {
                                                    root.refreshArtPreview(ids);
                                                    root.setStatus("Artwork removed.", false);
                                                } else {
                                                    root.setStatus(bridge.lastTagEditorError || "Failed to remove artwork.", true);
                                                }
                                            }
                                        }
                                    }
                                }

                                Text {
                                    text: "Tip: Drop an image file here or press Ctrl+V (when outside a text field) to paste."
                                    font.pixelSize: Math.max(10, Theme.fontSizeSmall - 2)
                                    color: Theme.textMuted
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }
                            }
                        }
                    }

                    // Cover Art Archive & MusicBrainz Picker Panel
                    Rectangle {
                        visible: root.showCaaPanel
                        Layout.fillWidth: true
                        implicitHeight: caaCol.implicitHeight + 20
                        color: Theme.surfaceElevated
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall
                        clip: true

                        ColumnLayout {
                            id: caaCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 10
                            spacing: 8

                            Text {
                                text: "Search Cover Art Archive (via MusicBrainz)"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 30
                                    color: Theme.background
                                    border.color: caaArtistInput.activeFocus ? Theme.accent : Theme.panelBorder
                                    border.width: 1
                                    radius: Theme.cornerRadiusSmall
                                    clip: true

                                    TextInput {
                                        id: caaArtistInput
                                        anchors.fill: parent
                                        anchors.margins: 6
                                        verticalAlignment: TextInput.AlignVCenter
                                        color: Theme.textPrimary
                                        font.pixelSize: Theme.fontSizeSmall
                                        selectByMouse: true
                                        onAccepted: root.startCaaSearch()
                                    }
                                    Text {
                                        visible: caaArtistInput.text.length === 0
                                        anchors.verticalCenter: parent.verticalCenter
                                        anchors.left: parent.left
                                        anchors.leftMargin: 6
                                        text: "Artist"
                                        font.pixelSize: Theme.fontSizeSmall
                                        color: Theme.textMuted
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 30
                                    color: Theme.background
                                    border.color: caaAlbumInput.activeFocus ? Theme.accent : Theme.panelBorder
                                    border.width: 1
                                    radius: Theme.cornerRadiusSmall
                                    clip: true

                                    TextInput {
                                        id: caaAlbumInput
                                        anchors.fill: parent
                                        anchors.margins: 6
                                        verticalAlignment: TextInput.AlignVCenter
                                        color: Theme.textPrimary
                                        font.pixelSize: Theme.fontSizeSmall
                                        selectByMouse: true
                                        onAccepted: root.startCaaSearch()
                                    }
                                    Text {
                                        visible: caaAlbumInput.text.length === 0
                                        anchors.verticalCenter: parent.verticalCenter
                                        anchors.left: parent.left
                                        anchors.leftMargin: 6
                                        text: "Album"
                                        font.pixelSize: Theme.fontSizeSmall
                                        color: Theme.textMuted
                                    }
                                }

                                Rectangle {
                                    Layout.preferredWidth: caaSearchText.implicitWidth + 22
                                    Layout.preferredHeight: 30
                                    radius: Theme.cornerRadiusSmall
                                    color: caaSearchMouse.containsMouse ? Theme.accentHover : Theme.accent
                                    Text {
                                        id: caaSearchText
                                        anchors.centerIn: parent
                                        text: root.caaSearching ? "Searching..." : "Search"
                                        font.pixelSize: Theme.fontSizeSmall
                                        font.bold: true
                                        color: Theme.background
                                    }
                                    MouseArea {
                                        id: caaSearchMouse
                                        anchors.fill: parent
                                        enabled: !root.caaSearching
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: root.startCaaSearch()
                                    }
                                }
                            }

                            Text {
                                visible: root.caaError.length > 0
                                text: root.caaError
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.warning
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }

                            Flow {
                                visible: root.caaResults.length > 0
                                Layout.fillWidth: true
                                spacing: 8

                                Repeater {
                                    model: root.caaResults
                                    delegate: Rectangle {
                                        id: relCard
                                        required property var modelData
                                        readonly property bool isSelected: root.caaSelectedRelease && root.caaSelectedRelease.mbid === modelData.mbid
                                        width: Math.max(150, Math.floor((caaCol.width - 24) / 4))
                                        height: 158
                                        radius: Theme.cornerRadiusSmall
                                        color: isSelected ? Theme.selection : Theme.background
                                        border.color: isSelected ? Theme.accent : (relMouse.containsMouse ? Theme.accentHover : Theme.panelBorder)
                                        border.width: 1
                                        clip: true

                                        ColumnLayout {
                                            anchors.fill: parent
                                            anchors.margins: 6
                                            spacing: 4

                                            Rectangle {
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 96
                                                color: Theme.surface
                                                radius: Theme.cornerRadiusSmall
                                                clip: true

                                                Image {
                                                    anchors.fill: parent
                                                    source: relCard.modelData.thumbnailUrl || ""
                                                    fillMode: Image.PreserveAspectFit
                                                }
                                                Text {
                                                    anchors.centerIn: parent
                                                    visible: !relCard.modelData.thumbnailUrl
                                                    text: relCard.modelData.hasFrontCover ? "Loading..." : "No Cover"
                                                    font.pixelSize: Theme.fontSizeSmall - 2
                                                    color: Theme.textMuted
                                                }
                                            }

                                            Text {
                                                text: relCard.modelData.title || "Untitled"
                                                font.pixelSize: Math.max(10, Theme.fontSizeSmall - 1)
                                                font.bold: true
                                                color: Theme.textPrimary
                                                elide: Text.ElideRight
                                                Layout.fillWidth: true
                                            }

                                            Text {
                                                text: (relCard.modelData.artist || "") +
                                                      (relCard.modelData.year ? (" • " + relCard.modelData.year) : "") +
                                                      (relCard.modelData.country ? (" • " + relCard.modelData.country) : "")
                                                font.pixelSize: Math.max(9, Theme.fontSizeSmall - 2)
                                                color: Theme.textMuted
                                                elide: Text.ElideRight
                                                Layout.fillWidth: true
                                            }
                                        }

                                        MouseArea {
                                            id: relMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                root.caaSelectedRelease = relCard.modelData;
                                                root.caaSelectedPreviewUrl = "";
                                                root.caaError = "";
                                                root.caaDownloading = true;
                                                bridge.downloadCoverArtArchive(relCard.modelData.mbid);
                                            }
                                        }
                                    }
                                }
                            }

                            // Selected release apply bar
                            RowLayout {
                                visible: root.caaSelectedRelease !== null
                                Layout.fillWidth: true
                                spacing: 8

                                Text {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    font.pixelSize: Theme.fontSizeSmall - 1
                                    color: Theme.textSecondary
                                    text: root.caaDownloading
                                          ? "Downloading full cover art..."
                                          : ("Selected: " + (root.caaSelectedRelease ? root.caaSelectedRelease.title : ""))
                                }

                                Rectangle {
                                    width: applyMetaText.implicitWidth + 16
                                    height: 28
                                    radius: Theme.cornerRadiusSmall
                                    color: applyMetaMouse.containsMouse ? Theme.selection : Theme.surface
                                    border.color: Theme.panelBorder
                                    Text {
                                        id: applyMetaText
                                        anchors.centerIn: parent
                                        text: "Apply Release Metadata"
                                        font.pixelSize: Theme.fontSizeSmall - 1
                                        color: Theme.textPrimary
                                    }
                                    MouseArea {
                                        id: applyMetaMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            if (!root.caaSelectedRelease) return;
                                            if (root.caaSelectedRelease.title) {
                                                albumInput.text = root.caaSelectedRelease.title;
                                                root.albumModified = true;
                                            }
                                            if (root.caaSelectedRelease.artist) {
                                                albumArtistInput.text = root.caaSelectedRelease.artist;
                                                root.albumArtistModified = true;
                                            }
                                            if (root.caaSelectedRelease.year) {
                                                yearInput.text = root.caaSelectedRelease.year;
                                                root.yearModified = true;
                                            }
                                            root.setStatus("Release metadata filled — click Save Tags to commit.", false);
                                        }
                                    }
                                }

                                Rectangle {
                                    width: useArtText.implicitWidth + 18
                                    height: 28
                                    radius: Theme.cornerRadiusSmall
                                    opacity: root.caaSelectedPreviewUrl.length > 0 ? 1.0 : 0.5
                                    color: useArtMouse.containsMouse ? Theme.accentHover : Theme.accent
                                    Text {
                                        id: useArtText
                                        anchors.centerIn: parent
                                        text: "Use Artwork"
                                        font.pixelSize: Theme.fontSizeSmall - 1
                                        font.bold: true
                                        color: Theme.background
                                    }
                                    MouseArea {
                                        id: useArtMouse
                                        anchors.fill: parent
                                        enabled: root.caaSelectedPreviewUrl.length > 0 && !root.caaDownloading
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            var ids = root.getTargetIds();
                                            if (bridge.applyCoverArtArchiveToTracks(ids, root.caaSelectedRelease.mbid)) {
                                                root.refreshArtPreview(ids);
                                                root.setStatus("Cover art from Cover Art Archive embedded.", false);
                                            } else {
                                                root.setStatus(bridge.lastTagEditorError || "Failed to embed downloaded artwork.", true);
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // CUE virtual track info notice
                    Text {
                        visible: root.sharedData && root.sharedData.isVirtualTrack === true
                        text: root.sharedData && root.sharedData.hasExternalCue
                              ? "CUE-indexed track: cover art embeds into the container audio file; text tags update the library and external .cue file (an unmodified backup is saved in app data)."
                              : "CUE-indexed track: cover art embeds into the container audio file; per-track text tags are saved in the library database."
                        font.pixelSize: Theme.fontSizeSmall - 1
                        color: Theme.textSecondary
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    Text {
                        visible: root.isBatch
                        text: "Fields displaying <multiple values> vary across selected tracks. Only edited fields will be updated."
                        font.pixelSize: Theme.fontSizeSmall - 1
                        color: Theme.accentHover
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    // Title
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3
                        opacity: root.isBatch ? 0.45 : 1.0

                        Text { text: "Track Title"; font.pixelSize: Theme.fontSizeSmall; font.bold: true; color: Theme.textSecondary }
                        TagInput {
                            id: titleInput
                            inputEnabled: !root.isBatch
                            onEdited: root.titleModified = true
                        }
                    }

                    // Artist & Album Artist Row
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 3
                            Text { text: "Track Artist"; font.pixelSize: Theme.fontSizeSmall; font.bold: true; color: Theme.textSecondary }
                            TagInput {
                                id: artistInput
                                onEdited: root.artistModified = true
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 3
                            Text { text: "Album Artist"; font.pixelSize: Theme.fontSizeSmall; font.bold: true; color: Theme.textSecondary }
                            TagInput {
                                id: albumArtistInput
                                onEdited: root.albumArtistModified = true
                            }
                        }
                    }

                    // Album & Genre Row
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 3
                            Text { text: "Album"; font.pixelSize: Theme.fontSizeSmall; font.bold: true; color: Theme.textSecondary }
                            TagInput {
                                id: albumInput
                                onEdited: root.albumModified = true
                            }
                        }

                        ColumnLayout {
                            Layout.preferredWidth: 170
                            spacing: 3
                            Text { text: "Genre"; font.pixelSize: Theme.fontSizeSmall; font.bold: true; color: Theme.textSecondary }
                            TagInput {
                                id: genreInput
                                onEdited: root.genreModified = true
                            }
                        }
                    }

                    // Year, Track #, Disc #
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        ColumnLayout {
                            Layout.preferredWidth: 96
                            spacing: 3
                            Text { text: "Year"; font.pixelSize: Theme.fontSizeSmall; font.bold: true; color: Theme.textSecondary }
                            TagInput {
                                id: yearInput
                                onEdited: root.yearModified = true
                            }
                        }

                        ColumnLayout {
                            Layout.preferredWidth: 96
                            spacing: 3
                            opacity: root.isBatch ? 0.45 : 1.0
                            Text { text: "Track #"; font.pixelSize: Theme.fontSizeSmall; font.bold: true; color: Theme.textSecondary }
                            TagInput {
                                id: trackNumberInput
                                inputEnabled: !root.isBatch
                                onEdited: root.trackNumberModified = true
                            }
                        }

                        ColumnLayout {
                            Layout.preferredWidth: 96
                            spacing: 3
                            Text { text: "Disc #"; font.pixelSize: Theme.fontSizeSmall; font.bold: true; color: Theme.textSecondary }
                            TagInput {
                                id: discNumberInput
                                onEdited: root.discNumberModified = true
                            }
                        }

                        Item { Layout.fillWidth: true }
                    }

                    // Comment
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.bottomMargin: 8
                        spacing: 3
                        Text { text: "Comment / Description"; font.pixelSize: Theme.fontSizeSmall; font.bold: true; color: Theme.textSecondary }
                        TagInput {
                            id: commentInput
                            onEdited: root.commentModified = true
                        }
                    }
                }
            }

            // Footer Actions Row
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 52
                color: Theme.surfaceElevated
                border.color: Theme.panelBorder
                border.width: 1

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.panelPadding
                    anchors.rightMargin: 36 // Safe margin for ResizeGrip
                    spacing: Theme.spacingMedium

                    Item { Layout.fillWidth: true }

                    Rectangle {
                        Layout.preferredWidth: 80
                        Layout.preferredHeight: 30
                        radius: Theme.cornerRadiusSmall
                        color: cancelMouse.containsMouse ? Theme.surface : "transparent"
                        border.color: Theme.panelBorder

                        Text {
                            anchors.centerIn: parent
                            text: "Cancel"
                            font.pixelSize: Theme.fontSizeSmall
                            color: Theme.textSecondary
                        }

                        MouseArea {
                            id: cancelMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.close()
                        }
                    }

                    Rectangle {
                        Layout.preferredWidth: 112
                        Layout.preferredHeight: 30
                        radius: Theme.cornerRadiusSmall
                        color: saveMouse.containsMouse ? Theme.accentHover : Theme.accent

                        RowLayout {
                            anchors.centerIn: parent
                            spacing: Theme.spacingSmall
                            VectorIcon {
                                name: "check"
                                width: 11
                                height: 11
                                color: Theme.background
                            }
                            Text {
                                text: "Save Tags"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.background
                            }
                        }

                        MouseArea {
                            id: saveMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                var tags = {};
                                if (!root.isBatch && root.titleModified) {
                                    tags["title"] = titleInput.text.trim();
                                }
                                if (root.artistModified) {
                                    tags["artist"] = artistInput.text.trim();
                                }
                                if (root.albumModified) {
                                    tags["album"] = albumInput.text.trim();
                                }
                                if (root.albumArtistModified) {
                                    tags["albumArtist"] = albumArtistInput.text.trim();
                                }
                                if (root.genreModified) {
                                    tags["genre"] = genreInput.text.trim();
                                }
                                if (root.yearModified) {
                                    var y = parseInt(yearInput.text.trim());
                                    tags["year"] = isNaN(y) ? 0 : y;
                                }
                                if (root.discNumberModified) {
                                    var d = parseInt(discNumberInput.text.trim());
                                    tags["discNumber"] = isNaN(d) ? 0 : d;
                                }
                                if (!root.isBatch && root.trackNumberModified) {
                                    var trk = parseInt(trackNumberInput.text.trim());
                                    tags["trackNumber"] = isNaN(trk) ? 0 : trk;
                                }
                                if (root.commentModified) {
                                    tags["comment"] = commentInput.text.trim();
                                }

                                var ids = root.getTargetIds();
                                if (Object.keys(tags).length === 0) {
                                    root.close();
                                    return;
                                }

                                var ok = false;
                                if (ids.length > 1) {
                                    ok = bridge.updateMultipleTrackTags(ids, tags);
                                } else if (ids.length === 1) {
                                    ok = bridge.updateTrackTags(ids[0], tags);
                                }

                                if (ok) {
                                    root.tagsSaved();
                                    root.close();
                                } else {
                                    root.setStatus(bridge.lastTagEditorError || "Failed to save tags.", true);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    ResizeGrip {
        target: root
        minWidth: 560
        minHeight: 460
    }
}
