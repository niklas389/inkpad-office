import QtQuick

// Task widget (M3): open tasks of all lists from the planner (CalDAV), overdue and dated
// first. Tap the box to tick a task off (tap again to undo), tap the text to open the
// planner, Update syncs with the server.
Rectangle {
    id: w
    border.color: "black"; border.width: 3; radius: 12
    clip: true

    property date now: new Date()
    // stopped behind other apps (battery); fires at once when home comes back
    Timer { interval: 60000; running: launcher.inFront; repeat: true; triggeredOnStart: true; onTriggered: w.now = new Date() }

    // Tasks ticked off here stay visible (ticked) until the launcher restarts, so a
    // mistaken tap can be undone.
    property var doneHere: ({})

    readonly property var tasks: {
        taskStore.revision // re-evaluate when the data changes
        const out = []
        const lists = taskStore.lists
        for (let i = 0; i < lists.length; ++i) {
            const all = taskStore.tasksOf(lists[i].id, true)
            for (let j = 0; j < all.length; ++j) {
                const t = all[j]
                if (!t.completed || w.doneHere[t.id])
                    out.push(t)
            }
        }
        out.sort((a, b) => {
            if (a.hasDue !== b.hasDue)
                return a.hasDue ? -1 : 1
            if (a.hasDue && a.due.getTime() !== b.due.getTime())
                return a.due.getTime() - b.due.getTime()
            return b.priority - a.priority
        })
        return out
    }
    readonly property int openCount: tasks.filter(t => !t.completed).length

    function dueLabel(t) {
        if (!t.hasDue)
            return ""
        const today = new Date(w.now.getFullYear(), w.now.getMonth(), w.now.getDate())
        const due = new Date(t.due.getFullYear(), t.due.getMonth(), t.due.getDate())
        const diff = Math.round((due - today) / 86400000)
        if (diff < 0)
            return "Overdue · " + Qt.formatDate(due, "d MMM")
        if (diff === 0)
            return "Today"
        if (diff === 1)
            return "Tomorrow"
        if (diff < 7)
            return Qt.formatDate(due, "dddd")
        return Qt.formatDate(due, "d MMM")
    }

    Item {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 20 }
        height: 64
        Text {
            anchors { left: parent.left; verticalCenter: parent.verticalCenter }
            text: "Tasks" + (w.openCount > 0 ? "  " + w.openCount : "")
            font.pixelSize: 34; font.bold: true
            font.underline: titleMa.pressed
        }
        MouseArea {   // header: open the planner's task view
            id: titleMa
            anchors { left: parent.left; top: parent.top; bottom: parent.bottom; right: syncBtn.left }
            onClicked: launcher.openPlanner("tasks", new Date())
        }
        IconButton {
            id: syncBtn
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            icon: "refresh"
            busy: taskStore.busy
            enabled: taskStore.configured
            onClicked: taskStore.sync()
        }
    }
    Rectangle {
        id: rule
        anchors { left: parent.left; right: parent.right; top: header.bottom; topMargin: 12 }
        height: 2; color: "black"
    }

    Flickable {
        id: list
        anchors { left: parent.left; right: parent.right; top: rule.bottom; bottom: footer.top; margins: 20 }
        contentHeight: col.height
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height + 2
        clip: true
        readonly property bool more: contentY + height < contentHeight - 2
        Column {
            id: col
            width: list.width
            spacing: 4
            Text {
                visible: w.tasks.length === 0
                width: col.width; wrapMode: Text.Wrap
                text: taskStore.configured ? "No open tasks"
                                           : "No task server set up. Add [caldav] in the Planner's config.ini."
                font.pixelSize: 28; color: "#444"
            }
            Repeater {
                model: w.tasks
                Item {
                    readonly property var task: modelData
                    readonly property string due: w.dueLabel(task)
                    width: col.width
                    height: Math.max(box.height, textCol.height) + 16
                    Rectangle {
                        id: box
                        y: 4
                        width: 48; height: 48; radius: 6
                        border.color: "black"; border.width: 3
                        color: task.completed ? "black" : "white"
                        Text {
                            anchors.centerIn: parent
                            visible: task.completed
                            text: "✓"; color: "white"; font.pixelSize: 34; font.bold: true
                        }
                        MouseArea {
                            anchors.fill: parent; anchors.margins: -12
                            onClicked: {
                                const done = !task.completed
                                if (done) {
                                    const d = Object.assign({}, w.doneHere)
                                    d[task.id] = true
                                    w.doneHere = d
                                }
                                taskStore.setCompleted(task.id, done)
                            }
                        }
                    }
                    Column {
                        id: textCol
                        anchors { left: box.right; right: parent.right; leftMargin: 18 }
                        Text {
                            width: parent.width
                            text: task.title
                            font.pixelSize: 28; font.bold: !task.completed
                            font.strikeout: task.completed
                            color: task.completed ? "#888" : "black"
                            wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight
                        }
                        Text {
                            visible: due !== ""
                            text: due + (task.pending ? "  ·  not synced" : "")
                            font.pixelSize: 22; font.bold: due.startsWith("Overdue")
                            color: task.completed ? "#888" : "#333"
                        }
                        Text {
                            visible: due === "" && task.pending
                            text: "not synced"
                            font.pixelSize: 22; color: "#333"
                        }
                    }
                    Rectangle {   // tap feedback
                        anchors.fill: textCol; anchors.margins: -4
                        visible: taskMa.pressed; color: "#dddddd"; radius: 6; z: -1
                    }
                    MouseArea {
                        id: taskMa
                        anchors.fill: textCol
                        onClicked: launcher.openPlannerTask(task.id)
                    }
                }
            }
        }
    }

    Text {
        anchors { right: parent.right; bottom: parent.bottom; margins: 20 }
        visible: list.visible && list.more
        text: "More ▾"; font.pixelSize: 22; font.bold: true
    }
    Text {
        id: footer
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 20; rightMargin: 120 }
        elide: Text.ElideRight
        // Store messages start with "Tasks: "; the widget title already says that.
        readonly property string msg: taskStore.status.replace(/^Tasks: /, "")
        readonly property bool problem: /fail|could not|changed elsewhere/i.test(msg)
        text: taskStore.pending > 0 ? taskStore.pending + " change(s) waiting to sync · " + msg
              : !problem && !taskStore.busy && taskStore.lastSync.getTime() > 0
                ? "Updated " + Qt.formatTime(taskStore.lastSync, "hh:mm") : msg
        font.pixelSize: 22; color: "#666"
    }
}
