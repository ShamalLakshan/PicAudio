import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ".."

Rectangle {
    id: zoneHost

    property string zoneId: ""
    property int orientation: Qt.Vertical
    property var panelCallbacks: null
    property bool showEmptyHint: false

    property var zoneElements: []
    property var splitElements: []
    property var stackedElements: []
    property string zoneStackMode: "sub_tabs"
    property int activeStackIndex: 0

    readonly property color accentColor: Theme.accent

    color: Theme.surface
    clip: true

    function refreshElements() {
        if (!bridge || !bridge.layoutModel || !zoneId) {
            zoneElements = [];
            splitElements = [];
            stackedElements = [];
            return;
        }
        var els = bridge.layoutModel.getElementsForZone(zoneId);
        zoneElements = els;

        var splits = [];
        var stacks = [];
        for (var i = 0; i < els.length; ++i) {
            if (els[i].isStacked) {
                stacks.push(els[i]);
            } else {
                splits.push(els[i]);
            }
        }

        // If only one element is marked stacked, treat it as a normal panel so no useless tab strip appears
        if (stacks.length === 1) {
            splits.push(stacks[0]);
            stacks = [];
        }

        splitElements = splits;
        stackedElements = stacks;

        if (stacks.length > 0) {
            zoneStackMode = stacks[0].stackMode === "header_cycle" ? "header_cycle" : "sub_tabs";
            var savedIdx = stacks[0].activeStackIndex;
            if (savedIdx < 0 || savedIdx >= stacks.length) {
                savedIdx = 0;
            }
            activeStackIndex = savedIdx;
        } else {
            zoneStackMode = "sub_tabs";
            activeStackIndex = 0;
        }
    }

    function selectStackIndex(idx) {
        if (stackedElements.length === 0) return;
        var clamped = ((idx % stackedElements.length) + stackedElements.length) % stackedElements.length;
        activeStackIndex = clamped;
        if (bridge && bridge.layoutModel) {
            bridge.layoutModel.setElementActiveStackIndex(stackedElements[0].elementId, clamped);
        }
    }

    Component.onCompleted: refreshElements()
    onZoneIdChanged: refreshElements()

    Connections {
        target: bridge ? bridge.layoutModel : null
        function onLayoutChanged() {
            zoneHost.refreshElements();
        }
    }

    // Empty hint when a visible zone has no widgets assigned
    Text {
        anchors.centerIn: parent
        width: Math.max(80, parent.width - 24)
        visible: zoneHost.showEmptyHint && zoneHost.zoneElements.length === 0
        text: qsTr("No widgets assigned.\nAdd one in Workspace Layout.")
        color: Theme.textMuted
        font.pixelSize: Theme.fontSizeSmall
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
    }

    // Stacked container component (reused in both horizontal and vertical layouts)
    Component {
        id: stackedGroupComp
        ColumnLayout {
            spacing: 0

            // Tab strip mode
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.round(28 * Theme.uiScale)
                color: Theme.surfaceElevated
                border.color: Theme.panelBorder
                border.width: 1
                visible: zoneHost.zoneStackMode === "sub_tabs" && zoneHost.stackedElements.length > 1
                clip: true

                RowLayout {
                    anchors.fill: parent
                    spacing: 0

                    Repeater {
                        model: zoneHost.stackedElements

                        delegate: Rectangle {
                            id: stackTab
                            required property var modelData
                            required property int index
                            readonly property bool isCurrent: index === zoneHost.activeStackIndex

                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.minimumWidth: 40
                            color: isCurrent ? Theme.selection : (tabHover.hovered ? Qt.rgba(zoneHost.accentColor.r, zoneHost.accentColor.g, zoneHost.accentColor.b, 0.08) : "transparent")
                            clip: true

                            Text {
                                anchors.fill: parent
                                anchors.leftMargin: 6
                                anchors.rightMargin: 6
                                text: stackTab.modelData.name
                                color: stackTab.isCurrent ? Theme.textPrimary : Theme.textMuted
                                font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                                font.weight: stackTab.isCurrent ? Font.DemiBold : Font.Normal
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
                                visible: stackTab.isCurrent
                            }

                            Rectangle {
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.bottom: parent.bottom
                                width: 1
                                color: Theme.panelBorder
                                visible: stackTab.index < zoneHost.stackedElements.length - 1
                            }

                            HoverHandler { id: tabHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler {
                                onTapped: zoneHost.selectStackIndex(stackTab.index)
                            }
                        }
                    }
                }
            }

            // Header cycle mode
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.round(28 * Theme.uiScale)
                color: Theme.surfaceElevated
                border.color: Theme.panelBorder
                border.width: 1
                visible: zoneHost.zoneStackMode === "header_cycle" && zoneHost.stackedElements.length > 1
                clip: true

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 4
                    anchors.rightMargin: 4
                    spacing: 4

                    Rectangle {
                        Layout.preferredWidth: Math.round(22 * Theme.uiScale)
                        Layout.preferredHeight: Math.round(20 * Theme.uiScale)
                        radius: Theme.cornerRadiusSmall
                        color: prevHover.hovered ? Theme.selection : "transparent"

                        Text {
                            anchors.centerIn: parent
                            text: "‹"
                            color: Theme.textPrimary
                            font.pixelSize: Theme.fontSizeBase
                        }

                        HoverHandler { id: prevHover; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: zoneHost.selectStackIndex(zoneHost.activeStackIndex - 1) }
                    }

                    Text {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: {
                            var active = zoneHost.stackedElements[zoneHost.activeStackIndex];
                            if (!active) return "";
                            return active.name + " (" + (zoneHost.activeStackIndex + 1) + "/" + zoneHost.stackedElements.length + ")";
                        }
                        color: Theme.textPrimary
                        font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                        font.weight: Font.DemiBold
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: zoneHost.selectStackIndex(zoneHost.activeStackIndex + 1)
                        }
                    }

                    Rectangle {
                        Layout.preferredWidth: Math.round(22 * Theme.uiScale)
                        Layout.preferredHeight: Math.round(20 * Theme.uiScale)
                        radius: Theme.cornerRadiusSmall
                        color: nextHover.hovered ? Theme.selection : "transparent"

                        Text {
                            anchors.centerIn: parent
                            text: "›"
                            color: Theme.textPrimary
                            font.pixelSize: Theme.fontSizeBase
                        }

                        HoverHandler { id: nextHover; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: zoneHost.selectStackIndex(zoneHost.activeStackIndex + 1) }
                    }
                }
            }

            WidgetRenderer {
                Layout.fillWidth: true
                Layout.fillHeight: true
                elementId: zoneHost.stackedElements[zoneHost.activeStackIndex] ? zoneHost.stackedElements[zoneHost.activeStackIndex].elementId : ""
                elementName: zoneHost.stackedElements[zoneHost.activeStackIndex] ? zoneHost.stackedElements[zoneHost.activeStackIndex].name : ""
                isPluginElement: zoneHost.stackedElements[zoneHost.activeStackIndex] ? !!zoneHost.stackedElements[zoneHost.activeStackIndex].isPluginElement : false
                pluginId: zoneHost.stackedElements[zoneHost.activeStackIndex] ? (zoneHost.stackedElements[zoneHost.activeStackIndex].pluginId || "") : ""
                panelId: zoneHost.stackedElements[zoneHost.activeStackIndex] ? (zoneHost.stackedElements[zoneHost.activeStackIndex].panelId || "") : ""
                zoneId: zoneHost.zoneId
                isHorizontalZone: zoneHost.orientation === Qt.Horizontal
                panelCallbacks: zoneHost.panelCallbacks
            }
        }
    }

    // Horizontal layout for topPanel / horizontal strips
    RowLayout {
        anchors.fill: parent
        spacing: 0
        visible: zoneHost.orientation === Qt.Horizontal && zoneHost.zoneElements.length > 0

        Repeater {
            model: zoneHost.splitElements

            delegate: Item {
                required property var modelData
                required property int index
                Layout.fillWidth: true
                Layout.fillHeight: true

                WidgetRenderer {
                    anchors.fill: parent
                    elementId: modelData.elementId
                    elementName: modelData.name
                    isPluginElement: !!modelData.isPluginElement
                    pluginId: modelData.pluginId || ""
                    panelId: modelData.panelId || ""
                    zoneId: zoneHost.zoneId
                    isHorizontalZone: true
                    panelCallbacks: zoneHost.panelCallbacks
                }

                Rectangle {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 1
                    color: Theme.panelBorder
                    visible: index < zoneHost.splitElements.length - 1 || zoneHost.stackedElements.length > 1
                }
            }
        }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            active: zoneHost.stackedElements.length > 1
            visible: active
            sourceComponent: stackedGroupComp
        }
    }

    // Vertical layout for sidebars, inner panels, and floating window
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: zoneHost.orientation !== Qt.Horizontal && zoneHost.zoneElements.length > 0

        Repeater {
            model: zoneHost.splitElements

            delegate: Item {
                required property var modelData
                required property int index
                Layout.fillWidth: true
                Layout.fillHeight: true

                WidgetRenderer {
                    anchors.fill: parent
                    elementId: modelData.elementId
                    elementName: modelData.name
                    isPluginElement: !!modelData.isPluginElement
                    pluginId: modelData.pluginId || ""
                    panelId: modelData.panelId || ""
                    zoneId: zoneHost.zoneId
                    isHorizontalZone: false
                    panelCallbacks: zoneHost.panelCallbacks
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: Theme.panelBorder
                    visible: index < zoneHost.splitElements.length - 1 || zoneHost.stackedElements.length > 1
                }
            }
        }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            active: zoneHost.stackedElements.length > 1
            visible: active
            sourceComponent: stackedGroupComp
        }
    }
}
