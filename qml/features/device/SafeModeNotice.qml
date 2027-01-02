import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flint.Flare

AppCard {
    objectName: "safeModeNotice"
    required property var session
    visible: session.connected && session.safeMode === true
    Layout.fillWidth: true
    implicitHeight: content.implicitHeight + topPadding + bottomPadding
    RowLayout {
        id: content
        anchors.fill: parent
        spacing: 12
        AppIcon {
            name: "shield"
            tint: Theme.accent
            width: 22
            height: 22
            Layout.alignment: Qt.AlignTop
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            Label {
                text: qsTr("Watch in safe mode")
                Layout.fillWidth: true
                color: Theme.text
                font.pixelSize: 18
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
            }
            Caption {
                objectName: "safeModeHelp"
                text: qsTr("The watch started with the factory watch face. You can remove a problem app in Ignite Hub. Restart the watch normally to exit safe mode.")
                Layout.fillWidth: true
            }
        }
    }
}
