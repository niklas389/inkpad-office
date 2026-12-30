import QtQuick
import InkNotes 1.0

Item {
    id: ed

    readonly property var tools: [
        { id: "ballpoint", label: "Pen" }, { id: "fineliner", label: "Fineliner" },
        { id: "pencil", label: "Pencil" }, { id: "marker", label: "Marker" },
        { id: "highlighter", label: "Highlighter" }, { id: "calligraphy", label: "Calligraphy" }
    ]

    // ---- top bar: navigation and document actions
    Rectangle {
        id: top
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 96
        Row {
            anchors { left: parent.left; leftMargin: 10; verticalCenter: parent.verticalCenter }
            spacing: 8
            Btn { icon: "library"; onClicked: notes.closeNotebook() }
            Btn { icon: "undo"; enabledLook: notes.canUndo; onClicked: notes.undo() }
            Btn { icon: "redo"; enabledLook: notes.canRedo; onClicked: notes.redo() }
            Btn { icon: "refresh"; onClicked: { notes.fetchChanges(); canvas.refreshScreen() } }
            Btn { icon: "fit"; visible: canvas.zoom > 1.01; onClicked: canvas.resetZoom() }
        }
        Text {
            anchors.centerIn: parent
            width: 300
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: notes.title
            font.pixelSize: 28
            font.bold: true
        }
        Row {
            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
            spacing: 8
            Btn { icon: "prev"; enabledLook: notes.pageIndex > 0; onClicked: notes.prevPage() }
            Btn { objectName: "pagesButton"; text: (notes.pageIndex + 1) + " / " + notes.pageCount; onClicked: overview.open() }
            Btn { icon: "next"; enabledLook: notes.pageIndex + 1 < notes.pageCount; onClicked: notes.nextPage() }
            Btn { icon: "addpage"; enabledLook: notes.canEditPages; onClicked: notes.addPage() }
        }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 2; color: "black" }
    }

    // ---- tool bar
    Rectangle {
        id: toolbar
        anchors { left: parent.left; right: parent.right; top: top.bottom }
        height: 92
        Row {
            anchors { left: parent.left; leftMargin: 10; verticalCenter: parent.verticalCenter }
            spacing: 6
            visible: notes.canEdit
            Repeater {
                model: ed.tools
                Btn {
                    icon: modelData.id
                    text: modelData.label
                    active: notes.mode === "draw" && notes.tool === modelData.id
                    onClicked: notes.tool = modelData.id
                }
            }
            Btn { icon: "erase"; text: "Erase"; active: notes.mode === "erase"; onClicked: notes.mode = "erase" }
            Btn { icon: "erasearea"; text: "Erase area"; active: notes.mode === "eraseArea"; onClicked: notes.mode = "eraseArea" }
            Btn { icon: "lasso"; text: "Lasso"; active: notes.mode === "lasso"; onClicked: notes.mode = "lasso" }
            Btn { text: "Size " + "SML"[notes.sizeIndex]; onClicked: notes.sizeIndex = (notes.sizeIndex + 1) % 3 }
        }
        Text {
            visible: !notes.canEdit && notes.isOpen
            anchors { left: parent.left; right: parent.right; margins: 20; verticalCenter: parent.verticalCenter }
            text: "View only: " + notes.readOnlyReason
            font.pixelSize: 26
            wrapMode: Text.WordWrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 2; color: "black" }
    }

    // ---- page
    PageCanvas {
        id: canvas
        objectName: "canvas"
        backend: notes
        enabled: !picker.visible && !overview.visible && !linkDlg.visible
        anchors { left: parent.left; right: parent.right; top: toolbar.bottom; bottom: bottom.top }
    }

    // ---- bottom bar: selection actions or page actions
    Rectangle {
        id: bottom
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 92
        Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 2; color: "black" }
        Row {
            visible: notes.mode === "lasso" && notes.canEdit
            anchors { left: parent.left; leftMargin: 10; verticalCenter: parent.verticalCenter }
            spacing: 8
            Btn { text: "Delete"; enabledLook: notes.hasSelection; onClicked: notes.deleteSelection() }
            Btn { text: "Cut"; enabledLook: notes.hasSelection; onClicked: notes.cutSelection() }
            Btn { text: "Copy"; enabledLook: notes.hasSelection; onClicked: notes.copySelection() }
            Btn { text: "Paste"; enabledLook: notes.hasClipboard; onClicked: notes.paste() }
            Btn { text: "Rotate"; enabledLook: notes.hasSelection; onClicked: notes.rotateSelection(90) }
            Btn { objectName: "linkButton"; text: "Link"; visible: !notes.vaultNotebook; enabledLook: notes.hasSelection || notes.links.length > 0; onClicked: linkDlg.open() }
            Text { anchors.verticalCenter: parent.verticalCenter; width: 330; wrapMode: Text.WordWrap; font.pixelSize: 20
                   text: notes.hasSelection ? "Drag the box to move, the black corner to resize" : "Circle strokes to select" }
        }
        Row {
            visible: notes.mode !== "lasso" || !notes.canEdit
            anchors { left: parent.left; leftMargin: 10; verticalCenter: parent.verticalCenter }
            spacing: 8
            Btn { icon: "template"; text: "Template"; enabledLook: notes.canEdit; onClicked: picker.visible = true }
            Btn { icon: "trash"; text: "Delete page"; enabledLook: notes.canEditPages; onClicked: notes.deletePage() }
            Btn { icon: "export"; text: "Export PDF"; onClicked: notes.exportPdf() }
            Btn { objectName: "backButton"; icon: "prev"; text: "Back"; visible: notes.canGoBack; onClicked: notes.goBack() }
            Btn { text: "Connect Wi-Fi"; visible: notes.vaultNotebook && sync.configured && !sync.online; onClicked: sync.connectWifi() }
        }
        Text {
            anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
            visible: notes.mode !== "lasso"
            text: notes.status !== "" ? notes.status : notes.vaultNotebook && sync.configured && sync.state !== "Connected" ? sync.state : (canvas.penSeen ? "Pen active, finger ignored" : "")
            font.pixelSize: 20
            color: "#444444"
            width: 560
            horizontalAlignment: Text.AlignRight
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
    }

    TemplatePicker {
        id: picker
        objectName: "picker"
        visible: false
        anchors.centerIn: canvas
        onDone: visible = false
    }

    PageOverview {
        id: overview
        objectName: "overview"
        anchors { left: parent.left; right: parent.right; top: top.bottom; bottom: parent.bottom }
        onClosed: visible = false
    }
    LinkDialog {
        id: linkDlg
        objectName: "linkDialog"
        anchors { left: parent.left; right: parent.right; top: top.bottom; bottom: parent.bottom }
        onClosed: visible = false
    }
}
