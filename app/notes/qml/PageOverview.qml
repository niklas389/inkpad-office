import QtQuick

// Page overview: thumbnails of all pages. Tap opens a page; press and hold
// selects one for the actions below (move, copy, insert, delete).
Rectangle {
    id: ov
    color: "white"
    visible: false
    property int selected: 0
    property bool confirmDelete: false
    signal closed()
    MouseArea { anchors.fill: parent }  // nothing reaches the page underneath

    function open() { selected = notes.pageIndex; confirmDelete = false; visible = true; grid.positionViewAtIndex(selected, GridView.Contain) }

    Rectangle {
        id: head
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 84
        Text {
            anchors { left: parent.left; leftMargin: 24; verticalCenter: parent.verticalCenter }
            text: notes.pageCount + (notes.pageCount === 1 ? " page" : " pages") + "  ·  tap to open, hold to select"
            font.pixelSize: 26
        }
        Btn { anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter } text: "Close"; onClicked: ov.closed() }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 2; color: "black" }
    }

    GridView {
        id: grid
        anchors { left: parent.left; right: parent.right; top: head.bottom; bottom: actions.top; margins: 12 }
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        cellWidth: Math.floor(width / 4)
        cellHeight: 470
        model: ov.visible ? notes.pageCount : 0
        delegate: Item {
            id: cell
            required property int index
            width: grid.cellWidth; height: grid.cellHeight
            Rectangle {
                id: frame
                anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 10 }
                width: 304; height: 404
                border.width: cell.index === ov.selected ? 6 : 2
                border.color: "black"
                Image {
                    anchors { fill: parent; margins: frame.border.width }
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    sourceSize: Qt.size(296, 396)
                    source: "image://thumb/" + cell.index + "/" + notes.thumbRev
                }
            }
            Text {
                anchors { horizontalCenter: parent.horizontalCenter; top: frame.bottom; topMargin: 8 }
                text: (cell.index + 1) + (cell.index === notes.pageIndex ? "  (current)" : "")
                font.pixelSize: 24
                font.bold: cell.index === ov.selected
            }
            MouseArea {
                anchors.fill: parent
                onClicked: { notes.goToPage(cell.index); ov.closed() }
                onPressAndHold: { ov.selected = cell.index; ov.confirmDelete = false }
            }
        }
    }

    Rectangle {
        id: actions
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 96
        Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 2; color: "black" }
        Row {
            anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
            spacing: 8
            Text { anchors.verticalCenter: parent.verticalCenter; text: "Page " + (ov.selected + 1) + ":"; font.pixelSize: 26; width: 130 }
            Btn { text: "Open"; onClicked: { notes.goToPage(ov.selected); ov.closed() } }
            Btn { text: "Move left"; enabledLook: ov.selected > 0 && notes.canEditPages; onClicked: { notes.movePage(ov.selected, ov.selected - 1); ov.selected-- } }
            Btn { text: "Move right"; enabledLook: ov.selected + 1 < notes.pageCount && notes.canEditPages; onClicked: { notes.movePage(ov.selected, ov.selected + 1); ov.selected++ } }
            Btn { text: "Duplicate"; enabledLook: notes.canEditPages; onClicked: notes.duplicatePageAt(ov.selected) }
            Btn { text: "New page after"; enabledLook: notes.canEditPages; onClicked: { notes.insertPageAfter(ov.selected); ov.selected++ } }
            Btn {
                text: ov.confirmDelete ? "Really delete?" : "Delete"
                active: ov.confirmDelete
                enabledLook: notes.pageCount > 1 && notes.canEditPages
                onClicked: {
                    if (!ov.confirmDelete) { ov.confirmDelete = true; return }
                    ov.confirmDelete = false
                    notes.deletePageAt(ov.selected)
                    ov.selected = Math.min(ov.selected, notes.pageCount - 1)
                }
            }
        }
    }
}
