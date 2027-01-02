import QtQuick
import QtTest
import Flint.Flare

TestCase {
    id: test
    name: "SyncHistory"
    when: windowShown
    visible: true
    width: 1320
    height: 880

    QtObject {
        id: watch
        signal disconnected()
        property bool connected: true
        property bool timeSyncBusy: false
        property string timeSyncError: ""
        property bool timeSynced: false
        property bool busy: false
        property string error: ""
        property bool followComputer: true
        property string computerOffset: "+05:45"
        property string watchOffset: "+05:45"
        property string timeSource: ""
        property string lastSync: ""
        property int reads: 0
        function refresh() { ++reads }
        function normalizedOffset(value) { return value }
    }

    Component {
        id: controls
        WatchControls { session: watch; zone: watch }
    }

    function test_history_data() {
        return [{tag: "narrow", width: 490}, {tag: "wide", width: 1150}]
    }

    function test_history(data) {
        watch.timeSource = "unset"
        watch.lastSync = ""
        const reads = watch.reads
        const card = createTemporaryObject(controls, test, { width: data.width })
        verify(card)
        compare(watch.reads, reads + 1)
        const history = findChild(card, "lastWatchSync")
        const warning = findChild(card, "watchTimeWarning")
        compare(history.text, "Last confirmed sync unknown")
        verify(warning.visible && warning.text.includes("not set"))
        watch.lastSync = "11/14/2023 06:43:20 PM UTC-03:30"
        watch.timeSource = "checkpoint"
        compare(history.text, "Last confirmed sync: " + watch.lastSync)
        compare(history.Accessible.name, history.text)
        verify(warning.visible && warning.text.includes("restored"))
        tryVerify(() => history.width > 0 && warning.width > 0)
        verify(history.contentWidth <= history.width && warning.contentWidth <= warning.width)
        verify(history.y + history.height <= warning.y)
        watch.timeSource = "rtc"
        verify(!warning.visible)
        watch.lastSync = ""
        watch.timeSource = ""
        compare(history.text, "Last confirmed sync unknown")
        verify(!warning.visible)
    }
}
