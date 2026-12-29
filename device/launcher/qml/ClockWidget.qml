import QtQuick

// Clock widget (M5): analog or digital, redrawn once a minute (on the minute) to keep
// E-Ink refreshes rare. The digital clock also shows the date.
Rectangle {
    id: w
    property bool analog: false
    border.color: "black"; border.width: 3; radius: 12
    clip: true

    property date now: new Date()
    Timer {
        id: tick
        // first fire on the next full minute, then every minute
        interval: 60000 - (Date.now() % 60000) + 200
        running: launcher.inFront; repeat: true // stopped behind other apps (battery)
        onTriggered: { w.now = new Date(); interval = 60000 - (Date.now() % 60000) + 200 }
    }
    // after the home screen comes back, show the right time at once and tick on the full minute
    Connections {
        target: launcher
        function onInFrontChanged() {
            if (!launcher.inFront) return
            w.now = new Date()
            tick.interval = 60000 - (Date.now() % 60000) + 200
        }
    }

    // ---- digital ----
    Column {
        visible: !w.analog
        anchors.centerIn: parent
        spacing: 4
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: Qt.formatTime(w.now, "hh:mm")
            font.pixelSize: Math.min(w.height * 0.5, w.width * 0.32)
            font.bold: true
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: w.height > 150
            text: Qt.formatDate(w.now, w.width > 420 ? "dddd, d MMMM" : "ddd, d MMM")
            font.pixelSize: Math.max(22, Math.min(w.height * 0.12, 40))
            color: "#333"
        }
    }

    // ---- analog ----
    Canvas {
        id: face
        visible: w.analog
        readonly property real size: Math.min(w.width, w.height) - 32
        width: size; height: size
        anchors.centerIn: parent
        renderStrategy: Canvas.Immediate
        property date t: w.now
        onTChanged: requestPaint()
        onWidthChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            const r = width / 2
            ctx.reset()
            ctx.translate(r, r)
            ctx.strokeStyle = "black"; ctx.fillStyle = "black"; ctx.lineCap = "round"
            // dial
            ctx.lineWidth = Math.max(2, r * 0.03)
            ctx.beginPath(); ctx.arc(0, 0, r - ctx.lineWidth, 0, 2 * Math.PI); ctx.stroke()
            for (let i = 0; i < 60; ++i) {
                const a = i * Math.PI / 30
                const major = i % 5 === 0
                ctx.lineWidth = major ? Math.max(3, r * 0.04) : Math.max(1, r * 0.012)
                const r1 = r * (major ? 0.78 : 0.86), r2 = r * 0.92
                if (!major && r < 120) continue
                ctx.beginPath()
                ctx.moveTo(r1 * Math.sin(a), -r1 * Math.cos(a))
                ctx.lineTo(r2 * Math.sin(a), -r2 * Math.cos(a))
                ctx.stroke()
            }
            const h = t.getHours() % 12, m = t.getMinutes()
            const hand = (angle, len, width) => {
                ctx.lineWidth = width
                ctx.beginPath()
                ctx.moveTo(-0.1 * len * Math.sin(angle), 0.1 * len * Math.cos(angle))
                ctx.lineTo(len * Math.sin(angle), -len * Math.cos(angle))
                ctx.stroke()
            }
            hand((h + m / 60) * Math.PI / 6, r * 0.5, Math.max(5, r * 0.07))
            hand(m * Math.PI / 30, r * 0.74, Math.max(3, r * 0.045))
            ctx.beginPath(); ctx.arc(0, 0, Math.max(5, r * 0.05), 0, 2 * Math.PI); ctx.fill()
        }
    }
}
