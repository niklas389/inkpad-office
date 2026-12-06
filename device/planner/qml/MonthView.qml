import QtQuick

// Month grid: 6 weeks x 7 days. Tapping a day opens the day view.
Item {
    id: month
    readonly property date first: new Date(root.anchor.getFullYear(), root.anchor.getMonth(), 1)
    readonly property date gridStart: root.weekStart(first)
    readonly property int headerH: 56
    readonly property real cellW: width / 7
    readonly property real cellH: (height - headerH) / 6
    readonly property int maxLines: Math.max(1, Math.floor((cellH - 60) / 36))

    // Events of the whole grid, re-read when the feed changes.
    readonly property var events: {
        calendar.revision;
        return calendar.eventsBetween(gridStart, root.addDays(gridStart, 42));
    }
    readonly property var taskCounts: { tasks.revision; return tasks.countsPerDay(gridStart, 42); }
    function eventsOn(day) {
        const next = root.addDays(day, 1);
        return events.filter(e => e.start < next && (e.end > day || (+e.end === +e.start && e.start >= day)));
    }

    Row {
        Repeater {
            model: 7
            Text {
                width: month.cellW; height: month.headerH
                horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                font.pixelSize: root.fontSmall; font.bold: true
                text: root.addDays(month.gridStart, index).toLocaleDateString(root.loc, "ddd")
            }
        }
    }

    Grid {
        y: month.headerH
        columns: 7
        Repeater {
            model: 42
            Rectangle {
                id: cell
                readonly property date day: root.addDays(month.gridStart, index)
                readonly property bool inMonth: day.getMonth() === month.first.getMonth()
                readonly property bool isToday: root.sameDay(day, new Date())
                readonly property var dayEvents: month.eventsOn(day)
                width: month.cellW; height: month.cellH
                color: "white"; border.color: "black"; border.width: 1

                Rectangle {
                    x: 8; y: 6; width: 52; height: 52; radius: 26
                    color: cell.isToday ? "black" : "white"
                    Text {
                        anchors.centerIn: parent
                        text: cell.day.getDate()
                        font.pixelSize: root.fontBody; font.bold: cell.isToday
                        color: cell.isToday ? "white" : (cell.inMonth ? "black" : "#999999")
                    }
                }
                Text {
                    // Open tasks due that day.
                    anchors { right: parent.right; rightMargin: 10; top: parent.top; topMargin: 12 }
                    visible: month.taskCounts[index] > 0
                    font.pixelSize: 26; font.bold: true
                    text: "☐ " + month.taskCounts[index]
                }
                Column {
                    id: evCol
                    x: 8; y: 62; width: parent.width - 16
                    Repeater {
                        model: cell.dayEvents.slice(0, month.maxLines)
                        Row {
                            property var ev: modelData
                            width: parent.width; spacing: 4
                            Tag { id: mTag; size: 28; anchors.verticalCenter: parent.verticalCenter
                                  marker: modelData.marker; icon: modelData.icon
                                  opacity: cell.inMonth ? 1 : 0.5 }
                            Text {
                                width: parent.width - mTag.width - (mTag.shown ? 4 : 0)
                                elide: Text.ElideRight
                                font.pixelSize: 26
                                font.bold: modelData.allDay
                                color: cell.inMonth ? "black" : "#777777"
                                text: (modelData.allDay ? "" : root.timeText(modelData.start) + " ") + modelData.title
                            }
                        }
                    }
                    Text {
                        visible: cell.dayEvents.length > month.maxLines
                        font.pixelSize: 24
                        text: root.t("+%1 more").arg(cell.dayEvents.length - month.maxLines)
                    }
                }
                // Tap on an event line: event popup. Elsewhere in the cell: day view.
                TapHandler {
                    onTapped: (ev) => {
                        const hit = evCol.childAt(ev.position.x - evCol.x, ev.position.y - evCol.y);
                        if (hit && hit.ev) root.showEvent(hit.ev);
                        else root.openDay(cell.day);
                    }
                }
            }
        }
    }
}
