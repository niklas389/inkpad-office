import QtQuick

// KOReader "continue reading" widget.
Rectangle {
    id: card
    border.color: "black"; border.width: 3; radius: 12
    readonly property var book: launcher.continueReading
    readonly property bool hasBook: book.path !== undefined
    Column {
        anchors.fill: parent; anchors.margins: 24
        spacing: 8
        Text { text: "Continue reading"; font.pixelSize: 28; color: "#444" }
        Text {
            width: parent.width
            text: card.hasBook ? card.book.title : "No book opened in KOReader yet"
            font.pixelSize: 40; font.bold: true; elide: Text.ElideRight
        }
        Text {
            width: parent.width
            visible: card.hasBook
            text: {
                const b = card.book
                const p = b.percent >= 0 ? Math.round(b.percent * 100) + " %" : ""
                return [b.author, p].filter(s => s && s.length).join("  ·  ")
            }
            font.pixelSize: 28; elide: Text.ElideRight
        }
    }
    MouseArea {
        anchors.fill: parent
        onClicked: card.hasBook ? launcher.openLastBook() : launcher.launch("koreader")
    }
}
