import QtQuick

// Calendar widget (M3): events of today and the next days from the planner's calendars.
// Range 1, 2 or 7 days (saved in the config), update button, tap an event to open the planner.
Rectangle {
    id: w
    border.color: "black"; border.width: 3; radius: 12
    clip: true

    property date now: new Date()
    Timer { interval: 60000; running: true; repeat: true; onTriggered: w.now = new Date() }

    readonly property int days: launcher.calendarDays
    readonly property var sections: {
        calendarStore.revision // re-evaluate when the data changes
        const out = []
        const start = new Date(w.now.getFullYear(), w.now.getMonth(), w.now.getDate())
        for (let i = 0; i < w.days; ++i) {
            const from = new Date(start.getFullYear(), start.getMonth(), start.getDate() + i)
            const to = new Date(start.getFullYear(), start.getMonth(), start.getDate() + i + 1)
            out.push({ day: from, offset: i, events: calendarStore.eventsBetween(from, to) })
        }
        return out
    }

    function dayLabel(d, offset) {
        const name = offset === 0 ? "Today" : offset === 1 ? "Tomorrow" : Qt.formatDate(d, "dddd")
        return name + ", " + Qt.formatDate(d, "d MMM")
    }
    function timeLabel(e, day) {
        if (e.allDay)
            return "All day"
        const dayStart = day.getTime(), dayEnd = dayStart + 86400000
        const s = e.start.getTime() < dayStart ? "…" : Qt.formatTime(e.start, "hh:mm")
        const en = e.end.getTime() > dayEnd ? "…" : Qt.formatTime(e.end, "hh:mm")
        return s + "–" + en
    }

    // ---- header: title, range, update ----
    Item {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 20 }
        height: 64
        Text {
            id: calTitle
            anchors { left: parent.left; verticalCenter: parent.verticalCenter }
            visible: header.width - buttons.width >= implicitWidth + 12
            text: "Calendar"; font.pixelSize: 34; font.bold: true
            font.underline: titleMa.pressed
        }
        MouseArea {   // header: open the planner (day view for 1 day, else week view)
            id: titleMa
            anchors { left: parent.left; top: parent.top; bottom: parent.bottom; right: buttons.left }
            onClicked: launcher.openPlanner(w.days === 1 ? "day" : "week", new Date())
        }
        Row {
            id: buttons
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            spacing: 10
            Repeater {
                model: [1, 2, 7]
                SmallButton {
                    text: modelData === 1 ? "1 day" : modelData + " days"
                    selected: w.days === modelData
                    onClicked: if (!selected) launcher.setCalendarDays(modelData)
                }
            }
            SmallButton {
                text: calendarStore.busy ? "Updating" : "Update"
                enabled: calendarStore.configured && !calendarStore.busy
                onClicked: calendarStore.refresh()
            }
        }
    }
    Rectangle {
        id: rule
        anchors { left: parent.left; right: parent.right; top: header.bottom; topMargin: 12 }
        height: 2; color: "black"
    }

    // ---- events ----
    Flickable {
        id: list
        anchors { left: parent.left; right: parent.right; top: rule.bottom; bottom: footer.top; margins: 20 }
        contentHeight: col.height
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height + 2
        clip: true
        readonly property bool more: contentY + height < contentHeight - 2
        visible: calendarStore.configured
        Column {
            id: col
            width: list.width
            spacing: 6
            Repeater {
                model: w.sections
                Column {
                    id: section
                    readonly property date sectionDay: modelData.day
                    width: col.width
                    spacing: 4
                    Text {
                        visible: w.days > 1
                        text: w.dayLabel(modelData.day, modelData.offset)
                        font.pixelSize: 26; font.bold: true; color: "#444"
                        topPadding: index > 0 ? 12 : 0
                    }
                    Text {
                        visible: modelData.events.length === 0
                        text: "No events"
                        font.pixelSize: 28; color: "#777"
                    }
                    Repeater {
                        model: modelData.events
                        Item {
                            readonly property var ev: modelData
                            readonly property bool past: !ev.allDay && ev.end.getTime() <= w.now.getTime()
                            width: col.width
                            height: Math.max(timeText.height, titleText.height) + 12
                            Text {
                                id: timeText
                                width: 196
                                text: w.timeLabel(ev, section.sectionDay)
                                font.pixelSize: 28; color: parent.past ? "#888" : "black"
                            }
                            Tag {
                                id: tag
                                anchors { left: timeText.right; leftMargin: 8; top: parent.top; topMargin: 2 }
                                marker: ev.marker || ""
                                icon: ev.icon || ""
                                size: 32
                            }
                            Text {
                                id: titleText
                                anchors { left: tag.right; right: parent.right; leftMargin: tag.shown ? 8 : 0 }
                                text: ev.title + (ev.location ? "  ·  " + ev.location : "")
                                font.pixelSize: 28; font.bold: !parent.past
                                color: parent.past ? "#888" : "black"
                                wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight
                            }
                            Rectangle {   // tap feedback
                                anchors.fill: parent; anchors.margins: -4
                                visible: evMa.pressed; color: "#dddddd"; radius: 6; z: -1
                            }
                            MouseArea {
                                id: evMa
                                anchors.fill: parent
                                onClicked: launcher.openPlannerEvent(ev.uid || "", section.sectionDay)
                            }
                        }
                    }
                }
            }
        }
    }
    Text {
        visible: !calendarStore.configured
        anchors { left: parent.left; right: parent.right; top: rule.bottom; margins: 20 }
        wrapMode: Text.Wrap
        text: "No calendar set up. Add an ics_url in the Planner's config.ini."
        font.pixelSize: 28; color: "#444"
    }

    // ---- footer: status ----
    Text {
        anchors { right: parent.right; bottom: parent.bottom; margins: 20 }
        visible: list.visible && list.more
        text: "More ▾"; font.pixelSize: 22; font.bold: true
    }
    Text {
        id: footer
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 20; rightMargin: 120 }
        elide: Text.ElideRight
        text: calendarStore.lastSync.getTime() > 0
              && (calendarStore.status === "Up to date" || calendarStore.status === "Showing saved calendar")
              ? "Updated " + Qt.formatTime(calendarStore.lastSync, "hh:mm")
              : calendarStore.status
        font.pixelSize: 22; color: "#666"
    }
}
