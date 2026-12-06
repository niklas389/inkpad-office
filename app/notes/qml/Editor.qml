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
            Btn { icon: "refresh"; onClicked: canvas.refreshScreen() }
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
            Text { anchors.verticalCenter: parent.verticalCenter; text: (notes.pageIndex + 1) + "/" + notes.pageCount; font.pixelSize: 28; width: 80; horizontalAlignment: Text.AlignHCenter }
            Btn { icon: "next"; enabledLook: notes.pageIndex + 1 < notes.pageCount; onClicked: notes.nextPage() }
            Btn { icon: "addpage"; onClicked: notes.addPage() }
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
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 2; color: "black" }
    }

    // ---- page
    PageCanvas {
        id: canvas
        objectName: "canvas"
        backend: notes
        enabled: !picker.visible
        anchors { left: parent.left; right: parent.right; top: toolbar.bottom; bottom: bottom.top }
    }

    // ---- bottom bar: selection actions or page actions
    Rectangle {
        id: bottom
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 92
        Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 2; color: "black" }
        Row {
            visible: notes.mode === "lasso"
            anchors { left: parent.left; leftMargin: 10; verticalCenter: parent.verticalCenter }
            spacing: 8
            Btn { text: "Delete"; enabledLook: notes.hasSelection; onClicked: notes.deleteSelection() }
            Btn { text: "Copy"; enabledLook: notes.hasSelection; onClicked: notes.copySelection() }
            Btn { text: "Paste"; enabledLook: notes.hasClipboard; onClicked: notes.paste() }
            Btn { text: "Smaller"; enabledLook: notes.hasSelection; onClicked: notes.scaleSelection(0.8) }
            Btn { text: "Bigger"; enabledLook: notes.hasSelection; onClicked: notes.scaleSelection(1.25) }
            Btn { text: "Rotate"; enabledLook: notes.hasSelection; onClicked: notes.rotateSelection(90) }
            Text { anchors.verticalCenter: parent.verticalCenter; text: notes.hasSelection ? "Drag inside the box to move" : "Circle strokes to select"; font.pixelSize: 22 }
        }
        Row {
            visible: notes.mode !== "lasso"
            anchors { left: parent.left; leftMargin: 10; verticalCenter: parent.verticalCenter }
            spacing: 8
            Btn { icon: "template"; text: "Template"; onClicked: picker.visible = true }
            Btn { icon: "trash"; text: "Delete page"; onClicked: notes.deletePage() }
            Btn { icon: "export"; text: "Export PDF"; onClicked: notes.exportPdf() }
            Btn { text: canvas.fastInk ? "Fast ink: on" : "Fast ink: off"; onClicked: canvas.fastInk = !canvas.fastInk }
        }
        Text {
            anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
            text: notes.status !== "" ? notes.status : (canvas.penSeen ? "Pen active, finger ignored" : "")
            font.pixelSize: 20
            color: "#444444"
            width: 300
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideLeft
        }
    }

    TemplatePicker {
        id: picker
        visible: false
        anchors.centerIn: canvas
        onDone: visible = false
    }
}
