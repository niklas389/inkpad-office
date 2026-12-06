import QtQuick

// Weather details page (M6), opened from the weather widget. Layout ideas from weather
// apps such as WeatherMaster (large current conditions, hourly strip, week with
// temperature ranges, condition tiles), drawn for E-Ink: black lines, no colour.
Rectangle {
    id: page
    signal closed()
    signal settingsRequested()
    property string sub: ""          // sub-view: "", "sun", "air", "rain"
    onVisibleChanged: if (!visible) sub = ""
    color: "white"

    readonly property var cur: weather.current
    readonly property bool hasData: cur.temperature !== undefined
    readonly property bool fahrenheit: weather.units === "fahrenheit"
    readonly property var today: weather.daily.length > 0 ? weather.daily[0] : ({})
    function deg(v) { return v === undefined || v === null ? "–" : Math.round(v) + "°" }
    function compass(d) {
        if (d === undefined || d === null) return ""
        return ["N", "NE", "E", "SE", "S", "SW", "W", "NW"][Math.round(d / 45) % 8]
    }
    function uvLabel(u) {
        if (u === undefined || u === null) return ""
        return u < 3 ? "Low" : u < 6 ? "Moderate" : u < 8 ? "High" : u < 11 ? "Very high" : "Extreme"
    }
    readonly property var hours: {
        const now = Date.now(), out = []
        for (let i = 0; i < weather.hourly.length && out.length < 8; ++i) {
            const h = weather.hourly[i]
            if (h.time.getTime() > now - 3600000 && (out.length === 0 || h.time.getHours() % 3 === 0)) out.push(h)
        }
        return out
    }
    readonly property real weekMin: Math.min.apply(null, weather.daily.map(d => d.min))
    readonly property real weekMax: Math.max.apply(null, weather.daily.map(d => d.max))

    // ---- header ----
    Item {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 72
        Column {
            anchors { left: parent.left; right: buttons.left; rightMargin: 16; verticalCenter: parent.verticalCenter }
            Text { width: parent.width; text: weather.place || "Weather"; font.pixelSize: 40; font.bold: true; elide: Text.ElideRight }
            Text {
                width: parent.width; elide: Text.ElideRight
                text: weather.error !== "" ? weather.error
                      : weather.busy ? "Updating…"
                      : weather.updated.getTime() > 0 ? "Updated " + Qt.formatTime(weather.updated, "hh:mm") + " · Open-Meteo" : ""
                font.pixelSize: 22; color: "#555"
            }
        }
        Row {
            id: buttons
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            spacing: 16
            IconButton { icon: "refresh"; busy: weather.busy; onClicked: weather.refresh() }
            IconButton { icon: "settings"; onClicked: page.settingsRequested() }
            SmallButton { height: 60; radius: 30; text: page.sub !== "" ? "Back" : "Close"; onClicked: page.sub !== "" ? page.sub = "" : page.closed() }
        }
    }

    Text {
        visible: !page.hasData
        anchors.centerIn: parent
        text: weather.busy ? "Loading the forecast…" : "No forecast yet."
        font.pixelSize: 32; color: "#444"
    }

    WeatherSubView {
        anchors { left: parent.left; right: parent.right; top: header.bottom; bottom: parent.bottom; topMargin: 20 }
        visible: page.hasData && page.sub !== ""
        kind: page.sub
    }

    Flickable {
        anchors { left: parent.left; right: parent.right; top: header.bottom; bottom: parent.bottom; topMargin: 20 }
        visible: page.hasData && page.sub === ""
        contentHeight: body.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height + 2

        Column {
            id: body
            width: parent.width
            spacing: 24

            // ---- now ----
            Row {
                spacing: 28
                Image {
                    width: 170; height: 170
                    source: page.hasData ? "qrc:/launcher/weather/" + page.cur.icon + ".png" : ""
                    sourceSize: Qt.size(192, 192); smooth: true
                }
                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    Text { text: page.deg(page.cur.temperature); font.pixelSize: 128; font.bold: true; lineHeight: 0.9 }
                    Text { text: page.cur.text || ""; font.pixelSize: 36 }
                    Text {
                        text: "Feels like " + page.deg(page.cur.feelsLike)
                              + "  ·  High " + page.deg(page.today.max) + "  ·  Low " + page.deg(page.today.min)
                        font.pixelSize: 26; color: "#333"
                    }
                }
            }

            // ---- next hours ----
            Rectangle {
                width: body.width; height: 190; radius: 16
                border.color: "black"; border.width: 2
                Row {
                    anchors.fill: parent; anchors.margins: 12
                    Repeater {
                        model: page.hours
                        Column {
                            width: (body.width - 24) / Math.max(1, page.hours.length)
                            spacing: 2
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: index === 0 ? "Now" : Qt.formatTime(modelData.time, "hh:mm")
                                font.pixelSize: 22; font.bold: index === 0; color: "#333"
                            }
                            Image {
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: 64; height: 64; sourceSize: Qt.size(96, 96); smooth: true
                                source: "qrc:/launcher/weather/" + (index === 0 ? page.cur.icon : modelData.icon) + ".png"
                            }
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: page.deg(index === 0 ? page.cur.temperature : modelData.temperature)
                                font.pixelSize: 30; font.bold: true
                            }
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                visible: modelData.rainChance !== undefined && modelData.rainChance >= 10
                                text: Math.round(modelData.rainChance) + " %"
                                font.pixelSize: 20; color: "#333"
                            }
                        }
                    }
                }
            }

            // ---- next days ----
            Rectangle {
                width: body.width; height: days.height + 24; radius: 16
                border.color: "black"; border.width: 2
                Column {
                    id: days
                    anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12; leftMargin: 20; rightMargin: 20 }
                    Repeater {
                        model: weather.daily
                        Item {
                            width: days.width; height: 62
                            Text {
                                anchors { left: parent.left; verticalCenter: parent.verticalCenter }
                                width: 190
                                text: index === 0 ? "Today" : Qt.formatDate(modelData.date, "dddd")
                                font.pixelSize: 28; font.bold: index === 0
                            }
                            Image {
                                id: dIcon
                                anchors { left: parent.left; leftMargin: 195; verticalCenter: parent.verticalCenter }
                                width: 50; height: 50; sourceSize: Qt.size(96, 96); smooth: true
                                source: "qrc:/launcher/weather/" + modelData.icon + ".png"
                            }
                            Text {
                                anchors { left: dIcon.right; leftMargin: 8; verticalCenter: parent.verticalCenter }
                                width: 90
                                text: modelData.rainChance >= 10 ? Math.round(modelData.rainChance) + " %" : ""
                                font.pixelSize: 22; color: "#333"
                            }
                            Text {
                                id: minT
                                anchors { right: bar.left; rightMargin: 14; verticalCenter: parent.verticalCenter }
                                text: page.deg(modelData.min); font.pixelSize: 28; color: "#444"
                            }
                            // temperature range of the day within the week's range
                            Rectangle {
                                id: bar
                                anchors { right: maxT.left; rightMargin: 14; verticalCenter: parent.verticalCenter }
                                width: days.width * 0.38; height: 12; radius: 6
                                color: "#e0e0e0"
                                Rectangle {
                                    readonly property real span: Math.max(1, page.weekMax - page.weekMin)
                                    x: (modelData.min - page.weekMin) / span * parent.width
                                    width: Math.max(12, (modelData.max - modelData.min) / span * parent.width)
                                    height: parent.height; radius: 6; color: "black"
                                }
                            }
                            Text {
                                id: maxT
                                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                                width: 70; horizontalAlignment: Text.AlignRight
                                text: page.deg(modelData.max); font.pixelSize: 28; font.bold: true
                            }
                        }
                    }
                }
            }

            // ---- conditions ----
            Grid {
                id: tiles
                width: body.width
                columns: 3; spacing: 16
                readonly property real tileW: (width - 2 * spacing) / 3
                Repeater {
                    model: [
                        { icon: "wind", label: "Wind", view: "",
                          value: page.cur.wind !== undefined ? Math.round(page.cur.wind) + (page.fahrenheit ? " mph" : " km/h") : "–",
                          sub: page.compass(page.cur.windDirection) + (page.cur.gusts ? "  ·  gusts " + Math.round(page.cur.gusts) : "") },
                        { icon: "humidity", label: "Humidity", view: "",
                          value: page.cur.humidity !== undefined ? Math.round(page.cur.humidity) + " %" : "–",
                          sub: page.cur.dewPoint !== undefined ? "Dew point " + page.deg(page.cur.dewPoint) : "" },
                        { icon: "uv", label: "UV index", view: "sun",
                          value: page.today.uv !== undefined ? Math.round(page.today.uv) : "–",
                          sub: page.uvLabel(page.today.uv) },
                        { icon: "rain", label: "Precipitation", view: "rain",
                          value: page.today.rain !== undefined ? (Math.round(page.today.rain * 10) / 10) + (page.fahrenheit ? " in" : " mm") : "–",
                          sub: page.today.rainChance !== undefined ? Math.round(page.today.rainChance) + " % chance today" : "" },
                        { icon: "pressure", label: "Pressure", view: "",
                          value: page.cur.pressure !== undefined ? Math.round(page.cur.pressure) + " hPa" : "–",
                          sub: "at sea level" },
                        { icon: "visibility", label: "Visibility", view: "",
                          value: page.cur.visibility !== undefined ? Math.round(page.cur.visibility / 1000) + " km" : "–",
                          sub: page.cur.cloudCover !== undefined ? "Clouds " + Math.round(page.cur.cloudCover) + " %" : "" },
                        { icon: "thermometer", label: "Feels like", view: "",
                          value: page.deg(page.cur.feelsLike),
                          sub: "Actual " + page.deg(page.cur.temperature) },
                        { icon: "humidity", label: "Air quality", view: "air",
                          value: weather.air.europeanAqi !== undefined ? Math.round(weather.air.europeanAqi) : "–",
                          sub: weather.air.label || "European AQI" },
                        { icon: "sunrise", label: "Sun", view: "sun",
                          value: page.today.sunrise ? Qt.formatTime(page.today.sunrise, "hh:mm") : "–",
                          sub: page.today.sunset ? "Sunset " + Qt.formatTime(page.today.sunset, "hh:mm") : "" }
                    ]
                    Rectangle {
                        width: tiles.tileW; height: 170; radius: 16
                        border.color: "black"; border.width: 2
                        Column {
                            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 18 }
                            spacing: 6
                            Row {
                                spacing: 8
                                Image { width: 36; height: 36; sourceSize: Qt.size(64, 64); smooth: true; source: "qrc:/launcher/ui/" + modelData.icon + ".png" }
                                Text { anchors.verticalCenter: parent.verticalCenter; text: modelData.label; font.pixelSize: 24; color: "#333" }
                            }
                            Text { text: modelData.value; font.pixelSize: 40; font.bold: true }
                            Text { width: parent.width; text: modelData.sub; font.pixelSize: 22; color: "#333"; elide: Text.ElideRight }
                        }
                        Text {   // has a sub-view
                            visible: modelData.view !== ""
                            anchors { right: parent.right; top: parent.top; margins: 14 }
                            text: "›"; font.pixelSize: 40; font.bold: true
                        }
                        color: tileMa.pressed && modelData.view !== "" ? "#dddddd" : "white"
                        MouseArea { id: tileMa; anchors.fill: parent; enabled: modelData.view !== ""; onClicked: page.sub = modelData.view }
                    }
                }
            }
        }
    }
}
