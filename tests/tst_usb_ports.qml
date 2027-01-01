import QtQuick
import QtTest
import Flint.Flare

TestCase {
    name: "UsbPortPicker"
    when: windowShown
    width: 700
    height: 560
    readonly property var first: ({ path: "port-a", label: "USB A", serial: "a" })
    readonly property var second: ({ path: "port-b", label: "USB B", serial: "b" })

    QtObject {
        id: mock
        property var ports: []
        property bool refreshingPorts: false
        property int requests: 0
        property string status: "Connected"
        property bool connected: true
        property bool connecting: false
        property bool bleActive: false
        property bool bleScanning: false
        property var bleDevices: []
        property bool localTrustChannel: false
        property string watchPairingCode: ""
        property string requested: ""
        function refreshPorts() {
            if (!refreshingPorts) {
                ++requests
                refreshingPorts = true
            }
        }
        function complete(snapshot) {
            ports = snapshot
            refreshingPorts = false
        }
        function connectSelectedUsb(port) { requested = port.path }
    }

    Component {
        id: fixture
        ConnectionCard { width: 700; session: mock; offline: false; active: true }
    }

    function init() {
        mock.complete([])
        mock.requests = 0
        mock.requested = ""
    }

    function test_refresh() {
        const card = createTemporaryObject(fixture, this)
        const picker = findChild(card, "usbPortPicker")
        const refresh = findChild(card, "refreshUsbPorts")
        const connect = findChild(card, "connectUsb")
        tryCompare(mock, "requests", 1)
        mock.complete([first, second])
        compare(picker.count, 2)
        compare(picker.currentIndex, -1)
        verify(!connect.enabled)
        verify(refresh.accessibleName.length > 0)
        picker.currentIndex = 1
        refresh.clicked()
        verify(!refresh.enabled && !connect.enabled)
        compare(picker.currentIndex, 1)
        mock.complete([second, first])
        compare(picker.currentValue, second.path)
        compare(picker.currentIndex, 0)
        compare(mock.requested, "")
        verify(mock.connected)
        refresh.clicked()
        mock.complete([first])
        compare(picker.currentIndex, -1)
        compare(picker.displayText, "Select USB port")
        verify(!connect.enabled)
        picker.currentIndex = 0
        refresh.clicked()
        mock.complete([{path: first.path, label: first.label, serial: "other"}])
        compare(picker.currentIndex, -1)
        verify(!connect.enabled)
        refresh.clicked()
        mock.complete([])
        compare(picker.count, 0)
        compare(picker.displayText, "No USB ports")
        verify(!picker.enabled)
        verify(refresh.enabled)
        verify(!connect.enabled)
        refresh.clicked()
        mock.complete([first])
        compare(picker.currentIndex, -1)
        picker.currentIndex = 0
        verify(connect.enabled)
        connect.clicked()
        compare(mock.requested, first.path)
    }

    function test_offline() {
        mock.ports = [first]
        const card = createTemporaryObject(fixture, this, { offline: true })
        waitForRendering(card)
        compare(mock.requests, 0)
        compare(findChild(card, "usbPortPicker").count, 0)
        verify(!findChild(card, "refreshUsbPorts").enabled)
        verify(!findChild(card, "connectUsb").enabled)
    }

    function test_inactive() {
        const card = createTemporaryObject(fixture, this, { active: false })
        waitForRendering(card)
        compare(mock.requests, 0)
        card.active = true
        tryCompare(mock, "requests", 1)
    }
}
