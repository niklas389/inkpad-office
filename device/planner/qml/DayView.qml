import QtQuick

// Agenda of one day: all-day events first, then timed events. Tap an event for details.
Item {
    id: dayView
    readonly property date day: root.dayStart(root.anchor)
    readonly property var events: {
        calendar.revision;
        return calendar.eventsBetween(day, root.addDays(day, 1));
    }
    // Tasks due this day (today: also overdue ones), shown above the events.
    readonly property bool isToday: root.sameDay(day, new Date())
    readonly property var dueTasks: { tasks.revision; return tasks.tasksDue(day, isToday); }
    readonly property int taskRows: Math.min(dueTasks.length, 4)
    readonly property real eventsTop: taskBlock.height
    readonly property int perPage: Math.max(1, Math.floor((height - eventsTop) / 150))
    property int page: 0
    onDayChanged: page = 0
    readonly property int pages: Math.max(1, Math.ceil(events.length / perPage))

    Column {
        id: taskBlock
        width: parent.width
        visible: tasks.configured
        Item {
            width: parent.width; height: tasks.configured ? 104 : 0
            Text { anchors.verticalCenter: parent.verticalCenter; font.pixelSize: root.fontBody; font.bold: true
                   text: root.t("Tasks") + (dayView.dueTasks.length > dayView.taskRows
                         ? "  (" + root.t("+%1 more").arg(dayView.dueTasks.length - dayView.taskRows) + ")" : "") }
            Btn { anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                  text: "+ " + root.t("New task"); onClicked: root.newTask("", dayView.day) }
        }
        Repeater {
            model: dayView.dueTasks.slice(0, dayView.taskRows)
            TaskRow { task: modelData; showDue: !root.sameDay(modelData.due, dayView.day) }
        }
        Rectangle { width: parent.width; height: tasks.configured ? 6 : 0; color: "black" }
    }

    Text {
        visible: dayView.events.length === 0
        anchors { horizontalCenter: parent.horizontalCenter; top: taskBlock.bottom; topMargin: 80 }
        font.pixelSize: root.fontBody
        color: "#555555"
        text: calendar.configured ? root.t("No events") : calendar.status
        width: parent.width - 80
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignHCenter
    }

    Column {
        y: dayView.eventsTop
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
                        if (modelData.allDay) return root.t("All day");
                        // Show the date for events that start or end on another day.
                        const s = root.sameDay(modelData.start, dayView.day) ? root.timeText(modelData.start)
                                : modelData.start.toLocaleDateString(root.loc, root.df("d MMM"));
                        const e = root.sameDay(modelData.end, dayView.day) || +modelData.end === +root.addDays(dayView.day, 1)
                                ? root.timeText(modelData.end) : modelData.end.toLocaleDateString(root.loc, root.df("d MMM"));
                        return s + "\n" + e;
                    }
                }
                Column {
                    x: 330; y: 20; width: parent.width - 340
                    Row {
                        width: parent.width; spacing: 10
                        Tag { id: dTag; size: 40; anchors.verticalCenter: parent.verticalCenter
                              marker: modelData.marker; icon: modelData.icon }
                        Text { width: parent.width - dTag.width - (dTag.shown ? 10 : 0); elide: Text.ElideRight
                               font.pixelSize: root.fontBody; font.bold: true; text: modelData.title }
                    }
                    Text { width: parent.width; elide: Text.ElideRight; font.pixelSize: root.fontSmall
                           visible: text.length > 0; text: modelData.location }
                }
                TapHandler { onTapped: root.showEvent(modelData) }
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
