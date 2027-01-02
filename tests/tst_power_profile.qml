import QtQuick
import QtTest
import Flint.Flare

TestCase {
    name: "PowerProfileCard"
    when: windowShown
    visible: true
    width: 540
    height: 500

    QtObject {
        id: settings
        readonly property var powerProfiles: ["balanced", "performance", "economy", "watch_only", "night"]
        property var settings: ({})
        property bool settingsBusy: false
        property string settingsMessage: ""
        function refreshSettings() {}
    }
    Component {
        id: panel
        PowerProfileCard { width: 500; controller: settings }
    }
    function test_availabilityAndSelection() {
        settings.settings = {power_profile: "balanced"}
        const card = createTemporaryObject(panel, this)
        verify(card !== null)
        const picker = findChild(card, "powerProfilePicker")
        const apply = findChild(card, "applyPowerProfile")
        compare(apply.iconName, "check")
        compare(findChild(card, "refreshPowerProfile").iconName, "sync")
        const labels = ["Balanced", "Performance", "Economy", "Watch only", "Night"]
        compare(picker.count, labels.length)
        for (let i = 0; i < labels.length; ++i)
            compare(picker.textAt(i), labels[i])
        compare(picker.Accessible.name, "Power profile")
        picker.activated(4)
        compare(card.choice, 4)
        verify(apply.enabled)
        settings.settingsBusy = true
        verify(!picker.enabled && !apply.enabled)
        compare(card.confirmed, 0)
        settings.settingsBusy = false
        // A failed read clears the snapshot. Reconnecting to another balanced watch
        // must not bring back the unsubmitted Night choice.
        settings.settings = {}
        verify(!picker.visible && !apply.visible)
        compare(card.selected, -1)
        settings.settings = {power_profile: "balanced"}
        compare(picker.currentIndex, 0)
        verify(!apply.enabled)
        settings.settings = {power_profile: "unrecognized"}
        verify(!picker.visible && !apply.visible)
    }
}
