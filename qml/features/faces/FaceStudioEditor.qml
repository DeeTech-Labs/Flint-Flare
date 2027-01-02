import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs
import Flint.Flare

AppCard {
    id: card
    property bool pageActive: true
    implicitHeight: content.implicitHeight + topPadding + bottomPadding
    StudioLeaveDialog { id: leave }
    FileDialog {
        id: project
        title: qsTr("Select Ignite project")
        nameFilters: ["JSON (*.json)"]
        onAccepted: studio.project = selectedFile
    }
    FileDialog {
        id: output
        title: qsTr("Save Ignite")
        fileMode: FileDialog.SaveFile
        nameFilters: ["Ignite (*.ignit)"]
        defaultSuffix: "ignit"
        onAccepted: studio.build(studio.project, selectedFile)
    }
    ColumnLayout {
        id: content
        width: parent.width
        spacing: 14
        RowLayout {
            AppIcon {
                name: "edit"
                width: 22
                height: 22
                tint: Theme.accent
            }
            Label {
                text: "Ignite Studio"
                color: Theme.text
                font.pixelSize: 21
                font.weight: Font.DemiBold
            }
        }
        Caption {
            visible: !studio.canvas.active
            text: qsTr("Compile a JSON project with its own screens, images, font subsets and data into a binary Ignite.")
            Layout.fillWidth: true
        }
        Caption {
            visible: !studio.canvas.active
            text: qsTr("Font and image compilation requires Python and Pillow.")
            Layout.fillWidth: true
        }
        Caption {
            text: studio.project.toString()
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            maximumLineCount: 1
            wrapMode: Text.NoWrap
            Layout.fillWidth: true
        }
        Flow {
            Layout.minimumWidth: 0
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 10
            AppButton {
                iconName: "search"
                text: qsTr("Choose project")
                available: !studio.canvas.busy && !studio.busy
                onClicked: leave.request(() => project.open())
            }
            AppButton {
                objectName: "studioEdit"
                text: studio.canvas.active ? qsTr("Close canvas") : qsTr("Edit layout")
                iconName: "edit"
                busy: studio.canvas.busy
                available: !studio.busy && studio.project.toString().length > 0
                onClicked: {
                    if (studio.canvas.active) leave.request(() => {})
                    else studio.edit()
                }
            }
            AppButton {
                iconName: "check"
                text: qsTr("Build Ignite")
                primary: !studio.canvas.active
                busy: studio.busy
                available: !studio.canvas.busy && studio.project.toString().length > 0
                onClicked: leave.request(() => output.open())
            }
            AppButton {
                iconName: "save"
                visible: !studio.canvas.active
                text: qsTr("Install build")
                available: client.packageBudgetKnown && !hub.busy && !studio.busy && studio.output.toString().length > 0
                onClicked: hub.install(studio.output)
            }
        }
        Caption {
            visible: text.length > 0
            textFormat: Text.PlainText
            text: studio.canvas.error || studio.message
            Layout.fillWidth: true
        }
        Loader {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            active: studio.canvas.active
            visible: active
            sourceComponent: StudioBoard { editor: studio.canvas; pageActive: card.pageActive }
        }
    }
}
