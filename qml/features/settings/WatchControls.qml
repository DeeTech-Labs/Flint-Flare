import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flint.Flare

AppCard {
    objectName: "watchControls"
    id: card
    required property var session
    Component.onCompleted: watchTimeZone.refresh()
    Dialog {
        id: recovery
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, parent.width - 32)
        modal: true
        title: qsTr("Restore factory components?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: if (card.session.connected) card.session.recover()
        contentItem: Caption {
            text: qsTr("This will restore the watch’s factory components. Continue?")
        }
    }
    Connections {
        target: card.session
        function onDisconnected() { recovery.close(); }
    }
    Layout.fillWidth: true
    implicitHeight: content.implicitHeight + topPadding + bottomPadding
    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 12
        RowLayout {
            AppIcon {
                name: "clock"
                width: 22
                height: 22
                tint: Theme.accent
            }
            Label {
                text: qsTr("Time and time zone")
                font.pixelSize: 21
                font.weight: Font.DemiBold
            }
        }
        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: 20
            rowSpacing: 4
            Caption { text: qsTr("This computer"); Layout.fillWidth: true }
            Caption { text: qsTr("Watch"); Layout.fillWidth: true }
            Label {
                Layout.fillWidth: true
                font.pixelSize: 18
                font.weight: Font.DemiBold
                text: watchTimeZone.computerOffset ? "UTC" + watchTimeZone.computerOffset : qsTr("Unavailable")
            }
            Label {
                objectName: "confirmedWatchOffset"
                Layout.fillWidth: true
                font.pixelSize: 18
                font.weight: Font.DemiBold
                text: watchTimeZone.watchOffset ? "UTC" + watchTimeZone.watchOffset : qsTr("Unavailable")
            }
        }
        AppSwitch {
            id: automatic
            objectName: "followComputerZone"
            Layout.fillWidth: true
            text: qsTr("Follow this computer’s time zone")
            checked: watchTimeZone.followComputer
            enabled: card.session.connected && !watchTimeZone.busy
            onToggled: watchTimeZone.followComputer = checked
        }
        Caption {
            Layout.fillWidth: true
            text: watchTimeZone.followComputer
                ? qsTr("Flare updates the offset on every connected watch, including daylight saving changes. Offline, the watch keeps its last offset until reconnection.")
                : qsTr("Set a fixed UTC offset from −12:00 to +14:00. Include the sign, for example +05:45. The watch won’t adjust for daylight saving time.")
        }
        RowLayout {
            Layout.fillWidth: true
            visible: !watchTimeZone.followComputer
            spacing: 10
            AppTextField {
                id: offset
                objectName: "manualWatchOffset"
                Layout.preferredWidth: 114
                readonly property string confirmed: watchTimeZone.followComputer ? "" : watchTimeZone.watchOffset
                readonly property string normalized: watchTimeZone.normalizedOffset(text)
                text: confirmed
                placeholderText: "+05:45"
                Accessible.name: qsTr("Manual UTC offset")
                enabled: card.session.connected && !watchTimeZone.busy && watchTimeZone.watchOffset.length > 0
                onAccepted: if (applyOffset.enabled) applyOffset.clicked()
            }
            AppButton {
                id: applyOffset
                objectName: "applyWatchOffset"
                iconName: "check"
                text: qsTr("Apply to watch")
                primary: true
                available: offset.enabled && offset.normalized.length > 0 && offset.normalized !== offset.confirmed
                onClicked: watchTimeZone.applyManual(offset.text)
            }
        }
        Caption {
            Layout.fillWidth: true
            visible: !watchTimeZone.followComputer && offset.enabled && offset.normalized.length === 0
            text: qsTr("Enter an offset between −12:00 and +14:00.")
            color: Theme.error
        }
        RowLayout {
            visible: watchTimeZone.busy || watchTimeZone.error.length > 0
            Layout.fillWidth: true
            Caption {
                Layout.fillWidth: true
                text: watchTimeZone.busy ? qsTr("Checking the watch offset…") : watchTimeZone.error
                color: watchTimeZone.busy ? Theme.muted : Theme.error
            }
            AppButton {
                visible: !watchTimeZone.busy
                text: qsTr("Retry")
                onClicked: watchTimeZone.refresh()
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.divider
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            AppButton {
                iconName: "sync"
                text: qsTr("Sync time")
                busy: card.session.timeSyncBusy
                available: card.session.connected
                onClicked: card.session.syncTime()
            }
            Caption {
                Layout.fillWidth: true
                text: card.session.timeSyncBusy ? qsTr("Syncing UTC…")
                    : card.session.timeSyncError || (card.session.timeSynced ? qsTr("UTC synchronized") : qsTr("Sync UTC separately from the time zone."))
                color: card.session.timeSyncError ? Theme.error : Theme.muted
            }
        }
        AppButton {
            iconName: "home"
            text: qsTr("Restore factory components")
            available: card.session.connected
            onClicked: recovery.open()
        }
    }
}
