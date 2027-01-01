import QtQuick
import QtTest
import Flint.Flare

TestCase {
    name: "UsbPortPicker"
    when: windowShown
    width: 700
    height: 560
    readonly property var first: ({ path: "port-a", label: "USB A" })
    readonly property var second: ({ path: "port-b", label: "USB B" })

    QtObject {
        id: mock
        property var ports: []
        property string status: "Connected"
        property bool connected: true
        property var bleDevices: []
        property bool localTrustChannel: false
        property string watchPairingCode: ""
        property string requested: ""
        function connectUsb(path) { requested = path }
    }

    Component {
        id: fixture
        ConnectionCard { width: 700; session: mock; offline: false }
    }

    function test_refresh() {
        mock.ports = [first, second]
        const card = createTemporaryObject(fixture, this)
        const picker = findChild(card, "usbPortPicker")
        const refresh = findChild(card, "refreshUsbPorts")
        const connect = findChild(card, "connectUsb")
        compare(picker.count, 2)
        compare(picker.currentIndex, -1)
        verify(!connect.enabled)
        verify(refresh.accessibleName.length > 0)
        picker.currentIndex = 1
        mock.ports = [second, first]
        compare(picker.currentIndex, 1)
        refresh.clicked()
        compare(picker.currentValue, second.path)
        compare(picker.currentIndex, 0)
        compare(mock.requested, "")
        verify(mock.connected)
        mock.ports = [first]
        connect.clicked()
        compare(mock.requested, "")
        compare(picker.currentIndex, -1)
        compare(picker.displayText, "Select USB port")
        verify(!connect.enabled)
        mock.ports = []
        refresh.clicked()
        compare(picker.count, 0)
        compare(picker.displayText, "No USB ports")
        verify(!picker.enabled)
        verify(refresh.enabled)
        verify(!connect.enabled)
        mock.ports = [first]
        refresh.clicked()
        compare(picker.currentIndex, -1)
        picker.currentIndex = 0
        verify(connect.enabled)
        connect.clicked()
        compare(mock.requested, first.path)
    }

    function test_offline() {
        mock.ports = [first]
        const card = createTemporaryObject(fixture, this, { offline: true })
        compare(findChild(card, "usbPortPicker").count, 0)
        verify(!findChild(card, "refreshUsbPorts").enabled)
        verify(!findChild(card, "connectUsb").enabled)
    }
}
