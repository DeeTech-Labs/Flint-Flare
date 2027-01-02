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
            Accessible.name: parent.title + " " + text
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
                if (card.diagnostics.busy) return qsTr("Reading snapshot…")
                if (card.diagnostics.failed) return qsTr("Snapshot failed. %1").arg(card.diagnostics.errorText())
                if (card.session.simulated) {
                    if (!card.ready) return qsTr("Simulator. Read the available counters on demand.")
                    return card.hasCounters ? qsTr("Simulator snapshot.") : qsTr("The simulator reported no hardware counters.")
                }
                if (!card.ready) return qsTr("Read the watch counters on demand.")
                return qsTr("Watch snapshot. Read again to update.")
            }
        }
        Caption {
            objectName: "partialSnapshot"
            visible: card.sample.truncated === true
            Layout.fillWidth: true
            text: qsTr("Partial snapshot. Some fields may be missing.")
        }
        Caption {
            visible: card.ready && !card.hasCounters && !card.session.simulated && !card.sample.truncated
            Layout.fillWidth: true
            text: qsTr("The watch reported no memory or USB counters.")
        }
        Repeater {
            model: card.hasCounters ? [
                { title: qsTr("Internal heap (bytes)"), prefix: "internal" },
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
                    Counter { field: memory.modelData.prefix + "_free_bytes"; title: qsTr("Free") }
                    Counter { field: memory.modelData.prefix + "_largest_bytes"; title: qsTr("Largest free block") }
                    Counter { field: memory.modelData.prefix + "_minimum_bytes"; title: qsTr("Minimum free") }
                }
            }
        }
        Label {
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
            Counter { field: "usb_rx_bytes"; title: qsTr("Received (bytes)") }
            Counter { field: "usb_tx_bytes"; title: qsTr("Sent (bytes)") }
            Counter { field: "usb_tx_errors"; title: qsTr("Transmission errors") }
            Counter { field: "usb_disconnects"; title: qsTr("Disconnects") }
        }
    }
}
