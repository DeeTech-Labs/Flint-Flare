import QtQuick
import QtQuick.Layouts
import Flint.Flare

Caption {
    required property var session
    required property string timeSource
    required property string busyText
    required property string syncedText
    property string idleText: ""
    property color normalColor: Theme.muted

    Layout.fillWidth: true
    textFormat: Text.PlainText
    Accessible.role: Accessible.StaticText
    Accessible.name: text
    color: !session.timeSyncBusy && session.timeSyncError ? Theme.error : normalColor
    text: {
        if (session.timeSyncBusy) return busyText
        const manual = timeSource === "manual" ? qsTr("Time set manually on the watch") : ""
        if (session.timeSyncError) {
            const attempt = qsTr("Last sync attempt — %1").arg(session.timeSyncError)
            return manual ? manual + "\n" + attempt : attempt
        }
        if (manual) return manual
        return session.timeSynced && timeSource === "companion" ? syncedText : idleText
    }
}
