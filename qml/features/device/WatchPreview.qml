pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs
import Flint.Flare

MetalSurface {
    id: card
    required property var session
    property bool compact: false
    property bool frameVisible: true
    property int zoom: 0
    objectName: compact ? "overviewPreview" : "watchPreview"
    implicitHeight: Math.max(compact ? 250 : 410, content.implicitHeight + 32)
    Layout.preferredHeight: compact ? implicitHeight
        : Math.max(content.implicitHeight + 32, 400 + (metrics.active ? metrics.implicitHeight + content.spacing : 0))
    implicitWidth: 300
    tone: Theme.surface
    subtle: true
    raised: false
    radius: 12
    FileDialog {
        id: captureDialog
        fileMode: FileDialog.SaveFile
        nameFilters: ["PNG (*.png)"]
        defaultSuffix: "png"
        onAccepted: preview.capture(selectedFile)
    }
    ColumnLayout {
        id: content
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            AppIcon {
                name: "watch"
                width: 18
                height: 18
                tint: Theme.accent
            }
            Label {
                color: Theme.text
                text: qsTr("Watch screen")
                Layout.fillWidth: true
                font.weight: Font.DemiBold
            }
            AppButton {
                id: toggle
                objectName: "toggleMetrics"
                visible: !card.compact
                checkable: true
                text: checked ? qsTr("Hide metrics") : qsTr("Metrics")
            }
            Rectangle {
                width: 6
                height: 6
                radius: 3
                color: card.session.connected ? Theme.accent : Theme.offlineDot
            }
        }
        Item {
            id: screen
            implicitWidth: frame.implicitWidth
            implicitHeight: frame.implicitHeight
            activeFocusOnTab: activeFocus || (card.session.simulated && preview.active)
            onActiveFocusChanged: preview.setInputFocus(activeFocus)
            Keys.onPressed: event => {
                if (!card.session.simulated || !preview.active || event.isAutoRepeat) return
                if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    preview.sendInput("press", 1)
                    event.accepted = true
                } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                    preview.sendInput("rotate", event.key === Qt.Key_Up ? 1 : -1)
                    event.accepted = true
                }
            }
            Keys.onReleased: event => {
                if (card.session.simulated && preview.active && !event.isAutoRepeat
                        && (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                    preview.sendInput("release", 0)
                    event.accepted = true
                }
            }
            MouseArea {
                anchors.fill: frame
                enabled: card.session.simulated && preview.active
                acceptedButtons: Qt.NoButton
                onWheel: wheel => {
                    if (wheel.angleDelta.y !== 0) {
                        screen.forceActiveFocus()
                        preview.sendInput("rotate", wheel.angleDelta.y > 0 ? 1 : -1)
                        wheel.accepted = true
                    }
                }
            }
            // One area handles both mouse and native touch so one gesture produces one stream.
            MultiPointTouchArea {
                id: input
                objectName: "previewTouch"
                anchors.fill: frame
                enabled: card.session.simulated && preview.active && screen.visible && frame.fit > 0
                maximumTouchPoints: 1
                property bool tracking: false
                function send(phase, point) {
                    if (!preview.frameInView(frame)) {
                        cancel()
                        return false
                    }
                    return preview.sendTouch(phase, point.x / frame.fit, point.y / frame.fit)
                }
                function cancel() {
                    if (tracking) preview.sendTouch("cancel")
                    tracking = false
                }
                onPressed: points => {
                    if (tracking || points.length !== 1) {
                        cancel()
                        return
                    }
                    screen.forceActiveFocus()
                    tracking = send("down", points[0])
                }
                onGestureStarted: gesture => {
                    if (tracking) gesture.grab()
                }
                onUpdated: points => {
                    if (tracking && points.length === 1)
                        tracking = send("move", points[0])
                }
                onReleased: points => {
                    if (tracking && points.length === 1) send("up", points[0])
                    else cancel()
                    tracking = false
                }
                onCanceled: cancel()
                onEnabledChanged: {
                    if (!enabled) {
                        cancel()
                        screen.focus = false
                    }
                }
                Timer {
                    interval: 1000
                    running: input.tracking
                    onTriggered: preview.sendTouch("hold")
                }
            }
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 160
            visible: card.frameVisible
            Image {
                id: frame
                z: -1
                anchors.centerIn: parent
                readonly property real fit: Math.min(screen.width / 280, screen.height / 240)
                width: 280 * fit
                height: 240 * fit
                source: "image://ignite/" + preview.revision
                function trackPresentation() {
                    if (card.session.simulated && visible && preview.active
                            && source.toString() === "image://ignite/" + preview.revision
                            && (status === Image.Ready || status === Image.Error))
                        preview.trackFrame(frame, preview.revision, status === Image.Ready)
                }
                onStatusChanged: Qt.callLater(trackPresentation)
                onSourceChanged: Qt.callLater(trackPresentation)
                onVisibleChanged: Qt.callLater(trackPresentation)
                sourceSize.width: 280
                sourceSize.height: 240
                cache: false
                smooth: false
                clip: true
                // Spark's 5 mm corners correspond to 43 px on the native 280 x 240 panel.
                Repeater {
                    model: card.session.info.profile === "flint_spark" ? 4 : 0
                    delegate: Canvas {
                        required property int index
                        readonly property color tint: card.tone
                        readonly property real corner: 43 * frame.fit
                        readonly property bool rightSide: index % 2 === 1
                        readonly property bool bottomSide: index >= 2
                        smooth: false
                        antialiasing: true
                        width: Math.ceil(corner)
                        height: width
                        x: rightSide ? frame.width - width : 0
                        y: bottomSide ? frame.height - height : 0
                        onTintChanged: requestPaint()
                        onCornerChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.setTransform(rightSide ? -1 : 1, 0, 0, bottomSide ? -1 : 1,
                                             rightSide ? width : 0, bottomSide ? height : 0)
                            ctx.clearRect(0, 0, width, height)
                            ctx.beginPath()
                            ctx.moveTo(0, 0)
                            ctx.arc(corner, corner, corner, -Math.PI / 2, -Math.PI, true)
                            ctx.closePath()
                            ctx.fillStyle = tint
                            ctx.fill()
                        }
                    }
                }
            }
        }
        Caption {
            objectName: "previewStatus"
            text: preview.status || qsTr("Connect a watch or start the local simulator")
            Layout.fillWidth: true
        }
        Caption {
            visible: card.session.simulated && !card.compact
            text: qsTr("Tap or drag the screen. Hold the watch face to choose another. Space presses the button. Use Up/Down or the wheel to rotate.")
            Layout.fillWidth: true
        }
        RowLayout {
            visible: !card.compact
            AppButton {
                iconName: "sync"
                text: qsTr("Refresh")
                available: card.session.connected
                onClicked: preview.refresh()
            }
            AppButton {
                iconName: "camera"
                text: qsTr("Save preview")
                available: card.session.connected
                onClicked: captureDialog.open()
            }
        }
        Loader {
            id: metrics
            active: !card.compact && toggle.checked
            visible: active
            Layout.fillWidth: true
            sourceComponent: GridLayout {
                id: panel
                objectName: "previewMetrics"
                readonly property var numberLocale: Qt.locale(localization.language)
                columns: 2
                columnSpacing: 12
                rowSpacing: 5
                readonly property var sample: preview.frameMetrics
                readonly property bool ready: sample.commands !== undefined
                readonly property bool pair: sample.changedPercent !== undefined
                function decimal(value) {
                    return value.toLocaleString(numberLocale, "f", 3)
                }

                Label {
                    Layout.columnSpan: 2
                    Layout.fillWidth: true
                    objectName: "metricsSource"
                    color: Theme.text
                    font.weight: Font.DemiBold
                    wrapMode: Text.WordWrap
                    text: qsTr("Preview on this computer")
                }
                Caption {
                    Layout.columnSpan: 2
                    Layout.fillWidth: true
                    objectName: "metricsState"
                    visible: !panel.pair
                    text: !preview.active ? qsTr("Preview paused")
                        : !panel.ready ? qsTr("No frame measured")
                        : qsTr("First frame. Comparison starts with the next frame.")
                }
                Caption {
                    Layout.fillWidth: true
                    visible: panel.ready
                    objectName: "metricsScene"
                    text: panel.sample.decoded ? qsTr("Scene decoding") : qsTr("Simulator scene")
                }
                Label {
                    visible: panel.ready
                    Layout.alignment: Qt.AlignRight
                    color: Theme.text
                    text: panel.ready ? qsTr("%1 ms").arg(panel.decimal(panel.sample.sceneMs)) : ""
                }
                Caption { Layout.fillWidth: true; visible: panel.ready; text: qsTr("Rasterization") }
                Label {
                    visible: panel.ready
                    Layout.alignment: Qt.AlignRight
                    color: Theme.text
                    text: panel.ready ? qsTr("%1 ms").arg(panel.decimal(panel.sample.rasterMs)) : ""
                }
                Caption { Layout.fillWidth: true; visible: panel.ready; text: qsTr("Draw commands") }
                Label {
                    visible: panel.ready
                    Layout.alignment: Qt.AlignRight
                    color: Theme.text
                    text: panel.sample.commands ?? ""
                }
                Caption { Layout.fillWidth: true; visible: panel.pair; text: qsTr("Changed pixels") }
                Label {
                    objectName: "metricsChange"
                    visible: panel.pair
                    Layout.alignment: Qt.AlignRight
                    color: Theme.text
                    text: panel.pair ? qsTr("%1%").arg(panel.decimal(panel.sample.changedPercent)) : ""
                }
                Caption {
                    Layout.fillWidth: true
                    visible: panel.pair
                    text: qsTr("Rate between the last two frames")
                }
                Label {
                    objectName: "metricsRate"
                    visible: panel.pair
                    Layout.alignment: Qt.AlignRight
                    color: Theme.text
                    text: panel.sample.framesPerSecond === undefined ? "—"
                        : qsTr("%1 frames/s").arg(panel.sample.framesPerSecond.toLocaleString(panel.numberLocale, 'g', 4))
                }
            }
        }
    }
}
