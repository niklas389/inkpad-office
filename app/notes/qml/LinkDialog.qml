import QtQuick

// Links the lasso selection to a planner day or task. Also lists this
// page's links so they can be removed.
Rectangle {
    id: dlg
    visible: false
    color: "#80ffffff"
    property string tab: "day"
    property date month: new Date()
    property date picked: new Date()
    property var tasks: []
    signal closed()
    MouseArea { anchors.fill: parent }

    function open() {
        tasks = notes.plannerTasks()
        picked = new Date()
        month = new Date(picked.getFullYear(), picked.getMonth(), 1)
        visible = true
    }
    function iso(d) { return Qt.formatDate(d, "yyyy-MM-dd") }
    function shiftMonth(n) { month = new Date(month.getFullYear(), month.getMonth() + n, 1) }
    // first cell = Monday on or before the 1st
    function cellDate(i) {
        const first = new Date(month.getFullYear(), month.getMonth(), 1)
        const lead = (first.getDay() + 6) % 7
        return new Date(month.getFullYear(), month.getMonth(), 1 - lead + i)
    }

    Rectangle {
        id: box
        anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 40 }
        width: parent.width - 120
        height: parent.height - 80
        color: "white"; border.color: "black"; border.width: 3; radius: 8

        Row {
            id: tabs
            x: 24; y: 24
            spacing: 10
            Text { text: "Link to"; font.pixelSize: 32; font.bold: true; anchors.verticalCenter: parent.verticalCenter; width: 140 }
            Btn { text: "Calendar day"; active: dlg.tab === "day"; onClicked: dlg.tab = "day" }
            Btn { text: "Task"; active: dlg.tab === "task"; onClicked: dlg.tab = "task" }
        }

        // ---- day picker
        Column {
            visible: dlg.tab === "day"
            anchors { left: parent.left; right: parent.right; top: tabs.bottom; margins: 24 }
            spacing: 12
            Row {
                spacing: 12
                Btn { icon: "prev"; onClicked: dlg.shiftMonth(-1) }
                Text { anchors.verticalCenter: parent.verticalCenter; width: 340; horizontalAlignment: Text.AlignHCenter; text: Qt.formatDate(dlg.month, "MMMM yyyy"); font.pixelSize: 30 }
                Btn { icon: "next"; onClicked: dlg.shiftMonth(1) }
                Btn { text: "Today"; onClicked: { dlg.picked = new Date(); dlg.month = new Date(dlg.picked.getFullYear(), dlg.picked.getMonth(), 1) } }
            }
            Grid {
                columns: 7
                spacing: 6
                Repeater {
                    model: ["Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"]
                    Text { width: 140; horizontalAlignment: Text.AlignHCenter; text: modelData; font.pixelSize: 22; color: "#444444" }
                }
                Repeater {
                    model: 42
                    Rectangle {
                        required property int index
                        readonly property date d: dlg.cellDate(index)
                        readonly property bool inMonth: d.getMonth() === dlg.month.getMonth()
                        readonly property bool sel: dlg.iso(d) === dlg.iso(dlg.picked)
                        width: 140; height: 76
                        border.width: dlg.iso(d) === dlg.iso(new Date()) ? 3 : 1
                        border.color: "black"
                        color: sel ? "black" : "white"
                        Text { anchors.centerIn: parent; text: d.getDate(); font.pixelSize: 28; color: parent.sel ? "white" : (parent.inMonth ? "black" : "#aaaaaa") }
                        MouseArea { anchors.fill: parent; onClicked: dlg.picked = parent.d }
                    }
                }
            }
            Btn {
                text: "Link to " + Qt.formatDate(dlg.picked, "ddd d MMM yyyy")
                onClicked: { notes.addLink("day", dlg.iso(dlg.picked), Qt.formatDate(dlg.picked, "ddd d MMM")); dlg.closed() }
            }
        }

        // ---- task list (open tasks from the planner)
        ListView {
            id: taskList
            visible: dlg.tab === "task"
            anchors { left: parent.left; right: parent.right; top: tabs.bottom; bottom: existing.top; margins: 24 }
            clip: true
            spacing: 8
            boundsBehavior: Flickable.StopAtBounds
            model: dlg.tasks
            delegate: Rectangle {
                required property var modelData
                width: taskList.width; height: 76
                border.width: 2; border.color: "black"; radius: 6
                Text {
                    anchors { left: parent.left; leftMargin: 20; right: due.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
                    text: modelData.title; font.pixelSize: 28; elide: Text.ElideRight
                }
                Text { id: due; anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter } text: modelData.due; font.pixelSize: 22; color: "#444444" }
                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        const t = modelData.title.length > 28 ? modelData.title.substring(0, 27) + "…" : modelData.title
                        notes.addLink("task", modelData.id, t)
                        dlg.closed()
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: taskList.count === 0
                width: parent.width
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignHCenter
                text: "No open tasks found.\nOpen the planner once so it can save its task list."
                font.pixelSize: 26; color: "#444444"
            }
        }

        // ---- links already on this page
        Column {
            id: existing
            anchors { left: parent.left; right: parent.right; bottom: cancel.top; margins: 24 }
            spacing: 8
            Text { visible: notes.links.length > 0; text: "Links on this page"; font.pixelSize: 24; font.bold: true }
            Repeater {
                model: notes.links
                Row {
                    required property var modelData
                    spacing: 12
                    Text { anchors.verticalCenter: parent.verticalCenter; width: 600; elide: Text.ElideRight; font.pixelSize: 24
                           text: (modelData.kind === "day" ? "Day: " : "Task: ") + modelData.label }
                    Btn { text: "Remove"; onClicked: notes.removeLink(modelData.index) }
                }
            }
        }
        Btn {
            id: cancel
            anchors { left: parent.left; bottom: parent.bottom; margins: 24 }
            text: "Cancel"
            onClicked: dlg.closed()
        }
    }
}
