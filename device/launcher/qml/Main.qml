import QtQuick
import QtQuick.Window

// Home screen. Sized explicitly (not FullScreen): see docs/phase0.md.
// E-Ink rules: black on white, no animations, no flicking, large targets.
Window {
    id: root
    width: windowWidth
    height: windowHeight
    visible: true
    color: "white"
    title: "Home"

    readonly property int pad: 32
    property bool showAll: false
    property date now: new Date()

    Timer {   // minute clock; one partial refresh per minute
        interval: 60000 - (new Date().getSeconds() * 1000)
        running: true; repeat: true
        onTriggered: { root.now = new Date(); interval = 60000 }
    }

    // ---------------- home page ----------------
    Item {
        anchors.fill: parent
        visible: !root.showAll

        Column {
            id: top
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: root.pad }
            spacing: 24

            Row {   // date and time
                width: parent.width
                Text {
                    width: parent.width / 2
                    text: Qt.formatDate(root.now, "dddd, d MMMM")
                    font.pixelSize: 40
                }
                Text {
                    width: parent.width / 2
                    horizontalAlignment: Text.AlignRight
                    text: Qt.formatTime(root.now, "HH:mm")
                    font.pixelSize: 40; font.bold: true
                }
            }

            // Continue reading (KOReader)
            Rectangle {
                width: parent.width
                height: 200
                visible: launcher.showContinueReading
                border.color: "black"; border.width: 3; radius: 12
                readonly property var book: launcher.continueReading
                readonly property bool hasBook: book.path !== undefined
                Column {
                    anchors.fill: parent; anchors.margins: 24
                    spacing: 8
                    Text { text: "Continue reading"; font.pixelSize: 28; color: "#444" }
                    Text {
                        width: parent.width
                        text: parent.parent.hasBook ? parent.parent.book.title : "No book opened in KOReader yet"
                        font.pixelSize: 40; font.bold: true; elide: Text.ElideRight
                    }
                    Text {
                        width: parent.width
                        visible: parent.parent.hasBook
                        text: {
                            const b = parent.parent.book
                            const p = b.percent >= 0 ? Math.round(b.percent * 100) + " %" : ""
                            return [b.author, p].filter(s => s && s.length).join("  ·  ")
                        }
                        font.pixelSize: 28; elide: Text.ElideRight
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: parent.hasBook ? launcher.openLastBook() : launcher.launch("koreader")
                }
            }

            // Calendar and task widgets (M3; need the planner's local data)
            Rectangle {
                width: parent.width
                height: 360
                border.color: "black"; border.width: 2; radius: 12
                Text {
                    anchors.centerIn: parent
                    width: parent.width - 48
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: "Calendar (" + (launcher.calendarDays === 1 ? "today"
                          : launcher.calendarDays === 2 ? "today and tomorrow" : "next 7 days")
                          + ") and tasks\nwill appear here (milestone 3)"
                    font.pixelSize: 30; color: "#444"
                }
            }
        }

        // App grid
        Grid {
            id: grid
            anchors { left: parent.left; right: parent.right; top: top.bottom; margins: root.pad }
            columns: launcher.gridColumns
            spacing: 24
            readonly property real cell: (width - (columns - 1) * spacing) / columns
            Repeater {
                model: launcher.grid
                Tile {
                    width: grid.cell; height: 150
                    label: modelData.title
                    onClicked: launcher.launch(modelData.id)
                }
            }
        }
    }

    // ---------------- all apps page ----------------
    Item {
        anchors.fill: parent
        anchors.bottomMargin: dock.height + bottomInset
        visible: root.showAll
        Text {
            id: allTitle
            anchors { left: parent.left; top: parent.top; margins: root.pad }
            text: "All apps"; font.pixelSize: 44; font.bold: true
        }
        Grid {
            id: allGrid
            anchors { left: parent.left; right: parent.right; top: allTitle.bottom; margins: root.pad }
            columns: 4
            spacing: 20
            readonly property real cell: (width - (columns - 1) * spacing) / columns
            Repeater {
                model: launcher.allApps
                Tile {
                    width: allGrid.cell; height: 130
                    label: modelData.title
                    onClicked: { root.showAll = false; launcher.launch(modelData.id) }
                }
            }
        }
    }

    // ---------------- status line and dock ----------------
    Text {
        anchors { left: parent.left; right: parent.right; bottom: dock.top; margins: root.pad }
        horizontalAlignment: Text.AlignHCenter
        text: launcher.status
        font.pixelSize: 26; color: "#444"
    }

    Rectangle {
        id: dock
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; bottomMargin: bottomInset }
        height: 200
        color: "white"
        Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 3; color: "black" }
        Row {
            id: dockRow
            anchors.fill: parent
            anchors.margins: root.pad
            spacing: 24
            readonly property int n: Math.max(1, launcher.dock.length)
            Repeater {
                model: launcher.dock
                Tile {
                    width: (dockRow.width - (dockRow.n - 1) * dockRow.spacing) / dockRow.n
                    height: dockRow.height
                    label: modelData.id === "apps" && root.showAll ? "Home" : modelData.title
                    inverted: modelData.id === "apps" && root.showAll
                    onClicked: {
                        if (modelData.id === "apps") { root.showAll = !root.showAll; return }
                        root.showAll = false
                        launcher.launch(modelData.id)
                    }
                }
            }
        }
    }
}
