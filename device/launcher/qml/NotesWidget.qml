import QtQuick

// Notes widget (M4): recently changed notebooks of InkPad Notes (/mnt/ext1/Notes).
// Tap a notebook to open it, "New" to start one. Shows the notebook's thumb.png when the
// notes app writes one; otherwise title, folder, date and page count.
Rectangle {
    id: w
    border.color: "black"; border.width: 3; radius: 12
    clip: true

    readonly property var books: launcher.notebooks
    readonly property bool thumbs: books.some(b => b.thumb !== "")

    function dateLabel(ms) {
        const d = new Date(ms), now = new Date()
        const today = new Date(now.getFullYear(), now.getMonth(), now.getDate())
        const diff = Math.floor((today - new Date(d.getFullYear(), d.getMonth(), d.getDate())) / 86400000)
        if (diff === 0) return "Today " + Qt.formatTime(d, "hh:mm")
        if (diff === 1) return "Yesterday"
        if (diff < 7) return Qt.formatDate(d, "dddd")
        return Qt.formatDate(d, "d MMM yyyy")
    }

    Item {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 20 }
        height: 64
        Text {
            anchors { left: parent.left; verticalCenter: parent.verticalCenter }
            text: "Notes"; font.pixelSize: 34; font.bold: true
            font.underline: titleMa.pressed
        }
        MouseArea {   // header: open InkPad Notes
            id: titleMa
            anchors { left: parent.left; top: parent.top; bottom: parent.bottom; right: newBtn.left }
            onClicked: launcher.launch("notes")
        }
        IconButton {   // new notebook
            id: newBtn
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            icon: "plus"
            onClicked: launcher.newNotebook()
        }
    }
    Rectangle {
        id: rule
        anchors { left: parent.left; right: parent.right; top: header.bottom; topMargin: 12 }
        height: 2; color: "black"
    }

    Flickable {
        id: list
        anchors { left: parent.left; right: parent.right; top: rule.bottom; bottom: parent.bottom; margins: 20 }
        contentHeight: col.height
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height + 2
        clip: true
        readonly property bool more: contentY + height < contentHeight - 2
        Column {
            id: col
            width: list.width
            spacing: 8
            Text {
                visible: w.books.length === 0
                width: col.width; wrapMode: Text.Wrap
                text: "No notebooks yet."
                font.pixelSize: 28; color: "#444"
            }
            Repeater {
                model: w.books
                Item {
                    width: col.width
                    height: Math.max(w.thumbs ? 120 : 0, info.height) + 12
                    Rectangle {
                        id: thumbBox
                        visible: w.thumbs
                        width: w.thumbs ? 90 : 0; height: 120
                        border.color: "black"; border.width: 2
                        Image {
                            anchors.fill: parent; anchors.margins: 2
                            source: modelData.thumb
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                        }
                    }
                    Column {
                        id: info
                        anchors { left: thumbBox.right; right: parent.right; leftMargin: w.thumbs ? 18 : 0 }
                        Text {
                            width: parent.width
                            text: modelData.title
                            font.pixelSize: 30; font.bold: true; elide: Text.ElideRight
                        }
                        Text {
                            width: parent.width
                            text: [modelData.folder, w.dateLabel(modelData.modified),
                                   modelData.pages === 1 ? "1 page" : modelData.pages + " pages"]
                                  .filter(s => s !== "").join("  ·  ")
                            font.pixelSize: 22; color: "#333"; elide: Text.ElideRight
                        }
                    }
                    Rectangle {
                        anchors.fill: parent; anchors.margins: -4
                        visible: nbMa.pressed; color: "#dddddd"; radius: 6; z: -1
                    }
                    MouseArea { id: nbMa; anchors.fill: parent; onClicked: launcher.openNotebook(modelData.path) }
                }
            }
        }
    }
    Rectangle {
        anchors { right: parent.right; bottom: parent.bottom; margins: 8 }
        visible: list.more
        width: moreText.implicitWidth + 20; height: moreText.implicitHeight + 8; color: "white"
        Text { id: moreText; anchors.centerIn: parent; text: "More ▾"; font.pixelSize: 22; font.bold: true }
    }
}
