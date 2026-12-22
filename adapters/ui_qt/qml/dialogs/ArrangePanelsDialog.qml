import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ".."
import "../components"

Dialog {
    id: arrangePanelsDialog
    title: qsTr("Workspace Layout")
    modal: true
    width: Math.min(1120, parent ? Math.max(820, parent.width - 48) : 1120)
    height: Math.min(720, parent ? Math.max(560, parent.height - 48) : 720)
    anchors.centerIn: parent
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent | Popup.CloseOnPressOutside

    readonly property color accentColor: Theme.accent

    property string selectedZoneId: "rightSidebar"
    property var zonesList: []
    property var zonesById: ({})
    property var currentZoneElements: []
    property var availableElements: []
    property string selectedZoneMode: "permanent"
    property string statusMessage: qsTr("Changes apply live and are saved automatically.")
    property bool isSyncingCombos: false

    readonly property var selectedZoneObj: zonesById[selectedZoneId] || null
    readonly property string selectedZoneName: selectedZoneObj ? selectedZoneObj.name : selectedZoneId
    readonly property string selectedZoneDesc: selectedZoneObj ? (selectedZoneObj.description || "") : ""
    readonly property bool isSidebarZone: selectedZoneId === "leftSidebar" || selectedZoneId === "rightSidebar"
    readonly property bool isModeConfigurable: selectedZoneId !== "mainPanel" && selectedZoneId !== "floatingWindow"

    readonly property string currentArrangementMode: {
        if (!currentZoneElements || currentZoneElements.length < 2) return "split";
        var stackedCount = 0;
        var mode = "sub_tabs";
        for (var i = 0; i < currentZoneElements.length; ++i) {
            if (currentZoneElements[i].isStacked) {
                stackedCount++;
                if (currentZoneElements[i].stackMode === "header_cycle") {
                    mode = "header_cycle";
                }
            }
        }
        if (stackedCount >= 2) return mode;
        return "split";
    }

    function zoneStateLabel(zoneId) {
        var z = zonesById[zoneId];
        if (!z) return "";
        if (zoneId === "floatingWindow") {
            return z.elementCount > 0 ? qsTr("Open") : qsTr("Closed");
        }
        if (zoneId === "mainPanel") {
            return qsTr("Always on");
        }
        if (z.mode === "auto_open") return qsTr("Auto-hide");
        if (z.mode === "hidden") return qsTr("Hidden");
        return qsTr("Shown");
    }

    function zoneIsVisibleLike(zoneId) {
        var z = zonesById[zoneId];
        if (!z) return false;
        if (zoneId === "floatingWindow") return z.elementCount > 0;
        return z.mode !== "hidden";
    }

    function visibilityHelpText() {
        if (selectedZoneId === "floatingWindow") {
            return qsTr("Opens automatically as a separate window whenever it has at least one widget.");
        }
        if (selectedZoneId === "mainPanel") {
            return qsTr("The main workspace stays visible. Tabs switch the view shown inside this area.");
        }
        if (selectedZoneId === "headerBar") {
            return selectedZoneMode === "hidden"
                ? qsTr("Top toolbar and tabs are hidden. Use menu shortcuts to bring this back.")
                : qsTr("Displays the toolbar, search box, and view tabs above your library.");
        }
        if (isSidebarZone) {
            if (selectedZoneMode === "auto_open") {
                return qsTr("Tucked away until you move your pointer to the window edge.");
            }
            if (selectedZoneMode === "hidden") {
                return qsTr("Completely hidden until you turn it back on.");
            }
            return qsTr("Always docked beside your main library view.");
        }
        return selectedZoneMode === "hidden"
            ? qsTr("Hidden from the window. Turn it on or add a widget to show it.")
            : qsTr("Visible whenever it has at least one widget assigned.");
    }

    function refreshData() {
        if (!bridge || !bridge.layoutModel) return;
        var zl = bridge.layoutModel.getZones();
        zonesList = zl;

        var map = {};
        for (var i = 0; i < zl.length; ++i) {
            map[zl[i].zoneId] = zl[i];
        }
        zonesById = map;

        currentZoneElements = bridge.layoutModel.getElementsForZone(selectedZoneId);
        availableElements = bridge.layoutModel.getAllAvailableElements();
        selectedZoneMode = bridge.layoutModel.getZoneMode(selectedZoneId);

        isSyncingCombos = true;
        var presets = presetCombo.model;
        var curPreset = bridge.layoutModel.currentPreset || "studio";
        for (var p = 0; p < presets.length; ++p) {
            if (presets[p].id === curPreset) {
                presetCombo.currentIndex = p;
                break;
            }
        }
        isSyncingCombos = false;
    }

    function selectZone(zoneId) {
        selectedZoneId = zoneId;
        refreshData();
    }

    function applyArrangement(mode) {
        if (!bridge || !bridge.layoutModel || !currentZoneElements) return;
        for (var i = 0; i < currentZoneElements.length; ++i) {
            var elId = currentZoneElements[i].elementId;
            if (mode === "split") {
                bridge.layoutModel.setElementStacked(elId, false, "sub_tabs");
            } else {
                bridge.layoutModel.setElementStacked(elId, true, mode);
            }
        }
        if (mode === "split") {
            statusMessage = qsTr("Set %1 to split layout.").arg(selectedZoneName);
        } else if (mode === "sub_tabs") {
            statusMessage = qsTr("Stacked widgets in %1 with tabs.").arg(selectedZoneName);
        } else {
            statusMessage = qsTr("Stacked widgets in %1 with header arrows.").arg(selectedZoneName);
        }
        refreshData();
    }

    function addOrMoveWidget(elementId, elementName) {
        if (!bridge || !bridge.layoutModel) return;
        var wasHidden = isModeConfigurable && selectedZoneMode === "hidden";
        bridge.layoutModel.assignElement(elementId, selectedZoneId);
        if (wasHidden) {
            var newMode = isSidebarZone ? "permanent" : "visible";
            bridge.layoutModel.setZoneMode(selectedZoneId, newMode);
            statusMessage = qsTr("Added %1 to %2 and made the area visible.").arg(elementName).arg(selectedZoneName);
        } else {
            statusMessage = qsTr("Moved %1 to %2.").arg(elementName).arg(selectedZoneName);
        }
        refreshData();
    }

    onAboutToShow: {
        statusMessage = qsTr("Changes apply live and are saved automatically.");
        refreshData();
    }

    Connections {
        target: bridge ? bridge.layoutModel : null
        function onLayoutChanged() {
            if (arrangePanelsDialog.visible) {
                arrangePanelsDialog.refreshData();
            }
        }
    }

    component ActionBtn: Button {
        id: btnControl
        property bool activeToggle: false
        implicitHeight: Math.round(28 * Theme.uiScale)
        leftPadding: Math.round(Theme.spacingMedium * Theme.uiScale)
        rightPadding: Math.round(Theme.spacingMedium * Theme.uiScale)
        topPadding: 0
        bottomPadding: 0
        hoverEnabled: true

        contentItem: Text {
            text: btnControl.text
            font.pixelSize: Theme.fontSizeSmall
            font.family: Theme.fontFamily
            font.weight: (btnControl.highlighted || btnControl.activeToggle) ? Font.DemiBold : Font.Normal
            color: !btnControl.enabled
                   ? Theme.textMuted
                   : ((btnControl.highlighted || btnControl.activeToggle) ? Theme.background : (btnControl.hovered ? Theme.accentHover : Theme.textPrimary))
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }

        background: Rectangle {
            color: !btnControl.enabled
                   ? Theme.surfaceElevated
                   : ((btnControl.highlighted || btnControl.activeToggle) ? Theme.accent : (btnControl.hovered ? Theme.surfaceElevated : Theme.background))
            border.color: !btnControl.enabled
                          ? Theme.panelBorder
                          : ((btnControl.highlighted || btnControl.activeToggle) ? Theme.accentHover : (btnControl.hovered ? Theme.accent : Theme.panelBorder))
            border.width: 1
            radius: Theme.cornerRadiusSmall
        }

        MouseArea {
            anchors.fill: parent
            cursorShape: btnControl.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            acceptedButtons: Qt.NoButton
        }
    }

    component MapTile: Rectangle {
        id: tile
        property string zoneId: ""
        property string shortLabel: ""
        property bool isDetached: false
        readonly property bool isSelected: arrangePanelsDialog.selectedZoneId === zoneId
        readonly property bool isShown: arrangePanelsDialog.zoneIsVisibleLike(zoneId)
        readonly property int widgetCount: {
            var z = arrangePanelsDialog.zonesById[zoneId];
            return z ? z.elementCount : 0;
        }

        radius: Theme.cornerRadiusSmall
        clip: true
        color: isSelected
               ? Qt.rgba(arrangePanelsDialog.accentColor.r, arrangePanelsDialog.accentColor.g, arrangePanelsDialog.accentColor.b, 0.18)
               : (tileHover.hovered ? Theme.surfaceElevated : (isShown ? Theme.surface : Theme.background))
        border.color: isSelected ? Theme.accent : (tileHover.hovered ? Theme.accentHover : Theme.panelBorder)
        border.width: isSelected ? 2 : 1
        opacity: (isShown || isSelected) ? 1.0 : 0.72

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: Math.round(4 * Theme.uiScale)
            spacing: 1

            Item { Layout.fillHeight: true }

            Text {
                Layout.fillWidth: true
                text: tile.shortLabel
                color: tile.isSelected ? Theme.accent : Theme.textPrimary
                font.pixelSize: Math.max(9, Math.round(10 * Theme.uiScale))
                font.weight: tile.isSelected ? Font.Bold : Font.DemiBold
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
            }

            Text {
                Layout.fillWidth: true
                text: arrangePanelsDialog.zoneStateLabel(tile.zoneId) + (tile.widgetCount > 0 ? " · " + tile.widgetCount : "")
                color: tile.isSelected ? Theme.textPrimary : Theme.textMuted
                font.pixelSize: Math.max(8, Math.round(9 * Theme.uiScale))
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
            }

            Item { Layout.fillHeight: true }
        }

        HoverHandler { id: tileHover; cursorShape: Qt.PointingHandCursor }
        TapHandler {
            onTapped: arrangePanelsDialog.selectZone(tile.zoneId)
        }
    }

    background: Rectangle {
        color: Theme.surface
        border.color: Theme.panelBorder
        border.width: 1
        radius: Theme.cardCornerRadius
    }

    header: Rectangle {
        color: Theme.surface
        height: Math.round(62 * Theme.uiScale)
        border.color: Theme.panelBorder
        border.width: 1

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Math.round(Theme.panelPadding * Theme.uiScale)
            anchors.rightMargin: Math.round(Theme.panelPadding * Theme.uiScale)
            spacing: Math.round(Theme.spacingMedium * Theme.uiScale)

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 1

                Text {
                    text: qsTr("Workspace Layout")
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontSizeLarge
                    font.weight: Font.DemiBold
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }

                Text {
                    text: qsTr("Click any area on the window map to choose what appears there.")
                    color: Theme.textSecondary
                    font.pixelSize: Math.max(10, Theme.fontSizeSmall - 1)
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
            }

            Text {
                text: qsTr("Preset:")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSizeSmall
            }

            StyledComboBox {
                id: presetCombo
                Layout.preferredWidth: Math.round(160 * Theme.uiScale)
                Layout.preferredHeight: Math.round(30 * Theme.uiScale)
                textRole: "name"
                model: bridge.layoutModel ? bridge.layoutModel.getAvailablePresets() : []
                onActivated: function(index) {
                    if (arrangePanelsDialog.isSyncingCombos) return;
                    var p = model[index];
                    if (p && bridge) {
                        bridge.applyLayoutPreset(p.id);
                        arrangePanelsDialog.statusMessage = qsTr("Applied the %1 preset.").arg(p.name);
                        arrangePanelsDialog.refreshData();
                    }
                }
            }

            ActionBtn {
                text: qsTr("Reset Default")
                implicitHeight: Math.round(30 * Theme.uiScale)
                onClicked: {
                    if (bridge && bridge.layoutModel) {
                        bridge.layoutModel.resetToDefaultLayout();
                        arrangePanelsDialog.statusMessage = qsTr("Restored the default Studio layout.");
                        arrangePanelsDialog.refreshData();
                    }
                }
            }
        }
    }

    contentItem: Item {
        clip: true

        RowLayout {
            anchors.fill: parent
            anchors.margins: Math.round(Theme.spacingMedium * Theme.uiScale)
            spacing: Math.round(Theme.spacingMedium * Theme.uiScale)

            // Column 1: Interactive Visual Window Map
            Rectangle {
                Layout.preferredWidth: Math.round(310 * Theme.uiScale)
                Layout.minimumWidth: Math.round(250 * Theme.uiScale)
                Layout.fillHeight: true
                color: Theme.background
                border.color: Theme.panelBorder
                border.width: 1
                radius: Theme.cornerRadiusSmall
                clip: true

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: Math.round(10 * Theme.uiScale)
                    spacing: Math.round(8 * Theme.uiScale)

                    Text {
                        text: qsTr("1. Window Map")
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontSizeSmall
                        font.weight: Font.Bold
                    }

                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Select the part of the window you want to change.")
                        color: Theme.textMuted
                        font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                        wrapMode: Text.WordWrap
                    }

                    // Mini Window Blueprint
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.round(250 * Theme.uiScale)
                        color: Theme.surfaceElevated
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall
                        clip: true

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: Math.round(6 * Theme.uiScale)
                            spacing: Math.round(4 * Theme.uiScale)

                            MapTile {
                                Layout.fillWidth: true
                                Layout.preferredHeight: Math.round(38 * Theme.uiScale)
                                zoneId: "headerBar"
                                shortLabel: qsTr("Top Header Bar")
                            }

                            MapTile {
                                Layout.fillWidth: true
                                Layout.preferredHeight: Math.round(34 * Theme.uiScale)
                                zoneId: "topPanel"
                                shortLabel: qsTr("Top Strip")
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                spacing: Math.round(4 * Theme.uiScale)

                                MapTile {
                                    Layout.preferredWidth: Math.round(52 * Theme.uiScale)
                                    Layout.fillHeight: true
                                    zoneId: "leftSidebar"
                                    shortLabel: qsTr("Left")
                                }

                                MapTile {
                                    Layout.preferredWidth: Math.round(46 * Theme.uiScale)
                                    Layout.fillHeight: true
                                    zoneId: "leftMainPanel"
                                    shortLabel: qsTr("In-L")
                                }

                                MapTile {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    zoneId: "mainPanel"
                                    shortLabel: qsTr("Main View")
                                }

                                MapTile {
                                    Layout.preferredWidth: Math.round(46 * Theme.uiScale)
                                    Layout.fillHeight: true
                                    zoneId: "rightMainPanel"
                                    shortLabel: qsTr("In-R")
                                }

                                MapTile {
                                    Layout.preferredWidth: Math.round(52 * Theme.uiScale)
                                    Layout.fillHeight: true
                                    zoneId: "rightSidebar"
                                    shortLabel: qsTr("Right")
                                }
                            }

                            MapTile {
                                Layout.fillWidth: true
                                Layout.preferredHeight: Math.round(40 * Theme.uiScale)
                                zoneId: "bottomPanel"
                                shortLabel: qsTr("Bottom Bar")
                            }
                        }
                    }

                    // Detached Floating Window tile
                    Text {
                        text: qsTr("Detached Window")
                        color: Theme.textSecondary
                        font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                        font.weight: Font.DemiBold
                        Layout.topMargin: Math.round(4 * Theme.uiScale)
                    }

                    MapTile {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.round(48 * Theme.uiScale)
                        zoneId: "floatingWindow"
                        shortLabel: qsTr("Floating Window")
                        isDetached: true
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        height: 1
                        color: Theme.panelBorder
                        Layout.topMargin: Math.round(2 * Theme.uiScale)
                    }

                    // Quick note about tabs
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Note: Workspace tabs switch what is shown inside Main View. Sidebars and outer bars stay the same across tabs.")
                        color: Theme.textMuted
                        font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                        wrapMode: Text.WordWrap
                    }

                    Item { Layout.fillHeight: true }
                }
            }

            // Column 2: Selected Area Editor
            Rectangle {
                Layout.fillWidth: true
                Layout.minimumWidth: Math.round(330 * Theme.uiScale)
                Layout.fillHeight: true
                color: Theme.background
                border.color: Theme.panelBorder
                border.width: 1
                radius: Theme.cornerRadiusSmall
                clip: true

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: Math.round(12 * Theme.uiScale)
                    spacing: Math.round(10 * Theme.uiScale)

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        Text {
                            text: qsTr("2. %1").arg(arrangePanelsDialog.selectedZoneName)
                            color: Theme.textPrimary
                            font.pixelSize: Theme.fontSizeBase
                            font.bold: true
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                        }

                        Text {
                            text: arrangePanelsDialog.selectedZoneDesc
                            color: Theme.textSecondary
                            font.pixelSize: Math.max(10, Theme.fontSizeSmall - 1)
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                        }
                    }

                    // Visibility controls
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: visCol.implicitHeight + Math.round(14 * Theme.uiScale)
                        color: Theme.surface
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall
                        clip: true

                        ColumnLayout {
                            id: visCol
                            anchors.fill: parent
                            anchors.margins: Math.round(8 * Theme.uiScale)
                            spacing: Math.round(6 * Theme.uiScale)

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Math.round(6 * Theme.uiScale)

                                Text {
                                    text: qsTr("Visibility:")
                                    color: Theme.textSecondary
                                    font.pixelSize: Theme.fontSizeSmall
                                    font.weight: Font.DemiBold
                                    Layout.fillWidth: true
                                }

                                RowLayout {
                                    spacing: Math.round(4 * Theme.uiScale)
                                    visible: arrangePanelsDialog.isModeConfigurable && arrangePanelsDialog.isSidebarZone

                                    ActionBtn {
                                        text: qsTr("Always Shown")
                                        activeToggle: arrangePanelsDialog.selectedZoneMode === "permanent"
                                        onClicked: {
                                            bridge.layoutModel.setZoneMode(arrangePanelsDialog.selectedZoneId, "permanent");
                                            arrangePanelsDialog.statusMessage = qsTr("%1 is now always shown.").arg(arrangePanelsDialog.selectedZoneName);
                                            arrangePanelsDialog.refreshData();
                                        }
                                    }
                                    ActionBtn {
                                        text: qsTr("Auto-hide")
                                        activeToggle: arrangePanelsDialog.selectedZoneMode === "auto_open"
                                        onClicked: {
                                            bridge.layoutModel.setZoneMode(arrangePanelsDialog.selectedZoneId, "auto_open");
                                            arrangePanelsDialog.statusMessage = qsTr("%1 now opens on edge hover.").arg(arrangePanelsDialog.selectedZoneName);
                                            arrangePanelsDialog.refreshData();
                                        }
                                    }
                                    ActionBtn {
                                        text: qsTr("Hidden")
                                        activeToggle: arrangePanelsDialog.selectedZoneMode === "hidden"
                                        onClicked: {
                                            bridge.layoutModel.setZoneMode(arrangePanelsDialog.selectedZoneId, "hidden");
                                            arrangePanelsDialog.statusMessage = qsTr("%1 is now hidden.").arg(arrangePanelsDialog.selectedZoneName);
                                            arrangePanelsDialog.refreshData();
                                        }
                                    }
                                }

                                RowLayout {
                                    spacing: Math.round(4 * Theme.uiScale)
                                    visible: arrangePanelsDialog.isModeConfigurable && !arrangePanelsDialog.isSidebarZone

                                    ActionBtn {
                                        text: qsTr("Shown")
                                        activeToggle: arrangePanelsDialog.selectedZoneMode !== "hidden"
                                        onClicked: {
                                            bridge.layoutModel.setZoneMode(arrangePanelsDialog.selectedZoneId, "visible");
                                            arrangePanelsDialog.statusMessage = qsTr("%1 is now shown.").arg(arrangePanelsDialog.selectedZoneName);
                                            arrangePanelsDialog.refreshData();
                                        }
                                    }
                                    ActionBtn {
                                        text: qsTr("Hidden")
                                        activeToggle: arrangePanelsDialog.selectedZoneMode === "hidden"
                                        onClicked: {
                                            bridge.layoutModel.setZoneMode(arrangePanelsDialog.selectedZoneId, "hidden");
                                            arrangePanelsDialog.statusMessage = qsTr("%1 is now hidden.").arg(arrangePanelsDialog.selectedZoneName);
                                            arrangePanelsDialog.refreshData();
                                        }
                                    }
                                }
                            }

                            Text {
                                Layout.fillWidth: true
                                text: arrangePanelsDialog.visibilityHelpText()
                                color: Theme.textMuted
                                font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                                wrapMode: Text.WordWrap
                            }
                        }
                    }

                    // Arrangement toggle (only meaningful when 2+ widgets are placed here)
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: arrCol.implicitHeight + Math.round(14 * Theme.uiScale)
                        color: Theme.surface
                        border.color: Theme.panelBorder
                        border.width: 1
                        radius: Theme.cornerRadiusSmall
                        visible: arrangePanelsDialog.currentZoneElements && arrangePanelsDialog.currentZoneElements.length > 1
                        clip: true

                        ColumnLayout {
                            id: arrCol
                            anchors.fill: parent
                            anchors.margins: Math.round(8 * Theme.uiScale)
                            spacing: Math.round(6 * Theme.uiScale)

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Math.round(4 * Theme.uiScale)

                                Text {
                                    text: qsTr("Multiple Widgets:")
                                    color: Theme.textSecondary
                                    font.pixelSize: Theme.fontSizeSmall
                                    font.weight: Font.DemiBold
                                    Layout.fillWidth: true
                                }

                                ActionBtn {
                                    text: qsTr("Split")
                                    activeToggle: arrangePanelsDialog.currentArrangementMode === "split"
                                    onClicked: arrangePanelsDialog.applyArrangement("split")
                                }
                                ActionBtn {
                                    text: qsTr("Tabs")
                                    activeToggle: arrangePanelsDialog.currentArrangementMode === "sub_tabs"
                                    onClicked: arrangePanelsDialog.applyArrangement("sub_tabs")
                                }
                                ActionBtn {
                                    text: qsTr("Cycle Header")
                                    activeToggle: arrangePanelsDialog.currentArrangementMode === "header_cycle"
                                    onClicked: arrangePanelsDialog.applyArrangement("header_cycle")
                                }
                            }

                            Text {
                                Layout.fillWidth: true
                                text: {
                                    if (arrangePanelsDialog.currentArrangementMode === "sub_tabs") {
                                        return qsTr("Shows one widget at a time with clickable tabs along the top.");
                                    }
                                    if (arrangePanelsDialog.currentArrangementMode === "header_cycle") {
                                        return qsTr("Shows one widget at a time with arrow buttons to switch.");
                                    }
                                    return qsTr("Shows all widgets in this area at the same time.");
                                }
                                color: Theme.textMuted
                                font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                                wrapMode: Text.WordWrap
                            }
                        }
                    }

                    Text {
                        text: qsTr("Widgets in this area (%1)").arg(arrangePanelsDialog.currentZoneElements ? arrangePanelsDialog.currentZoneElements.length : 0)
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSizeSmall
                        font.weight: Font.DemiBold
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true

                        ListView {
                            id: assignedListView
                            anchors.fill: parent
                            clip: true
                            model: arrangePanelsDialog.currentZoneElements
                            spacing: Math.round(6 * Theme.uiScale)
                            visible: arrangePanelsDialog.currentZoneElements && arrangePanelsDialog.currentZoneElements.length > 0
                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                            ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AlwaysOff }

                            delegate: Rectangle {
                                id: assignedItem
                                required property var modelData
                                required property int index
                                width: assignedListView.width
                                implicitHeight: assignedRow.implicitHeight + Math.round(14 * Theme.uiScale)
                                color: Theme.surface
                                border.color: Theme.panelBorder
                                border.width: 1
                                radius: Theme.cornerRadiusSmall
                                clip: true

                                RowLayout {
                                    id: assignedRow
                                    anchors.fill: parent
                                    anchors.margins: Math.round(8 * Theme.uiScale)
                                    spacing: Math.round(6 * Theme.uiScale)

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        spacing: 1

                                        Text {
                                            text: assignedItem.modelData.name + (assignedItem.modelData.available === false ? qsTr(" (Plugin unavailable)") : "")
                                            color: assignedItem.modelData.available === false ? Theme.textMuted : Theme.textPrimary
                                            font.pixelSize: Theme.fontSizeSmall
                                            font.weight: Font.DemiBold
                                            elide: Text.ElideRight
                                            Layout.fillWidth: true
                                        }

                                        Text {
                                            text: assignedItem.modelData.description || ""
                                            color: Theme.textMuted
                                            font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                                            elide: Text.ElideRight
                                            Layout.fillWidth: true
                                            visible: text.length > 0
                                        }
                                    }

                                    ActionBtn {
                                        text: "↑"
                                        implicitWidth: Math.round(26 * Theme.uiScale)
                                        implicitHeight: Math.round(26 * Theme.uiScale)
                                        leftPadding: 0
                                        rightPadding: 0
                                        enabled: assignedItem.index > 0
                                        ToolTip.visible: hovered && enabled
                                        ToolTip.text: qsTr("Move up")
                                        onClicked: {
                                            bridge.layoutModel.moveElement(assignedItem.modelData.elementId, arrangePanelsDialog.selectedZoneId, assignedItem.index - 1);
                                            arrangePanelsDialog.statusMessage = qsTr("Reordered %1 in %2.").arg(assignedItem.modelData.name).arg(arrangePanelsDialog.selectedZoneName);
                                            arrangePanelsDialog.refreshData();
                                        }
                                    }

                                    ActionBtn {
                                        text: "↓"
                                        implicitWidth: Math.round(26 * Theme.uiScale)
                                        implicitHeight: Math.round(26 * Theme.uiScale)
                                        leftPadding: 0
                                        rightPadding: 0
                                        enabled: assignedItem.index < assignedListView.count - 1
                                        ToolTip.visible: hovered && enabled
                                        ToolTip.text: qsTr("Move down")
                                        onClicked: {
                                            bridge.layoutModel.moveElement(assignedItem.modelData.elementId, arrangePanelsDialog.selectedZoneId, assignedItem.index + 1);
                                            arrangePanelsDialog.statusMessage = qsTr("Reordered %1 in %2.").arg(assignedItem.modelData.name).arg(arrangePanelsDialog.selectedZoneName);
                                            arrangePanelsDialog.refreshData();
                                        }
                                    }

                                    ActionBtn {
                                        text: "✕"
                                        implicitWidth: Math.round(26 * Theme.uiScale)
                                        implicitHeight: Math.round(26 * Theme.uiScale)
                                        leftPadding: 0
                                        rightPadding: 0
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("Remove from this area")
                                        onClicked: {
                                            bridge.layoutModel.removeElement(assignedItem.modelData.elementId);
                                            arrangePanelsDialog.statusMessage = qsTr("Removed %1 from %2.").arg(assignedItem.modelData.name).arg(arrangePanelsDialog.selectedZoneName);
                                            arrangePanelsDialog.refreshData();
                                        }
                                    }
                                }
                            }
                        }

                        ColumnLayout {
                            anchors.centerIn: parent
                            width: Math.max(120, parent.width - 24)
                            visible: !arrangePanelsDialog.currentZoneElements || arrangePanelsDialog.currentZoneElements.length === 0
                            spacing: Math.round(6 * Theme.uiScale)

                            Text {
                                Layout.fillWidth: true
                                text: qsTr("Nothing is placed in %1 yet.").arg(arrangePanelsDialog.selectedZoneName)
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontSizeSmall
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.WordWrap
                            }

                            Text {
                                Layout.fillWidth: true
                                text: qsTr("Pick a widget from the right list to put it here.")
                                color: Theme.textMuted
                                font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.WordWrap
                            }
                        }
                    }
                }
            }

            // Column 3: Available Widgets Catalog
            Rectangle {
                Layout.preferredWidth: Math.round(290 * Theme.uiScale)
                Layout.minimumWidth: Math.round(230 * Theme.uiScale)
                Layout.fillHeight: true
                color: Theme.background
                border.color: Theme.panelBorder
                border.width: 1
                radius: Theme.cornerRadiusSmall
                clip: true

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: Math.round(10 * Theme.uiScale)
                    spacing: Math.round(6 * Theme.uiScale)

                    Text {
                        text: qsTr("3. Add or Move Widgets")
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontSizeSmall
                        font.weight: Font.Bold
                    }

                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Click Add to place a widget in %1. Each widget can live in one area at a time.").arg(arrangePanelsDialog.selectedZoneName)
                        color: Theme.textMuted
                        font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                        wrapMode: Text.WordWrap
                    }

                    ListView {
                        id: availableListView
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        model: arrangePanelsDialog.availableElements
                        spacing: Math.round(5 * Theme.uiScale)
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                        ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AlwaysOff }

                        delegate: Rectangle {
                            id: availItem
                            required property var modelData
                            readonly property bool isAlreadyHere: modelData.currentZoneId === arrangePanelsDialog.selectedZoneId
                            readonly property bool isAssignedElsewhere: modelData.currentZoneId && modelData.currentZoneId.length > 0 && !isAlreadyHere

                            width: availableListView.width
                            implicitHeight: availRow.implicitHeight + Math.round(12 * Theme.uiScale)
                            radius: Theme.cornerRadiusSmall
                            color: isAlreadyHere
                                   ? Qt.rgba(arrangePanelsDialog.accentColor.r, arrangePanelsDialog.accentColor.g, arrangePanelsDialog.accentColor.b, 0.08)
                                   : Theme.surface
                            border.color: isAlreadyHere ? Theme.accent : Theme.panelBorder
                            border.width: 1
                            clip: true

                            RowLayout {
                                id: availRow
                                anchors.fill: parent
                                anchors.margins: Math.round(7 * Theme.uiScale)
                                spacing: Math.round(6 * Theme.uiScale)

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1

                                    Text {
                                        Layout.fillWidth: true
                                        text: availItem.modelData.name
                                        color: Theme.textPrimary
                                        font.pixelSize: Math.max(10, Theme.fontSizeSmall - 1)
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        text: availItem.modelData.description || ""
                                        color: Theme.textMuted
                                        font.pixelSize: Math.max(9, Math.round(9 * Theme.uiScale))
                                        elide: Text.ElideRight
                                        visible: text.length > 0
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        text: {
                                            var suffix = availItem.modelData.isPluginElement ? qsTr(" · Plugin") : "";
                                            if (availItem.isAlreadyHere) return qsTr("Currently here") + suffix;
                                            if (availItem.isAssignedElsewhere) return qsTr("In %1").arg(availItem.modelData.currentZoneName || availItem.modelData.currentZoneId) + suffix;
                                            return qsTr("Unused") + suffix;
                                        }
                                        color: availItem.isAlreadyHere ? Theme.accent : Theme.textSecondary
                                        font.pixelSize: Math.max(8, Math.round(9 * Theme.uiScale))
                                        elide: Text.ElideRight
                                    }
                                }

                                ActionBtn {
                                    text: availItem.isAlreadyHere ? qsTr("Here") : (availItem.isAssignedElsewhere ? qsTr("Move") : qsTr("Add"))
                                    enabled: !availItem.isAlreadyHere
                                    implicitWidth: Math.round(52 * Theme.uiScale)
                                    implicitHeight: Math.round(26 * Theme.uiScale)
                                    leftPadding: 4
                                    rightPadding: 4
                                    onClicked: arrangePanelsDialog.addOrMoveWidget(availItem.modelData.elementId, availItem.modelData.name)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    footer: Rectangle {
        color: Theme.surface
        height: Math.round(54 * Theme.uiScale)
        border.color: Theme.panelBorder
        border.width: 1

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Math.round(Theme.panelPadding * Theme.uiScale)
            anchors.rightMargin: Math.round(38 * Theme.uiScale)
            spacing: Math.round(Theme.spacingMedium * Theme.uiScale)

            Text {
                text: arrangePanelsDialog.statusMessage
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSizeSmall
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                elide: Text.ElideRight
            }

            ActionBtn {
                text: qsTr("Done")
                highlighted: true
                implicitWidth: Math.round(96 * Theme.uiScale)
                implicitHeight: Math.round(32 * Theme.uiScale)
                onClicked: {
                    if (bridge && bridge.layoutModel) {
                        bridge.layoutModel.saveLayoutProfile("default");
                    }
                    arrangePanelsDialog.close();
                }
            }
        }

        ResizeGrip {
            target: arrangePanelsDialog
            minWidth: 820
            minHeight: 560
        }
    }
}
