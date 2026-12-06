import QtQuick

// Task lists from the CalDAV server. Paging instead of scrolling (E-Ink).
Item {
    id: tv
    property bool showDone: false
    readonly property string listId: root.taskList !== "" ? root.taskList
                                     : (tasks.lists.length ? tasks.lists[0].id : "")
    readonly property var items: { tasks.revision; return tasks.tasksOf(listId, showDone); }
    readonly property int perPage: Math.max(1, Math.floor((height - bar.height - 130) / 120))
    property int page: 0
    onListIdChanged: page = 0
    readonly property int pages: Math.max(1, Math.ceil(items.length / perPage))
    onPagesChanged: if (page >= pages) page = pages - 1

    Flow {
        id: bar
        width: parent.width; spacing: 12
        Repeater {
            model: tasks.lists
            Btn { text: modelData.name; checked: tv.listId === modelData.id; onClicked: root.taskList = modelData.id }
        }
    }

    Row {
        id: actions
        anchors { top: bar.bottom; topMargin: 16 }
        spacing: 12
        visible: tasks.lists.length > 0
        Btn { text: "+ " + root.t("New task"); onClicked: root.newTask(tv.listId, null) }
        Btn { text: tv.showDone ? root.t("Hide done") : root.t("Show done"); onClicked: tv.showDone = !tv.showDone }
    }

    Text {
        anchors.centerIn: parent
        width: parent.width - 80
        wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter
        font.pixelSize: root.fontBody; color: "#555555"
        visible: tv.items.length === 0
        text: tasks.lists.length === 0
              ? root.t("No task lists. Set [caldav] in config.ini and create a task list on the server.")
              : root.t("No tasks")
    }

    Column {
        anchors { top: actions.bottom; topMargin: 16; left: parent.left; right: parent.right }
        Repeater {
            model: tv.items.slice(tv.page * tv.perPage, (tv.page + 1) * tv.perPage)
            TaskRow { task: modelData }
        }
    }

    Row {
        visible: tv.pages > 1
        anchors { bottom: parent.bottom; right: parent.right; bottomMargin: 12 }
        spacing: 12
        Btn { text: "▲"; minWidth: 92; onClicked: tv.page = Math.max(0, tv.page - 1) }
        Text { height: 92; verticalAlignment: Text.AlignVCenter; font.pixelSize: root.fontSmall
               text: (tv.page + 1) + " / " + tv.pages }
        Btn { text: "▼"; minWidth: 92; onClicked: tv.page = Math.min(tv.pages - 1, tv.page + 1) }
    }
}
