import QtQuick

// Weather settings overlay (M5): search a place (Open-Meteo geocoding), units, update now.
Rectangle {
    id: s
    signal closed()
    color: "white"; border.color: "black"; border.width: 3; radius: 12

    function runSearch() {
        Qt.inputMethod.hide()
        weather.search(field.text)
    }

    Column {
        id: col
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 28 }
        spacing: 20
        Item {
            width: parent.width; height: 72
            Text { anchors.verticalCenter: parent.verticalCenter; text: "Weather"; font.pixelSize: 40; font.bold: true }
            SmallButton {
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                height: 72; radius: 36; text: "Close"
                onClicked: { Qt.inputMethod.hide(); s.closed() }
            }
        }
        Text {
            width: parent.width; wrapMode: Text.Wrap
            text: weather.configured ? "Place: " + weather.place : "No place set yet."
            font.pixelSize: 30
        }
        Row {
            spacing: 16
            Text { anchors.verticalCenter: parent.verticalCenter; text: "Units"; font.pixelSize: 28 }
            SmallButton { text: "°C, km/h"; selected: weather.units !== "fahrenheit"; onClicked: launcher.setWeather("", 0, 0, "celsius") }
            SmallButton { text: "°F, mph"; selected: weather.units === "fahrenheit"; onClicked: launcher.setWeather("", 0, 0, "fahrenheit") }
            SmallButton { text: weather.busy ? "Updating…" : "Update now"; enabled: weather.configured && !weather.busy; onClicked: weather.refresh() }
        }
        Row {
            spacing: 16
            Text { anchors.verticalCenter: parent.verticalCenter; text: "Widget"; font.pixelSize: 28 }
            SmallButton { text: "Days as rows"; selected: launcher.widgetOptions.weather_style !== "columns"; onClicked: launcher.setWidgetOption("weather_style", "list") }
            SmallButton { text: "Days as columns"; selected: launcher.widgetOptions.weather_style === "columns"; onClicked: launcher.setWidgetOption("weather_style", "columns") }
        }
        Text {
            visible: weather.error !== ""
            width: parent.width; wrapMode: Text.Wrap
            text: weather.error; font.pixelSize: 24; color: "#444"
        }
        Rectangle { width: parent.width; height: 2; color: "black" }
        Text { text: "Find a place"; font.pixelSize: 30; font.bold: true }
        Row {
            width: parent.width
            spacing: 16
            Rectangle {
                width: parent.width - searchBtn.width - 16; height: 72; radius: 8
                border.color: "black"; border.width: 2
                TextInput {
                    id: field
                    anchors { fill: parent; leftMargin: 16; rightMargin: 16 }
                    verticalAlignment: TextInput.AlignVCenter
                    font.pixelSize: 32
                    clip: true
                    inputMethodHints: Qt.ImhNoPredictiveText
                    onAccepted: s.runSearch()
                    onActiveFocusChanged: if (activeFocus) Qt.inputMethod.show()
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: field.text === "" && !field.activeFocus
                        text: "City or town"; font.pixelSize: 32; color: "#999"
                    }
                }
                MouseArea { anchors.fill: parent; onClicked: { field.forceActiveFocus(); Qt.inputMethod.show() } }
            }
            SmallButton {
                id: searchBtn
                height: 72; radius: 36
                text: weather.searching ? "Searching…" : "Search"
                enabled: !weather.searching
                onClicked: s.runSearch()
            }
        }
        Text {
            visible: weather.searchError !== ""
            text: weather.searchError; font.pixelSize: 26; color: "#444"
        }

    }

    Flickable {
        id: results
        anchors { left: parent.left; right: parent.right; top: col.bottom; bottom: parent.bottom; margins: 28; topMargin: 12 }
        contentHeight: resCol.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height + 2
        Column {
            id: resCol
            width: results.width
            spacing: 8
            Repeater {
                model: weather.searchResults
                Rectangle {
                    width: results.width; height: 84; radius: 8
                    color: rma.pressed ? "#dddddd" : "white"
                    border.color: "#999999"; border.width: 1
                    Column {
                        anchors { left: parent.left; leftMargin: 20; right: parent.right; verticalCenter: parent.verticalCenter }
                        Text { text: modelData.name; font.pixelSize: 30; font.bold: true }
                        Text { text: modelData.detail; font.pixelSize: 22; color: "#444"; width: parent.width; elide: Text.ElideRight }
                    }
                    MouseArea {
                        id: rma
                        anchors.fill: parent
                        onClicked: launcher.setWeather(modelData.detail ? modelData.name + ", " + modelData.detail.split(", ")[0] : modelData.name, modelData.latitude, modelData.longitude, weather.units)
                    }
                }
            }
        }
    }
}
