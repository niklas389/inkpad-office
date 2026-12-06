import QtQuick
import QtQuick.Window

// Plain QtQuick only (no Controls), so the probe depends on as few device modules as possible.
Window {
    id: root
    // Explicit size, like PocketBook's own calendar (its root is a plain Window sized to
    // the screen). Build 5 used visibility: FullScreen and painted nothing on the device.
    width: Screen.width
    height: Screen.height
    visible: true
    color: "white"
    title: "InkPad probe"

    property var strokes: []      // finished strokes: arrays of {x, y}
    property var current: null    // stroke in progress
    property string netResult: "not tested"

    component Button: Rectangle {
        property alias text: label.text
        signal clicked()
        width: 300; height: 110
        border.color: "black"; border.width: 3; radius: 12
        color: tap.pressed ? "#bbbbbb" : "white"
        Text { id: label; anchors.centerIn: parent; font.pixelSize: 36 }
        TapHandler { id: tap; onTapped: parent.clicked() }
    }

    function testHttps() {
        netResult = "running...";
        const xhr = new XMLHttpRequest();
        const started = Date.now();
        xhr.onreadystatechange = function() {
            if (xhr.readyState === XMLHttpRequest.DONE)
                netResult = "HTTP " + xhr.status + ", " + xhr.responseText.length
                          + " bytes, " + (Date.now() - started) + " ms";
        };
        xhr.open("GET", "https://www.example.com/");
        xhr.send();
    }

    Column {
        id: header
        x: 30; y: 30; spacing: 16
        width: parent.width - 60

        Text { text: "InkPad One probe"; font.pixelSize: 52; font.bold: true }
        Text { text: probeInfo; font.pixelSize: 30; width: parent.width; wrapMode: Text.Wrap }
        Text { text: probe.summary; font.pixelSize: 30; width: parent.width; wrapMode: Text.Wrap }
        Text { text: "HTTPS test: " + root.netResult; font.pixelSize: 30 }

        Row {
            spacing: 24
            Button { text: "Test HTTPS"; onClicked: root.testHttps() }
            Button { text: "Clear"; onClicked: { root.strokes = []; root.current = null; canvas.requestPaint() } }
            Button { text: "Exit"; onClicked: Qt.quit() }
        }
    }

    Rectangle {
        anchors { top: header.bottom; topMargin: 24; left: parent.left; right: parent.right;
                  bottom: parent.bottom; margins: 30 }
        border.color: "black"; border.width: 2

        Text { anchors.centerIn: parent; text: "Draw here with the pen"; font.pixelSize: 34
               color: "#999999"; visible: root.strokes.length === 0 && !root.current }

        Canvas {
            id: canvas
            anchors.fill: parent
            renderStrategy: Canvas.Immediate
            onPaint: {
                const ctx = getContext("2d");
                ctx.clearRect(0, 0, width, height);
                ctx.lineWidth = 3; ctx.lineCap = "round"; ctx.lineJoin = "round";
                ctx.strokeStyle = "black";
                const all = root.current ? root.strokes.concat([root.current]) : root.strokes;
                for (const s of all) {
                    if (s.length < 2) continue;
                    ctx.beginPath(); ctx.moveTo(s[0].x, s[0].y);
                    for (let i = 1; i < s.length; ++i) ctx.lineTo(s[i].x, s[i].y);
                    ctx.stroke();
                }
            }
        }

        // Accepts every pointer type (finger, pen, mouse) so the log shows what the device sends.
        PointHandler {
            id: pen
            acceptedDevices: PointerDevice.AllDevices
            acceptedPointerTypes: PointerDevice.AllPointerTypes
            onActiveChanged: {
                if (active) {
                    root.current = [{ x: point.position.x, y: point.position.y }];
                } else if (root.current) {
                    root.strokes = root.strokes.concat([root.current]);
                    root.current = null;
                }
                canvas.requestPaint();
            }
            onPointChanged: {
                if (!active || !root.current) return;
                root.current.push({ x: point.position.x, y: point.position.y });
                canvas.requestPaint();
            }
        }
    }
}
