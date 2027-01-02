pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flint.Flare

ColumnLayout {
    id: board
    required property var editor
    required property bool pageActive
    readonly property var layers: editor.layers
    readonly property var selection: layers[editor.selected] ?? ({})
    readonly property bool wide: width >= 800
    readonly property int maxZoom: Math.max(1, Math.floor((width - (wide ? 456 : 0)) / 280))
    property int zoom: 0
    readonly property int scaleFactor: Math.min(maxZoom, zoom || (wide ? 2 : 1))
    readonly property bool movable: editor.selected > 0 && !editor.busy
    property bool grid: false
    spacing: 12
    enabled: !editor.busy
    function layerName(index) {
        const item = layers[index]
        if (!item) return ""
        if (!index) return qsTr("Background · locked")
        return item.text || [ "", qsTr("Rectangle"), qsTr("Rounded rectangle"),
            qsTr("Line"), qsTr("Text"), qsTr("Bitmap") ][item.kind]
    }
    function cancelDrag() {
        pointer.dragIndex = -1
        pointer.dx = pointer.dy = 0
    }
    function leavePage() {
        cancelDrag()
        if (editor) editor.finishCoordinate()
    }
    onPageActiveChanged: if (!pageActive) leavePage()
    onVisibleChanged: if (!visible) leavePage()
    Connections {
        target: board.editor
        function onChanged() { board.cancelDrag() }
    }
    onScaleFactorChanged: cancelDrag()
    Flow {
        Layout.fillWidth: true
        Layout.preferredHeight: childrenRect.height
        spacing: 6
        AppComboBox {
            width: 156
            model: board.editor.screens
            currentIndex: board.editor.screen
            Accessible.name: qsTr("Screen")
            onActivated: index => board.editor.select(index, 0)
        }
        AppButton {
            objectName: "studioZoomOut"
            text: "−"
            accessibleName: qsTr("Zoom out")
            available: board.scaleFactor > 1
            onClicked: board.zoom = board.scaleFactor - 1
        }
        Label { text: board.scaleFactor + "×"; color: Theme.text; height: Theme.controlHeight; verticalAlignment: Text.AlignVCenter }
        AppButton {
            objectName: "studioZoomIn"
            text: "+"
            accessibleName: qsTr("Zoom in")
            available: board.scaleFactor < board.maxZoom
            onClicked: board.zoom = board.scaleFactor + 1
        }
        AppButton {
            text: board.grid ? qsTr("Grid on") : qsTr("Grid off")
            onClicked: board.grid = !board.grid
        }
        AppButton { text: qsTr("Undo"); available: board.editor.canUndo; onClicked: board.editor.undo() }
        AppButton { text: qsTr("Redo"); available: board.editor.canRedo; onClicked: board.editor.redo() }
        AppButton {
            objectName: "studioSave"
            text: qsTr("Save project")
            iconName: "save"
            primary: true
            available: board.editor.dirty && !board.editor.invalidInput
            onClicked: board.editor.save()
        }
    }
    GridLayout {
        Layout.fillWidth: true
        Layout.maximumWidth: board.wide ? panel.implicitWidth + 492 : Infinity
        Layout.alignment: Qt.AlignHCenter
        columnSpacing: 16
        rowSpacing: 14
        ColumnLayout {
            Layout.row: board.wide ? 0 : 2
            Layout.column: 0
            Layout.preferredWidth: 200
            Layout.maximumWidth: board.wide ? 220 : Infinity
            Layout.minimumWidth: 0
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            Label { text: qsTr("Layers"); color: Theme.text; font.weight: Font.DemiBold }
            Repeater {
                model: board.layers.length
                delegate: ItemDelegate {
                    id: row
                    required property int index
                    objectName: "studioLayer-" + index
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredWidth: 180
                    implicitHeight: Theme.controlHeight
                    text: board.layerName(index)
                    highlighted: board.editor.selected === index
                    Accessible.selected: highlighted
                    contentItem: Text {
                        text: row.text
                        color: Theme.text
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: 8
                        color: row.highlighted ? Theme.metric : row.hovered ? Theme.buttonHover : "transparent"
                        border.color: row.visualFocus ? Theme.accent : "transparent"
                    }
                    onClicked: {
                        board.editor.select(board.editor.screen, index)
                        panel.forceActiveFocus()
                    }
                }
            }
        }
        Item {
            id: panel
            objectName: "studioPanel"
            Layout.row: 0
            Layout.column: board.wide ? 1 : 0
            Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
            implicitWidth: 280 * board.scaleFactor
            implicitHeight: 240 * board.scaleFactor
            clip: true
            activeFocusOnTab: true
            Accessible.role: Accessible.Canvas
            Accessible.name: qsTr("Screen layout")
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Escape) {
                    board.cancelDrag()
                    event.accepted = true
                    return
                }
                if (!board.movable || pointer.pressed) return
                const step = event.modifiers & Qt.ShiftModifier ? 8 : 1
                const dx = event.key === Qt.Key_Left ? -step : event.key === Qt.Key_Right ? step : 0
                const dy = event.key === Qt.Key_Up ? -step : event.key === Qt.Key_Down ? step : 0
                if (dx || dy) {
                    board.editor.moveLayer(board.selection.x + dx, board.selection.y + dy)
                    event.accepted = true
                }
            }
            Image {
                anchors.fill: parent
                source: board.editor.image
                cache: false
                smooth: false
            }
            Canvas {
                anchors.fill: parent
                readonly property bool grid: board.grid
                readonly property color surface: Theme.surface
                onGridChanged: requestPaint()
                onSurfaceChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    const s = width / 280
                    if (grid) {
                        ctx.strokeStyle = "#55ffffff"
                        ctx.beginPath()
                        for (let x = 8; x < 280; x += 8) { ctx.moveTo(x*s,0); ctx.lineTo(x*s,height) }
                        for (let y = 8; y < 240; y += 8) { ctx.moveTo(0,y*s); ctx.lineTo(width,y*s) }
                        ctx.stroke()
                        ctx.beginPath()
                        ctx.roundedRect(3*s, 3*s, 274*s, 234*s, 40*s, 40*s)
                        ctx.stroke()
                    }
                    ctx.fillStyle = surface
                    for (let i = 0; i < 4; ++i) {
                        ctx.save()
                        ctx.translate(i % 2 ? width : 0, i >= 2 ? height : 0)
                        ctx.scale(i % 2 ? -s : s, i >= 2 ? -s : s)
                        ctx.beginPath()
                        ctx.moveTo(0,0)
                        ctx.lineTo(43,0)
                        ctx.arc(43,43,43,-Math.PI/2,-Math.PI,true)
                        ctx.closePath()
                        ctx.fill()
                        ctx.restore()
                    }
                }
            }
            Rectangle {
                visible: board.movable
                x: ((board.selection.left ?? 0) + pointer.dx) * board.scaleFactor
                y: ((board.selection.top ?? 0) + pointer.dy) * board.scaleFactor
                width: (board.selection.width ?? 0) * board.scaleFactor
                height: (board.selection.height ?? 0) * board.scaleFactor
                color: "transparent"
                border.width: 2
                border.color: "#63ceff"
            }
            Rectangle {
                objectName: "studioFocusRing"
                anchors.fill: parent
                radius: 43 * board.scaleFactor
                color: "transparent"
                border.color: Theme.accent
                border.width: 3
                visible: panel.activeFocus
            }
            MouseArea {
                id: pointer
                anchors.fill: parent
                preventStealing: true
                property int dragIndex: -1
                property point origin
                property int dx: 0
                property int dy: 0
                onPressed: mouse => {
                    const x = mouse.x / board.scaleFactor, y = mouse.y / board.scaleFactor
                    const cx = Math.max(43-x, x-237, 0), cy = Math.max(43-y, y-197, 0)
                    if (cx*cx + cy*cy <= 43*43) {
                        for (let i = board.layers.length - 1; i > 0; --i) {
                            const b = board.layers[i]
                            if (x >= b.left && x < b.left+b.width && y >= b.top && y < b.top+b.height) {
                                panel.forceActiveFocus()
                                board.editor.select(board.editor.screen, i)
                                origin = Qt.point(mouse.x,mouse.y)
                                dragIndex = i
                                return
                            }
                        }
                    }
                    mouse.accepted = false
                }
                function updatePosition(mouse) {
                    if (dragIndex < 0) return
                    dx = Math.round((mouse.x-origin.x)/board.scaleFactor)
                    dy = Math.round((mouse.y-origin.y)/board.scaleFactor)
                }
                onPositionChanged: mouse => updatePosition(mouse)
                onReleased: mouse => {
                    updatePosition(mouse)
                    if (dragIndex > 0 && dragIndex === board.editor.selected)
                        board.editor.moveLayer(board.selection.x + dx, board.selection.y + dy)
                    board.cancelDrag()
                }
                onCanceled: board.cancelDrag()
            }
        }
        ColumnLayout {
            Layout.row: board.wide ? 0 : 1
            Layout.column: board.wide ? 2 : 0
            Layout.alignment: Qt.AlignTop
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredWidth: 220
            Layout.maximumWidth: board.wide ? 240 : Infinity
            Label { text: qsTr("Position in pixels"); color: Theme.text; font.weight: Font.DemiBold }
            RowLayout {
                Layout.fillWidth: true
                Repeater {
                    model: ["x","y"]
                    delegate: ColumnLayout {
                        id: axis
                        required property string modelData
                        Layout.minimumWidth: 0
                        Layout.fillWidth: true
                        Caption { text: axis.modelData.toUpperCase() }
                        AppTextField {
                            objectName: "studio-" + axis.modelData
                            Layout.minimumWidth: 0
                            Layout.fillWidth: true
                            enabled: board.movable
                            Accessible.name: axis.modelData.toUpperCase()
                            validator: IntValidator { bottom: -320; top: 640; locale: "C" }
                            text: String(board.selection[axis.modelData] ?? 0)
                            onTextEdited: board.editor.stageCoordinate(axis.modelData === "x", text)
                            onEditingFinished: board.editor.finishCoordinate()
                            onActiveFocusChanged: {
                                if (!activeFocus) {
                                    board.editor.finishCoordinate()
                                    text = Qt.binding(() => String(board.selection[axis.modelData] ?? 0))
                                }
                            }
                        }
                    }
                }
            }
            Caption {
                Layout.fillWidth: true
                visible: board.editor.invalidInput
                color: Theme.error
                text: qsTr("Enter an integer from −320 to 640.")
            }
            Caption {
                Layout.fillWidth: true
                text: qsTr("Drag a layer or use the arrow keys. Hold Shift for 8 px. Esc cancels a drag.")
            }
            Caption {
                Layout.fillWidth: true
                text: board.editor.dirty ? qsTr("Unsaved changes") : qsTr("Saved")
            }
        }
    }
    Shortcut {
        sequences: [StandardKey.Undo]
        enabled: board.visible && board.pageActive && !board.editor.busy
        onActivated: {
            board.cancelDrag()
            board.editor.undo()
        }
    }
    Shortcut {
        sequence: "Ctrl+Shift+Z"
        enabled: board.visible && board.pageActive && !board.editor.busy
        onActivated: {
            board.cancelDrag()
            board.editor.redo()
        }
    }
    Shortcut { sequences: [StandardKey.Save]; enabled: board.visible && board.pageActive && !board.editor.busy; onActivated: board.editor.save() }
}
