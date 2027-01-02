pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flint.Flare

AppCard {
    id: card
    required property var session
    required property var diagnostics
    readonly property var sample: diagnostics.snapshot
    readonly property bool ready: sample.truncated !== undefined
    readonly property bool hasCounters: ready && Object.keys(sample).length > 1
    implicitHeight: content.implicitHeight + topPadding + bottomPadding

    component Counter: ColumnLayout {
        required property string group
        required property string field
        required property string title
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.preferredWidth: 1
        Layout.alignment: Qt.AlignTop
        spacing: 2
        Caption {
            Layout.fillWidth: true
            text: parent.title
        }
        Label {
            objectName: "counter-" + parent.field
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: card.sample[parent.field] === undefined ? Theme.muted : Theme.text
            text: card.sample[parent.field] ?? (card.sample.truncated
                ? qsTr("Missing from partial snapshot") : qsTr("Not reported"))
            Accessible.name: parent.group + ", " + parent.title + ", " + text
        }
    }

    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 12
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Memory and USB")
                color: Theme.text
                font.pixelSize: 20
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
            }
            AppButton {
                objectName: "snapshotRefresh"
                text: qsTr("Read snapshot")
                iconName: "sync"
                available: card.session.connected
                busy: card.diagnostics.busy
                onClicked: card.diagnostics.refresh()
            }
        }
        Caption {
            objectName: "snapshotStatus"
            Layout.fillWidth: true
            color: card.diagnostics.failed ? Theme.error : Theme.muted
            text: {
                const language = localization.language
                if (!card.session.connected) return qsTr("Connect a watch to read its counters.")
                const source = card.session.simulated ? qsTr("Simulator") : qsTr("Watch")
                if (card.diagnostics.busy) return qsTr("%1 · Reading snapshot…").arg(source)
                if (card.diagnostics.failed)
                    return qsTr("%1 · Snapshot failed. %2").arg(source).arg(card.diagnostics.errorText())
                if (!card.ready) return qsTr("%1 · Read counters on demand.").arg(source)
                if (!card.hasCounters && !card.sample.truncated)
                    return qsTr("%1 · No hardware counters reported.").arg(source)
                return qsTr("%1 · Read again to update.").arg(source)
            }
        }
        Caption {
            objectName: "partialSnapshot"
            visible: card.sample.truncated === true
            Layout.fillWidth: true
            text: qsTr("Partial snapshot. Some fields may be missing.")
        }
        Repeater {
            model: card.hasCounters ? [
                { title: qsTr("On-chip RAM (bytes)"), prefix: "internal" },
                { title: qsTr("PSRAM (bytes)"), prefix: "psram" }
            ] : []
            delegate: ColumnLayout {
                id: memory
                required property var modelData
                Layout.fillWidth: true
                Label {
                    text: memory.modelData.title
                    font.weight: Font.DemiBold
                    color: Theme.text
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: content.width >= 560 ? 3 : 1
                    columnSpacing: 14
                    rowSpacing: 8
                    Counter { group: memory.modelData.title; field: memory.modelData.prefix + "_free_bytes"; title: qsTr("Free") }
                    Counter { group: memory.modelData.title; field: memory.modelData.prefix + "_largest_bytes"; title: qsTr("Largest free block") }
                    Counter { group: memory.modelData.title; field: memory.modelData.prefix + "_minimum_bytes"; title: qsTr("Minimum free") }
                }
            }
        }
        Label {
            id: usbTitle
            visible: card.hasCounters
            text: qsTr("USB")
            font.weight: Font.DemiBold
            color: Theme.text
        }
        GridLayout {
            visible: card.hasCounters
            Layout.fillWidth: true
            columns: content.width >= 420 ? 2 : 1
            columnSpacing: 14
            rowSpacing: 8
            Counter { group: usbTitle.text; field: "usb_rx_bytes"; title: qsTr("Received (bytes)") }
            Counter { group: usbTitle.text; field: "usb_tx_bytes"; title: qsTr("Sent (bytes)") }
            Counter { group: usbTitle.text; field: "usb_tx_errors"; title: qsTr("Transmission errors") }
            Counter { group: usbTitle.text; field: "usb_disconnects"; title: qsTr("Disconnects") }
        }
    }
}
