import QtQuick
import QtQuick.Controls.Basic
import Flint.Flare

SwipeView {
    id: pages
    required property var session
    WatchPreview { session: pages.session }
    Item {}
}
