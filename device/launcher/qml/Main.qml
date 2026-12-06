import QtQuick
import QtQuick.Window

// Home screen. Sized explicitly (not FullScreen): see docs/phase0.md.
// E-Ink rules: no animations, no flicking, large targets, few grey levels.
Window {
    id: root
    width: windowWidth
    height: windowHeight
    visible: true
    color: "white"
    title: "Home"

    readonly property int pad: 32
    readonly property int gap: 24
    property bool showAll: false
    property bool showHidden: false
    property bool menuOpen: false
    property bool showSettings: false
    property date today: new Date()
    Component.onCompleted: {
        showSettings = initialPage === "settings"
        showHidden = initialPage === "hidden"
        showAll = initialPage === "apps" || showHidden
    }

    Timer {   // date only (the system status bar shows the time); checked hourly
        interval: 3600000; running: launcher.showDate; repeat: true
        onTriggered: root.today = new Date()
    }

    // ---------------- top bar: optional date, menu button ----------------
    Item {
        id: topBar
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: root.pad }
        height: 72
        Text {
            anchors { left: parent.left; verticalCenter: parent.verticalCenter }
            visible: launcher.showDate || root.showAll || root.showSettings
            text: root.showSettings ? "Launcher settings"
                : root.showAll ? (root.showHidden ? "Tap to show or hide apps" : "All apps")
                : Qt.formatDate(root.today, "dddd, d MMMM")
            font.pixelSize: 40; font.bold: root.showAll || root.showSettings
        }
        Rectangle {
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            width: 72; height: 72; radius: 36
            color: root.menuOpen ? "black" : "white"
            border.color: "black"; border.width: 2
            Text {
                anchors.centerIn: parent
                text: "⋮"; font.pixelSize: 48; font.bold: true
                color: root.menuOpen ? "white" : "black"
            }
            MouseArea { anchors.fill: parent; onClicked: root.menuOpen = !root.menuOpen }
        }
    }

    // Area between the top bar and the dock.
    Item {
        id: content
        anchors {
            left: parent.left; right: parent.right; top: topBar.bottom; bottom: statusLine.top
            leftMargin: root.pad; rightMargin: root.pad; topMargin: root.gap; bottomMargin: 8
        }

        // ---------------- home page: configurable grid ----------------
        Item {
            id: home
            anchors.fill: parent
            visible: !root.showAll && !root.showSettings
            readonly property real cellW: (width - (launcher.homeColumns - 1) * root.gap) / launcher.homeColumns
            readonly property real cellH: (height - (launcher.homeRows - 1) * root.gap) / launcher.homeRows

            Repeater {
                model: launcher.homeItems
                Loader {
                    x: modelData.col * (home.cellW + root.gap)
                    y: modelData.row * (home.cellH + root.gap)
                    width: modelData.cols * home.cellW + (modelData.cols - 1) * root.gap
                    height: modelData.rows * home.cellH + (modelData.rows - 1) * root.gap
                    sourceComponent: modelData.widget === "continue_reading" ? readingComp
                                   : modelData.widget === "calendar" ? calendarComp
                                   : modelData.widget === "tasks" ? tasksComp
                                   : appComp
                    property var entry: modelData
                }
            }
            Component { id: readingComp; ReadingCard {} }
            Component {
                id: calendarComp
                PlaceholderWidget {
                    text: "Calendar (" + (launcher.calendarDays === 1 ? "today"
                          : launcher.calendarDays === 2 ? "today and tomorrow" : "next 7 days")
                          + ")\nmilestone 3"
                }
            }
            Component { id: tasksComp; PlaceholderWidget { text: "Tasks\nmilestone 3" } }
            Component {
                id: appComp
                Tile {
                    label: parent ? parent.entry.title : ""
                    onClicked: launcher.launch(parent.entry.id)
                }
            }
        }

        // ---------------- all apps page ----------------
        Grid {
            id: allGrid
            anchors.fill: parent
            visible: root.showAll && !root.showSettings
            columns: 4
            spacing: 20
            readonly property real cell: (width - (columns - 1) * spacing) / columns
            Repeater {
                model: root.showHidden ? launcher.allAppsWithHidden : launcher.allApps
                Tile {
                    width: allGrid.cell; height: 130
                    label: modelData.title
                    dimmed: modelData.hidden === true
                    onClicked: {
                        if (root.showHidden) {
                            launcher.setHidden(modelData.id, !modelData.hidden)
                            return
                        }
                        root.showAll = false
                        launcher.launch(modelData.id)
                    }
                    onPressAndHold: launcher.setHidden(modelData.id, !(modelData.hidden === true))
                }
            }
        }

        // ---------------- launcher settings ----------------
        Column {
            id: settingsPage
            anchors.fill: parent
            visible: root.showSettings
            spacing: 20
            Text { text: "Start at boot"; font.pixelSize: 34; font.bold: true }
            Text {
                width: parent.width; wrapMode: Text.Wrap
                text: "This app opens when the device starts. If it fails right away it is tried once more."
                font.pixelSize: 26; color: "#444"
            }
            Grid {
                id: bootGrid
                width: parent.width
                columns: 3
                spacing: 16
                readonly property real cell: (width - (columns - 1) * spacing) / columns
                Tile {
                    width: bootGrid.cell; height: 110; fontSize: 30
                    label: "None"
                    inverted: launcher.bootApp === ""
                    onClicked: launcher.setBootApp("")
                }
                Repeater {
                    model: launcher.allApps
                    Tile {
                        width: bootGrid.cell; height: 110; fontSize: 30
                        label: modelData.title
                        inverted: launcher.bootApp === modelData.id
                        onClicked: launcher.setBootApp(modelData.id)
                    }
                }
            }
        }
    }

    // ---------------- status line and floating dock ----------------
    Text {
        id: statusLine
        anchors { left: parent.left; right: parent.right; bottom: dock.top; margins: root.pad }
        horizontalAlignment: Text.AlignHCenter
        text: launcher.status
        font.pixelSize: 26; color: "#444"
        height: 34
    }

    Rectangle {   // floating dock: light grey, rounded, inset from the edges
        id: dock
        anchors {
            left: parent.left; right: parent.right; bottom: parent.bottom
            leftMargin: root.pad; rightMargin: root.pad; bottomMargin: bottomInset + root.pad
        }
        height: 176
        radius: 32
        color: "#e3e3e3"
        Row {
            id: dockRow
            anchors.fill: parent
            anchors.margins: 20
            spacing: 20
            readonly property int n: Math.max(1, launcher.dock.length)
            Repeater {
                model: launcher.dock
                Tile {
                    width: (dockRow.width - (dockRow.n - 1) * dockRow.spacing) / dockRow.n
                    height: dockRow.height
                    radius: 20
                    borderWidth: 0
                    label: modelData.id === "apps" && root.showAll ? "Home" : modelData.title
                    inverted: modelData.id === "apps" && root.showAll
                    onClicked: {
                        root.menuOpen = false
                        root.showSettings = false
                        if (modelData.id === "apps") { root.showAll = !root.showAll; root.showHidden = false; return }
                        root.showAll = false
                        launcher.launch(modelData.id)
                    }
                }
            }
        }
    }

    // ---------------- menu ----------------
    MouseArea {   // tap outside closes the menu
        anchors.fill: parent
        visible: root.menuOpen
        onClicked: root.menuOpen = false
    }
    Rectangle {
        visible: root.menuOpen
        anchors { right: parent.right; top: topBar.bottom; rightMargin: root.pad; topMargin: 8 }
        width: 560
        height: menuCol.height + 16
        color: "white"; border.color: "black"; border.width: 3; radius: 12
        Column {
            id: menuCol
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
            component MenuItem: Rectangle {
                property string label
                signal triggered()
                width: menuCol.width; height: 96; radius: 8
                color: ma.pressed ? "#dddddd" : "white"
                Text {
                    anchors { left: parent.left; leftMargin: 24; verticalCenter: parent.verticalCenter }
                    text: parent.label; font.pixelSize: 34
                }
                MouseArea { id: ma; anchors.fill: parent; onClicked: { root.menuOpen = false; parent.triggered() } }
            }
            MenuItem {
                label: root.showHidden ? "Done showing hidden apps" : "Show or hide apps"
                onTriggered: { root.showSettings = false; root.showHidden = !root.showHidden; root.showAll = root.showHidden || root.showAll }
            }
            MenuItem {
                label: root.showSettings ? "Close settings" : "Launcher settings"
                onTriggered: { root.showSettings = !root.showSettings; root.showHidden = false }
            }
            MenuItem {
                label: "Reload configuration"
                onTriggered: { launcher.reload(); launcher.refreshReading(); launcher.notify("Configuration reloaded") }
            }
            MenuItem {
                label: "Restart launcher"
                onTriggered: launcher.requestRestart()
            }
        }
    }
}
