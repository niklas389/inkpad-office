import QtQuick

// Weather widget (M5): Open-Meteo forecast for the place set on the device. Small sizes
// show the current weather; taller ones add the next hours and the next days.
// Tap: weather settings (place, units, update).
Rectangle {
    id: w
    signal settingsRequested()
    border.color: "black"; border.width: 3; radius: 12
    clip: true

    readonly property var cur: weather.current
    readonly property bool hasData: cur.temperature !== undefined
    readonly property string unit: weather.units === "fahrenheit" ? "°F" : "°C"
    readonly property bool wide: width > 420
    // "list": days as rows (default); "columns": days side by side under the hours
    readonly property bool columns: launcher.widgetOptions.weather_style === "columns"
    function deg(v) { return Math.round(v) + "°" }

    MouseArea { anchors.fill: parent; onClicked: w.settingsRequested() }

    // not set up
    Column {
        visible: !weather.configured
        anchors.centerIn: parent
        width: parent.width - 40
        spacing: 12
        Text { width: parent.width; horizontalAlignment: Text.AlignHCenter; text: "Weather"; font.pixelSize: 34; font.bold: true }
        Text {
            width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
            text: "Tap to choose a place"; font.pixelSize: 26; color: "#444"
        }
    }

    // current weather
    Item {
        id: top
        visible: weather.configured
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 20 }
        height: Math.min(w.height - 40, 150)
        Image {
            id: icon
            anchors { left: parent.left; verticalCenter: parent.verticalCenter }
            width: Math.min(parent.height, 110); height: width
            source: w.hasData ? "qrc:/launcher/weather/" + w.cur.icon + ".png" : ""
            sourceSize: Qt.size(96, 96)
            smooth: true
        }
        Column {
            anchors { left: icon.right; leftMargin: 16; right: parent.right; verticalCenter: parent.verticalCenter }
            Text {
                text: w.hasData ? w.deg(w.cur.temperature) + (w.wide ? "" : "") : "–"
                font.pixelSize: Math.min(top.height * 0.55, 72); font.bold: true
            }
            Text {
                width: parent.width; elide: Text.ElideRight
                visible: top.height >= 90
                text: w.hasData ? w.cur.text + (w.wide ? "  ·  wind " + Math.round(w.cur.wind) + (weather.units === "fahrenheit" ? " mph" : " km/h") : "") : ""
                font.pixelSize: 24
            }
            Text {
                width: parent.width; elide: Text.ElideRight
                visible: top.height >= 120
                text: weather.place
                font.pixelSize: 22; color: "#444"
            }
        }
    }

    // next hours (every 3 h)
    Row {
        id: hours
        visible: weather.configured && w.hasData && w.height >= 330
        anchors { left: parent.left; right: parent.right; top: top.bottom; topMargin: 12; leftMargin: 20; rightMargin: 20 }
        readonly property var items: {
            const now = Date.now(), out = []
            for (let i = 0; i < weather.hourly.length && out.length < (w.wide ? 6 : 4); ++i) {
                const hh = weather.hourly[i]
                if (hh.time.getTime() > now && hh.time.getHours() % 3 === 0) out.push(hh)
            }
            return out
        }
        readonly property real cellW: width / Math.max(1, items.length)
        Repeater {
            model: hours.items
            Column {
                width: hours.cellW
                Text { anchors.horizontalCenter: parent.horizontalCenter; text: Qt.formatTime(modelData.time, "hh:mm"); font.pixelSize: 20; color: "#444" }
                Image { anchors.horizontalCenter: parent.horizontalCenter; width: 48; height: 48; source: "qrc:/launcher/weather/" + modelData.icon + ".png"; sourceSize: Qt.size(96, 96); smooth: true }
                Text { anchors.horizontalCenter: parent.horizontalCenter; text: w.deg(modelData.temperature); font.pixelSize: 24; font.bold: true }
            }
        }
    }

    // next days as columns
    Row {
        id: dayCols
        visible: w.columns && weather.configured && w.hasData && w.height >= 330
        anchors { left: parent.left; right: parent.right; top: hours.bottom; topMargin: 18; leftMargin: 20; rightMargin: 20 }
        readonly property int n: Math.min(weather.daily.length, w.wide ? 7 : 4)
        Repeater {
            model: weather.daily.slice(0, dayCols.n)
            Column {
                width: dayCols.width / Math.max(1, dayCols.n)
                spacing: 2
                Rectangle { width: parent.width - 8; height: 2; color: "black"; anchors.horizontalCenter: parent.horizontalCenter }
                Text { anchors.horizontalCenter: parent.horizontalCenter; topPadding: 6; text: index === 0 ? "Today" : Qt.formatDate(modelData.date, "ddd"); font.pixelSize: 22; font.bold: index === 0 }
                Image { anchors.horizontalCenter: parent.horizontalCenter; width: 48; height: 48; source: "qrc:/launcher/weather/" + modelData.icon + ".png"; sourceSize: Qt.size(96, 96); smooth: true }
                Text { anchors.horizontalCenter: parent.horizontalCenter; text: w.deg(modelData.max); font.pixelSize: 26; font.bold: true }
                Text { anchors.horizontalCenter: parent.horizontalCenter; text: w.deg(modelData.min); font.pixelSize: 22; color: "#444" }
            }
        }
    }

    // next days as rows
    Column {
        id: days
        visible: !w.columns && weather.configured && w.hasData && w.height >= 330
        anchors { left: parent.left; right: parent.right; top: hours.bottom; bottom: footer.top; topMargin: 16; leftMargin: 20; rightMargin: 20 }
        clip: true
        Rectangle { width: parent.width; height: 2; color: "black" }
        Repeater {
            model: weather.daily
            Item {
                width: days.width; height: 52
                visible: (index + 1) * 52 + 2 <= days.height
                Text {
                    anchors { left: parent.left; verticalCenter: parent.verticalCenter }
                    width: 150
                    text: index === 0 ? "Today" : Qt.formatDate(modelData.date, w.wide ? "dddd" : "ddd")
                    font.pixelSize: 24
                }
                Image {
                    anchors { left: parent.left; leftMargin: 155; verticalCenter: parent.verticalCenter }
                    width: 40; height: 40; source: "qrc:/launcher/weather/" + modelData.icon + ".png"; sourceSize: Qt.size(96, 96); smooth: true
                }
                Text {
                    anchors { left: parent.left; leftMargin: 210; right: temps.left; verticalCenter: parent.verticalCenter }
                    visible: w.wide
                    text: modelData.text; font.pixelSize: 22; color: "#444"; elide: Text.ElideRight
                }
                Text {
                    id: temps
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                    text: w.deg(modelData.max) + "  " + w.deg(modelData.min)
                    font.pixelSize: 24; font.bold: true
                }
            }
        }
    }

    Text {
        id: footer
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 16 }
        // in the column style only if it fits under the days (an error always shows)
        visible: weather.configured && w.height >= 250
                 && (!w.columns || !dayCols.visible || weather.error !== "" || dayCols.y + dayCols.height + 44 < w.height)
        height: visible ? 28 : 0
        Rectangle { anchors.fill: parent; anchors.margins: -4; color: "white"; z: -1; visible: w.columns }
        elide: Text.ElideRight
        text: weather.error !== "" ? weather.error
              : weather.busy ? "Updating…"
              : weather.updated.getTime() > 0 ? "Open-Meteo · updated " + Qt.formatTime(weather.updated, "hh:mm") : ""
        font.pixelSize: 20; color: "#666"
    }
}
