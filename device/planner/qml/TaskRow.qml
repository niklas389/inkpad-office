import QtQuick

// One task: tap the box to complete, tap the text to edit.
Rectangle {
    id: row
    property var task
    property bool showDue: true
    width: parent ? parent.width : 0
    height: 120
    color: "white"
    Rectangle { width: parent.width; height: 2; anchors.bottom: parent.bottom; color: "black" }

    readonly property bool overdue: task.hasDue && !task.completed
        && root.dayStart(task.due) < root.dayStart(new Date())

    Rectangle {
        id: box
        x: 8; anchors.verticalCenter: parent.verticalCenter
        width: 64; height: 64; radius: 6
        border.color: "black"; border.width: 4
        color: row.task.completed ? "black" : "white"
        Text { anchors.centerIn: parent; text: "✓"; color: "white"; font.pixelSize: 44; visible: row.task.completed }
        TapHandler {
            // Generous touch area around the box.
            margin: 28
            onTapped: if (!root.tapBlocked()) tasks.setCompleted(row.task.id, !row.task.completed)
        }
    }
    Column {
        anchors { left: box.right; leftMargin: 28; right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
        Text {
            width: parent.width; elide: Text.ElideRight
            font.pixelSize: root.fontBody; font.bold: !row.task.completed
            font.strikeout: row.task.completed
            color: row.task.completed ? "#777777" : "black"
            text: root.t(row.task.title) + (row.task.pending ? "  ↑" : "")
        }
        Text {
            visible: row.showDue && row.task.hasDue
            font.pixelSize: root.fontSmall
            font.bold: row.overdue
            text: row.overdue ? root.t("Overdue") + " · " + row.task.due.toLocaleDateString(root.loc, root.df("ddd d MMM"))
                              : row.task.hasDue ? root.t("due %1").arg(row.task.due.toLocaleDateString(root.loc, root.df("ddd d MMM"))) : ""
        }
    }
    TapHandler {
        onTapped: (ev) => { if (!root.tapBlocked() && ev.position.x > box.x + box.width + 28) root.editing = row.task; }
    }
}
