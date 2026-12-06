import QtQuick

// Agenda of one day: all-day events first, then timed events. Tap an event for details.
Item {
    id: dayView
    readonly property date day: root.dayStart(root.anchor)
    readonly property var events: {
        calendar.revision;
        return calendar.eventsBetween(day, root.addDays(day, 1));
    }
    readonly property int perPage: Math.max(1, Math.floor(height / 150))
    property int page: 0
    onDayChanged: page = 0
    readonly property int pages: Math.max(1, Math.ceil(events.length / perPage))

    Text {
        visible: dayView.events.length === 0
        anchors.centerIn: parent
        font.pixelSize: root.fontBody
        color: "#555555"
        text: calendar.configured ? qsTr("No events") : calendar.status
        width: parent.width - 80
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignHCenter
    }

    Column {
        width: parent.width
        Repeater {
            model: dayView.events.slice(dayView.page * dayView.perPage, (dayView.page + 1) * dayView.perPage)
            Rectangle {
                width: parent.width; height: 150
                color: "white"
                Rectangle { width: parent.width; height: 2; anchors.bottom: parent.bottom; color: "black" }
                Text {
                    x: 8; y: 20; width: 300
                    font.pixelSize: root.fontBody
                    font.bold: modelData.allDay
                    text: {
                        if (modelData.allDay) return qsTr("All day");
                        // Show the date for events that start or end on another day.
                        const s = root.sameDay(modelData.start, dayView.day) ? root.timeText(modelData.start)
                                : modelData.start.toLocaleDateString(root.loc, "d MMM");
                        const e = root.sameDay(modelData.end, dayView.day) || +modelData.end === +root.addDays(dayView.day, 1)
                                ? root.timeText(modelData.end) : modelData.end.toLocaleDateString(root.loc, "d MMM");
                        return s + "\n" + e;
                    }
                }
                Column {
                    x: 330; y: 20; width: parent.width - 340
                    Text { width: parent.width; elide: Text.ElideRight; font.pixelSize: root.fontBody; font.bold: true
                           text: modelData.title }
                    Text { width: parent.width; elide: Text.ElideRight; font.pixelSize: root.fontSmall
                           visible: text.length > 0; text: modelData.location }
                }
                TapHandler { onTapped: root.selected = modelData }
            }
        }
    }

    // Paging instead of scrolling (no flicking on E-Ink).
    Row {
        visible: dayView.pages > 1
        anchors { bottom: parent.bottom; right: parent.right; bottomMargin: 12 }
        spacing: 12
        Btn { text: "▲"; minWidth: 92; onClicked: dayView.page = Math.max(0, dayView.page - 1) }
        Text { height: 92; verticalAlignment: Text.AlignVCenter; font.pixelSize: root.fontSmall
               text: (dayView.page + 1) + " / " + dayView.pages }
        Btn { text: "▼"; minWidth: 92; onClicked: dayView.page = Math.min(dayView.pages - 1, dayView.page + 1) }
    }
}
