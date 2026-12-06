import QtQuick

// Settings of one widget (M6), from Edit home screen > Settings…  Currently the calendar
// widget's range; the weather widget has its own page (WeatherSettings).
Rectangle {
    id: s
    property string widget: ""
    signal closed()
    color: "white"; border.color: "black"; border.width: 3; radius: 12
    height: col.height + 56

    Column {
        id: col
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 28 }
        spacing: 24
        Item {
            width: parent.width; height: 72
            Text { anchors.verticalCenter: parent.verticalCenter; text: "Calendar widget"; font.pixelSize: 40; font.bold: true }
            SmallButton {
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                height: 72; radius: 36; text: "Close"
                onClicked: s.closed()
            }
        }
        Text { text: "Days shown"; font.pixelSize: 30 }
        Row {
            spacing: 16
            Repeater {
                model: [1, 2, 7]
                SmallButton {
                    height: 72; radius: 36
                    text: modelData === 1 ? "Today" : modelData === 2 ? "Today and tomorrow" : "7 days"
                    selected: launcher.calendarDays === modelData
                    onClicked: launcher.setCalendarDays(modelData)
                }
            }
        }
        Text {
            width: parent.width; wrapMode: Text.Wrap
            text: "Calendars, their names, icons and markers are set in the Planner (its settings page)."
            font.pixelSize: 24; color: "#444"
        }
    }
}
