import QtQuick
import InkNotes 1.0

// An ordinary Obsidian note, view only: tap the left or right edge (or the
// buttons) to turn pages, tap a link to follow it.
Rectangle {
    color: "white"
    Rectangle {
        id: top
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 96
        Btn { id: back; icon: "prev"; anchors { left: parent.left; leftMargin: 10; verticalCenter: parent.verticalCenter } onClicked: notes.closeDocument() }
        Text {
            anchors { left: back.right; right: tools.left; margins: 16; verticalCenter: parent.verticalCenter }
            text: notes.docTitle
            elide: Text.ElideRight
            font.pixelSize: 32
            font.bold: true
        }
        Row {
            id: tools
            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
            spacing: 8
            Btn { text: "A−"; onClicked: view.fontSize -= 4 }
            Btn { text: "A+"; onClicked: view.fontSize += 4 }
            Btn { icon: "prev"; enabledLook: view.page > 0; onClicked: view.page-- }
            Text { anchors.verticalCenter: parent.verticalCenter; text: (view.page + 1) + " / " + view.pages; font.pixelSize: 26 }
            Btn { icon: "next"; enabledLook: view.page + 1 < view.pages; onClicked: view.page++ }
        }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 2; color: "black" }
    }
    MarkdownView {
        id: view
        objectName: "noteView"
        backend: notes
        anchors { left: parent.left; right: parent.right; top: top.bottom; bottom: foot.top }
        MouseArea {
            anchors.fill: parent
            onClicked: (m) => {
                const link = view.linkAt(m.x, m.y)
                if (link !== "") notes.followLink(link)
                else if (m.x > width * 0.7) view.page++
                else if (m.x < width * 0.3) view.page--
            }
        }
    }
    Rectangle {
        id: foot
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 48
        Text { anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
               text: notes.status !== "" ? notes.status : "View only"; font.pixelSize: 20; color: "#444444" }
    }
}
