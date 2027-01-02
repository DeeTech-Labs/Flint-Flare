import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flint.Flare

Dialog {
    id: prompt
    objectName: "studioLeave"
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(440, parent ? parent.width - 32 : 440)
    title: qsTr("Save changes to the project?")
    property var continuation: null
    property bool saving: false
    function request(action) {
        if (studio.canvas.busy) return
        if (!studio.canvas.dirty) {
            studio.canvas.close()
            action()
            return
        }
        continuation = action
        open()
    }
    function proceed() {
        const action = continuation
        continuation = null
        close()
        studio.canvas.close()
        action()
    }
    closePolicy: saving ? Popup.NoAutoClose : Popup.CloseOnEscape
    Connections {
        target: studio.canvas
        function onChanged() {
            if (!prompt.saving || studio.canvas.busy) return
            prompt.saving = false
            if (!studio.canvas.dirty) prompt.proceed()
        }
    }
    contentItem: ColumnLayout {
        Label {
            Layout.fillWidth: true
            text: studio.canvas.error
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            visible: text.length > 0
        }
        RowLayout {
            enabled: !prompt.saving
            AppButton { objectName: "studioCancelChoice"; text: qsTr("Cancel"); onClicked: prompt.reject() }
            AppButton { objectName: "studioDiscardChoice"; text: qsTr("Discard"); onClicked: prompt.proceed() }
            AppButton {
                objectName: "studioSaveChoice"; text: qsTr("Save")
                primary: true
                onClicked: {
                    prompt.saving = true
                    studio.canvas.save()
                }
            }
        }
    }
}
