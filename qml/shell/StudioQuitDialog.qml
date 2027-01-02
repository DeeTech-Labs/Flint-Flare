import QtQuick
import Flint.Flare

StudioLeaveDialog {
    id: prompt
    required property Window owner
    property bool waitingForCanvas: false

    function requestQuit() {
        if (visible || saving) return
        waitingForCanvas = studio.canvas.busy
        if (waitingForCanvas) return
        // Dock Quit can arrive before the focused coordinate field loses focus.
        studio.canvas.finishCoordinate()
        request(() => Qt.quit())
    }

    Connections {
        target: backgroundAgent
        function onQuitRequested() {
            if (prompt.owner.visibility === Window.Minimized) prompt.owner.showNormal()
            else if (!prompt.owner.visible) prompt.owner.show()
            prompt.owner.raise()
            prompt.owner.requestActivate()
            prompt.requestQuit()
        }
    }
    Connections {
        target: studio.canvas
        function onChanged() {
            if (prompt.waitingForCanvas && !studio.canvas.busy) prompt.requestQuit()
        }
    }
    Connections {
        target: prompt.owner
        function onClosing(close) {
            if (backgroundAgent.enabled) {
                close.accepted = false
                prompt.owner.hide()
            } else if (studio.canvas.dirty || studio.canvas.busy) {
                close.accepted = false
                prompt.requestQuit()
            }
        }
    }
}
