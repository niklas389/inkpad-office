import QtQuick

// Sub-views of the weather details page (M6.1): "sun" (sun path, daylight, UV by hour,
// week of sunrise/sunset), "air" (European AQI, pollutants, next 24 h) and "rain"
// (rain chance by hour, precipitation by day). Bars are plain rectangles (E-Ink).
Item {
    id: v
    property string kind: ""
    readonly property var today: weather.daily.length > 0 ? weather.daily[0] : ({})
    readonly property bool fahrenheit: weather.units === "fahrenheit"
    readonly property var next24: {
        const now = Date.now() - 3600000
        return weather.hourly.filter(h => h.time.getTime() > now).slice(0, 24)
    }
    function hm(ms) { const m = Math.round(ms / 60000); return Math.floor(m / 60) + " h " + (m % 60) + " min" }

    // Bar chart of 24 hourly values
    component Bars: Item {
        id: bars
        property var values: []        // numbers or undefined
        property var times: []
        property real maxValue: 100
        property string unit: ""
        height: 260
        Row {
            id: barRow
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; bottomMargin: 34 }
            height: parent.height - 70
            spacing: 4
            Repeater {
                model: bars.values.length
                Item {
                    width: (barRow.width - (bars.values.length - 1) * 4) / Math.max(1, bars.values.length)
                    height: barRow.height
                    readonly property var val: bars.values[index]
                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: val === undefined ? 0 : Math.max(2, Math.min(1, val / bars.maxValue) * parent.height)
                        color: "black"
                    }
                    Text {   // value above every third bar
                        visible: index % 3 === 0 && val !== undefined
                        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: (val === undefined ? 0 : Math.min(1, val / bars.maxValue) * parent.height) + 4 }
                        text: val === undefined ? "" : Math.round(val) + bars.unit
                        font.pixelSize: 20
                    }
                    Text {   // hour below every third bar
                        visible: index % 3 === 0
                        anchors { horizontalCenter: parent.horizontalCenter; top: parent.bottom; topMargin: 6 }
                        text: bars.times[index] ? Qt.formatTime(bars.times[index], "hh") : ""
                        font.pixelSize: 20; color: "#444"
                    }
                }
            }
        }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: barRow.bottom } height: 2; color: "black" }
    }

    component Card: Rectangle {
        default property alias content: inner.data
        property string title
        width: parent ? parent.width : 0
        height: inner.height + titleText.height + 52
        radius: 16; border.color: "black"; border.width: 2
        Text { id: titleText; x: 20; y: 16; text: parent.title; font.pixelSize: 28; font.bold: true }
        Column { id: inner; anchors { left: parent.left; right: parent.right; top: titleText.bottom; margins: 20; topMargin: 12 } spacing: 12 }
    }

    Flickable {
        anchors.fill: parent
        contentHeight: col.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height + 2
        Column {
            id: col
            width: parent.width
            spacing: 24

            // ================= sun =================
            Card {
                visible: v.kind === "sun"
                title: "Sun"
                Item {
                    id: sunBox
                    width: parent.width; height: 300
                    readonly property real rise: v.today.sunrise ? v.today.sunrise.getTime() : 0
                    readonly property real set: v.today.sunset ? v.today.sunset.getTime() : 0
                    readonly property real frac: set > rise ? Math.max(0, Math.min(1, (Date.now() - rise) / (set - rise))) : 0
                    Canvas {
                        id: arc
                        anchors.fill: parent
                        renderStrategy: Canvas.Immediate
                        property real f: sunBox.frac
                        onFChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            const base = height - 50, cx = width / 2, rx = width * 0.42, ry = height - 90
                            ctx.strokeStyle = "black"; ctx.lineWidth = 3
                            ctx.beginPath(); ctx.moveTo(20, base); ctx.lineTo(width - 20, base); ctx.stroke()
                            // sun path (dashed) and the part already travelled (solid)
                            ctx.setLineDash([10, 8])
                            ctx.beginPath(); ctx.ellipse(cx - rx, base - ry, 2 * rx, 2 * ry); ctx.stroke()
                            ctx.setLineDash([])
                            const a = Math.PI + f * Math.PI
                            ctx.lineWidth = 5
                            ctx.beginPath()
                            for (let t = Math.PI; t <= a + 0.001; t += 0.02)
                                ctx.lineTo(cx + rx * Math.cos(t), base + ry * Math.sin(t))
                            ctx.stroke()
                            // the sun
                            if (f > 0 && f < 1) {
                                const sx = cx + rx * Math.cos(a), sy = base + ry * Math.sin(a)
                                ctx.fillStyle = "white"; ctx.lineWidth = 4
                                ctx.beginPath(); ctx.arc(sx, sy, 18, 0, 2 * Math.PI); ctx.fill(); ctx.stroke()
                            }
                            // hide the lower half of the ellipse
                            ctx.fillStyle = "white"; ctx.fillRect(0, base + 2, width, height - base)
                        }
                    }
                    Text { anchors { left: parent.left; bottom: parent.bottom } text: v.today.sunrise ? "Sunrise " + Qt.formatTime(v.today.sunrise, "hh:mm") : ""; font.pixelSize: 26; font.bold: true }
                    Text { anchors { right: parent.right; bottom: parent.bottom } text: v.today.sunset ? "Sunset " + Qt.formatTime(v.today.sunset, "hh:mm") : ""; font.pixelSize: 26; font.bold: true }
                }
                Text {
                    width: parent.width; wrapMode: Text.Wrap
                    font.pixelSize: 26
                    text: {
                        if (!sunBox.set) return ""
                        const len = "Daylight " + v.hm(sunBox.set - sunBox.rise)
                        const now = Date.now()
                        if (now < sunBox.rise) return len + "  ·  sunrise in " + v.hm(sunBox.rise - now)
                        if (now < sunBox.set) return len + "  ·  " + v.hm(sunBox.set - now) + " of daylight left"
                        return len
                    }
                }
            }
            Card {
                visible: v.kind === "sun"
                title: "UV index, next 24 hours"
                Bars {
                    width: parent.width
                    values: v.next24.map(h => h.uv)
                    times: v.next24.map(h => h.time)
                    maxValue: Math.max(3, Math.max.apply(null, v.next24.map(h => h.uv || 0)))
                }
                Text { text: "0–2 low · 3–5 moderate · 6–7 high · 8–10 very high · 11+ extreme"; font.pixelSize: 22; color: "#444" }
            }
            Card {
                visible: v.kind === "sun"
                title: "This week"
                Repeater {
                    model: weather.daily
                    Item {
                        width: parent.width; height: 44
                        Text { width: 200; text: index === 0 ? "Today" : Qt.formatDate(modelData.date, "dddd"); font.pixelSize: 26 }
                        Text { x: 210; text: modelData.sunrise ? "Rise " + Qt.formatTime(modelData.sunrise, "hh:mm") : ""; font.pixelSize: 26 }
                        Text { x: 370; text: modelData.sunset ? "Set " + Qt.formatTime(modelData.sunset, "hh:mm") : ""; font.pixelSize: 26 }
                        Text {
                            anchors.right: parent.right
                            text: modelData.sunrise && modelData.sunset ? v.hm(modelData.sunset.getTime() - modelData.sunrise.getTime()) : ""
                            font.pixelSize: 26; color: "#333"
                        }
                    }
                }
            }

            // ================= air quality =================
            Card {
                visible: v.kind === "air"
                title: "Air quality (European AQI)"
                Row {
                    spacing: 24
                    Text { text: weather.air.europeanAqi !== undefined ? Math.round(weather.air.europeanAqi) : "–"; font.pixelSize: 110; font.bold: true }
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        Text { text: weather.air.label || "No data"; font.pixelSize: 38; font.bold: true }
                        Text { text: weather.air.usAqi !== undefined ? "US AQI " + Math.round(weather.air.usAqi) : ""; font.pixelSize: 24; color: "#444" }
                    }
                }
                // scale 0..100+ with a marker
                Item {
                    width: parent.width; height: 70
                    Row {
                        id: aqiScale
                        width: parent.width; height: 20
                        Repeater {
                            model: [["Good", "#ffffff"], ["Fair", "#e6e6e6"], ["Moderate", "#bdbdbd"], ["Poor", "#8a8a8a"], ["Very poor", "#555555"], ["Extreme", "#000000"]]
                            Rectangle {
                                width: aqiScale.width / 6; height: 20
                                color: modelData[1]; border.color: "black"; border.width: 1
                                Text { anchors { top: parent.bottom; topMargin: 6; horizontalCenter: parent.horizontalCenter } text: modelData[0]; font.pixelSize: 18 }
                            }
                        }
                    }
                    Rectangle {
                        visible: weather.air.europeanAqi !== undefined
                        x: Math.min(1, (weather.air.europeanAqi || 0) / 120) * (aqiScale.width - width)
                        y: -6; width: 8; height: 32; color: "black"; border.color: "white"; border.width: 2
                    }
                }
            }
            Card {
                visible: v.kind === "air"
                title: "Pollutants (μg/m³)"
                Grid {
                    width: parent.width; columns: 3; rowSpacing: 16
                    Repeater {
                        model: [["PM2.5", "pm2_5"], ["PM10", "pm10"], ["Nitrogen dioxide", "no2"], ["Ozone", "o3"], ["Sulphur dioxide", "so2"], ["Carbon monoxide", "co"]]
                        Column {
                            width: parent.width / 3
                            Text { text: modelData[0]; font.pixelSize: 22; color: "#444" }
                            Text {
                                text: weather.air[modelData[1]] !== undefined ? Math.round(weather.air[modelData[1]]) : "–"
                                font.pixelSize: 36; font.bold: true
                            }
                        }
                    }
                }
            }
            Card {
                visible: v.kind === "air"
                title: "Next 24 hours"
                Bars {
                    width: parent.width
                    values: weather.airHourly.slice(0, 24).map(h => h.aqi)
                    times: weather.airHourly.slice(0, 24).map(h => h.time)
                    maxValue: Math.max(60, Math.max.apply(null, weather.airHourly.map(h => h.aqi || 0)))
                }
            }
            Text {
                visible: v.kind === "air"
                width: parent.width; wrapMode: Text.Wrap
                text: "Source: Open-Meteo air quality (CAMS). Updated together with the forecast."
                font.pixelSize: 22; color: "#555"
            }

            // ================= rain =================
            Card {
                visible: v.kind === "rain"
                title: "Chance of rain, next 24 hours"
                Bars {
                    width: parent.width
                    values: v.next24.map(h => h.rainChance)
                    times: v.next24.map(h => h.time)
                    maxValue: 100
                    unit: "%"
                }
            }
            Card {
                visible: v.kind === "rain"
                title: "Precipitation this week"
                Repeater {
                    model: weather.daily
                    Item {
                        width: parent.width; height: 48
                        Text { width: 200; anchors.verticalCenter: parent.verticalCenter; text: index === 0 ? "Today" : Qt.formatDate(modelData.date, "dddd"); font.pixelSize: 26 }
                        Rectangle {
                            x: 210; anchors.verticalCenter: parent.verticalCenter
                            readonly property real maxRain: Math.max(v.fahrenheit ? 0.4 : 10, Math.max.apply(null, weather.daily.map(d => d.rain || 0)))
                            width: Math.max(2, (modelData.rain || 0) / maxRain * (parent.width - 460)); height: 16; color: "black"
                        }
                        Text {
                            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                            text: (modelData.rain !== undefined ? (Math.round(modelData.rain * 10) / 10) + (v.fahrenheit ? " in" : " mm") : "–")
                                  + (modelData.rainChance !== undefined ? "  ·  " + Math.round(modelData.rainChance) + " %" : "")
                            font.pixelSize: 26
                        }
                    }
                }
            }
        }
    }
}
