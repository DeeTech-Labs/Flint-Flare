import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flint.Flare

AppPage {
    id: page
    required property var session
    required property var presentation
    onCurrentSwipePageChanged: {
        if (currentSwipePage && session && session.connected)
            watchTimeZone.refreshHistory()
    }
    signal connectRequested
    signal watchRequested
    signal facesRequested
    signal permissionsRequested
    signal companionRequested(int tab)
    SafeModeNotice {
        session: page.session
    }
    DeviceHero {
        timeSource: watchTimeZone.timeSource
        Layout.fillWidth: true
        frameVisible: !page.inSwipeView || page.currentSwipePage
        session: page.session
        presentation: page.presentation
        onConnectRequested: page.connectRequested()
        onSyncRequested: page.session.syncTime()
        onSettingsRequested: page.watchRequested()
    }
    GridLayout {
        Layout.fillWidth: true
        columns: width >= 880 ? 2 : 1
        columnSpacing: 16
        rowSpacing: 16
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredWidth: 2
            Layout.alignment: Qt.AlignTop
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                Label {
                    text: qsTr("Quick actions")
                    font.pixelSize: 18
                    font.weight: Font.Medium
                    font.letterSpacing: -0.5
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: width >= 510 ? 2 : 1
                columnSpacing: 12
                rowSpacing: 12
                QuickAction {
                    objectName: "hubAction"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    iconName: "grid"
                    text: "Ignite Hub"
                    detail: qsTr("Apps, watch faces, themes and languages")
                    onClicked: page.facesRequested()
                }
                QuickAction {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    objectName: "permissionsAction"
                    iconName: "shield"
                    text: qsTr("Permissions")
                    detail: qsTr("Control each application’s access")
                    onClicked: page.permissionsRequested()
                }
                QuickAction {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    iconName: "companion"
                    text: "Companion"
                    detail: qsTr("Computer metrics with your permission")
                    onClicked: page.companionRequested(1)
                }
                QuickAction {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    iconName: "connection"
                    text: qsTr("Connection")
                    detail: qsTr("Manage USB and Bluetooth")
                    onClicked: page.connectRequested()
                }
            }
        }
        WatchPreview {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredWidth: 1
            session: page.session
            compact: true
            frameVisible: !page.inSwipeView || page.currentSwipePage
        }
    }
}
