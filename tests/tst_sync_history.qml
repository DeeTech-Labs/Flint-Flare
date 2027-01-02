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
        property bool simulated: true
        property var info: ({ profile: "flint_spark" })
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
        function refreshHistory() {
            ++reads
            timeSource = ""
        }
        function normalizedOffset(value) { return value }
    }

    Component {
        id: controls
        WatchControls { session: watch; zone: watch }
    }

    Component {
        id: overview
        DeviceHero {
            session: watch
            presentation: watch
            frameVisible: false
            timeSource: watch.timeSource
            height: implicitHeight
        }
    }

    function test_history_data() {
        return [{tag: "narrow", width: 490}, {tag: "wide", width: 1150}]
    }

    function test_history(data) {
        watch.timeSyncError = ""
        watch.timeSynced = false
        watch.timeSyncBusy = false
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
        const hero = createTemporaryObject(overview, test, { width: data.width })
        verify(hero)
        const summary = findChild(hero, "timeSyncFeedback")
        const feedback = findChild(card, "utcFeedback")
        watch.timeSynced = true
        watch.timeSource = "companion"
        compare(feedback.text, "UTC synchronized")
        compare(summary.text, "Time synchronized")
        card.pageActive = false
        compare(watch.reads, reads + 1)
        card.pageActive = true
        compare(watch.reads, reads + 2)
        verify(feedback.text !== "UTC synchronized")
        verify(!summary.visible)
        watch.timeSource = "manual"
        compare(feedback.text, "Time set manually on the watch")
        compare(summary.text, feedback.text)
        tryVerify(() => summary.visible && summary.width > 0 && summary.contentWidth <= summary.width)
        compare(history.text, "Last confirmed sync: " + watch.lastSync)
        verify(!warning.visible)
        watch.timeSynced = false
        watch.timeSyncError = "RTC unconfirmed"
        const both = "Time set manually on the watch\nLast sync attempt — RTC unconfirmed"
        compare(feedback.text, both)
        compare(summary.text, both)
        compare(feedback.Accessible.name, both)
        compare(summary.Accessible.name, both)
        tryVerify(() => feedback.contentWidth <= feedback.width && summary.contentWidth <= summary.width)
        compare(history.text, "Last confirmed sync: " + watch.lastSync)
        watch.timeSyncBusy = true
        verify(!feedback.text.includes("RTC") && !summary.text.includes("RTC"))
        watch.timeSyncBusy = false
        watch.timeSource = "rtc"
        compare(feedback.text, "Last sync attempt — RTC unconfirmed")
        compare(summary.text, feedback.text)
        watch.timeSyncError = ""
        verify(!warning.visible)
        watch.lastSync = ""
        watch.timeSource = ""
        compare(history.text, "Last confirmed sync unknown")
        verify(!warning.visible)
    }
}
