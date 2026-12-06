import QtQuick

// Seven day columns with an all-day row and a time grid. Overlapping events share
// the column width. Tap a day header for the day view, an event for details.
Item {
    id: week
    readonly property date start: root.weekStart(root.anchor)
    readonly property int timeW: 90
    readonly property real colW: (width - timeW) / 7
    readonly property int headH: 84

    readonly property var events: {
        calendar.revision;
        return calendar.eventsBetween(start, root.addDays(start, 7));
    }

    // Visible hours: the configured range, widened to fit this week's events.
    readonly property var hours: {
        let first = settings.dayStartHour, last = settings.dayEndHour;
        for (const e of events) {
            if (e.allDay) continue;
            if (root.sameDay(e.start, e.end) || +e.end === +root.addDays(root.dayStart(e.start), 1)) {
                first = Math.min(first, e.start.getHours());
                const endHour = root.sameDay(e.start, e.end) ? e.end.getHours() + (e.end.getMinutes() > 0 ? 1 : 0) : 24;
                last = Math.max(last, endHour);
            }
        }
        return { first: first, last: Math.min(24, last) };
    }

    function allDayOn(day) {
        const next = root.addDays(day, 1);
        return events.filter(e => (e.allDay || (e.end - e.start) >= 86400000) && e.start < next && e.end > day);
    }
    // Timed events of one day, clipped to the day, with overlap columns assigned.
    function timedOn(day) {
        const next = root.addDays(day, 1);
        const list = events.filter(e => !e.allDay && (e.end - e.start) < 86400000 && e.start < next
                                        && (e.end > day || (+e.end === +e.start && e.start >= day)))
                           .map(e => ({ ev: e, s: Math.max(+e.start, +day), t: Math.min(+e.end, +next) }));
        list.sort((a, b) => a.s - b.s);
        // Greedy lanes within clusters of overlapping events.
        let cluster = [], clusterEnd = 0;
        const flush = () => {
            const lanes = [];
            for (const it of cluster) {
                let lane = lanes.findIndex(end => end <= it.s);
                if (lane < 0) { lane = lanes.length; lanes.push(0); }
                lanes[lane] = Math.max(it.t, it.s + 15 * 60000);
                it.lane = lane;
            }
            for (const it of cluster) it.lanes = lanes.length;
            cluster = [];
        };
        for (const it of list) {
            if (cluster.length && it.s >= clusterEnd) flush();
            cluster.push(it);
            clusterEnd = Math.max(clusterEnd, it.t, it.s + 15 * 60000);
        }
        flush();
        return list;
    }

    readonly property int allDayRows: {
        let n = 0;
        for (let i = 0; i < 7; ++i) n = Math.max(n, allDayOn(root.addDays(start, i)).length);
        return Math.min(n, 3);
    }
    readonly property int allDayH: allDayRows * 44 + (allDayRows ? 8 : 0)
    readonly property real gridTop: headH + allDayH
    readonly property real hourH: (height - gridTop) / Math.max(1, hours.last - hours.first)

    // Day headers
    Repeater {
        model: 7
        Rectangle {
            readonly property date day: root.addDays(week.start, index)
            readonly property bool isToday: root.sameDay(day, new Date())
            x: week.timeW + index * week.colW; width: week.colW; height: week.headH
            color: isToday ? "black" : "white"
            Text {
                anchors.centerIn: parent
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: root.fontSmall; font.bold: true
                color: parent.isToday ? "white" : "black"
                text: parent.day.toLocaleDateString(root.loc, "ddd") + "\n" + parent.day.getDate()
            }
            TapHandler { onTapped: root.openDay(parent.day) }
        }
    }

    // All-day row
    Repeater {
        model: 7
        Column {
            readonly property date day: root.addDays(week.start, index)
            readonly property var items: week.allDayOn(day)
            x: week.timeW + index * week.colW + 3; y: week.headH + 4; width: week.colW - 6
            spacing: 4
            Repeater {
                model: parent.items.slice(0, 3)
                Rectangle {
                    width: parent.width; height: 40; color: "black"; radius: 6
                    Tag { id: adTag; x: 4; anchors.verticalCenter: parent.verticalCenter; size: 32
                          marker: modelData.marker; icon: modelData.icon }
                    Text { anchors { fill: parent; leftMargin: adTag.width + 10; rightMargin: 4 }
                           verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
                           color: "white"; font.pixelSize: 24; text: modelData.title }
                    TapHandler { onTapped: root.showEvent(modelData) }
                }
            }
        }
    }

    // Hour lines and labels
    Repeater {
        model: week.hours.last - week.hours.first + 1
        Item {
            y: week.gridTop + index * week.hourH
            width: week.width
            Rectangle { x: week.timeW; width: parent.width - week.timeW; height: 1; color: "#999999" }
            Text {
                visible: index < week.hours.last - week.hours.first
                x: 0; y: 4; width: week.timeW - 10
                horizontalAlignment: Text.AlignRight
                font.pixelSize: 24
                text: (week.hours.first + index) + ":00"
            }
        }
    }
    // Day separators
    Repeater {
        model: 8
        Rectangle { x: week.timeW + index * week.colW; y: 0; width: 2; height: week.height; color: "black" }
    }

    // Timed events
    Repeater {
        model: 7
        Item {
            readonly property date day: root.addDays(week.start, index)
            readonly property var items: week.timedOn(day)
            x: week.timeW + index * week.colW; y: week.gridTop
            width: week.colW; height: week.height - week.gridTop
            Repeater {
                model: parent.items
                Rectangle {
                    readonly property real yTop: (modelData.s - (+parent.day + week.hours.first * 3600000)) / 3600000 * week.hourH
                    readonly property real yBottom: (modelData.t - (+parent.day + week.hours.first * 3600000)) / 3600000 * week.hourH
                    x: 4 + modelData.lane * (parent.width - 8) / modelData.lanes
                    width: (parent.width - 8) / modelData.lanes - 4
                    y: Math.max(0, yTop)
                    height: Math.max(44, Math.min(parent.height, yBottom) - Math.max(0, yTop) - 2)
                    color: "white"; border.color: "black"; border.width: 3; radius: 6
                    clip: true
                    Column {
                        anchors { fill: parent; margins: 6 }
                        spacing: 2
                        Row {
                            spacing: 6
                            Tag { size: 28; marker: modelData.ev.marker; icon: modelData.ev.icon }
                            Text { font.pixelSize: 24; font.bold: true; text: root.timeText(modelData.ev.start) }
                        }
                        Text {
                            width: parent.width
                            height: Math.max(0, parent.height - 32)
                            wrapMode: Text.Wrap; elide: Text.ElideRight
                            font.pixelSize: 24
                            text: modelData.ev.title
                        }
                    }
                    TapHandler { onTapped: root.showEvent(modelData.ev) }
                }
            }
        }
    }
}
