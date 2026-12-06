import QtQuick

// Overlay to create or edit a task. `task` is a task map from TaskStore, or
// { id: "", listId, title: "", notes: "", hasDue, due } for a new task.
Rectangle {
    id: editor
    property var task: null
    signal closed()

    property string title: ""
    property string notes: ""
    property var due: null          // Date or null
    property string listId: ""
    readonly property bool isNew: task !== null && task.id === ""

    onTaskChanged: {
        if (!task) return;
        title = task.title === "(no title)" ? "" : task.title;
        notes = task.notes || "";
        due = task.hasDue ? root.dayStart(task.due) : null;
        listId = task.listId;
        titleInput.text = title;
        notesInput.text = notes;
        if (isNew) titleInput.forceActiveFocus();
    }

    function save() {
        const t = titleInput.text.trim();
        if (t.length === 0) return;
        if (isNew) {
            const id = tasks.add(listId, t, due);
            if (id && notesInput.text.trim().length)
                tasks.update(id, t, notesInput.text, due);
        } else {
            tasks.update(task.id, t, notesInput.text, due);
        }
        closed();
    }

    color: "#80ffffff"
    MouseArea { anchors.fill: parent } // swallow taps on the dimmed background

    component Field: Rectangle {
        property alias input: inner
        height: 96
        border.color: "black"; border.width: 3; radius: 8
        TextInput {
            id: inner
            anchors { fill: parent; margins: 20 }
            font.pixelSize: root.fontBody
            clip: true
            // Ask the platform (PocketBook keyboard) for input when focused.
            onActiveFocusChanged: if (activeFocus) Qt.inputMethod.show()
        }
        TapHandler { onTapped: inner.forceActiveFocus() }
    }

    Rectangle {
        anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 140 }
        width: parent.width - 120
        height: form.implicitHeight + 80
        color: "white"; border.color: "black"; border.width: 4; radius: 12

        Column {
            id: form
            x: 40; y: 40; width: parent.width - 80; spacing: 22

            Text { text: editor.isNew ? root.t("New task") : root.t("Title"); font.pixelSize: root.fontTitle; font.bold: true }
            Field { id: titleField; width: parent.width }
            Text { text: root.t("Notes"); font.pixelSize: root.fontSmall; font.bold: true }
            Field { id: notesField; width: parent.width }

            Text {
                font.pixelSize: root.fontSmall; font.bold: true
                text: root.t("Due") + ": " + (editor.due ? editor.due.toLocaleDateString(root.loc, root.df("dddd, d MMMM yyyy"))
                                                         : root.t("No date"))
            }
            Flow {
                width: parent.width; spacing: 12
                Btn { text: root.t("No date"); checked: editor.due === null; onClicked: editor.due = null }
                Btn { text: root.t("Today"); onClicked: editor.due = root.dayStart(new Date()) }
                Btn { text: root.t("Tomorrow"); onClicked: editor.due = root.addDays(root.dayStart(new Date()), 1) }
                Btn { text: root.t("Next week"); onClicked: editor.due = root.addDays(root.weekStart(new Date()), 7) }
                Btn { text: "◀"; minWidth: 92; onClicked: editor.due = root.addDays(editor.due || root.dayStart(new Date()), -1) }
                Btn { text: "▶"; minWidth: 92; onClicked: editor.due = root.addDays(editor.due || root.dayStart(new Date()), 1) }
            }

            Text { visible: editor.isNew && tasks.lists.length > 1; text: root.t("List"); font.pixelSize: root.fontSmall; font.bold: true }
            Flow {
                visible: editor.isNew && tasks.lists.length > 1
                width: parent.width; spacing: 12
                Repeater {
                    model: tasks.lists
                    Btn { text: modelData.name; checked: editor.listId === modelData.id; onClicked: editor.listId = modelData.id }
                }
            }

            Item { width: 1; height: 10 }
            Row {
                spacing: 16
                Btn { text: root.t("Save"); checked: true; onClicked: editor.save() }
                Btn { text: root.t("Cancel"); onClicked: editor.closed() }
                Btn { text: root.t("Delete"); visible: !editor.isNew
                      onClicked: { tasks.remove(editor.task.id); editor.closed(); } }
            }
        }
    }
    property alias titleInput: titleField.input
    property alias notesInput: notesField.input
}
