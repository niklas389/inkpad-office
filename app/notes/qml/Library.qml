import QtQuick

Item {
    id: lib
    property string confirmDelete: ""

    Rectangle {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 100
        color: "white"
        Text {
            anchors { left: parent.left; leftMargin: 30; verticalCenter: parent.verticalCenter }
            text: "Notebooks"
            font.pixelSize: 40
            font.bold: true
        }
        Row {
            anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
            spacing: 14
            Btn { text: "+ New notebook"; onClicked: notes.createNotebook("") }
            Btn { text: "Close app"; onClicked: Qt.quit() }
        }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 2; color: "black" }
    }

    ListView {
        id: list
        anchors { left: parent.left; right: parent.right; top: header.bottom; bottom: footer.top; margins: 20 }
        clip: true
        spacing: 12
        boundsBehavior: Flickable.StopAtBounds
        model: notes.notebooks
        delegate: Rectangle {
            width: list.width
            height: 120
            border.width: 2
            border.color: "black"
            radius: 6
            Column {
                anchors { left: parent.left; leftMargin: 24; verticalCenter: parent.verticalCenter; right: actions.left; rightMargin: 12 }
                spacing: 6
                Text { text: modelData.title; font.pixelSize: 32; elide: Text.ElideRight; width: parent.width }
                Text { text: modelData.pages + (modelData.pages === 1 ? " page" : " pages") + "  ·  " + modelData.modified; font.pixelSize: 22; color: "#444444" }
            }
            MouseArea { anchors.fill: parent; onClicked: notes.openNotebook(modelData.folder) }
            Row {
                id: actions
                anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
                spacing: 10
                Btn { text: "PDF"; onClicked: notes.exportPdfOf(modelData.folder) }
                Btn {
                    text: lib.confirmDelete === modelData.folder ? "Really delete?" : "Delete"
                    active: lib.confirmDelete === modelData.folder
                    onClicked: {
                        if (lib.confirmDelete === modelData.folder) {
                            // reset first: deleting destroys this delegate
                            const f = modelData.folder
                            lib.confirmDelete = ""
                            notes.deleteNotebook(f)
                        }
                        else lib.confirmDelete = modelData.folder
                    }
                }
            }
        }
        Text {
            anchors.centerIn: parent
            visible: list.count === 0
            text: "No notebooks yet.\nTap \"+ New notebook\" to start."
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: 30
            color: "#444444"
        }
    }

    Rectangle {
        id: footer
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 60
        Text {
            anchors { left: parent.left; leftMargin: 30; verticalCenter: parent.verticalCenter }
            text: notes.status !== "" ? notes.status : "Stored in " + notes.rootDir
            font.pixelSize: 22
            color: "#444444"
        }
    }
}
