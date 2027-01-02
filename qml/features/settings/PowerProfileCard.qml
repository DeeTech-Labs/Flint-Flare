import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flint.Flare

AppCard {
    id: card
    objectName: "powerProfileCard"
    required property var controller
    readonly property var labels: [qsTr("Balanced"), qsTr("Performance"), qsTr("Economy"), qsTr("Watch only"), qsTr("Night")]
    readonly property var descriptions: [
        qsTr("Default profile for everyday use."),
        qsTr("Shortens the time between frames in menus, lists and the splash screen. Respects reduced motion."),
        qsTr("Caps brightness at 40%."),
        qsTr("Caps brightness at 20% and switches to the factory clock. Apps are restricted. Open Quick Settings to leave this profile."),
        qsTr("Caps brightness at 10% and silences app sounds. System alarms and the timer follow the watch’s mute setting.")
    ]
    readonly property int confirmed: controller.powerProfiles.indexOf(controller.settings.power_profile || "")
    property int selected: -1
    readonly property int choice: selected < 0 ? confirmed : selected
    onControllerChanged: selected = -1
    onConfirmedChanged: selected = -1
    Component.onCompleted: controller.refreshSettings()

    Layout.fillWidth: true
    implicitHeight: content.implicitHeight + topPadding + bottomPadding
    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 10
        RowLayout {
            AppIcon {
                name: "settings"
                width: 22
                height: 22
                tint: Theme.accent
            }
            Label {
                text: qsTr("Power profile")
                font.pixelSize: 21
                font.weight: Font.DemiBold
            }
        }
        Caption {
            Layout.fillWidth: true
            text: card.confirmed >= 0 ? qsTr("Active on watch: %1").arg(card.labels[card.confirmed])
                : card.controller.settingsBusy ? qsTr("Reading watch settings…") : qsTr("Power profile unavailable on this watch.")
        }
        AppComboBox {
            id: picker
            objectName: "powerProfilePicker"
            Layout.fillWidth: true
            visible: card.confirmed >= 0
            enabled: visible && !card.controller.settingsBusy
            Accessible.name: qsTr("Power profile")
            Accessible.description: description.text
            model: card.labels
            currentIndex: card.choice
            onActivated: index => card.selected = index
        }
        Caption {
            id: description
            Layout.fillWidth: true
            visible: card.confirmed >= 0
            text: card.choice < 0 ? "" : card.choice < 2 ? card.descriptions[card.choice]
                : card.descriptions[card.choice] + " " + qsTr("Background services pause. System animations and factory clock seconds are off.")
        }
        Caption {
            Layout.fillWidth: true
            visible: card.confirmed >= 0
            text: qsTr("Switching profiles preserves your personal settings.")
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 8
            AppButton {
                objectName: "applyPowerProfile"
                visible: card.confirmed >= 0
                available: visible && !card.controller.settingsBusy && card.choice !== card.confirmed
                iconName: "check"
                text: qsTr("Apply profile")
                onClicked: card.controller.setSetting("power_profile", card.controller.powerProfiles[card.choice])
            }
            AppButton {
                available: !card.controller.settingsBusy
                objectName: "refreshPowerProfile"
                iconName: "sync"
                text: qsTr("Refresh settings")
                onClicked: {
                    card.selected = -1
                    card.controller.refreshSettings()
                }
            }
        }
        Caption {
            Layout.fillWidth: true
            visible: text.length > 0
            text: card.controller.settingsMessage
        }
    }
}
