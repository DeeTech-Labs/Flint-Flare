import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flint.Flare

AppCard {
    id: card
    required property var session
    required property bool offline
    required property bool active
    property var usbPorts: []

    function updatePorts() {
        const previous = usbPorts[ports.currentIndex]
        usbPorts = offline ? [] : session.ports
        const index = previous ? ports.indexOfValue(previous.path) : -1
        const candidate = usbPorts[index]
        // Never let a model reset implicitly select another adapter.
        ports.currentIndex = candidate && candidate.label === previous.label
                && candidate.serial === previous.serial && candidate.vendor === previous.vendor
                && candidate.product === previous.product ? index : -1
    }

    Component.onCompleted: updatePorts()
    Connections {
        target: card.session
        function onPortsChanged() { card.updatePorts() }
    }
    Timer {
        interval: 3000
        repeat: true
        triggeredOnStart: true
        running: card.active && !card.offline && !ports.popup.visible
        onTriggered: card.session.refreshPorts()
    }
    implicitHeight: content.implicitHeight + topPadding + bottomPadding
    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 16
        Label {
            text: qsTr("Connect your watch")
            font.pixelSize: 22
            font.weight: Font.DemiBold
        }
        Caption {
            text: card.session.status
            Layout.fillWidth: true
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 10
            AppComboBox {
                id: ports
                width: 260
                objectName: "usbPortPicker"
                model: card.usbPorts
                textRole: "label"
                valueRole: "path"
                enabled: count > 0 && !card.session.refreshingPorts
                displayText: count === 0 ? qsTr("No USB ports") :
                    currentIndex < 0 ? qsTr("Select USB port") : currentText
                Accessible.name: qsTr("USB port")
            }
            AppButton {
                objectName: "refreshUsbPorts"
                iconName: "sync"
                accessibleName: qsTr("Refresh USB ports")
                available: !card.offline && !card.session.refreshingPorts
                onClicked: card.session.refreshPorts()
            }
            AppButton {
                objectName: "connectUsb"
                iconName: "usb"
                text: "USB"
                available: !card.offline && !card.session.refreshingPorts && !!ports.currentValue
                onClicked: card.session.connectSelectedUsb(card.usbPorts[ports.currentIndex])
            }
            AppButton {
                iconName: "bluetooth"
                objectName: "scanBleButton"
                text: card.session.bleScanning ? qsTr("Cancel scan") : qsTr("Scan Bluetooth")
                available: !card.session.bleActive && !card.session.connecting
                onClicked: card.session.bleScanning ? card.session.cancelBleScan() : card.session.scanBle()
            }
            AppComboBox {
                id: ble
                objectName: "bleSelector"
                width: 260
                model: card.session.bleDevices
                textRole: "label"
                valueRole: "path"
            }
            AppButton {
                iconName: "bluetooth"
                objectName: "connectBleButton"
                text: "BLE"
                available: ble.currentIndex >= 0 && !card.session.bleActive && !card.session.connecting
                onClicked: card.session.connectBle(ble.currentValue)
            }
        }
        RowLayout {
            AppButton {
                iconName: "play"
                text: qsTr("Start simulator")
                onClicked: card.session.startSimulator()
            }
            AppButton {
                iconName: "close"
                objectName: "disconnectButton"
                text: card.session.connecting ? qsTr("Cancel connection") : qsTr("Disconnect")
                available: card.session.connected || card.session.connecting
                onClicked: card.session.disconnectDevice()
            }
        }
        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: Theme.divider
        }
        Label {
            text: qsTr("Trust a new Bluetooth device")
            font.pixelSize: 17
        }
        Caption {
            text: qsTr("Open pairing over USB, compare the code, and confirm on both sides.")
            Layout.fillWidth: true
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 10
            AppButton {
                objectName: "openPairingButton"
                text: qsTr("Open pairing for 60 seconds")
                available: card.session.localTrustChannel
                onClicked: card.session.pairing("open")
            }
            AppTextField {
                id: code
                width: 180
                text: card.session.watchPairingCode
                placeholderText: qsTr("Six-digit code")
                maximumLength: 6
                validator: RegularExpressionValidator {
                    regularExpression: /[0-9]{6}/
                }
            }
            AppButton {
                text: qsTr("Confirm on watch")
                available: card.session.localTrustChannel && code.acceptableInput
                onClicked: card.session.pairing("confirm=" + code.text)
            }
            AppButton {
                text: qsTr("Reject")
                available: card.session.localTrustChannel
                onClicked: card.session.pairing("reject")
            }
        }
    }
}
