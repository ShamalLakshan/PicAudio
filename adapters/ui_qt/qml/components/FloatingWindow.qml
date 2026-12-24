import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ".."

Window {
    id: floatingWin
    width: Math.round(480 * Theme.uiScale)
    height: Math.round(560 * Theme.uiScale)
    minimumWidth: Math.round(320 * Theme.uiScale)
    minimumHeight: Math.round(320 * Theme.uiScale)
    title: qsTr("PicAudio - Floating Window")
    color: Theme.background
    visible: bridge.layoutModel ? bridge.layoutModel.isFloatingWindowActive : false

    property var panelCallbacks: null

    Connections {
        target: bridge ? bridge.layoutModel : null
        function onLayoutChanged() {
            floatingWin.visible = bridge.layoutModel.isFloatingWindowActive
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Header strip
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(34 * Theme.uiScale)
            color: Theme.surfaceElevated
            border.color: Theme.panelBorder
            border.width: 1

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Math.round(12 * Theme.uiScale)
                anchors.rightMargin: Math.round(12 * Theme.uiScale)
                spacing: 8

                Text {
                    text: qsTr("Floating Window")
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontSizeSmall
                    font.weight: Font.DemiBold
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }

                Text {
                    text: qsTr("Manage in Workspace Layout")
                    color: Theme.textMuted
                    font.pixelSize: Math.max(9, Theme.fontSizeSmall - 1)
                    elide: Text.ElideRight
                }
            }
        }

        DockZoneHost {
            Layout.fillWidth: true
            Layout.fillHeight: true
            zoneId: "floatingWindow"
            orientation: Qt.Vertical
            panelCallbacks: floatingWin.panelCallbacks
            showEmptyHint: true
        }
    }
}
