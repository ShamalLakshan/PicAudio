import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import ".."
import "../components"

Dialog {
    id: root
    title: "Preferences & Settings"
    width: Math.min(960, Overlay.overlay ? Math.max(760, Overlay.overlay.width - 48) : 960)
    height: Math.min(700, Overlay.overlay ? Math.max(560, Overlay.overlay.height - 48) : 700)
    modal: true
    x: Math.round(((Overlay.overlay ? Overlay.overlay.width : (parent ? parent.width : 960)) - width) / 2)
    y: Math.round(((Overlay.overlay ? Overlay.overlay.height : (parent ? parent.height : 700)) - height) / 2)

    property int activeCategory: 1 // default to Themes & Appearance
    property var discoveredPluginsList: []
    property var selectedPluginDetail: null
    property var selectedPluginSettings: []
    property var selectedPluginReadonlyValues: ({})
    property var pluginSettingDrafts: ({})
    property bool pluginSettingsDirty: false
    property bool pluginSettingsSavedNotice: false
    property var pluginToRemove: null
    signal requestLibraryHealth()

    function escapeHtmlText(text) {
        if (!text) return "";
        return String(text)
            .replace(/&/g, "&amp;")
            .replace(/</g, "&lt;")
            .replace(/>/g, "&gt;")
            .replace(/"/g, "&quot;");
    }

    function linkifyUrls(text) {
        var escaped = escapeHtmlText(text);
        return escaped.replace(/(https?:\/\/[^\s<>"')]+)/g, function(url) {
            return '<a href="' + url + '" style="color:' + Theme.accent + ';">' + url + '</a>';
        });
    }

    function refreshReadonlyMap(fields) {
        var map = {};
        if (fields) {
            for (var i = 0; i < fields.length; ++i) {
                if (fields[i].type === 5) {
                    map[fields[i].key] = fields[i].value;
                }
            }
        }
        selectedPluginReadonlyValues = map;
    }

    function loadPluginSettingsIntoDialog(pluginId, preserveDrafts) {
        if (typeof bridge === "undefined" || !bridge || !pluginId) {
            selectedPluginSettings = [];
            selectedPluginReadonlyValues = ({});
            if (!preserveDrafts) {
                pluginSettingDrafts = ({});
                pluginSettingsDirty = false;
            }
            return;
        }
        var fresh = bridge.getPluginSettings(pluginId);
        refreshReadonlyMap(fresh);
        if (!preserveDrafts) {
            selectedPluginSettings = fresh;
            pluginSettingDrafts = ({});
            pluginSettingsDirty = false;
            pluginSettingsSavedNotice = false;
        }
    }

    function updatePluginDraft(key, value) {
        var next = Object.assign({}, pluginSettingDrafts);
        next[key] = value;
        pluginSettingDrafts = next;
        pluginSettingsDirty = true;
        pluginSettingsSavedNotice = false;
    }

    function flushPluginSettingDrafts() {
        if (!selectedPluginDetail || !pluginSettingsDirty) {
            return false;
        }
        var keys = Object.keys(pluginSettingDrafts);
        if (keys.length === 0) {
            pluginSettingsDirty = false;
            return false;
        }
        var pluginId = selectedPluginDetail.id;
        for (var i = 0; i < keys.length; ++i) {
            var k = keys[i];
            bridge.setPluginSetting(pluginId, k, String(pluginSettingDrafts[k]));
        }
        pluginSettingDrafts = ({});
        pluginSettingsDirty = false;
        pluginSettingsSavedNotice = true;
        loadPluginSettingsIntoDialog(pluginId, false);
        return true;
    }

    function refreshPlugins() {
        if (typeof bridge !== "undefined" && bridge) {
            discoveredPluginsList = bridge.getDiscoveredPlugins()
            if (selectedPluginDetail && bridge.getPluginDetails) {
                selectedPluginDetail = bridge.getPluginDetails(selectedPluginDetail.id)
                if (selectedPluginDetail && selectedPluginDetail.hasSettings && bridge.getPluginSettings) {
                    if (pluginConfigDialog.visible) {
                        var fresh = bridge.getPluginSettings(selectedPluginDetail.id);
                        refreshReadonlyMap(fresh);
                        if (!pluginSettingsDirty) {
                            selectedPluginSettings = fresh;
                        }
                    } else {
                        loadPluginSettingsIntoDialog(selectedPluginDetail.id, false);
                    }
                }
            }
        }
    }

    onOpened: {
        refreshPlugins()
    }

    Connections {
        target: (typeof bridge !== "undefined") ? bridge : null
        function onPluginsChanged() {
            root.refreshPlugins()
        }
    }

    component StyledCheckBox: CheckBox {
        id: cbControl
        implicitHeight: 30
        hoverEnabled: true
        indicator: Rectangle {
            implicitWidth: 16
            implicitHeight: 16
            x: cbControl.leftPadding
            y: Math.round(parent.height / 2 - height / 2)
            radius: Theme.cornerRadiusSmall
            color: cbControl.checked ? Theme.accent : Theme.surfaceElevated
            border.color: cbControl.checked ? Theme.accent : (cbControl.hovered ? Theme.accentHover : Theme.panelBorder)
            border.width: 1

            VectorIcon {
                anchors.centerIn: parent
                width: 10
                height: 10
                name: "check"
                color: Theme.background
                visible: cbControl.checked
            }
        }
        contentItem: Text {
            text: cbControl.text
            font.pixelSize: Theme.fontSizeSmall
            font.family: Theme.fontFamily
            color: Theme.textPrimary
            verticalAlignment: Text.AlignVCenter
            leftPadding: cbControl.indicator.width + Theme.spacingMedium
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            acceptedButtons: Qt.NoButton
        }
    }

    component StyledSlider: Slider {
        id: sldControl
        implicitHeight: 30
        hoverEnabled: true
        background: Rectangle {
            x: sldControl.leftPadding
            y: Math.round(sldControl.topPadding + sldControl.availableHeight / 2 - 2)
            implicitWidth: 160
            implicitHeight: 4
            width: sldControl.availableWidth
            height: 4
            radius: 2
            color: Theme.sliderTrack

            Rectangle {
                width: sldControl.visualPosition * parent.width
                height: parent.height
                color: Theme.sliderTrackFilled
                radius: 2
            }
        }
        handle: Rectangle {
            x: Math.round(sldControl.leftPadding + sldControl.visualPosition * (sldControl.availableWidth - width))
            y: Math.round(sldControl.topPadding + sldControl.availableHeight / 2 - height / 2)
            implicitWidth: 16
            implicitHeight: 16
            radius: 8
            color: sldControl.pressed ? Theme.textPrimary : (sldControl.hovered ? Theme.sliderHandleHover : Theme.sliderHandle)
            border.color: sldControl.hovered ? Theme.accentHover : Theme.panelBorder
            border.width: 1
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            acceptedButtons: Qt.NoButton
        }
    }

    component StyledButton: Button {
        id: btnControl
        implicitHeight: 32
        leftPadding: Theme.spacingMedium + 4
        rightPadding: Theme.spacingMedium + 4
        topPadding: Theme.spacingSmall
        bottomPadding: Theme.spacingSmall
        hoverEnabled: true
        contentItem: Text {
            text: btnControl.text
            font.pixelSize: Theme.fontSizeSmall
            font.family: Theme.fontFamily
            font.bold: btnControl.highlighted
            color: btnControl.highlighted ? Theme.accentHover : Theme.textPrimary
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle {
            color: btnControl.highlighted ? Theme.selection : (btnControl.hovered ? Theme.surfaceElevated : Theme.background)
            border.color: btnControl.highlighted ? Theme.accent : (btnControl.hovered ? Theme.accentHover : Theme.panelBorder)
            border.width: 1
            radius: Theme.cornerRadiusSmall
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            acceptedButtons: Qt.NoButton
        }
    }

    component StyledTextField: TextField {
        id: tfControl
        implicitHeight: 30
        leftPadding: Theme.spacingMedium
        rightPadding: Theme.spacingMedium
        font.pixelSize: Theme.fontSizeSmall
        font.family: Theme.fontFamily
        color: Theme.textPrimary
        selectionColor: Theme.selection
        selectedTextColor: Theme.accentHover
        background: Rectangle {
            color: Theme.surfaceElevated
            border.color: tfControl.activeFocus ? Theme.accent : Theme.panelBorder
            border.width: 1
            radius: Theme.cornerRadiusSmall
        }
    }

    FileDialog {
        id: themeFileDialog
        title: "Select Theme File (.json)"
        nameFilters: ["JSON Theme files (*.json)"]
        onAccepted: {
            bridge.theme.installTheme(selectedFile.toString());
        }
    }

    FileDialog {
        id: pluginBundleFileDialog
        title: "Select Plugin Bundle (.paplugin, .zip)"
        nameFilters: ["PicAudio Plugin Bundles (*.paplugin *.zip)", "All Files (*)"]
        onAccepted: {
            bridge.installPlugin(selectedFile.toString());
            root.refreshPlugins();
        }
    }

    Dialog {
        id: pluginRemoveConfirmDialog
        title: "Remove Plugin"
        modal: true
        standardButtons: Dialog.Yes | Dialog.No
        x: Math.round(((Overlay.overlay ? Overlay.overlay.width : 800) - width) / 2)
        y: Math.round(((Overlay.overlay ? Overlay.overlay.height : 600) - height) / 2)
        width: 440
        background: Rectangle {
            color: Theme.surface
            border.color: Theme.panelBorder
            border.width: 1
            radius: Theme.cornerRadiusMedium
        }
        contentItem: ColumnLayout {
            spacing: 12
            Text {
                text: "Are you sure you want to remove the plugin \"" + (root.pluginToRemove ? root.pluginToRemove.name : "") + "\"?"
                color: Theme.textPrimary
                font.bold: true
                font.pixelSize: Theme.fontSizeBase
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Text {
                text: "This will remove the plugin files from disk. If the files are locked by the operating system, removal will complete on next application start."
                color: Theme.textMuted
                font.pixelSize: Theme.fontSizeSmall
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
        onAccepted: {
            if (root.pluginToRemove) {
                bridge.removePlugin(root.pluginToRemove.id);
                root.pluginToRemove = null;
                root.refreshPlugins();
            }
        }
    }

    FileDialog {
        id: exportBackupDialog
        title: "Export SQLite Database Backup"
        fileMode: FileDialog.SaveFile
        nameFilters: ["SQLite Database (*.db)", "All Files (*)"]
        onAccepted: {
            bridge.exportDatabaseBackup(selectedFile.toString());
        }
    }

    FileDialog {
        id: exportDiagnosticsDialog
        title: "Export Diagnostics Report"
        fileMode: FileDialog.SaveFile
        nameFilters: ["Text Report (*.txt)", "All Files (*)"]
        onAccepted: {
            bridge.exportDiagnosticsReport(selectedFile.toString());
        }
    }

    FolderDialog {
        id: addFolderDialog
        title: "Add Folder to Monitored Music Folders"
        onAccepted: {
            bridge.addMonitoredFolder(selectedFolder.toString());
        }
    }

    Dialog {
        id: confirmClearDbDialog
        modal: true
        x: Math.round(((Overlay.overlay ? Overlay.overlay.width : 800) - width) / 2)
        y: Math.round(((Overlay.overlay ? Overlay.overlay.height : 600) - height) / 2)
        width: Math.min(420, Overlay.overlay ? Overlay.overlay.width - 32 : 420)
        standardButtons: Dialog.Ok | Dialog.Cancel
        header: Rectangle {
            height: 36
            color: Theme.surfaceElevated
            border.color: Theme.panelBorder
            border.width: 1
            MovableHeaderArea { target: confirmClearDbDialog }
            Text {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: "Clear Entire Music Library"
                font.bold: true
                font.pixelSize: Theme.fontSizeBase
                color: Theme.textPrimary
            }
        }
        background: Rectangle {
            color: Theme.surface
            border.color: Theme.panelBorder
            border.width: 1
            radius: Theme.cornerRadiusMedium
            ResizeGrip {
                target: confirmClearDbDialog
                minWidth: 360
                minHeight: 180
            }
        }
        contentItem: ColumnLayout {
            spacing: 12
            Text {
                text: "Are you sure you want to clear the entire music database?"
                font.pixelSize: Theme.fontSizeBase
                font.bold: true
                color: Theme.textPrimary
            }
            Text {
                text: "All indexed track records and metadata will be permanently purged from the local database. Your actual audio files on disk will NOT be touched or modified."
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.textMuted
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
        onAccepted: {
            bridge.clearLibrary();
        }
    }

    Dialog {
        id: resetFactoryDefaultsDialog
        modal: true
        x: Math.round(((Overlay.overlay ? Overlay.overlay.width : 800) - width) / 2)
        y: Math.round(((Overlay.overlay ? Overlay.overlay.height : 600) - height) / 2)
        width: Math.min(420, Overlay.overlay ? Overlay.overlay.width - 32 : 420)
        standardButtons: Dialog.Ok | Dialog.Cancel
        header: Rectangle {
            height: 36
            color: Theme.surfaceElevated
            border.color: Theme.panelBorder
            border.width: 1
            MovableHeaderArea { target: resetFactoryDefaultsDialog }
            Text {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: "Reset All Preferences to Defaults"
                font.bold: true
                font.pixelSize: Theme.fontSizeBase
                color: Theme.textPrimary
            }
        }
        background: Rectangle {
            color: Theme.surface
            border.color: Theme.panelBorder
            border.width: 1
            radius: Theme.cornerRadiusMedium
            ResizeGrip {
                target: resetFactoryDefaultsDialog
                minWidth: 360
                minHeight: 180
            }
        }
        contentItem: ColumnLayout {
            spacing: 12
            Text {
                text: "Are you sure you want to reset all settings?"
                font.pixelSize: Theme.fontSizeBase
                font.bold: true
                color: Theme.textPrimary
            }
            Text {
                text: "All application preferences, appearance themes, audio configurations, and hotkeys will be reset to factory defaults."
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.textMuted
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
        onAccepted: {
            bridge.resetAllSettingsToDefaults();
        }
    }

    FileDialog {
        id: importKeymapDialog
        title: "Import Keymap JSON"
        nameFilters: ["Keymap JSON files (*.json)", "All files (*)"]
        onAccepted: {
            if (bridge.importHotkeys(selectedFile.toString())) {
                bridge.showToast("Keymap imported successfully", "success");
            } else {
                bridge.showToast("Failed to import keymap JSON", "error");
            }
        }
    }

    FileDialog {
        id: exportKeymapDialog
        title: "Export Keymap JSON"
        fileMode: FileDialog.SaveFile
        nameFilters: ["Keymap JSON files (*.json)", "All files (*)"]
        onAccepted: {
            if (bridge.exportHotkeys(selectedFile.toString())) {
                bridge.showToast("Keymap exported successfully", "success");
            } else {
                bridge.showToast("Failed to export keymap JSON", "error");
            }
        }
    }

    property string editingActionId: ""
    property string editingActionName: ""
    property string editingKeySequence: ""
    property string hotkeyConflictText: ""
    property string dbIntegrityStatus: ""

    Dialog {
        id: pluginConfigDialog
        modal: true
        x: Math.round(((Overlay.overlay ? Overlay.overlay.width : 800) - width) / 2)
        y: Math.round(((Overlay.overlay ? Overlay.overlay.height : 600) - height) / 2)
        width: Math.min(760, Overlay.overlay ? Math.max(540, Overlay.overlay.width - 48) : 760)
        height: Math.min(660, Overlay.overlay ? Math.max(460, Overlay.overlay.height - 56) : 620)
        standardButtons: Dialog.Close
        onAboutToShow: {
            if (root.selectedPluginDetail && root.selectedPluginDetail.hasSettings) {
                root.loadPluginSettingsIntoDialog(root.selectedPluginDetail.id, false);
            } else {
                root.loadPluginSettingsIntoDialog("", false);
            }
        }
        onClosed: {
            root.pluginSettingDrafts = ({});
            root.pluginSettingsDirty = false;
            root.pluginSettingsSavedNotice = false;
        }
        header: Rectangle {
            height: 38
            color: Theme.surfaceElevated
            border.color: Theme.panelBorder
            border.width: 1
            MovableHeaderArea { target: pluginConfigDialog }
            Text {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.right: parent.right
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: root.selectedPluginDetail ? (root.selectedPluginDetail.name + " — Configuration") : "Plugin Configuration"
                font.bold: true
                font.pixelSize: Theme.fontSizeBase
                color: Theme.textPrimary
                elide: Text.ElideRight
            }
        }
        background: Rectangle {
            color: Theme.surface
            border.color: Theme.panelBorder
            border.width: 1
            radius: Theme.cornerRadiusMedium
            ResizeGrip {
                target: pluginConfigDialog
                minWidth: 540
                minHeight: 420
            }
        }
        contentItem: ScrollView {
            id: pluginCfgScroll
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ScrollBar.vertical.policy: ScrollBar.AsNeeded
            contentWidth: availableWidth

            ColumnLayout {
                width: Math.max(300, pluginCfgScroll.availableWidth - 16)
                spacing: Theme.spacingMedium

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingMedium

                    Text {
                        text: root.selectedPluginDetail ? root.selectedPluginDetail.name : "Plugin Details"
                        font.pixelSize: Theme.fontSizeLarge
                        font.bold: true
                        color: Theme.textPrimary
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }

                    Text {
                        text: root.selectedPluginDetail ? (root.selectedPluginDetail.loaded ? "Active" : (root.selectedPluginDetail.loadError.length > 0 ? "Error" : "Disabled")) : ""
                        color: root.selectedPluginDetail && root.selectedPluginDetail.loaded ? Theme.accent : (root.selectedPluginDetail && root.selectedPluginDetail.loadError.length > 0 ? Theme.error : Theme.textMuted)
                        font.bold: true
                        font.pixelSize: Theme.fontSizeSmall
                    }
                }

                // Declarative settings rendered first so users immediately see setup & token fields
                Rectangle {
                    Layout.fillWidth: true
                    height: 1
                    color: Theme.panelBorder
                    visible: root.selectedPluginSettings.length > 0
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: root.selectedPluginSettings.length > 0
                    spacing: Theme.spacingSmall

                    Text {
                        text: "Settings & Setup"
                        font.bold: true
                        font.pixelSize: Theme.fontSizeBase
                        color: Theme.textPrimary
                        Layout.fillWidth: true
                    }

                    Text {
                        visible: root.pluginSettingsDirty
                        text: "Unsaved changes"
                        font.pixelSize: Theme.fontSizeSmall
                        font.bold: true
                        color: Theme.warning
                    }

                    Text {
                        visible: !root.pluginSettingsDirty && root.pluginSettingsSavedNotice
                        text: "Saved"
                        font.pixelSize: Theme.fontSizeSmall
                        font.bold: true
                        color: Theme.success
                    }
                }

                Repeater {
                    model: root.selectedPluginSettings
                    delegate: ColumnLayout {
                        id: fieldDelegate
                        required property var modelData
                        property bool secretVisible: false
                        property string readonlyText: {
                            var map = root.selectedPluginReadonlyValues;
                            return (map && map[modelData.key] !== undefined) ? String(map[modelData.key]) : String(modelData.value);
                        }
                        Layout.fillWidth: true
                        spacing: 4

                        // type 0: STRING, 1: SECRET, 2: BOOL, 3: INT, 4: ENUM, 5: READONLY
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.spacingMedium
                            visible: fieldDelegate.modelData.type !== 2 && fieldDelegate.modelData.type !== 5

                            Text {
                                text: fieldDelegate.modelData.label + ":"
                                font.bold: true
                                font.pixelSize: Theme.fontSizeSmall
                                color: Theme.textSecondary
                                Layout.preferredWidth: 170
                                elide: Text.ElideRight
                            }

                            StyledTextField {
                                id: strField
                                Layout.fillWidth: true
                                visible: fieldDelegate.modelData.type === 0 || fieldDelegate.modelData.type === 1
                                text: (root.pluginSettingDrafts[fieldDelegate.modelData.key] !== undefined)
                                      ? String(root.pluginSettingDrafts[fieldDelegate.modelData.key])
                                      : fieldDelegate.modelData.value
                                echoMode: (fieldDelegate.modelData.type === 1 && !fieldDelegate.secretVisible) ? TextInput.Password : TextInput.Normal
                                placeholderText: fieldDelegate.modelData.type === 1
                                                 ? "Enter value..."
                                                 : fieldDelegate.modelData.defaultValue
                                onTextEdited: {
                                    root.updatePluginDraft(fieldDelegate.modelData.key, text);
                                }
                                onAccepted: {
                                    root.flushPluginSettingDrafts();
                                }
                            }

                            StyledButton {
                                visible: fieldDelegate.modelData.type === 1
                                text: fieldDelegate.secretVisible ? "Hide" : "Show"
                                Layout.preferredWidth: 68
                                onClicked: fieldDelegate.secretVisible = !fieldDelegate.secretVisible
                            }

                            StyledTextField {
                                id: intField
                                Layout.preferredWidth: 140
                                visible: fieldDelegate.modelData.type === 3
                                text: (root.pluginSettingDrafts[fieldDelegate.modelData.key] !== undefined)
                                      ? String(root.pluginSettingDrafts[fieldDelegate.modelData.key])
                                      : fieldDelegate.modelData.value
                                placeholderText: fieldDelegate.modelData.defaultValue
                                onTextEdited: {
                                    root.updatePluginDraft(fieldDelegate.modelData.key, text);
                                }
                                onEditingFinished: {
                                    var parsed = parseInt(text);
                                    if (!isNaN(parsed)) {
                                        if (fieldDelegate.modelData.maxVal > fieldDelegate.modelData.minVal) {
                                            parsed = Math.max(fieldDelegate.modelData.minVal, Math.min(fieldDelegate.modelData.maxVal, parsed));
                                        }
                                        text = String(parsed);
                                        root.updatePluginDraft(fieldDelegate.modelData.key, String(parsed));
                                    }
                                }
                            }

                            ComboBox {
                                id: enumCombo
                                Layout.fillWidth: true
                                visible: fieldDelegate.modelData.type === 4
                                hoverEnabled: true
                                model: fieldDelegate.modelData.optionsCsv ? fieldDelegate.modelData.optionsCsv.split(",") : []
                                currentIndex: {
                                    var opts = fieldDelegate.modelData.optionsCsv ? fieldDelegate.modelData.optionsCsv.split(",") : [];
                                    var val = (root.pluginSettingDrafts[fieldDelegate.modelData.key] !== undefined)
                                              ? String(root.pluginSettingDrafts[fieldDelegate.modelData.key])
                                              : fieldDelegate.modelData.value;
                                    var idx = opts.indexOf(val);
                                    return idx >= 0 ? idx : 0;
                                }
                                onActivated: {
                                    bridge.setPluginSetting(root.selectedPluginDetail.id, fieldDelegate.modelData.key, currentText);
                                    root.loadPluginSettingsIntoDialog(root.selectedPluginDetail.id, true);
                                    var fresh = bridge.getPluginSettings(root.selectedPluginDetail.id);
                                    root.refreshReadonlyMap(fresh);
                                }
                                contentItem: Text {
                                    leftPadding: 8
                                    rightPadding: 24
                                    text: enumCombo.displayText
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textPrimary
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideRight
                                }
                                popup: Popup {
                                    y: enumCombo.height + 2
                                    width: enumCombo.width
                                    implicitHeight: Math.min(240, contentItem.implicitHeight + padding * 2)
                                    padding: 4
                                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent | Popup.CloseOnPressOutside
                                    background: Rectangle {
                                        color: Theme.surfaceElevated
                                        border.color: Theme.panelBorder
                                        border.width: 1
                                        radius: Theme.cornerRadiusSmall
                                    }
                                    contentItem: ListView {
                                        clip: true
                                        implicitHeight: contentHeight
                                        model: enumCombo.popup.visible ? enumCombo.delegateModel : null
                                        currentIndex: enumCombo.highlightedIndex
                                    }
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    acceptedButtons: Qt.NoButton
                                }
                            }
                        }

                        // READONLY status & instruction card (selectable text + clickable URLs)
                        Rectangle {
                            visible: fieldDelegate.modelData.type === 5
                            Layout.fillWidth: true
                            implicitHeight: roCol.implicitHeight + 16
                            color: Theme.surfaceElevated
                            border.color: Theme.panelBorder
                            border.width: 1
                            radius: Theme.cornerRadiusSmall
                            clip: true

                            ColumnLayout {
                                id: roCol
                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 4

                                Text {
                                    text: fieldDelegate.modelData.label
                                    font.bold: true
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textSecondary
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }

                                Text {
                                    text: root.linkifyUrls(fieldDelegate.readonlyText)
                                    textFormat: Text.StyledText
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textPrimary
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                    onLinkActivated: function(link) { Qt.openUrlExternally(link); }
                                    MouseArea {
                                        anchors.fill: parent
                                        acceptedButtons: Qt.NoButton
                                        cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor
                                    }
                                }
                            }
                        }

                        StyledCheckBox {
                            visible: fieldDelegate.modelData.type === 2
                            text: fieldDelegate.modelData.label
                            checked: fieldDelegate.modelData.value === "true" || fieldDelegate.modelData.value === "1"
                            onToggled: {
                                bridge.setPluginSetting(root.selectedPluginDetail.id, fieldDelegate.modelData.key, checked ? "true" : "false");
                                var fresh = bridge.getPluginSettings(root.selectedPluginDetail.id);
                                root.refreshReadonlyMap(fresh);
                            }
                        }

                        Text {
                            visible: fieldDelegate.modelData.type !== 5 && fieldDelegate.modelData.description && fieldDelegate.modelData.description.length > 0
                            text: root.linkifyUrls(fieldDelegate.modelData.description)
                            textFormat: Text.StyledText
                            font.pixelSize: Math.max(10, Theme.fontSizeSmall - 1)
                            color: Theme.textMuted
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                            onLinkActivated: function(link) { Qt.openUrlExternally(link); }
                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.NoButton
                                cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor
                            }
                        }
                    }
                }

                Flow {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    Layout.bottomMargin: 4
                    layoutDirection: Qt.RightToLeft
                    spacing: 8
                    visible: root.selectedPluginSettings.length > 0 || (root.selectedPluginDetail && (root.selectedPluginDetail.hasWindow || (root.selectedPluginDetail.customActions && root.selectedPluginDetail.customActions.length > 0)))

                    StyledButton {
                        visible: root.selectedPluginSettings.length > 0
                        highlighted: root.pluginSettingsDirty
                        enabled: root.pluginSettingsDirty
                        text: "Save Settings"
                        onClicked: {
                            root.flushPluginSettingDrafts();
                        }
                    }

                    StyledButton {
                        visible: root.selectedPluginDetail && root.selectedPluginDetail.hasWindow === true
                        enabled: root.selectedPluginDetail && root.selectedPluginDetail.loaded && root.selectedPluginDetail.enabled
                        text: root.selectedPluginDetail && root.selectedPluginDetail.windowVisible ? "Hide Window" : "Open Window"
                        onClicked: {
                            root.flushPluginSettingDrafts();
                            if (root.selectedPluginDetail.windowVisible) {
                                bridge.hidePluginWindow(root.selectedPluginDetail.id);
                            } else {
                                bridge.showPluginWindow(root.selectedPluginDetail.id);
                            }
                            root.selectedPluginDetail = bridge.getPluginDetails(root.selectedPluginDetail.id);
                        }
                    }

                    Repeater {
                        model: root.selectedPluginDetail && root.selectedPluginDetail.customActions ? root.selectedPluginDetail.customActions : []
                        delegate: StyledButton {
                            required property var modelData
                            text: modelData.label
                            highlighted: modelData.isPrimary === true
                            ToolTip.visible: (hovered || activeFocus) && modelData.tooltip && modelData.tooltip.length > 0
                            ToolTip.text: modelData.tooltip ? modelData.tooltip : ""
                            onClicked: {
                                root.flushPluginSettingDrafts();
                                bridge.triggerPluginAction(root.selectedPluginDetail.id, modelData.id);
                                if (root.selectedPluginDetail && root.selectedPluginDetail.hasSettings) {
                                    var fresh = bridge.getPluginSettings(root.selectedPluginDetail.id);
                                    root.refreshReadonlyMap(fresh);
                                }
                            }
                        }
                    }
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                Text {
                    text: "Plugin Details & Paths"
                    font.bold: true
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.textSecondary
                }

                GridLayout {
                    columns: 2
                    rowSpacing: 6
                    columnSpacing: 12
                    Layout.fillWidth: true
                    Layout.bottomMargin: 24

                    Text { text: "Plugin ID:"; font.bold: true; color: Theme.textSecondary; font.pixelSize: Theme.fontSizeSmall }
                    Text { text: root.selectedPluginDetail ? root.selectedPluginDetail.id : ""; color: Theme.textPrimary; font.pixelSize: Theme.fontSizeSmall; elide: Text.ElideRight; Layout.fillWidth: true }

                    Text { text: "Version:"; font.bold: true; color: Theme.textSecondary; font.pixelSize: Theme.fontSizeSmall }
                    Text { text: root.selectedPluginDetail ? ("v" + root.selectedPluginDetail.version) : ""; color: Theme.textPrimary; font.pixelSize: Theme.fontSizeSmall }

                    Text { text: "Author:"; font.bold: true; color: Theme.textSecondary; font.pixelSize: Theme.fontSizeSmall }
                    Text { text: root.selectedPluginDetail ? root.selectedPluginDetail.author : ""; color: Theme.textPrimary; font.pixelSize: Theme.fontSizeSmall }

                    Text { text: "Target API:"; font.bold: true; color: Theme.textSecondary; font.pixelSize: Theme.fontSizeSmall }
                    Text { text: root.selectedPluginDetail ? ("v" + root.selectedPluginDetail.targetApiVersion) : ""; color: Theme.textPrimary; font.pixelSize: Theme.fontSizeSmall }

                    Text { text: "Description:"; font.bold: true; color: Theme.textSecondary; font.pixelSize: Theme.fontSizeSmall; Layout.alignment: Qt.AlignTop }
                    Text { text: root.selectedPluginDetail ? root.selectedPluginDetail.description : ""; color: Theme.textPrimary; font.pixelSize: Theme.fontSizeSmall; wrapMode: Text.WordWrap; Layout.fillWidth: true }

                    Text { text: "Directory:"; font.bold: true; color: Theme.textSecondary; font.pixelSize: Theme.fontSizeSmall; Layout.alignment: Qt.AlignTop }
                    Text { text: root.selectedPluginDetail ? root.selectedPluginDetail.directory : ""; color: Theme.textMuted; font.pixelSize: Theme.fontSizeSmall; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }

                    Text { text: "Library:"; font.bold: true; color: Theme.textSecondary; font.pixelSize: Theme.fontSizeSmall; Layout.alignment: Qt.AlignTop }
                    Text { text: root.selectedPluginDetail ? root.selectedPluginDetail.libraryPath : ""; color: Theme.textMuted; font.pixelSize: Theme.fontSizeSmall; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }

                    Text { text: "Data Dir:"; font.bold: true; color: Theme.textSecondary; font.pixelSize: Theme.fontSizeSmall; Layout.alignment: Qt.AlignTop; visible: root.selectedPluginDetail && root.selectedPluginDetail.dataDir && root.selectedPluginDetail.dataDir.length > 0 }
                    Text { text: root.selectedPluginDetail && root.selectedPluginDetail.dataDir ? root.selectedPluginDetail.dataDir : ""; color: Theme.textMuted; font.pixelSize: Theme.fontSizeSmall; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true; visible: root.selectedPluginDetail && root.selectedPluginDetail.dataDir && root.selectedPluginDetail.dataDir.length > 0 }

                    Text { text: "Status:"; font.bold: true; color: Theme.textSecondary; font.pixelSize: Theme.fontSizeSmall }
                    Text {
                        text: root.selectedPluginDetail ? (root.selectedPluginDetail.loaded ? "Loaded & Active" : (root.selectedPluginDetail.loadError.length > 0 ? root.selectedPluginDetail.loadError : "Disabled")) : ""
                        color: root.selectedPluginDetail && root.selectedPluginDetail.loaded ? Theme.accent : (root.selectedPluginDetail && root.selectedPluginDetail.loadError.length > 0 ? Theme.error : Theme.textMuted)
                        font.bold: true
                        font.pixelSize: Theme.fontSizeSmall
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
            }
        }
    }

    Dialog {
        id: rebindHotkeyDialog
        modal: true
        x: Math.round(((Overlay.overlay ? Overlay.overlay.width : 800) - width) / 2)
        y: Math.round(((Overlay.overlay ? Overlay.overlay.height : 600) - height) / 2)
        width: Math.min(440, Overlay.overlay ? Overlay.overlay.width - 32 : 440)
        standardButtons: Dialog.Ok | Dialog.Cancel
        header: Rectangle {
            height: 36
            color: Theme.surfaceElevated
            border.color: Theme.panelBorder
            border.width: 1
            MovableHeaderArea { target: rebindHotkeyDialog }
            Text {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: "Rebind Shortcut"
                font.bold: true
                font.pixelSize: Theme.fontSizeBase
                color: Theme.textPrimary
            }
        }
        background: Rectangle {
            color: Theme.surface
            border.color: Theme.panelBorder
            border.width: 1
            radius: Theme.cornerRadiusMedium
            ResizeGrip {
                target: rebindHotkeyDialog
                minWidth: 380
                minHeight: 240
            }
        }
        contentItem: ColumnLayout {
            spacing: 12

            Text {
                text: "Rebinding action: " + root.editingActionName
                font.pixelSize: Theme.fontSizeBase
                font.bold: true
                color: Theme.textPrimary
            }

            Text {
                text: "Press any key combination to capture new shortcut:"
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.textSecondary
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 40
                color: Theme.surfaceElevated
                border.color: recorderInput.activeFocus ? Theme.accent : Theme.panelBorder
                border.width: 1
                radius: Theme.cornerRadiusSmall

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 8

                    Text {
                        text: root.editingKeySequence !== "" ? root.editingKeySequence : "Press shortcut keys..."
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: root.editingKeySequence !== "" ? Theme.accentHover : Theme.textMuted
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }

                    StyledButton {
                        text: "Clear"
                        implicitHeight: 24
                        onClicked: {
                            root.editingKeySequence = ""
                            root.hotkeyConflictText = ""
                        }
                    }
                }

                Item {
                    id: recorderInput
                    anchors.fill: parent
                    focus: true
                    Keys.onPressed: function(event) {
                        if (event.key === Qt.Key_Control || event.key === Qt.Key_Shift ||
                            event.key === Qt.Key_Alt || event.key === Qt.Key_Meta) {
                            return;
                        }
                        var parts = []
                        if (event.modifiers & Qt.ControlModifier) parts.push("Ctrl")
                        if (event.modifiers & Qt.ShiftModifier) parts.push("Shift")
                        if (event.modifiers & Qt.AltModifier) parts.push("Alt")
                        if (event.modifiers & Qt.MetaModifier) parts.push("Meta")

                        var keyText = ""
                        if (event.key === Qt.Key_Space) keyText = "Space"
                        else if (event.key === Qt.Key_Escape) keyText = "Escape"
                        else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) keyText = "Return"
                        else if (event.key === Qt.Key_Left) keyText = "Left"
                        else if (event.key === Qt.Key_Right) keyText = "Right"
                        else if (event.key === Qt.Key_Up) keyText = "Up"
                        else if (event.key === Qt.Key_Down) keyText = "Down"
                        else if (event.key === Qt.Key_Delete) keyText = "Del"
                        else if (event.key >= Qt.Key_F1 && event.key <= Qt.Key_F12) keyText = "F" + (event.key - Qt.Key_F1 + 1)
                        else if (event.text && event.text.length > 0 && event.text.charCodeAt(0) >= 32 && event.text.charCodeAt(0) <= 126) {
                            keyText = event.text.toUpperCase()
                        } else {
                            keyText = String.fromCharCode(event.key)
                        }

                        if (keyText) {
                            parts.push(keyText)
                            var seq = parts.join("+")
                            root.editingKeySequence = seq
                            var conflict = bridge.checkHotkeyConflict(root.editingActionId, seq)
                            if (conflict !== "") {
                                root.hotkeyConflictText = "⚠️ Conflict: Already mapped to \"" + conflict + "\""
                            } else {
                                root.hotkeyConflictText = ""
                            }
                        }
                        event.accepted = true
                    }
                }
            }

            Text {
                text: root.hotkeyConflictText
                visible: root.hotkeyConflictText !== ""
                font.pixelSize: Theme.fontSizeSmall
                font.bold: true
                color: Theme.accentHover
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
        onAccepted: {
            bridge.setHotkey(root.editingActionId, root.editingKeySequence);
        }
    }

    background: Rectangle {
        color: Theme.surface
        border.color: Theme.panelBorder
        border.width: 1
        radius: Theme.cornerRadiusMedium
    }

    header: Rectangle {
        height: 38
        color: Theme.surfaceElevated
        border.color: Theme.panelBorder
        border.width: 1

        MovableHeaderArea {
            target: root
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 16

            Text {
                text: "PREFERENCES & SETTINGS"
                font.pixelSize: Theme.fontSizeSmall
                font.bold: true
                font.letterSpacing: 1.0
                color: Theme.textPrimary
            }

            Item { Layout.fillWidth: true }

            Rectangle {
                width: 22
                height: 22
                radius: 3
                color: closeBtnMouse.containsMouse ? Theme.selection : "transparent"
                VectorIcon {
                    anchors.centerIn: parent
                    name: "close"
                    width: 10
                    height: 10
                    color: Theme.textSecondary
                }
                MouseArea {
                    id: closeBtnMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.close()
                }
            }
        }
    }

    contentItem: Item {
        clip: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

        // Categories
        Rectangle {
            Layout.preferredWidth: 210
            Layout.fillHeight: true
            color: Theme.background
            border.color: Theme.panelBorder
            border.width: 1

            ColumnLayout {
                anchors.fill: parent
                anchors.topMargin: 8
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                spacing: 2

                Repeater {
                    model: [
                        { idx: 0, label: "General", icon: "music" },
                        { idx: 1, label: "Themes & Appearance", icon: "grid" },
                        { idx: 2, label: "Audio Output", icon: "volume" },
                        { idx: 3, label: "Playback & DSP", icon: "equalizer" },
                        { idx: 4, label: "Queue", icon: "queue" },
                        { idx: 5, label: "Library & Folders", icon: "folder" },
                        { idx: 6, label: "Metadata & Lyrics", icon: "settings" },
                        { idx: 7, label: "Keyboard Shortcuts", icon: "info" },
                        { idx: 8, label: "Diagnostics & Advanced", icon: "info" },
                        { idx: 9, label: "Plugins & Extensions", icon: "equalizer" }
                    ]

                    delegate: Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 32
                        radius: Theme.cornerRadiusSmall
                        color: activeCategory === modelData.idx ? Theme.selection : (catMouse.containsMouse ? Theme.surfaceElevated : "transparent")

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            spacing: 8

                            VectorIcon {
                                name: modelData.icon
                                width: 12
                                height: 12
                                color: activeCategory === modelData.idx ? Theme.accent : Theme.textMuted
                            }

                            Text {
                                text: modelData.label
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: activeCategory === modelData.idx
                                color: activeCategory === modelData.idx ? Theme.textPrimary : Theme.textSecondary
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }

                        MouseArea {
                            id: catMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: activeCategory = modelData.idx
                        }
                    }
                }

                Item { Layout.fillHeight: true }
            }
        }

        // Settings content
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Theme.surface

            // General Settings
            ScrollView {
                id: generalScrollView
                anchors.fill: parent
                anchors.margins: 24
                visible: activeCategory === 0
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentWidth: availableWidth

                ColumnLayout {
                    width: generalScrollView.availableWidth
                    spacing: 16

                    Text {
                        text: "General Settings"
                        font.pixelSize: Theme.fontSizeLarge
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    Text {
                        text: "Configure interface localization, application startup behavior, window closing actions, and desktop alerts."
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.textMuted
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Language
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Interface Language"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Select application display language for menus, tooltips, and dialogs."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: languageCombo
                            model: ["System Default", "English", "Deutsch", "Français", "Español", "日本語"]
                            currentIndex: Math.max(0, model.indexOf(bridge.language))
                            onActivated: function(index) {
                                bridge.setLanguage(model[index])
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Startup Action
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Startup Action"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Behavior when launching PicAudio."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: startupCombo
                            model: ["Restore Session", "Open Empty", "Play Immediately"]
                            currentIndex: Math.max(0, model.indexOf(bridge.startupAction))
                            onActivated: function(index) {
                                bridge.setStartupAction(model[index])
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Window Lifecycle: Close Action & Minimize Action
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Window Close Action"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Choose what happens when the main window close button is pressed."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: closeActionCombo
                            model: ["Exit Application", "Minimize to System Tray"]
                            currentIndex: Math.max(0, model.indexOf(bridge.closeAction))
                            onActivated: function(index) {
                                bridge.setCloseAction(model[index])
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Window Minimize Action"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Choose where the application goes when minimized."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: minimizeActionCombo
                            model: ["Minimize to Taskbar", "Minimize to System Tray"]
                            currentIndex: Math.max(0, model.indexOf(bridge.minimizeAction))
                            onActivated: function(index) {
                                bridge.setMinimizeAction(model[index])
                            }
                        }
                    }

                    // Single-Instance
                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Allow only a single instance of PicAudio (forward tracks to running instance)"
                        checked: bridge.singleInstance
                        onToggled: bridge.setSingleInstance(checked)
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Software Updates
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Software Updates"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Check for new releases and security patches."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 8
                            StyledComboBox {
                                id: updateIntervalCombo
                                Layout.preferredWidth: 140
                                model: ["Never", "On Startup", "Daily", "Weekly", "Monthly"]
                                currentIndex: Math.max(0, model.indexOf(bridge.updateCheckInterval))
                                onActivated: function(index) {
                                    bridge.setUpdateCheckInterval(model[index])
                                }
                            }
                            StyledButton {
                                text: "Check Now"
                                onClicked: bridge.checkForUpdates()
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Notifications Section
                    Text {
                        text: "Desktop Notifications"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Show native desktop notifications on track changes"
                        checked: bridge.showNotifications
                        onToggled: bridge.setShowNotifications(checked)
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16
                        opacity: bridge.showNotifications ? 1.0 : 0.4
                        enabled: bridge.showNotifications

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Notification Duration"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "How long toast alerts remain visible before fading out."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 10
                            StyledSlider {
                                id: notifDurationSlider
                                Layout.preferredWidth: 140
                                from: 1
                                to: 10
                                stepSize: 1
                                value: bridge.notificationDurationSec
                                onMoved: bridge.setNotificationDurationSec(Math.round(value))
                            }
                            Text {
                                text: Math.round(notifDurationSlider.value) + "s"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.accentHover
                                Layout.preferredWidth: 30
                            }
                        }
                    }

                    StyledCheckBox {
                        Layout.fillWidth: true
                        opacity: bridge.showNotifications ? 1.0 : 0.4
                        enabled: bridge.showNotifications
                        text: "Suppress notifications when PicAudio is the focused foreground window"
                        checked: bridge.suppressNotificationsWhenFocused
                        onToggled: bridge.setSuppressNotificationsWhenFocused(checked)
                    }
                }
            }

            // Themes & Appearance
            ScrollView {
                id: themesScrollView
                anchors.fill: parent
                anchors.margins: 24
                visible: activeCategory === 1
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentWidth: availableWidth

                ColumnLayout {
                    width: themesScrollView.availableWidth
                    spacing: 16

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: "Installed Themes"
                            font.pixelSize: Theme.fontSizeLarge
                            font.bold: true
                            color: Theme.textPrimary
                        }
                        Item { Layout.fillWidth: true }

                        StyledButton {
                            text: "Install Theme from File..."
                            onClicked: themeFileDialog.open()
                        }

                        StyledButton {
                            text: "Open Themes Folder"
                            onClicked: bridge.theme.openThemesFolder()
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Theme Cards Grid
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        rowSpacing: 12
                        columnSpacing: 12

                        Repeater {
                            model: bridge.theme.availableThemes

                                delegate: Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 110
                                radius: Theme.cornerRadiusSmall
                                color: bridge.theme.themeId === modelData.id ? Theme.selection : (themeCardMouse.containsMouse ? Theme.surfaceElevated : Theme.background)
                                border.color: bridge.theme.themeId === modelData.id ? Theme.accent : Theme.panelBorder
                                border.width: bridge.theme.themeId === modelData.id ? 2 : 1

                                MouseArea {
                                    id: themeCardMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        bridge.theme.themeId = modelData.id;
                                    }
                                }

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 12
                                    spacing: 4

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Text {
                                            text: modelData.name
                                            font.pixelSize: Theme.fontSizeBase
                                            font.bold: true
                                            color: Theme.textPrimary
                                        }
                                        Rectangle {
                                            visible: !modelData.isBuiltIn
                                            color: Theme.surfaceElevated
                                            border.color: Theme.accent
                                            border.width: 1
                                            radius: 2
                                            implicitWidth: communityLabel.implicitWidth + 8
                                            implicitHeight: communityLabel.implicitHeight + 4
                                            Text {
                                                id: communityLabel
                                                anchors.centerIn: parent
                                                text: "COMMUNITY"
                                                font.pixelSize: 8
                                                font.bold: true
                                                color: Theme.accent
                                            }
                                        }
                                        Item { Layout.fillWidth: true }
                                        Text {
                                            text: "v" + modelData.version
                                            font.pixelSize: Theme.fontSizeSmall - 1
                                            color: Theme.textMuted
                                        }
                                        Rectangle {
                                            visible: !modelData.isBuiltIn && bridge.theme.themeId !== modelData.id
                                            width: 18
                                            height: 18
                                            radius: 2
                                            color: deleteMouse.containsMouse ? Theme.error : "transparent"
                                            Text {
                                                anchors.centerIn: parent
                                                text: "×"
                                                font.pixelSize: 14
                                                font.bold: true
                                                color: deleteMouse.containsMouse ? "#ffffff" : Theme.textMuted
                                            }
                                            MouseArea {
                                                id: deleteMouse
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: {
                                                    bridge.theme.deleteTheme(modelData.id);
                                                }
                                            }
                                        }
                                    }

                                    Text {
                                        text: "By " + modelData.author
                                        font.pixelSize: Theme.fontSizeSmall
                                        color: Theme.textSecondary
                                    }

                                    Text {
                                        text: modelData.description
                                        font.pixelSize: Theme.fontSizeSmall - 1
                                        color: Theme.textMuted
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }

                                    Item { Layout.fillHeight: true }

                                    // Palette Swatches
                                    RowLayout {
                                        spacing: 6
                                        Repeater {
                                            model: modelData.colors ? [
                                                modelData.colors.background,
                                                modelData.colors.surface,
                                                modelData.colors.surfaceElevated,
                                                modelData.colors.accent,
                                                modelData.colors.textPrimary
                                            ] : []

                                            delegate: Rectangle {
                                                width: 18
                                                height: 14
                                                radius: 2
                                                color: modelData || Theme.surfaceElevated
                                                border.color: Theme.panelBorder
                                                border.width: 1
                                            }
                                        }
                                        Item { Layout.fillWidth: true }
                                        Text {
                                            text: bridge.theme.themeId === modelData.id ? "ACTIVE" : "CLICK TO ACTIVATE"
                                            font.pixelSize: 8
                                            font.bold: true
                                            color: bridge.theme.themeId === modelData.id ? Theme.accent : Theme.textMuted
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Display Density
                    Text {
                        text: "Display Density & Metrics Scale"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    RowLayout {
                        spacing: 12
                        Repeater {
                            model: ["Compact", "Standard", "Comfortable"]
                            delegate: StyledButton {
                                text: modelData
                                highlighted: bridge.theme.densityPreset === modelData
                                onClicked: bridge.theme.densityPreset = modelData
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Typography & Font Settings
                    Text {
                        text: "Typography & Font Customization"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Font Family"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Global typeface family for the UI."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: fontCombo
                            model: ["Inter, sans-serif", "Segoe UI, sans-serif", "SF Pro, sans-serif", "Roboto, sans-serif", "System Monospace"]
                            currentIndex: Math.max(0, model.indexOf(bridge.fontFamily))
                            onActivated: function(index) {
                                bridge.setFontFamily(model[index])
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Base Font Size"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Controls baseline font scaling throughout the interface."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 10
                            StyledSlider {
                                id: baseFontSizeSlider
                                Layout.preferredWidth: 140
                                from: 9
                                to: 16
                                stepSize: 1
                                value: bridge.baseFontSize
                                onMoved: bridge.setBaseFontSize(Math.round(value))
                            }
                            Text {
                                text: Math.round(baseFontSizeSlider.value) + " pt"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.accentHover
                                Layout.preferredWidth: 40
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Track Table & UI Layout
                    Text {
                        text: "Table & Interface Layout"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Track Table Row Height"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Compact spacing for large libraries or taller rows for touch input."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 10
                            StyledSlider {
                                id: rowHeightSlider
                                Layout.preferredWidth: 140
                                from: 24
                                to: 48
                                stepSize: 2
                                value: bridge.tableRowHeight
                                onMoved: bridge.setTableRowHeight(Math.round(value))
                            }
                            Text {
                                text: Math.round(rowHeightSlider.value) + " px"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.accentHover
                                Layout.preferredWidth: 40
                            }
                        }
                    }

                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Enable alternating row background zebra striping in track tables"
                        checked: bridge.tableAlternatingRows
                        onToggled: bridge.setTableAlternatingRows(checked)
                    }

                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Display high-density audio waveform seekbar in player deck"
                        checked: bridge.waveformSeekbar
                        onToggled: bridge.setWaveformSeekbar(checked)
                    }

                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Display bottom status bar (track count, audio specs, scanning state)"
                        checked: bridge.showStatusBar
                        onToggled: bridge.setShowStatusBar(checked)
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Cover Art & Cache
                    Text {
                        text: "Artwork & Thumbnail Cache"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Thumbnail Scaling Quality"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Trade off image rendering speed against sharpness."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: artQualityCombo
                            model: ["Fast (Nearest)", "Balanced (Bilinear)", "Smooth (High Quality)"]
                            currentIndex: Math.max(0, model.indexOf(bridge.artThumbnailQuality))
                            onActivated: function(index) {
                                bridge.setArtThumbnailQuality(model[index])
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Disk Cache Size Limit"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Maximum local storage dedicated to cached album covers."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 10
                            StyledSlider {
                                id: artCacheSlider
                                Layout.preferredWidth: 140
                                from: 128
                                to: 4096
                                stepSize: 128
                                value: bridge.artCacheLimitMb
                                onMoved: bridge.setArtCacheLimitMb(Math.round(value))
                            }
                            Text {
                                text: Math.round(artCacheSlider.value) + " MB"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.accentHover
                                Layout.preferredWidth: 50
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Item { Layout.fillWidth: true }
                        StyledButton {
                            text: "Clear Artwork Disk Cache"
                            onClicked: bridge.clearArtCache()
                        }
                    }
                }
            }

            // Audio Output & Hardware Pipeline
            ScrollView {
                id: audioScrollView
                anchors.fill: parent
                anchors.margins: 24
                visible: activeCategory === 2
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentWidth: availableWidth

                ColumnLayout {
                    width: audioScrollView.availableWidth
                    spacing: 16

                    Text {
                        text: "Audio Hardware & Output Pipeline"
                        font.pixelSize: Theme.fontSizeLarge
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    Text {
                        text: "Configure audio output drivers, hardware exclusivity, buffers, and bit-perfect playback pipeline."
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.textMuted
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Hardware Status Card
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 74
                        radius: Theme.cornerRadiusSmall
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1

                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 14

                            Rectangle {
                                width: 36
                                height: 36
                                radius: Theme.cornerRadiusSmall
                                color: Theme.selection
                                border.color: Theme.accent
                                border.width: 1

                                VectorIcon {
                                    anchors.centerIn: parent
                                    name: "volume"
                                    width: 18
                                    height: 18
                                    color: Theme.accentHover
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                RowLayout {
                                    spacing: 8
                                    Text {
                                        text: "Audio Backend:"
                                        font.pixelSize: Theme.fontSizeSmall
                                        font.bold: true
                                        color: Theme.textPrimary
                                    }
                                    Text {
                                        text: bridge.audioBackend
                                        font.pixelSize: Theme.fontSizeSmall
                                        font.bold: true
                                        color: Theme.accentHover
                                    }
                                    Text {
                                        text: "(" + (bridge.bitPerfectExclusive ? "Exclusive" : "Shared") + ")"
                                        font.pixelSize: Theme.fontSizeSmall - 1
                                        color: bridge.bitPerfectExclusive ? Theme.accentHover : Theme.textMuted
                                    }
                                }

                                Text {
                                    text: (bridge.currentAudioSpecs.length > 0 ? bridge.currentAudioSpecs + " • " : "") + "Device: " + bridge.currentAudioDevice
                                    font.pixelSize: Theme.fontSizeSmall - 1
                                    color: Theme.textMuted
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                            }
                        }
                    }

                    // Audio Backend
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Audio Output Backend"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Select low-level audio driver interface."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: backendCombo
                            Layout.preferredWidth: 260
                            model: ["Linux PipeWire Lock-Free Client", "ALSA Direct Hardware (hw:)", "PulseAudio Legacy Client"]
                            currentIndex: Math.max(0, model.indexOf(bridge.audioBackend))
                            onActivated: function(index) {
                                bridge.setAudioBackend(model[index])
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Output Device
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Output Device"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Select physical sound card, DAC, or virtual output sink."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 8
                            StyledComboBox {
                                id: audioDeviceCombo
                                Layout.preferredWidth: 220
                                model: bridge.availableAudioDevices
                                currentIndex: Math.max(0, model.indexOf(bridge.currentAudioDevice))
                                onActivated: function(index) {
                                    bridge.setCurrentAudioDevice(model[index])
                                }
                            }
                            StyledButton {
                                text: "Refresh"
                                onClicked: bridge.refreshAudioDevices()
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Bit-Perfect Mode
                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Bit-perfect integer routing (exclusive mode, bypass OS mixer & resampling)"
                        checked: bridge.bitPerfectExclusive
                        onToggled: bridge.setBitPerfectExclusive(checked)
                    }

                    // Buffer Latency
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Hardware Buffer Latency"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Buffer duration in milliseconds. Lower values decrease seek delay; higher values prevent underruns."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 10
                            StyledSlider {
                                id: latencySlider
                                Layout.preferredWidth: 140
                                from: 10
                                to: 500
                                stepSize: 5
                                value: bridge.bufferLatencyMs
                                onMoved: bridge.setBufferLatencyMs(Math.round(value))
                            }
                            Text {
                                text: Math.round(latencySlider.value) + " ms"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.accentHover
                                Layout.preferredWidth: 45
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // DSP & Pipeline Preferences
                    Text {
                        text: "DSP & Resampling Pipeline"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Resampling Quality"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Algorithm used when source sample rate does not match DAC native rate."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: resamplerCombo
                            Layout.preferredWidth: 260
                            model: ["SoX Resampler Very High Quality (VHQ)", "SoX Resampler High Quality", "Speex Resampler", "Linear Resampler (Low Latency)"]
                            currentIndex: Math.max(0, model.indexOf(bridge.resamplerQuality))
                            onActivated: function(index) {
                                bridge.setResamplerQuality(model[index])
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Dithering Algorithm"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Applied during bit-depth truncation (e.g. 24-bit to 16-bit output)."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: ditherCombo
                            Layout.preferredWidth: 260
                            model: ["None (Direct Truncation)", "Flat TPDF (Triangular)", "High-Pass TPDF", "Shibata Noise Shaping"]
                            currentIndex: Math.max(0, model.indexOf(bridge.ditherMode))
                            onActivated: function(index) {
                                bridge.setDitherMode(model[index])
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Channel Processing & Downmix"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Multi-channel conversion strategy for stereo outputs."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 8

                            StyledComboBox {
                                id: channelCombo
                                Layout.preferredWidth: 220
                                model: ["Stereo Passthrough", "Downmix Surround to Stereo", "Mono Downmix", "Upmix Stereo to 5.1", "Cinema Surround Upmix (7.1)", "Custom Channel Matrix"]
                                currentIndex: Math.max(0, model.indexOf(bridge.channelProcessing))
                                onActivated: function(index) {
                                    bridge.setChannelProcessing(model[index])
                                }
                            }

                            StyledButton {
                                text: "Matrix..."
                                onClicked: bridge.openChannelMatrix()
                            }
                        }
                    }
                }
            }

            // Playback & DSP
            ScrollView {
                id: playbackScrollView
                anchors.fill: parent
                anchors.margins: 24
                visible: activeCategory === 3
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentWidth: availableWidth

                ColumnLayout {
                    width: playbackScrollView.availableWidth
                    spacing: 16

                    Text {
                        text: "Playback Transitions & DSP"
                        font.pixelSize: Theme.fontSizeLarge
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    Text {
                        text: "Configure gapless playback, crossfading, ReplayGain loudness normalization, and seeking."
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.textMuted
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Gapless Playback & Crossfade
                    Text {
                        text: "Transitions & Fading"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Enable gapless playback (pre-buffer next track)"
                        checked: bridge.gaplessPlayback
                        onToggled: bridge.setGaplessPlayback(checked)
                    }

                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Enable smooth crossfading between consecutive tracks"
                        checked: bridge.crossfadeEnabled
                        onToggled: bridge.setCrossfadeEnabled(checked)
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16
                        opacity: bridge.crossfadeEnabled ? 1.0 : 0.4
                        enabled: bridge.crossfadeEnabled

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Crossfade Duration"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Duration of overlapping transition between consecutive tracks."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 10
                            StyledSlider {
                                id: crossfadeSlider
                                Layout.preferredWidth: 140
                                from: 0.5
                                to: 10.0
                                stepSize: 0.5
                                value: bridge.crossfadeDurationSec
                                onMoved: bridge.setCrossfadeDurationSec(value)
                            }
                            Text {
                                text: crossfadeSlider.value.toFixed(1) + " s"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.accentHover
                                Layout.preferredWidth: 45
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16
                        opacity: bridge.crossfadeEnabled ? 1.0 : 0.4
                        enabled: bridge.crossfadeEnabled

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Crossfade Curve Profile"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Select attenuation curve profile during volume transitions."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: crossfadeCurveCombo
                            Layout.preferredWidth: 260
                            model: ["Equal Power (Constant Volume)", "Linear Transition", "Logarithmic Fade"]
                            currentIndex: Math.max(0, model.indexOf(bridge.crossfadeCurve))
                            onActivated: function(index) {
                                bridge.setCrossfadeCurve(model[index])
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // ReplayGain & Loudness Normalization
                    Text {
                        text: "ReplayGain Loudness Normalization"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "ReplayGain Mode"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Target loudness standard (EBU R128 / ReplayGain 2.0)."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: replayGainCombo
                            Layout.preferredWidth: 260
                            model: ["Disabled", "Track Gain (Uniform Loudness)", "Album Gain (Preserves Album Dynamics)", "Smart Gain (Auto Track/Album)"]
                            currentIndex: Math.max(0, model.indexOf(bridge.replayGainMode))
                            onActivated: function(index) {
                                bridge.setReplayGainMode(model[index])
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16
                        opacity: bridge.replayGainMode !== "Disabled" ? 1.0 : 0.4
                        enabled: bridge.replayGainMode !== "Disabled"

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Tagged Track Preamp"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Volume offset applied to tracks with ReplayGain tags."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 10
                            StyledSlider {
                                id: taggedPreampSlider
                                Layout.preferredWidth: 140
                                from: -12
                                to: 12
                                stepSize: 1
                                value: bridge.replayGainPreampDb
                                onMoved: bridge.setReplayGainPreampDb(Math.round(value))
                            }
                            Text {
                                text: (taggedPreampSlider.value > 0 ? "+" : "") + Math.round(taggedPreampSlider.value) + " dB"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.accentHover
                                Layout.preferredWidth: 55
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16
                        opacity: bridge.replayGainMode !== "Disabled" ? 1.0 : 0.4
                        enabled: bridge.replayGainMode !== "Disabled"

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Untagged Fallback Preamp"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Volume attenuation applied to tracks missing ReplayGain tags."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 10
                            StyledSlider {
                                id: untaggedPreampSlider
                                Layout.preferredWidth: 140
                                from: -12
                                to: 12
                                stepSize: 1
                                value: bridge.replayGainPreampWithoutGainDb
                                onMoved: bridge.setReplayGainPreampWithoutGainDb(Math.round(value))
                            }
                            Text {
                                text: (untaggedPreampSlider.value > 0 ? "+" : "") + Math.round(untaggedPreampSlider.value) + " dB"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.accentHover
                                Layout.preferredWidth: 55
                            }
                        }
                    }

                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Enable true-peak anti-clipping limiter (prevents inter-sample DAC clipping)"
                        checked: bridge.truePeakLimiter
                        onToggled: bridge.setTruePeakLimiter(checked)
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Seeking & Transport
                    Text {
                        text: "Transport & Seek Steps"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Short Seek Step (Arrow Keys)"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Time skipped with Left / Right arrow keys."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 10
                            StyledSlider {
                                id: shortSeekSlider
                                Layout.preferredWidth: 140
                                from: 1
                                to: 10
                                stepSize: 1
                                value: bridge.shortSeekStepSec
                                onMoved: bridge.setShortSeekStepSec(Math.round(value))
                            }
                            Text {
                                text: Math.round(shortSeekSlider.value) + " s"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.accentHover
                                Layout.preferredWidth: 40
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Long Seek Step (Shift + Arrow Keys)"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Time skipped with Shift + Left / Right keys."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 10
                            StyledSlider {
                                id: longSeekSlider
                                Layout.preferredWidth: 140
                                from: 15
                                to: 60
                                stepSize: 5
                                value: bridge.longSeekStepSec
                                onMoved: bridge.setLongSeekStepSec(Math.round(value))
                            }
                            Text {
                                text: Math.round(longSeekSlider.value) + " s"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.accentHover
                                Layout.preferredWidth: 40
                            }
                        }
                    }

                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Stop playback after current track finishes (Single-track playback mode)"
                        checked: bridge.stopAfterCurrentTrack
                        onToggled: bridge.setStopAfterCurrentTrack(checked)
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Equalizer & External DSP Processing Chain
                    Text {
                        text: "Parametric Equalizer & DSP Pipeline"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    Text {
                        text: "Configure the parametric equalizer and channel matrix (Mono to 7.1)."
                        font.pixelSize: Theme.fontSizeSmall - 1
                        color: Theme.textMuted
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    // Card 1: Parametric Equalizer
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: eqPrefCol.implicitHeight + 24
                        radius: Theme.cornerRadiusSmall
                        color: Theme.surfaceElevated
                        border.color: Theme.panelBorder
                        border.width: 1

                        ColumnLayout {
                            id: eqPrefCol
                            anchors.fill: parent
                            anchors.margins: 16
                            spacing: 12

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12

                                VectorIcon {
                                    name: "equalizer"
                                    width: 20
                                    height: 20
                                    color: Theme.accent
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        text: "Parametric Biquad Equalizer"
                                        font.pixelSize: Theme.fontSizeBase
                                        font.bold: true
                                        color: Theme.textPrimary
                                    }
                                    Text {
                                        text: "Cascaded biquad filters with soft-knee limiting."
                                        font.pixelSize: Theme.fontSizeSmall - 1
                                        color: Theme.textMuted
                                    }
                                }

                                StyledButton {
                                    text: "Open EQ Overlay..."
                                    implicitHeight: 30
                                    hoverEnabled: true
                                    onClicked: {
                                        if (equalizerOverlay) {
                                            equalizerOverlay.open();
                                        }
                                    }
                                }
                            }

                            StyledCheckBox {
                                Layout.fillWidth: true
                                text: "Enable Parametric Equalizer (" + (bridge ? bridge.eqBandCount : 10) + " Bands)"
                                checked: bridge.eqEnabled
                                onToggled: bridge.setEqEnabled(checked)
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        text: "Frequency Band Resolution"
                                        font.pixelSize: Theme.fontSizeSmall
                                        font.bold: true
                                        color: Theme.textPrimary
                                    }
                                    Text {
                                        text: "Select ISO standard frequency octave resolution: 10 bands (1 oct), 15 bands (2/3 oct), or 31 bands (1/3 oct)."
                                        font.pixelSize: Theme.fontSizeSmall - 1
                                        color: Theme.textMuted
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                }

                                StyledComboBox {
                                    Layout.preferredWidth: 280
                                    model: ["10 Bands (ISO 1 Octave)", "15 Bands (ISO 2/3 Octave)", "31 Bands (ISO 1/3 Octave)"]
                                    currentIndex: {
                                        var bc = bridge ? bridge.eqBandCount : 10;
                                        if (bc === 31) return 2;
                                        if (bc === 15) return 1;
                                        return 0;
                                    }
                                    onActivated: function(index) {
                                        if (!bridge) return;
                                        if (index === 2) bridge.setEqBandCount(31);
                                        else if (index === 1) bridge.setEqBandCount(15);
                                        else bridge.setEqBandCount(10);
                                    }
                                }
                            }
                        }
                    }

                    // Card 2: Channel Matrix & Surround Processor
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: matrixPrefCol.implicitHeight + 24
                        radius: Theme.cornerRadiusSmall
                        color: Theme.surfaceElevated
                        border.color: Theme.panelBorder
                        border.width: 1

                        ColumnLayout {
                            id: matrixPrefCol
                            anchors.fill: parent
                            anchors.margins: 16
                            spacing: 12

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12

                                VectorIcon {
                                    name: "equalizer"
                                    width: 20
                                    height: 20
                                    color: Theme.accentHover
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        text: "Multi-Channel Surround Matrix Processor"
                                        font.pixelSize: Theme.fontSizeBase
                                        font.bold: true
                                        color: Theme.textPrimary
                                    }
                                    Text {
                                        text: "Stereo downmix (ITU-R BS.775), mono sum, 5.1/7.1 upmix, and custom channel routing."
                                        font.pixelSize: Theme.fontSizeSmall - 1
                                        color: Theme.textMuted
                                    }
                                }

                                StyledButton {
                                    text: "Open Channel Matrix..."
                                    implicitHeight: 30
                                    highlighted: true
                                    hoverEnabled: true
                                    onClicked: {
                                        if (bridge) bridge.openChannelMatrix();
                                    }
                                }
                            }

                            StyledCheckBox {
                                Layout.fillWidth: true
                                text: "Enable Multi-Channel Surround Matrix Processor"
                                checked: bridge.dspMasterEnabled
                                onToggled: bridge.setDspMasterEnabled(checked)
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        text: "Channel Processing Preset"
                                        font.pixelSize: Theme.fontSizeSmall
                                        font.bold: true
                                        color: Theme.textPrimary
                                    }
                                    Text {
                                        text: "Active layout: " + (bridge ? bridge.channelProcessing : "Passthrough") + " (" + (bridge ? bridge.outputChannels : 2) + " Channels)"
                                        font.pixelSize: Theme.fontSizeSmall - 1
                                        color: Theme.textMuted
                                    }
                                }

                                StyledComboBox {
                                    Layout.preferredWidth: 280
                                    model: [
                                        "Stereo Passthrough",
                                        "Downmix to Stereo (ITU-R BS.775)",
                                        "Downmix to Mono",
                                        "Upmix to 5.1 Surround",
                                        "Upmix to 7.1 Surround",
                                        "Custom 8×8 Matrix"
                                    ]
                                    currentIndex: {
                                        if (!bridge) return 0;
                                        var p = bridge.channelProcessing;
                                        if (p === "Downmix to Stereo (ITU-R BS.775)") return 1;
                                        if (p === "Downmix to Mono") return 2;
                                        if (p === "Upmix to 5.1 Surround") return 3;
                                        if (p === "Upmix to 7.1 Surround") return 4;
                                        if (p === "Custom 8×8 Matrix" || p === "Custom Matrix") return 5;
                                        return 0;
                                    }
                                    onActivated: function(index) {
                                        if (!bridge) return;
                                        bridge.setChannelMatrixPreset(index);
                                    }
                                }
                            }
                        }
                    }

                    // Card 3: Execution Routing Order
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: routingPrefCol.implicitHeight + 24
                        radius: Theme.cornerRadiusSmall
                        color: Theme.surfaceElevated
                        border.color: Theme.panelBorder
                        border.width: 1

                        ColumnLayout {
                            id: routingPrefCol
                            anchors.fill: parent
                            anchors.margins: 16
                            spacing: 12

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        text: "DSP Pipeline Execution Sequence"
                                        font.pixelSize: Theme.fontSizeSmall
                                        font.bold: true
                                        color: Theme.textPrimary
                                    }
                                    Text {
                                        text: "Determine whether the equalizer precedes or succeeds the multi-channel matrix processor."
                                        font.pixelSize: Theme.fontSizeSmall - 1
                                        color: Theme.textMuted
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                }

                                StyledComboBox {
                                    Layout.preferredWidth: 280
                                    model: [
                                        "Equalizer → Channel Matrix",
                                        "Channel Matrix → Equalizer"
                                    ]
                                    currentIndex: bridge.dspRoutingOrder
                                    onActivated: function(index) {
                                        bridge.setDspRoutingOrder(index)
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Queue
            ScrollView {
                id: queueScrollView
                anchors.fill: parent
                anchors.margins: 24
                visible: activeCategory === 4
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentWidth: availableWidth

                ColumnLayout {
                    width: queueScrollView.availableWidth
                    spacing: 16

                    Text {
                        text: "Queue & Playback Behavior"
                        font.pixelSize: Theme.fontSizeLarge
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    Text {
                        text: "Customize mouse double-click and middle-click gestures, queue exhaustion behavior, shuffle strategies, and history retention."
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.textMuted
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Mouse Click Actions
                    Text {
                        text: "Mouse Click Actions"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Track Double-Click Action"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Action executed when double-clicking a track in the library or album view."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 8
                            Repeater {
                                model: ["Play Now", "Play Next", "Queue Last"]
                                delegate: StyledButton {
                                    text: modelData
                                    highlighted: bridge.doubleClickAction === modelData
                                    onClicked: bridge.setDoubleClickAction(modelData)
                                }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Track Middle-Click Action"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Action executed when middle-clicking a track with mouse wheel."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 8
                            Repeater {
                                model: ["Queue Last", "Play Next", "Play Now"]
                                delegate: StyledButton {
                                    text: modelData
                                    highlighted: bridge.middleClickAction === modelData
                                    onClicked: bridge.setMiddleClickAction(modelData)
                                }
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Queue Exhaustion & Autoplay
                    Text {
                        text: "Queue Exhaustion & Autoplay"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "When Queue Ends"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Behavior when all upcoming queued tracks finish playing."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 8
                            Repeater {
                                model: ["Stop Playback", "Loop Context", "Smart Autoplay (Similar Tracks)"]
                                delegate: StyledButton {
                                    text: modelData
                                    highlighted: bridge.queueAutoFillMode === modelData
                                    onClicked: bridge.setQueueAutoFillMode(modelData)
                                }
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Shuffle Mode Preference
                    Text {
                        text: "Shuffle Strategy"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Default Shuffle Mode"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Fisher-Yates track shuffle or album-by-album grouped shuffle."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 8
                            StyledButton {
                                text: "Track Shuffle (Fisher-Yates)"
                                highlighted: bridge.shuffleMode === 1
                                onClicked: bridge.setShuffleMode(1)
                            }
                            StyledButton {
                                text: "Album Shuffle (Keep Album Tracks)"
                                highlighted: bridge.shuffleMode === 2
                                onClicked: bridge.setShuffleMode(2)
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Playback History
                    Text {
                        text: "Playback History"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "History Retention Size"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Maximum number of past tracks remembered in the reversible history stack."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        RowLayout {
                            spacing: 10
                            StyledSlider {
                                id: historySlider
                                Layout.preferredWidth: 140
                                from: 50
                                to: 1000
                                stepSize: 50
                                value: bridge.historyRetentionLimit
                                onMoved: bridge.setHistoryRetentionLimit(Math.round(value))
                            }
                            Text {
                                text: Math.round(historySlider.value) + " tracks"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.accentHover
                                Layout.preferredWidth: 70
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Item { Layout.fillWidth: true }
                        StyledButton {
                            text: "Clear Playback History Now"
                            onClicked: bridge.clearPlaybackHistory()
                        }
                    }
                }
            }

            // Library & Folders
            ScrollView {
                id: libraryScrollView
                anchors.fill: parent
                anchors.margins: 24
                visible: activeCategory === 5
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentWidth: availableWidth

                ColumnLayout {
                    width: libraryScrollView.availableWidth
                    spacing: 16

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: "Monitored Music Folders"
                            font.pixelSize: Theme.fontSizeLarge
                            font.bold: true
                            color: Theme.textPrimary
                        }
                        Item { Layout.fillWidth: true }
                        StyledButton {
                            text: "+ Add Folder..."
                            onClicked: addFolderDialog.open()
                        }
                    }

                    Text {
                        text: "Configure monitored folders, automatic file watching, format filters, and library maintenance."
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.textMuted
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Monitored Directories List
                    ListView {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(70, count * 38)
                        model: bridge.monitoredFolders
                        clip: true
                        interactive: false

                        delegate: Rectangle {
                            width: parent.width
                            height: 34
                            color: Theme.background
                            border.color: Theme.panelBorder
                            border.width: 1
                            radius: Theme.cornerRadiusSmall

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                spacing: 8

                                VectorIcon {
                                    name: "folder"
                                    width: 14
                                    height: 14
                                    color: Theme.accent
                                }
                                Text {
                                    text: modelData
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textPrimary
                                    elide: Text.ElideMiddle
                                    Layout.fillWidth: true
                                }
                                StyledButton {
                                    text: "Reveal"
                                    onClicked: bridge.showInFileManager(modelData)
                                }
                                StyledButton {
                                    text: "Remove"
                                    onClicked: bridge.removeMonitoredFolder(index)
                                }
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 50
                        visible: bridge.monitoredFolders.length === 0
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall

                        RowLayout {
                            anchors.centerIn: parent
                            spacing: 8
                            VectorIcon { name: "folder"; width: 16; height: 16; color: Theme.textMuted }
                            Text {
                                text: "No monitored folders configured. Click '+ Add Folder...' to add music."
                                font.pixelSize: Theme.fontSizeSmall
                                color: Theme.textMuted
                            }
                        }
                    }

                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Watch folders for added, modified, or deleted files"
                        checked: bridge.filesystemWatcher
                        onToggled: bridge.setFilesystemWatcher(checked)
                    }

                    StyledCheckBox {
                        Layout.fillWidth: true
                        text: "Automatically rescan all monitored folders on application startup"
                        checked: bridge.autoScanOnStartup
                        onToggled: bridge.setAutoScanOnStartup(checked)
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Whitelisted File Formats
                    Text {
                        text: "Whitelisted Audio Formats"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    Text {
                        text: "Select audio file extensions that will be scanned and indexed into the database."
                        font.pixelSize: Theme.fontSizeSmall - 1
                        color: Theme.textMuted
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 4
                        rowSpacing: Theme.spacingSmall
                        columnSpacing: Theme.spacingMedium

                        Repeater {
                            model: bridge.availableFormatFilterGroups
                            delegate: StyledCheckBox {
                                Layout.fillWidth: true
                                text: modelData
                                checked: bridge.isFormatFilterEnabled(modelData)
                                onToggled: bridge.setFormatFilterEnabled(modelData, checked)
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Folder Exclusion Patterns
                    Text {
                        text: "Folder Exclusion Patterns"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    Text {
                        text: "Comma-separated subfolder names and glob patterns to ignore during scanning."
                        font.pixelSize: Theme.fontSizeSmall - 1
                        color: Theme.textMuted
                    }

                    StyledTextField {
                        Layout.fillWidth: true
                        text: bridge.excludeFolders
                        onEditingFinished: bridge.setExcludeFolders(text)
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Artwork Search Priority
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Cover Artwork Search Priority"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Priority order between embedded audio file tags and external folder images (cover.jpg, folder.jpg)."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledComboBox {
                            id: artworkPriorityCombo
                            Layout.preferredWidth: 260
                            model: ["Embedded Tags First", "External Folder Art First"]
                            currentIndex: Math.max(0, model.indexOf(bridge.artworkPriority))
                            onActivated: function(index) {
                                bridge.setArtworkPriority(model[index])
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Cover Art Archive Lookup (MusicBrainz)"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Allow searching Cover Art Archive and MusicBrainz on demand from the Tag Editor dialog."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledCheckBox {
                            text: "Enabled"
                            checked: bridge.coverArtArchiveEnabled
                            onToggled: bridge.setCoverArtArchiveEnabled(checked)
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Album Grouping & Featuring Artists
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Group Albums with Guest/Featuring Artists"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Keep albums with guest or featuring artists unified into a single album card instead of splitting them by artist combinations."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledCheckBox {
                            text: "Unified"
                            checked: bridge.groupAlbumsByTitle
                            onToggled: bridge.setGroupAlbumsByTitle(checked)
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Sync Ratings to Audio File Tags (Issue #48)
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: "Sync Ratings to Audio File Tags"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }
                            Text {
                                text: "Write 5-star ratings directly into audio file tags (ID3v2 POPM popularimeter and Vorbis RATING comment)."
                                font.pixelSize: Theme.fontSizeSmall - 1
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        StyledCheckBox {
                            text: "Sync to Tags"
                            checked: bridge.syncRatingsToTags
                            onToggled: bridge.setSyncRatingsToTags(checked)
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Maintenance Operations
                    Text {
                        text: "Library Maintenance & Database Utilities"
                        font.pixelSize: Theme.fontSizeBase
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 3
                        rowSpacing: 10
                        columnSpacing: 10

                        StyledButton {
                            Layout.fillWidth: true
                            text: "Library Health & Missing Files..."
                            onClicked: {
                                root.requestLibraryHealth();
                            }
                        }

                        StyledButton {
                            Layout.fillWidth: true
                            text: "Rescan All Folders Now"
                            onClicked: bridge.rescanAllMonitoredFolders()
                        }

                        StyledButton {
                            Layout.fillWidth: true
                            text: "Incremental Quick Scan"
                            onClicked: bridge.incrementalQuickScan()
                        }

                        StyledButton {
                            Layout.fillWidth: true
                            text: "Purge Missing / Dead Files"
                            onClicked: bridge.purgeMissingTracks()
                        }

                        StyledButton {
                            Layout.fillWidth: true
                            text: "Export Database Backup..."
                            onClicked: exportBackupDialog.open()
                        }

                        StyledButton {
                            Layout.fillWidth: true
                            text: "Optimize SQLite Database"
                            onClicked: bridge.optimizeDatabase()
                        }

                        StyledButton {
                            Layout.fillWidth: true
                            text: "Clear Entire Database"
                            onClicked: confirmClearDbDialog.open()
                        }
                    }
                }
            }

            // Metadata & Scrobbling
            ScrollView {
                id: metadataScrollView
                anchors.fill: parent
                anchors.margins: 24
                visible: activeCategory === 6
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentWidth: availableWidth

                ColumnLayout {
                    width: metadataScrollView.availableWidth
                    spacing: 16

                    Text {
                        text: "Metadata & Lyrics"
                        font.pixelSize: Theme.fontSizeLarge
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Play / Scrobble Threshold Rules (used for library play counts & scrobbler plugins)
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: rulesCol.implicitHeight + 28
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall

                        ColumnLayout {
                            id: rulesCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 12

                            Text {
                                text: "Play Count & Scrobble Thresholds"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }

                            Text {
                                text: "External scrobbling services (Last.fm, ListenBrainz, etc.) are configured in the Plugins tab."
                                font.pixelSize: Theme.fontSizeSmall
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                Text {
                                    text: "Playback percentage trigger: " + bridge.scrobbleThresholdPercent + "%"
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textSecondary
                                    Layout.preferredWidth: 200
                                }

                                StyledSlider {
                                    Layout.fillWidth: true
                                    from: 50
                                    to: 100
                                    stepSize: 5
                                    value: bridge.scrobbleThresholdPercent
                                    onMoved: bridge.setScrobbleThresholdPercent(Math.round(value))
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16

                                Text {
                                    text: "Maximum elapsed time: " + bridge.scrobbleThresholdTimeSec + "s"
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textSecondary
                                    Layout.preferredWidth: 200
                                }

                                StyledSlider {
                                    Layout.fillWidth: true
                                    from: 30
                                    to: 300
                                    stepSize: 10
                                    value: bridge.scrobbleThresholdTimeSec
                                    onMoved: bridge.setScrobbleThresholdTimeSec(Math.round(value))
                                }
                            }
                        }
                    }

                    // Lyrics & Extraction
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: lyricsCol.implicitHeight + 28
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall

                        ColumnLayout {
                            id: lyricsCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 10

                            Text {
                                text: "Lyrics & Tag Extraction"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12
                                Text {
                                    text: "Lyrics Provider Priority"
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textSecondary
                                    Layout.fillWidth: true
                                }
                                StyledComboBox {
                                    Layout.preferredWidth: 240
                                    model: [
                                        "Local .lrc sidecar first",
                                        "Embedded USLT/SYLT tags first",
                                        "Online lyrics services"
                                    ]
                                    currentIndex: Math.max(0, model.indexOf(bridge.lyricsProviderOrder))
                                    onActivated: bridge.setLyricsProviderOrder(currentText)
                                }
                            }

                            StyledCheckBox {
                                text: "Automatically fetch missing synchronized lyrics online"
                                checked: bridge.autoFetchLyrics
                                onToggled: bridge.setAutoFetchLyrics(checked)
                            }
                        }
                    }

                    // Online Artist Imagery
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: artistImgCol.implicitHeight + 28
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall

                        ColumnLayout {
                            id: artistImgCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 10

                            Text {
                                text: "Online Artist Imagery"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }

                            StyledCheckBox {
                                text: "Automatically download artist photography from online services"
                                checked: bridge.fetchArtistImagesOnline
                                onToggled: bridge.setFetchArtistImagesOnline(checked)
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12
                                Text {
                                    text: "Service Provider:"
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textSecondary
                                    Layout.preferredWidth: 140
                                }
                                Text {
                                    text: "Deezer API (deezer.com) — Free public artist discovery"
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textPrimary
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12

                                Text {
                                    text: "Cached artist portraits are saved locally in the application data directory."
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textMuted
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                }

                                Button {
                                    text: "Clear Artist Cache"
                                    implicitHeight: 30
                                    onClicked: bridge.clearArtistImageCache()
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        acceptedButtons: Qt.NoButton
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Keyboard Shortcuts
            ScrollView {
                id: shortcutsScrollView
                anchors.fill: parent
                anchors.margins: 24
                visible: activeCategory === 7
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentWidth: availableWidth

                ColumnLayout {
                    width: shortcutsScrollView.availableWidth
                    spacing: 14

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: "Keyboard Shortcuts & Hotkeys"
                            font.pixelSize: Theme.fontSizeLarge
                            font.bold: true
                            color: Theme.textPrimary
                        }
                        Item { Layout.fillWidth: true }
                        StyledButton {
                            text: "Import Keymap..."
                            onClicked: importKeymapDialog.open()
                        }
                        StyledButton {
                            text: "Export Keymap..."
                            onClicked: exportKeymapDialog.open()
                        }
                        StyledButton {
                            text: "Restore All Defaults"
                            onClicked: bridge.restoreDefaultHotkeys()
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    StyledCheckBox {
                        text: "Enable System-Wide Global Media Keys Hook (Play, Pause, Next, Prev)"
                        checked: bridge.globalMediaKeysEnabled
                        onToggled: bridge.setGlobalMediaKeysEnabled(checked)
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        StyledTextField {
                            id: shortcutFilterInput
                            Layout.fillWidth: true
                            placeholderText: "Search shortcuts by name or key sequence..."
                        }
                    }

                    // Hotkeys list table
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 340
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall
                        clip: true

                        ListView {
                            id: hotkeysListView
                            anchors.fill: parent
                            anchors.margins: 4
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            model: bridge.hotkeysModel
                            ScrollBar.vertical: ScrollBar { }

                            delegate: Rectangle {
                                width: hotkeysListView.width - 8
                                height: visible ? 36 : 0
                                radius: Theme.cornerRadiusSmall
                                color: index % 2 === 0 ? "transparent" : Theme.surfaceElevated
                                visible: {
                                    var q = shortcutFilterInput.text.trim().toLowerCase();
                                    if (!q) return true;
                                    return modelData.actionName.toLowerCase().indexOf(q) !== -1 ||
                                           modelData.category.toLowerCase().indexOf(q) !== -1 ||
                                           modelData.currentSequence.toLowerCase().indexOf(q) !== -1;
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    spacing: 8

                                    // Category badge
                                    Rectangle {
                                        Layout.preferredWidth: 105
                                        Layout.preferredHeight: 20
                                        radius: 3
                                        color: Theme.selection
                                        border.color: Theme.accent
                                        border.width: 1
                                        Text {
                                            anchors.centerIn: parent
                                            text: modelData.category
                                            font.pixelSize: 10
                                            font.bold: true
                                            color: Theme.accentHover
                                            elide: Text.ElideRight
                                        }
                                    }

                                    // Action name
                                    Text {
                                        text: modelData.actionName
                                        font.pixelSize: Theme.fontSizeSmall
                                        color: Theme.textPrimary
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                    }

                                    // Key sequence chip
                                    Rectangle {
                                        Layout.preferredWidth: 110
                                        Layout.preferredHeight: 22
                                        radius: 3
                                        color: Theme.surface
                                        border.color: Theme.panelBorder
                                        border.width: 1
                                        Text {
                                            anchors.centerIn: parent
                                            text: modelData.currentSequence !== "" ? modelData.currentSequence : "None"
                                            font.pixelSize: Theme.fontSizeSmall
                                            font.bold: true
                                            color: Theme.accent
                                            elide: Text.ElideRight
                                        }
                                    }

                                    // Edit button
                                    StyledButton {
                                        text: "Edit"
                                        implicitHeight: 24
                                        implicitWidth: 50
                                        onClicked: {
                                            root.editingActionId = modelData.id
                                            root.editingActionName = modelData.actionName
                                            root.editingKeySequence = modelData.currentSequence
                                            root.hotkeyConflictText = ""
                                            rebindHotkeyDialog.open()
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Diagnostics & Advanced
            ScrollView {
                id: diagnosticsScrollView
                anchors.fill: parent
                anchors.margins: 24
                visible: activeCategory === 8
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentWidth: availableWidth

                ColumnLayout {
                    width: diagnosticsScrollView.availableWidth
                    spacing: 16

                    Text {
                        text: "Diagnostics & Advanced Settings"
                        font.pixelSize: Theme.fontSizeLarge
                        font.bold: true
                        color: Theme.textPrimary
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                    // Logging Card
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: logCol.implicitHeight + 28
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall

                        ColumnLayout {
                            id: logCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 12

                            Text {
                                text: "Logging & System Diagnostics"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 16
                                Text {
                                    text: "Log Verbosity Level"
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textSecondary
                                    Layout.fillWidth: true
                                }
                                StyledComboBox {
                                    Layout.preferredWidth: 160
                                    model: ["Trace", "Debug", "Info", "Warning", "Error"]
                                    currentIndex: Math.max(0, model.indexOf(bridge.loggingVerbosity))
                                    onActivated: bridge.setLoggingVerbosity(currentText)
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12

                                StyledButton {
                                    Layout.fillWidth: true
                                    text: "Open Log Directory"
                                    onClicked: bridge.openLogDirectory()
                                }

                                StyledButton {
                                    Layout.fillWidth: true
                                    text: "Export Diagnostics Report..."
                                    onClicked: exportDiagnosticsDialog.open()
                                }
                            }
                        }
                    }

                    // Audio & Database Health Card
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: healthCol.implicitHeight + 28
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall

                        ColumnLayout {
                            id: healthCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 12

                            Text {
                                text: "Database & Pipeline Health"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12

                                StyledButton {
                                    Layout.fillWidth: true
                                    text: "Run SQLite Integrity Check"
                                    onClicked: {
                                        root.dbIntegrityStatus = bridge.checkDatabaseIntegrity()
                                    }
                                }

                                StyledButton {
                                    Layout.fillWidth: true
                                    text: "Audio Pipeline Diagnostics"
                                    ToolTip.visible: hovered
                                    ToolTip.text: "Open Audio Pipeline Diagnostics (Ctrl+J)"
                                    onClicked: bridge.openAudioDiagnostics()
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: integrityText.implicitHeight + 16
                                visible: root.dbIntegrityStatus !== ""
                                color: Theme.surfaceElevated
                                border.color: Theme.accent
                                border.width: 1
                                radius: Theme.cornerRadiusSmall

                                Text {
                                    id: integrityText
                                    anchors.fill: parent
                                    anchors.margins: 8
                                    text: root.dbIntegrityStatus
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.accentHover
                                    wrapMode: Text.WordWrap
                                }
                            }
                        }
                    }

                    // Reset Settings Card
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: resetCol.implicitHeight + 28
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall

                        ColumnLayout {
                            id: resetCol
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 12

                            Text {
                                text: "Factory Defaults"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textPrimary
                            }

                            Text {
                                text: "Reset all application preferences, hotkeys, themes, and audio configurations to initial values."
                                font.pixelSize: Theme.fontSizeSmall
                                color: Theme.textMuted
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }

                            StyledButton {
                                Layout.fillWidth: true
                                text: "Reset All Preferences to Factory Defaults..."
                                onClicked: resetFactoryDefaultsDialog.open()
                            }
                        }
                    }
                }
            }

            // Plugins & Extensions (Issue #33)
            Item {
                id: pluginsContainer
                anchors.fill: parent
                anchors.margins: 24
                visible: activeCategory === 9

                DropArea {
                    id: pluginDropArea
                    anchors.fill: parent
                    enabled: activeCategory === 9
                    onEntered: (drag) => {
                        if (drag.hasUrls) {
                            drag.acceptProposedAction();
                        }
                    }
                    onDropped: (drop) => {
                        if (drop.hasUrls && drop.urls.length > 0) {
                            for (var i = 0; i < drop.urls.length; ++i) {
                                var rawUrl = drop.urls[i].toString();
                                var lower = rawUrl.toLowerCase();
                                if (lower.endsWith(".paplugin") || lower.endsWith(".zip")) {
                                    bridge.installPlugin(rawUrl);
                                }
                            }
                            root.refreshPlugins();
                            drop.acceptProposedAction();
                        }
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    visible: pluginDropArea.containsDrag
                    color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.15)
                    border.color: Theme.accent
                    border.width: 2
                    radius: Theme.cornerRadiusMedium
                    z: 99

                    ColumnLayout {
                        anchors.centerIn: parent
                        spacing: 12
                        VectorIcon {
                            name: "folder"
                            width: 48
                            height: 48
                            color: Theme.accent
                            Layout.alignment: Qt.AlignHCenter
                        }
                        Text {
                            text: "Drop plugin bundle (.paplugin or .zip) to install"
                            font.bold: true
                            font.pixelSize: Theme.fontSizeLarge
                            color: Theme.textPrimary
                            Layout.alignment: Qt.AlignHCenter
                        }
                    }
                }

                ScrollView {
                    id: pluginsScrollView
                    anchors.fill: parent
                    clip: true
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    ScrollBar.vertical.policy: ScrollBar.AsNeeded
                    contentWidth: availableWidth

                    ColumnLayout {
                        width: pluginsScrollView.availableWidth
                        spacing: 16

                        RowLayout {
                            Layout.fillWidth: true
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 4
                                Text {
                                    text: "Plugins & Extensions (PicAudio SDK)"
                                    font.pixelSize: Theme.fontSizeLarge
                                    font.bold: true
                                    color: Theme.textPrimary
                                }
                                Text {
                                    text: "Public C-ABI dynamic extensions for spectrum visualization, lyrics, scrobbling, and DSP effects."
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textMuted
                                }
                            }

                            StyledButton {
                                text: "Install Plugin..."
                                onClicked: pluginBundleFileDialog.open()
                            }

                            StyledButton {
                                text: "Open Plugins Directory"
                                onClicked: bridge.openPluginsDirectory()
                            }

                            StyledButton {
                                text: "Rescan Plugins"
                                onClicked: {
                                    bridge.scanPlugins();
                                    root.refreshPlugins();
                                }
                            }
                        }

                        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.panelBorder }

                        // Active Visualizer Provider selector (built-in or third-party plugin)
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.spacingMedium
                            visible: bridge.getAvailableVisualizers().length > 1

                            Text {
                                text: "Active Visualizer:"
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: true
                                color: Theme.textSecondary
                            }

                            ComboBox {
                                id: visualizerProviderCombo
                                Layout.preferredWidth: 260
                                model: bridge.getAvailableVisualizers()
                                textRole: "name"
                                valueRole: "id"
                                currentIndex: {
                                    var list = bridge.getAvailableVisualizers();
                                    var activeId = bridge.activeVisualizerId;
                                    for (var i = 0; i < list.length; ++i) {
                                        if (list[i].id === activeId) return i;
                                    }
                                    return 0;
                                }
                                onActivated: {
                                    if (currentValue !== undefined) {
                                        bridge.setActiveVisualizerId(currentValue);
                                    }
                                }
                                contentItem: Text {
                                    leftPadding: 8
                                    rightPadding: 24
                                    text: visualizerProviderCombo.displayText
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textPrimary
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideRight
                                }
                            }

                            Item { Layout.fillWidth: true }
                        }

                    // Empty state placeholder
                    Rectangle {
                        visible: root.discoveredPluginsList.length === 0
                        Layout.fillWidth: true
                        implicitHeight: 120
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall

                        ColumnLayout {
                            anchors.centerIn: parent
                            spacing: 8
                            VectorIcon {
                                Layout.alignment: Qt.AlignHCenter
                                name: "settings"
                                width: 28
                                height: 28
                                color: Theme.textMuted
                            }
                            Text {
                                Layout.alignment: Qt.AlignHCenter
                                text: "No plugins discovered in plugin search paths."
                                font.bold: true
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontSizeBase
                            }
                            Text {
                                Layout.alignment: Qt.AlignHCenter
                                text: "Place plugin folders containing plugin.json and shared libraries into the plugins directory."
                                color: Theme.textMuted
                                font.pixelSize: Theme.fontSizeSmall
                            }
                        }
                    }

                    // Discovered plugins list
                    Repeater {
                        model: root.discoveredPluginsList
                        delegate: Rectangle {
                            id: pluginCard
                            required property var modelData
                            Layout.fillWidth: true
                            implicitHeight: cardCol.implicitHeight + 28
                            color: Theme.background
                            border.color: Theme.panelBorder
                            border.width: 1
                            radius: Theme.cornerRadiusSmall

                            ColumnLayout {
                                id: cardCol
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: 10

                                // Top row: Icon, Name, Version, Author, Spacer, Status/Toggle
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 12

                                    VectorIcon {
                                        name: (modelData.capabilities.indexOf("visualizer") >= 0) ? "equalizer" :
                                              ((modelData.capabilities.indexOf("lyrics") >= 0) ? "document" : "settings")
                                        width: 22
                                        height: 22
                                        color: modelData.enabled ? Theme.accent : Theme.textMuted
                                    }

                                    ColumnLayout {
                                        spacing: 2
                                        Layout.fillWidth: true

                                        RowLayout {
                                            spacing: 8
                                            Text {
                                                text: modelData.name
                                                font.bold: true
                                                font.pixelSize: Theme.fontSizeBase
                                                color: Theme.textPrimary
                                                elide: Text.ElideRight
                                            }

                                            Text {
                                                text: "v" + modelData.version
                                                font.pixelSize: Theme.fontSizeSmall
                                                color: Theme.textMuted
                                            }

                                            Text {
                                                text: "by " + modelData.author
                                                font.pixelSize: Theme.fontSizeSmall
                                                color: Theme.textSecondary
                                                elide: Text.ElideRight
                                            }
                                        }
                                    }

                                    Item { Layout.fillWidth: true }

                                    Badge {
                                        visible: modelData.isPendingRemoval
                                        text: "Pending Removal"
                                        badgeColor: "#3d2e14"
                                        textColor: "#ffb84d"
                                        badgeBorderColor: "#ff9900"
                                    }

                                    Badge {
                                        visible: !modelData.isCompatible
                                        text: "Incompatible API"
                                        badgeColor: "#3d1414"
                                        textColor: "#ff6b6b"
                                        badgeBorderColor: "#ff4444"
                                    }

                                    StyledCheckBox {
                                        text: modelData.enabled ? "Enabled" : "Disabled"
                                        checked: modelData.enabled
                                        enabled: !modelData.isPendingRemoval && modelData.isCompatible
                                        onToggled: bridge.setPluginEnabled(modelData.id, checked)
                                    }
                                }

                                // Description
                                Text {
                                    text: modelData.description
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.textMuted
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }

                                // Error status if present
                                Text {
                                    visible: modelData.loadError && modelData.loadError.length > 0
                                    text: "Load Error: " + modelData.loadError
                                    font.pixelSize: Theme.fontSizeSmall
                                    color: Theme.error
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }

                                // Action buttons row (dynamic popup windows & plugin actions only)
                                Flow {
                                    Layout.fillWidth: true
                                    layoutDirection: Qt.RightToLeft
                                    spacing: 8

                                    StyledButton {
                                        text: "Configure..."
                                        highlighted: modelData.hasSettings === true
                                        onClicked: {
                                            root.selectedPluginDetail = bridge.getPluginDetails(modelData.id);
                                            pluginConfigDialog.open();
                                        }
                                    }

                                    StyledButton {
                                        text: "Remove"
                                        enabled: !modelData.isPendingRemoval
                                        onClicked: {
                                            root.pluginToRemove = modelData;
                                            pluginRemoveConfirmDialog.open();
                                        }
                                    }

                                    StyledButton {
                                        visible: modelData.hasWindow === true
                                        text: modelData.windowVisible ? "Hide Window" : "Open Window"
                                        enabled: modelData.loaded && modelData.enabled && !modelData.isPendingRemoval
                                        onClicked: {
                                            if (modelData.windowVisible) {
                                                bridge.hidePluginWindow(modelData.id);
                                            } else {
                                                bridge.showPluginWindow(modelData.id);
                                            }
                                            root.refreshPlugins();
                                        }
                                    }

                                    Repeater {
                                        model: modelData.customActions ? modelData.customActions : []
                                        delegate: StyledButton {
                                            required property var modelData
                                            text: modelData.label
                                            enabled: pluginCard.modelData.loaded && pluginCard.modelData.enabled && !pluginCard.modelData.isPendingRemoval
                                            ToolTip.visible: (hovered || activeFocus) && modelData.tooltip && modelData.tooltip.length > 0
                                            ToolTip.text: modelData.tooltip ? modelData.tooltip : ""
                                            onClicked: bridge.triggerPluginAction(pluginCard.modelData.id, modelData.id)
                                        }
                                    }
                                }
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
        minWidth: 760
        minHeight: 520
    }
}
}
