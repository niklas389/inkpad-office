import QtQuick

// Notebook library: folders first, then notebooks (newest first).
Item {
    id: lib
    property string confirmDelete: ""

    Rectangle {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 100
        color: "white"
        Row {
            anchors { left: parent.left; leftMargin: 16; verticalCenter: parent.verticalCenter }
            spacing: 12
            Btn { icon: "home"; visible: notes.currentFolder === "" && !notes.inVault; onClicked: notes.goHome() }
            Btn { icon: "prev"; visible: notes.currentFolder !== "" || notes.inVault; onClicked: notes.upFolder() }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: 440
                elide: Text.ElideLeft
                text: notes.currentFolder === "" ? (notes.inVault ? "Obsidian vault" : "Notebooks") : notes.currentFolder.split("/").join("  ›  ")
                font.pixelSize: 38
                font.bold: true
            }
        }
        Row {
            anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
            spacing: 12
            Btn { text: "+ Folder"; onClicked: nameDlg.ask("folder", "", "New folder", "New folder") }
            Btn {
                text: "+ Notebook"
                onClicked: nameDlg.ask("notebook", "", "New notebook",
                                       "Notes " + Qt.formatDateTime(new Date(), "yyyy-MM-dd"))
            }
            Btn { text: "Sync"; visible: notes.inVault; onClicked: syncDlg.visible = true }
            Btn { objectName: "importPdf"; text: "Import PDF"; visible: !notes.inVault; onClicked: pdfDlg.open() }
        }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 2; color: "black" }
    }

    // the way into the vault, on the top level only
    Rectangle {
        id: vaultRow
        visible: !notes.inVault && notes.currentFolder === ""
        anchors { left: parent.left; right: parent.right; top: header.bottom; margins: 20 }
        height: 110
        border.width: 2
        border.color: "black"
        radius: 6
        color: "#eeeeee"
        Image {
            id: vaultIcon
            anchors { left: parent.left; leftMargin: 16; verticalCenter: parent.verticalCenter }
            source: "image://theme/folder"
            sourceSize: Qt.size(64, 64)
        }
        Column {
            anchors { left: vaultIcon.right; leftMargin: 16; verticalCenter: parent.verticalCenter }
            spacing: 6
            Text { text: "Obsidian vault"; font.pixelSize: 32 }
            Text { text: "LiveSync: " + sync.state; font.pixelSize: 22; color: "#444444" }
        }
        MouseArea {
            anchors.fill: parent
            onClicked: { notes.openVault(); if (!notes.inVault) syncDlg.visible = true }
        }
        Btn {
            anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
            text: "Sync"
            onClicked: syncDlg.visible = true
        }
    }

    ListView {
        id: list
        anchors { left: parent.left; right: parent.right; top: vaultRow.visible ? vaultRow.bottom : header.bottom; bottom: footer.top; margins: 20 }
        clip: true
        spacing: 12
        boundsBehavior: Flickable.StopAtBounds
        model: notes.notebooks
        delegate: Rectangle {
            id: row
            required property var modelData
            readonly property bool isFolder: modelData.kind === "folder"
            readonly property bool isNote: modelData.kind === "note"
            width: list.width
            height: 120
            border.width: 2
            border.color: "black"
            radius: 6
            Image {
                id: kindIcon
                anchors { left: parent.left; leftMargin: 16; verticalCenter: parent.verticalCenter }
                source: "image://theme/" + (row.isFolder ? "folder" : row.isNote ? "note" : "notebook")
                sourceSize: Qt.size(64, 64)
            }
            Column {
                anchors { left: kindIcon.right; leftMargin: 16; verticalCenter: parent.verticalCenter; right: actions.visible ? actions.left : parent.right; rightMargin: 12 }
                spacing: 6
                Text { text: row.modelData.title; font.pixelSize: 32; elide: Text.ElideRight; width: parent.width }
                Text {
                    font.pixelSize: 22; color: "#444444"
                    text: row.isFolder ? (row.modelData.count === 1 ? "1 item" : row.modelData.count + " items")
                        : notes.inVault ? row.modelData.about
                                       : row.modelData.pages + (row.modelData.pages === 1 ? " page" : " pages") + "  ·  " + row.modelData.modified
                }
            }
            MouseArea {
                anchors.fill: parent
                onClicked: row.isFolder ? notes.openFolder(row.modelData.folder)
                         : row.isNote ? notes.openDocument(row.modelData.folder) : notes.openSoon(row.modelData.folder)
            }
            Row {
                id: actions
                visible: !notes.inVault  // files of the vault are arranged in Obsidian
                anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
                spacing: 10
                Btn { text: "Rename"; onClicked: nameDlg.ask("rename", row.modelData.folder, "Rename", row.modelData.title) }
                Btn { text: "Move"; onClicked: moveDlg.open(row.modelData.folder, row.modelData.title) }
                Btn { text: "PDF"; visible: !row.isFolder; onClicked: notes.exportPdfOf(row.modelData.folder) }
                Btn {
                    // folders can only be deleted when empty
                    enabledLook: !row.isFolder || row.modelData.count === 0
                    text: lib.confirmDelete === row.modelData.folder ? "Really delete?" : "Delete"
                    active: lib.confirmDelete === row.modelData.folder
                    onClicked: {
                        if (lib.confirmDelete === row.modelData.folder) {
                            // reset first: deleting destroys this delegate
                            const f = row.modelData.folder
                            const folder = row.isFolder
                            lib.confirmDelete = ""
                            if (folder) notes.deleteFolder(f)
                            else notes.deleteNotebook(f)
                        } else lib.confirmDelete = row.modelData.folder
                    }
                }
            }
        }
        Text {
            anchors.centerIn: parent
            visible: list.count === 0
            text: notes.currentFolder === "" ? "No notebooks yet.\nTap \"+ Notebook\" to start." : "This folder is empty."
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
            text: notes.status !== "" ? notes.status : notes.inVault ? "LiveSync: " + sync.state : "Stored in " + notes.rootDir
            font.pixelSize: 22
            color: "#444444"
        }
    }

    NameDialog {
        id: nameDlg
        property string action: ""
        property string target: ""
        function ask(a, t, title, suggestion) { action = a; target = t; open(title, suggestion) }
        onAccepted: (text) => {
            if (action === "folder") notes.createFolder(text)
            else if (action === "notebook") notes.createNotebook(text)
            else if (action === "rename") notes.renameItem(target, text)
        }
    }
    MoveDialog { id: moveDlg }
    PdfDialog { id: pdfDlg }
    SyncDialog {
        id: syncDlg
        objectName: "syncDialog"
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: parent.bottom }
        visible: false
    }
}
