import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import PicAudioCanvas 1.0
import ".."

Rectangle {
    id: panelRoot

    property string pluginId: ""
    property string panelId: ""
    property string panelTitle: ""

    property var allNodes: []
    property int refreshIntervalMs: 0
    property bool panelAvailable: true
    property bool _reportedShown: false

    readonly property color accentColor: Theme.accent
    readonly property var hostBridge: typeof bridge !== "undefined" ? bridge : null

    // Node type constants matching picaudio_plugin.h
    readonly property int nodeText: 0
    readonly property int nodeImage: 1
    readonly property int nodeButton: 2
    readonly property int nodeTabs: 3
    readonly property int nodeProgress: 4
    readonly property int nodeSeparator: 5
    readonly property int nodeSpacer: 6
    readonly property int nodeRow: 7
    readonly property int nodeColumn: 8
    readonly property int nodeListItem: 9
    readonly property int nodeCanvas: 10

    // Node flag constants matching picaudio_plugin.h
    readonly property int flagFill: 1 << 0
    readonly property int flagWrap: 1 << 1
    readonly property int flagCenter: 1 << 2
    readonly property int flagMuted: 1 << 3
    readonly property int flagBold: 1 << 4
    readonly property int flagPrimary: 1 << 5
    readonly property int flagDisabled: 1 << 6
    readonly property int flagActive: 1 << 7
    readonly property int flagClickable: 1 << 8

    // Event type constants matching picaudio_plugin.h
    readonly property int evtClick: 0
    readonly property int evtTabChanged: 1
    readonly property int evtTimer: 2
    readonly property int evtShown: 3
    readonly property int evtHidden: 4

    color: Theme.surface
    clip: true

    function resolveImageUrl(val) {
        if (!val || val.length === 0) return "";
        if (val === "picaudio://current_artwork") {
            return bridge ? (bridge.currentArtUrl || "") : "";
        }
        if (val.indexOf("file://") === 0 || val.indexOf("image://") === 0 ||
            val.indexOf("http://") === 0 || val.indexOf("https://") === 0) {
            return val;
        }
        // Encode %, #, and ? safely so local paths with special characters load
        var normalized = val.replace(/\\/g, "/");
        var encoded = normalized.replace(/%/g, "%25").replace(/#/g, "%23").replace(/\?/g, "%3F");
        return (encoded.indexOf("/") === 0 ? "file://" : "file:///") + encoded;
    }

    function childrenOf(parentIdx) {
        var out = [];
        for (var i = 0; i < allNodes.length; ++i) {
            if (allNodes[i].parentIndex === parentIdx) {
                var entry = {};
                for (var k in allNodes[i]) {
                    entry[k] = allNodes[i][k];
                }
                entry._index = i;
                out.push(entry);
            }
        }
        return out;
    }

    function refreshPanel() {
        if (!bridge || !pluginId || !panelId) {
            panelAvailable = false;
            allNodes = [];
            refreshIntervalMs = 0;
            return;
        }
        var elementId = "plugin:" + pluginId + ":" + panelId;
        var avail = bridge.layoutModel ? bridge.layoutModel.isElementAvailable(elementId) : true;
        panelAvailable = avail;
        if (!avail) {
            allNodes = [];
            refreshIntervalMs = 0;
            return;
        }
        allNodes = bridge.renderPluginPanel(pluginId, panelId);
        refreshIntervalMs = bridge.getPluginPanelRefreshMs(pluginId, panelId);
    }

    function sendEvent(evtType, controlId, intVal, strVal) {
        if (!bridge || !pluginId || !panelId || !panelAvailable) return;
        bridge.dispatchPluginPanelEvent(pluginId, panelId, evtType,
                                        controlId ? controlId : "",
                                        intVal || 0,
                                        strVal ? strVal : "");
    }

    function syncVisibilityEvent() {
        if (visible && panelAvailable && pluginId && panelId) {
            if (!_reportedShown) {
                _reportedShown = true;
                sendEvent(evtShown, "", 0, "");
                refreshPanel();
            }
        } else if (_reportedShown) {
            _reportedShown = false;
            sendEvent(evtHidden, "", 0, "");
        }
    }

    Component.onCompleted: {
        refreshPanel();
        syncVisibilityEvent();
    }

    Component.onDestruction: {
        if (_reportedShown) {
            _reportedShown = false;
            sendEvent(evtHidden, "", 0, "");
        }
    }

    onPluginIdChanged: {
        _reportedShown = false;
        refreshPanel();
        syncVisibilityEvent();
    }
    onPanelIdChanged: {
        _reportedShown = false;
        refreshPanel();
        syncVisibilityEvent();
    }
    onVisibleChanged: syncVisibilityEvent()

    Connections {
        target: bridge
        function onPluginPanelUpdated(pid, panId) {
            if (pid === panelRoot.pluginId && (!panId || panId === panelRoot.panelId)) {
                panelRoot.refreshPanel();
            }
        }
        function onPluginsChanged() {
            panelRoot.refreshPanel();
            panelRoot.syncVisibilityEvent();
        }
    }

    Timer {
        interval: Math.max(250, panelRoot.refreshIntervalMs)
        repeat: true
        running: panelRoot.visible && panelRoot.panelAvailable && panelRoot.refreshIntervalMs >= 250
        onTriggered: panelRoot.sendEvent(panelRoot.evtTimer, "", 0, "")
    }

    // Fallback when owning plugin is disabled or removed
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.max(100, parent.width - 24)
        spacing: 6
        visible: !panelRoot.panelAvailable

        Text {
            Layout.fillWidth: true
            text: panelRoot.panelTitle.length > 0 ? panelRoot.panelTitle : qsTr("Plugin Panel")
            color: Theme.textPrimary
            font.pixelSize: Theme.fontSizeSmall
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
        }

        Text {
            Layout.fillWidth: true
            text: qsTr("This widget's plugin is currently disabled or not installed.")
            color: Theme.textMuted
            font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }
    }

    // Recursive node component (Loader avoids QML inline-component cycle check)
    Component {
        id: panelNodeComp

        Item {
            id: nodeItem
            property var nodeData: null
            property int depth: 0
            readonly property int nType: nodeData ? nodeData.type : -1
            readonly property int nFlags: nodeData ? nodeData.flags : 0
            readonly property bool isFill: (nFlags & panelRoot.flagFill) !== 0
            readonly property bool isWrap: (nFlags & panelRoot.flagWrap) !== 0
            readonly property bool isCenter: (nFlags & panelRoot.flagCenter) !== 0
            readonly property bool isMuted: (nFlags & panelRoot.flagMuted) !== 0
            readonly property bool isBold: (nFlags & panelRoot.flagBold) !== 0
            readonly property bool isPrimary: (nFlags & panelRoot.flagPrimary) !== 0
            readonly property bool isDisabled: (nFlags & panelRoot.flagDisabled) !== 0
            readonly property bool isActive: (nFlags & panelRoot.flagActive) !== 0
            readonly property bool isClickable: (nFlags & panelRoot.flagClickable) !== 0

            Layout.fillWidth: nType === panelRoot.nodeSpacer ? false : (isFill || nType === panelRoot.nodeText || nType === panelRoot.nodeImage || nType === panelRoot.nodeTabs || nType === panelRoot.nodeProgress || nType === panelRoot.nodeSeparator || nType === panelRoot.nodeRow || nType === panelRoot.nodeColumn || nType === panelRoot.nodeListItem || nType === panelRoot.nodeCanvas)
            Layout.fillHeight: (isFill && nType !== panelRoot.nodeText) || nType === panelRoot.nodeSpacer
            Layout.minimumWidth: 0
            implicitWidth: nodeLoader.item ? nodeLoader.item.implicitWidth : 0
            implicitHeight: nodeLoader.item ? nodeLoader.item.implicitHeight : 0

            Loader {
                id: nodeLoader
                anchors.fill: parent
                sourceComponent: {
                    if (!nodeItem.nodeData || nodeItem.depth > 8) return null;
                    if (nodeItem.nType === panelRoot.nodeText) return textComp;
                    if (nodeItem.nType === panelRoot.nodeImage) return imageComp;
                    if (nodeItem.nType === panelRoot.nodeButton) return buttonComp;
                    if (nodeItem.nType === panelRoot.nodeTabs) return tabsComp;
                    if (nodeItem.nType === panelRoot.nodeProgress) return progressComp;
                    if (nodeItem.nType === panelRoot.nodeSeparator) return separatorComp;
                    if (nodeItem.nType === panelRoot.nodeSpacer) return spacerComp;
                    if (nodeItem.nType === panelRoot.nodeRow) return rowComp;
                    if (nodeItem.nType === panelRoot.nodeColumn) return columnComp;
                    if (nodeItem.nType === panelRoot.nodeListItem) return listItemComp;
                    if (nodeItem.nType === panelRoot.nodeCanvas) return canvasComp;
                    return null;
                }
            }

            Component {
                id: textComp
                Text {
                    text: nodeItem.nodeData.label || ""
                    color: nodeItem.isMuted ? Theme.textMuted : Theme.textPrimary
                    font.pixelSize: nodeItem.isBold ? Theme.fontSizeBase : Theme.fontSizeSmall
                    font.weight: nodeItem.isBold ? Font.DemiBold : Font.Normal
                    wrapMode: nodeItem.isWrap ? Text.WordWrap : Text.NoWrap
                    elide: nodeItem.isWrap ? Text.ElideNone : Text.ElideRight
                    horizontalAlignment: nodeItem.isCenter ? Text.AlignHCenter : Text.AlignLeft
                }
            }

            Component {
                id: imageComp
                Rectangle {
                    implicitHeight: Math.round(180 * Theme.uiScale)
                    color: Theme.background
                    border.color: Theme.panelBorder
                    border.width: 1
                    radius: Theme.cornerRadiusSmall
                    clip: true

                    Image {
                        id: imgView
                        anchors.fill: parent
                        anchors.margins: 4
                        source: panelRoot.resolveImageUrl(nodeItem.nodeData.value || "")
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        cache: true
                    }

                    Text {
                        anchors.centerIn: parent
                        width: Math.max(60, parent.width - 16)
                        visible: imgView.status !== Image.Ready
                        text: nodeItem.nodeData.label || qsTr("No Image")
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontSizeSmall
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                    }

                    MouseArea {
                        anchors.fill: parent
                        enabled: nodeItem.isClickable && !nodeItem.isDisabled
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        hoverEnabled: true
                        onClicked: panelRoot.sendEvent(panelRoot.evtClick, nodeItem.nodeData.id, 0, nodeItem.nodeData.value)
                        ToolTip.visible: containsMouse && (nodeItem.nodeData.tooltip || "").length > 0
                        ToolTip.text: nodeItem.nodeData.tooltip || ""
                    }
                }
            }

            Component {
                id: buttonComp
                Button {
                    id: btn
                    text: nodeItem.nodeData.label || ""
                    enabled: !nodeItem.isDisabled
                    implicitHeight: Math.round(28 * Theme.uiScale)
                    leftPadding: Math.round(Theme.spacingMedium * Theme.uiScale)
                    rightPadding: Math.round(Theme.spacingMedium * Theme.uiScale)
                    hoverEnabled: true
                    onClicked: panelRoot.sendEvent(panelRoot.evtClick, nodeItem.nodeData.id, 0, nodeItem.nodeData.value)

                    contentItem: Text {
                        text: btn.text
                        font.pixelSize: Theme.fontSizeSmall
                        font.weight: (nodeItem.isPrimary || nodeItem.isActive) ? Font.DemiBold : Font.Normal
                        color: !btn.enabled
                               ? Theme.textMuted
                               : ((nodeItem.isPrimary || nodeItem.isActive) ? Theme.background : (btn.hovered ? Theme.accentHover : Theme.textPrimary))
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }

                    background: Rectangle {
                        color: !btn.enabled
                               ? Theme.surfaceElevated
                               : ((nodeItem.isPrimary || nodeItem.isActive) ? Theme.accent : (btn.hovered ? Theme.surfaceElevated : Theme.background))
                        border.color: !btn.enabled
                                      ? Theme.panelBorder
                                      : ((nodeItem.isPrimary || nodeItem.isActive) ? Theme.accentHover : (btn.hovered ? Theme.accent : Theme.panelBorder))
                        border.width: 1
                        radius: Theme.cornerRadiusSmall
                    }

                    ToolTip.visible: btn.hovered && (nodeItem.nodeData.tooltip || "").length > 0
                    ToolTip.text: nodeItem.nodeData.tooltip || ""

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: btn.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        acceptedButtons: Qt.NoButton
                    }
                }
            }

            Component {
                id: tabsComp
                Rectangle {
                    implicitHeight: Math.round(28 * Theme.uiScale)
                    color: Theme.surfaceElevated
                    border.color: Theme.panelBorder
                    border.width: 1
                    radius: Theme.cornerRadiusSmall
                    clip: true

                    RowLayout {
                        anchors.fill: parent
                        spacing: 0

                        Repeater {
                            model: (nodeItem.nodeData.label || "").split(",")

                            delegate: Rectangle {
                                id: tabBtn
                                required property string modelData
                                required property int index
                                readonly property bool selected: index === nodeItem.nodeData.intValue

                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                Layout.minimumWidth: 36
                                color: selected ? Theme.selection : (tHover.hovered ? Qt.rgba(panelRoot.accentColor.r, panelRoot.accentColor.g, panelRoot.accentColor.b, 0.08) : "transparent")
                                clip: true

                                Text {
                                    anchors.fill: parent
                                    anchors.leftMargin: 6
                                    anchors.rightMargin: 6
                                    text: tabBtn.modelData.trim()
                                    color: tabBtn.selected ? Theme.textPrimary : Theme.textMuted
                                    font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                                    font.weight: tabBtn.selected ? Font.DemiBold : Font.Normal
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideRight
                                }

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.bottom: parent.bottom
                                    height: 2
                                    color: Theme.accent
                                    visible: tabBtn.selected
                                }

                                HoverHandler { id: tHover; cursorShape: Qt.PointingHandCursor }
                                TapHandler {
                                    onTapped: panelRoot.sendEvent(panelRoot.evtTabChanged, nodeItem.nodeData.id, tabBtn.index, tabBtn.modelData.trim())
                                }
                            }
                        }
                    }
                }
            }

            Component {
                id: progressComp
                ColumnLayout {
                    spacing: 3
                    implicitHeight: progressLabel.visible ? Math.round(24 * Theme.uiScale) : Math.round(8 * Theme.uiScale)

                    Text {
                        id: progressLabel
                        Layout.fillWidth: true
                        text: nodeItem.nodeData.label || ""
                        visible: text.length > 0
                        color: Theme.textSecondary
                        font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                        elide: Text.ElideRight
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.round(6 * Theme.uiScale)
                        radius: height / 2
                        color: Theme.background
                        border.color: Theme.panelBorder
                        border.width: 1
                        clip: true

                        Rectangle {
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            width: parent.width * Math.max(0.0, Math.min(1.0, nodeItem.nodeData.floatValue || 0.0))
                            radius: height / 2
                            color: Theme.accent
                        }
                    }
                }
            }

            Component {
                id: separatorComp
                Rectangle {
                    implicitHeight: 1
                    color: Theme.panelBorder
                }
            }

            Component {
                id: spacerComp
                Item {
                    implicitWidth: 1
                    implicitHeight: 1
                }
            }

            Component {
                id: rowComp
                RowLayout {
                    spacing: Math.round(Theme.spacingSmall * Theme.uiScale)

                    Repeater {
                        model: panelRoot.childrenOf(nodeItem.nodeData._index)
                        delegate: Loader {
                            required property var modelData
                            sourceComponent: panelNodeComp
                            Layout.fillWidth: item ? item.Layout.fillWidth : false
                            Layout.fillHeight: item ? item.Layout.fillHeight : false
                            Layout.minimumWidth: 0
                            Layout.preferredWidth: item ? item.implicitWidth : 0
                            Layout.preferredHeight: item ? item.implicitHeight : 0
                            onLoaded: {
                                item.nodeData = modelData;
                                item.depth = nodeItem.depth + 1;
                            }
                        }
                    }
                }
            }

            Component {
                id: columnComp
                ColumnLayout {
                    spacing: Math.round(Theme.spacingSmall * Theme.uiScale)

                    Repeater {
                        model: panelRoot.childrenOf(nodeItem.nodeData._index)
                        delegate: Loader {
                            required property var modelData
                            sourceComponent: panelNodeComp
                            Layout.fillWidth: item ? item.Layout.fillWidth : false
                            Layout.fillHeight: item ? item.Layout.fillHeight : false
                            Layout.minimumWidth: 0
                            Layout.preferredWidth: item ? item.implicitWidth : 0
                            Layout.preferredHeight: item ? item.implicitHeight : 0
                            onLoaded: {
                                item.nodeData = modelData;
                                item.depth = nodeItem.depth + 1;
                            }
                        }
                    }
                }
            }

            Component {
                id: canvasComp
                Rectangle {
                    implicitHeight: Math.round(140 * Theme.uiScale)
                    color: Theme.background
                    border.color: Theme.panelBorder
                    border.width: 1
                    radius: Theme.cornerRadiusSmall
                    clip: true

                    PluginCanvasItem {
                        anchors.fill: parent
                        anchors.margins: 2
                        bridge: panelRoot.hostBridge
                        pluginId: panelRoot.pluginId
                        panelId: panelRoot.panelId
                        controlId: nodeItem.nodeData.id || ""
                        intervalMs: (nodeItem.nodeData.intValue && nodeItem.nodeData.intValue > 0) ? nodeItem.nodeData.intValue : 33
                        active: panelRoot.visible && panelRoot.panelAvailable && !nodeItem.isDisabled
                    }

                    MouseArea {
                        anchors.fill: parent
                        enabled: nodeItem.isClickable && !nodeItem.isDisabled
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        hoverEnabled: true
                        onClicked: panelRoot.sendEvent(panelRoot.evtClick, nodeItem.nodeData.id, 0, nodeItem.nodeData.value)
                        ToolTip.visible: containsMouse && (nodeItem.nodeData.tooltip || "").length > 0
                        ToolTip.text: nodeItem.nodeData.tooltip || ""
                    }
                }
            }

            Component {
                id: listItemComp
                Rectangle {
                    implicitHeight: itemRow.implicitHeight + Math.round(10 * Theme.uiScale)
                    radius: Theme.cornerRadiusSmall
                    color: nodeItem.isActive
                           ? Qt.rgba(panelRoot.accentColor.r, panelRoot.accentColor.g, panelRoot.accentColor.b, 0.14)
                           : (liHover.hovered ? Theme.surfaceElevated : Theme.background)
                    border.color: nodeItem.isActive ? Theme.accent : Theme.panelBorder
                    border.width: 1
                    clip: true

                    RowLayout {
                        id: itemRow
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        spacing: 8

                        Text {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: nodeItem.nodeData.label || ""
                            color: nodeItem.isActive ? Theme.accent : Theme.textPrimary
                            font.pixelSize: Theme.fontSizeSmall
                            font.weight: nodeItem.isBold ? Font.DemiBold : Font.Normal
                            elide: Text.ElideRight
                        }

                        Text {
                            text: nodeItem.nodeData.value || ""
                            color: Theme.textMuted
                            font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                            elide: Text.ElideRight
                            visible: text.length > 0
                            Layout.maximumWidth: Math.round(120 * Theme.uiScale)
                        }
                    }

                    HoverHandler {
                        id: liHover
                        cursorShape: nodeItem.isDisabled ? Qt.ArrowCursor : Qt.PointingHandCursor
                    }
                    TapHandler {
                        enabled: !nodeItem.isDisabled
                        onTapped: panelRoot.sendEvent(panelRoot.evtClick, nodeItem.nodeData.id, nodeItem.nodeData.intValue, nodeItem.nodeData.value)
                    }
                    ToolTip.visible: liHover.hovered && (nodeItem.nodeData.tooltip || "").length > 0
                    ToolTip.text: nodeItem.nodeData.tooltip || ""
                }
            }
        }
    }

    ScrollView {
        id: panelScroll
        anchors.fill: parent
        visible: panelRoot.panelAvailable
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ScrollBar.vertical.policy: ScrollBar.AsNeeded
        contentWidth: availableWidth

        ColumnLayout {
            width: panelScroll.availableWidth
            spacing: Math.round(Theme.spacingSmall * Theme.uiScale)

            Item { width: 1; height: 4 }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Math.round(Theme.spacingSmall * Theme.uiScale)
                Layout.rightMargin: Math.round(Theme.spacingSmall * Theme.uiScale)
                spacing: Math.round(Theme.spacingSmall * Theme.uiScale)

                Repeater {
                    model: panelRoot.childrenOf(-1)
                    delegate: Loader {
                        required property var modelData
                        sourceComponent: panelNodeComp
                        Layout.fillWidth: item ? item.Layout.fillWidth : false
                        Layout.fillHeight: item ? item.Layout.fillHeight : false
                        Layout.minimumWidth: 0
                        Layout.preferredWidth: item ? item.implicitWidth : 0
                        Layout.preferredHeight: item ? item.implicitHeight : 0
                        onLoaded: {
                            item.nodeData = modelData;
                            item.depth = 0;
                        }
                    }
                }
            }

            Item { width: 1; height: 4 }
        }
    }
}
