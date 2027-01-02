import QtQuick
import QtQuick.Controls.Basic
import Flint.Flare

SwipeView {
    id: pages
    required property var session
    Item {
        id: page
        Item {
            id: viewport
            objectName: "previewViewport"
            clip: true
            width: page.width
            height: page.height - y
            WatchPreview {
                session: pages.session
                y: -viewport.y
                width: page.width
                height: page.height
            }
        }
    }
    Item {}
}
