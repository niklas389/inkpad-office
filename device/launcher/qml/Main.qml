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
    property bool showSettings: false
    property bool menuOpen: false
    property int category: -1            // All apps tab: -1 = all, else index in launcher.categories
    property var menuApp: null           // app whose menu is open
    property string picker: ""           // "", "icon", "category"
    property date today: new Date()
    // M4 on-device editing of the home page and the dock
    property bool editing: false
    property var editDock: []            // dock entries while editing
    property int dockSel: -1
    property bool weatherSettings: false
    property bool weatherDetails: false
    property string widgetSettings: ""   // widget whose settings are open (calendar)

    function startEditing() {
        closeOverlays()
        showAll = false; showSettings = false; showHidden = false
        editor.load()
        editDock = launcher.dock.slice()
        dockSel = -1
        editing = true
    }
    function finishEditing(save) {
        if (save) {
            launcher.saveHome(editor.columns, editor.rows, editor.items)
            const ids = editDock.map(e => e.id)
            if (JSON.stringify(ids) !== JSON.stringify(launcher.dock.map(e => e.id)))
                launcher.setDock(ids)
        }
        editing = false
        editor.forDock = false
    }
    function moveDock(d) {
        const i = dockSel, j = i + d
        if (i < 0 || j < 0 || j >= editDock.length) return
        const copy = editDock.slice()
        const t = copy[i]; copy[i] = copy[j]; copy[j] = t
        editDock = copy
        dockSel = j
    }

    Component.onCompleted: {
        showSettings = initialPage === "settings"
        showHidden = initialPage === "hidden"
        showAll = initialPage === "apps" || showHidden
        if (initialPage === "appmenu") menuApp = launcher.allApps[0]
        if (initialPage === "icons") { menuApp = launcher.allApps[0]; picker = "icon" }
        if (initialPage.startsWith("edit")) startEditing()
        if (initialPage === "editsel") editor.selected = 1
        if (initialPage === "editadd") editor.addCell = { col: 3, row: 5 }
        if (initialPage === "editdock") dockSel = 1
        if (initialPage === "weather") { weatherSettings = true; weather.search("Frankfurt") }
        if (initialPage === "weatherdetails") weatherDetails = true
        if (initialPage.startsWith("weathersub-")) { weatherDetails = true; weatherPage.sub = initialPage.substring(11) }
        if (initialPage === "calsettings") { startEditing(); widgetSettings = "calendar" }
        if (initialPage === "edittest") {   // development aid: scripted edits, then save
            const log = m => console.log("edittest: " + m)
            log("items " + editor.items.length + " grid " + editor.columns + "x" + editor.rows)
            editor.setGrid(editor.columns, editor.rows + 2)
            log("rows now " + editor.rows)
            editor.addCell = { col: 0, row: 6 }
            editor.add({ widget: "notes" }, 2, 2)
            const n = editor.items[editor.items.length - 1]
            log("added notes at " + n.col + "," + n.row + " size " + n.cols + "x" + n.rows)
            log("move onto calendar allowed: " + editor.tryPlace(editor.items.length - 1, 0, 1, 2, 2))
            log("widen: " + editor.tryPlace(editor.items.length - 1, 0, 6, 3, 2))
            editor.addCell = { col: 3, row: 6 }
            editor.add({ id: "koreader" }, 1, 1)
            log("app added: " + JSON.stringify(editor.items[editor.items.length - 1]))
            log("shrink rows blocked: " + (editor.setGrid(editor.columns, 6), editor.rows))
            editDock = editDock.filter(e => e.id !== "planner")
            finishEditing(true)
            log("saved: rows " + launcher.homeRows + " items " + launcher.homeItems.length + " dock " + launcher.dock.map(e => e.id).join(","))
        }
    }

    function closeOverlays() { menuOpen = false; menuApp = null; picker = "" }
    function openApp(entry) {
        if (root.showHidden) { launcher.setHidden(entry.id, !(entry.hidden === true)); return }
        root.showAll = false
        launcher.launch(entry.id)
    }
    function categoryOf(id) {
        const cats = launcher.categories
        for (let i = 0; i < cats.length; ++i)
            for (let j = 0; j < cats[i].apps.length; ++j)
                if (cats[i].apps[j].id === id) return cats[i].name
        return ""
    }

    Timer {   // date only (the system status bar shows the time); checked hourly
        interval: 3600000; running: launcher.showDate; repeat: true
        onTriggered: root.today = new Date()
    }

    // ---------------- top bar: title or date, menu button ----------------
    Item {
        id: topBar
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: root.pad }
        height: 72
        Text {
            anchors { left: parent.left; verticalCenter: parent.verticalCenter }
            visible: launcher.showDate || root.showAll || root.showSettings || root.editing
            text: root.editing ? "Edit home screen"
                : root.showSettings ? "Launcher settings"
                : root.showAll ? (root.showHidden ? "Tap to show or hide apps" : "All apps")
                : Qt.formatDate(root.today, "dddd, d MMMM")
            font.pixelSize: 40; font.bold: root.showAll || root.showSettings || root.editing
        }
        Row {
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            visible: root.editing
            spacing: 16
            SmallButton { text: "Cancel"; height: 72; radius: 36; onClicked: root.finishEditing(false) }
            SmallButton { text: "Done"; height: 72; radius: 36; selected: true; onClicked: root.finishEditing(true) }
        }
        Rectangle {
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            visible: !root.editing
            width: 72; height: 72; radius: 36
            color: root.menuOpen ? "black" : "white"
            border.color: "black"; border.width: 2
            Text {
                anchors.centerIn: parent
                text: "⋮"; font.pixelSize: 48; font.bold: true
                color: root.menuOpen ? "white" : "black"
            }
            MouseArea { anchors.fill: parent; onClicked: { root.menuApp = null; root.picker = ""; root.menuOpen = !root.menuOpen } }
        }
    }

    // Area between the top bar and the dock.
    Item {
        id: content
        anchors {
            left: parent.left; right: parent.right; top: topBar.bottom; bottom: dock.top
            leftMargin: root.pad; rightMargin: root.pad; topMargin: root.gap; bottomMargin: root.gap
        }

        // ---------------- home page: configurable grid ----------------
        Item {
            id: home
            anchors.fill: parent
            visible: !root.showAll && !root.showSettings && !root.editing
            readonly property real cellW: (width - (launcher.homeColumns - 1) * root.gap) / launcher.homeColumns
            readonly property real cellH: (height - (launcher.homeRows - 1) * root.gap) / launcher.homeRows

            MouseArea {   // hold on an empty spot: edit the home screen
                anchors.fill: parent
                onPressAndHold: root.startEditing()
            }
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
                                   : modelData.widget === "notes" ? notesComp
                                   : modelData.widget === "clock_analog" ? analogComp
                                   : modelData.widget === "clock_digital" ? digitalComp
                                   : modelData.widget === "weather" ? weatherComp
                                   : appComp
                    property var entry: modelData
                }
            }
            Component { id: readingComp; ReadingCard {} }
            Component { id: calendarComp; CalendarWidget { onSettingsRequested: root.widgetSettings = "calendar" } }
            Component { id: tasksComp; TaskWidget {} }
            Component { id: notesComp; NotesWidget {} }
            Component { id: analogComp; ClockWidget { analog: true } }
            Component { id: digitalComp; ClockWidget { analog: false } }
            Component {
                id: weatherComp
                // tap: details once a place is set, else the settings
                WeatherWidget { onSettingsRequested: weather.configured ? root.weatherDetails = true : root.weatherSettings = true }
            }
            Component {
                id: appComp
                Tile {
                    entry: parent ? parent.entry : ({})
                    label: entry.title || ""
                    onClicked: launcher.launch(entry.id)
                    onPressAndHold: root.menuApp = entry
                }
            }
        }

        // ---------------- all apps page: category tabs and grid ----------------
        Item {
            anchors.fill: parent
            visible: root.showAll && !root.showSettings

            Flow {   // category tabs
                id: tabs
                anchors { left: parent.left; right: parent.right; top: parent.top }
                spacing: 12
                visible: !root.showHidden
                Repeater {
                    model: [{ name: "All", index: -1 }].concat(launcher.categories.map((c, i) => ({ name: c.name, index: i })))
                    Rectangle {
                        height: 72; radius: 36
                        width: tabText.implicitWidth + 56
                        color: root.category === modelData.index ? "black" : "white"
                        border.color: "black"; border.width: 2
                        Text {
                            id: tabText
                            anchors.centerIn: parent
                            text: modelData.name; font.pixelSize: 30; font.bold: true
                            color: root.category === modelData.index ? "white" : "black"
                        }
                        MouseArea { anchors.fill: parent; onClicked: root.category = modelData.index }
                    }
                }
            }
            Grid {
                id: allGrid
                anchors { left: parent.left; right: parent.right; top: tabs.visible ? tabs.bottom : parent.top; topMargin: tabs.visible ? root.gap : 0 }
                columns: 4
                spacing: 20
                readonly property real cell: (width - (columns - 1) * spacing) / columns
                Repeater {
                    model: root.showHidden ? launcher.allAppsWithHidden
                         : root.category < 0 || root.category >= launcher.categories.length ? launcher.allApps
                         : launcher.categories[root.category].apps
                    Tile {
                        width: allGrid.cell; height: 180
                        entry: modelData
                        label: modelData.title
                        dimmed: modelData.hidden === true
                        onClicked: root.openApp(modelData)
                        onPressAndHold: root.menuApp = modelData
                    }
                }
            }
        }

        // ---------------- home screen editor (M4) ----------------
        HomeEditor {
            id: editor
            anchors.fill: parent
            visible: root.editing
            dockSelected: root.dockSel >= 0
            onIconRequested: entry => { root.menuApp = entry; root.picker = "icon" }
            onSettingsRequested: widget => {
                if (widget === "weather") root.weatherSettings = true
                else root.widgetSettings = widget
            }
            onDockAppPicked: entry => {
                if (root.editDock.some(e => e.id === entry.id)) { launcher.notify(entry.title + " is already in the dock"); return }
                root.editDock = root.editDock.concat([entry])
                root.dockSel = root.editDock.length - 1
            }
        }

        // ---------------- launcher settings ----------------
        Column {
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
                    width: bootGrid.cell; height: 100; fontSize: 30
                    label: "None"
                    inverted: launcher.bootApp === ""
                    onClicked: launcher.setBootApp("")
                }
                Repeater {
                    model: launcher.allApps
                    Tile {
                        width: bootGrid.cell; height: 100; fontSize: 30
                        label: modelData.title
                        inverted: launcher.bootApp === modelData.id
                        onClicked: launcher.setBootApp(modelData.id)
                    }
                }
            }
            Text {
                width: parent.width; wrapMode: Text.Wrap
                text: "Icons and categories: hold an app (on the home page, in the dock or under All apps)."
                font.pixelSize: 26; color: "#444"
            }
        }
    }

    // ---------------- status line and floating dock ----------------
    Rectangle {   // problems and short hints only (M5); the launcher clears them after 8 s
        id: statusLine
        anchors { horizontalCenter: parent.horizontalCenter; bottom: dock.top; bottomMargin: 16 }
        width: Math.min(parent.width - 2 * root.pad, statusText.implicitWidth + 48)
        height: statusText.implicitHeight + 24
        radius: height / 2
        color: "white"; border.color: "black"; border.width: 2
        visible: launcher.status !== "" && !(root.editing && root.dockSel >= 0)
        Text {
            id: statusText
            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.parent.width - 2 * root.pad - 48)
            text: launcher.status
            font.pixelSize: 26; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter
        }
        MouseArea { anchors.fill: parent; onClicked: launcher.notify("") }
    }
    Row {   // dock actions while editing
        anchors { horizontalCenter: parent.horizontalCenter; bottom: dock.top; bottomMargin: 16 }
        visible: root.editing && root.dockSel >= 0
        spacing: 12
        readonly property var it: root.dockSel >= 0 && root.dockSel < root.editDock.length ? root.editDock[root.dockSel] : null
        SmallButton { text: "◀"; onClicked: root.moveDock(-1) }
        SmallButton { text: "▶"; onClicked: root.moveDock(1) }
        SmallButton {
            text: "Icon…"
            onClicked: { root.menuApp = parent.it; root.picker = "icon" }
        }
        SmallButton {
            text: "Remove"
            enabled: parent.it !== null && parent.it.id !== "apps"
            onClicked: { root.editDock = root.editDock.filter((_, k) => k !== root.dockSel); root.dockSel = -1 }
        }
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
            readonly property bool canAdd: root.editing && root.editDock.length < 6
            readonly property int n: Math.max(1, (root.editing ? root.editDock.length : launcher.dock.length) + (canAdd ? 1 : 0))
            Repeater {
                model: root.editing ? root.editDock : launcher.dock
                Tile {
                    width: (dockRow.width - (dockRow.n - 1) * dockRow.spacing) / dockRow.n
                    height: dockRow.height
                    radius: 20
                    borderWidth: 0
                    entry: modelData
                    label: modelData.id === "apps" && root.showAll ? "Home" : modelData.title
                    inverted: root.editing ? root.dockSel === index : modelData.id === "apps" && root.showAll
                    onClicked: {
                        if (root.editing) { root.dockSel = root.dockSel === index ? -1 : index; editor.selected = -1; return }
                        root.closeOverlays()
                        root.showSettings = false
                        if (modelData.id === "apps") { root.showAll = !root.showAll; root.showHidden = false; return }
                        root.showAll = false
                        launcher.launch(modelData.id)
                    }
                    onPressAndHold: if (!root.editing && modelData.id !== "apps") root.menuApp = modelData
                }
            }
            Tile {
                visible: dockRow.canAdd
                width: (dockRow.width - (dockRow.n - 1) * dockRow.spacing) / dockRow.n
                height: dockRow.height
                radius: 20
                borderWidth: 0
                label: "+ Add"
                onClicked: { root.dockSel = -1; editor.forDock = true }
            }
        }
    }

    // ---------------- overlays ----------------
    MouseArea {   // tap outside closes menus and pickers
        anchors.fill: parent
        visible: root.menuOpen || root.menuApp !== null
        onClicked: root.closeOverlays()
    }

    component MenuItem: Rectangle {
        property string label
        signal triggered()
        width: parent ? parent.width : 0; height: 96; radius: 8
        color: mia.pressed ? "#dddddd" : "white"
        Text {
            anchors { left: parent.left; leftMargin: 24; right: parent.right; rightMargin: 24; verticalCenter: parent.verticalCenter }
            text: parent.label; font.pixelSize: 34; elide: Text.ElideRight
        }
        MouseArea { id: mia; anchors.fill: parent; onClicked: parent.triggered() }
    }

    // Main menu
    Rectangle {
        visible: root.menuOpen
        anchors { right: parent.right; top: topBar.bottom; rightMargin: root.pad; topMargin: 8 }
        width: 560
        height: menuCol.height + 16
        color: "white"; border.color: "black"; border.width: 3; radius: 12
        Column {
            id: menuCol
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
            MenuItem {
                label: root.showHidden ? "Done showing hidden apps" : "Show or hide apps"
                onTriggered: { root.closeOverlays(); root.showSettings = false; root.showHidden = !root.showHidden; root.showAll = root.showHidden || root.showAll }
            }
            MenuItem {
                label: root.showSettings ? "Close settings" : "Launcher settings"
                onTriggered: { root.closeOverlays(); root.showSettings = !root.showSettings; root.showHidden = false }
            }
            MenuItem {
                label: "Edit home screen"
                onTriggered: root.startEditing()
            }
            MenuItem {
                label: "Reload configuration"
                onTriggered: { root.closeOverlays(); launcher.reload(); launcher.refreshReading(); launcher.notify("Configuration reloaded") }
            }
            MenuItem {
                label: "Restart launcher"
                onTriggered: { root.closeOverlays(); launcher.requestRestart() }
            }
        }
    }

    // App menu (hold an app)
    Rectangle {
        visible: root.menuApp !== null && root.picker === ""
        anchors.centerIn: parent
        width: 760
        height: appCol.height + 16
        color: "white"; border.color: "black"; border.width: 3; radius: 12
        Column {
            id: appCol
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
            Text {
                width: parent.width; height: 84; leftPadding: 24
                verticalAlignment: Text.AlignVCenter
                text: root.menuApp ? root.menuApp.title : ""; font.pixelSize: 38; font.bold: true
                elide: Text.ElideRight
            }
            MenuItem { label: "Set icon…"; onTriggered: root.picker = "icon" }
            MenuItem { label: "Edit home screen and dock"; onTriggered: root.startEditing() }
            MenuItem {
                visible: root.menuApp !== null && root.menuApp.customIcon === true
                label: "Use default icon"
                onTriggered: { launcher.setIcon(root.menuApp.id, ""); root.closeOverlays() }
            }
            MenuItem {
                label: "Category: " + (root.menuApp ? (root.categoryOf(root.menuApp.id) || "Other") : "") + "…"
                onTriggered: root.picker = "category"
            }
            MenuItem {
                label: root.menuApp && root.menuApp.hidden === true ? "Show in All apps" : "Hide from All apps"
                onTriggered: { launcher.setHidden(root.menuApp.id, !(root.menuApp.hidden === true)); root.closeOverlays() }
            }
        }
    }

    // Icon picker
    Rectangle {
        visible: root.menuApp !== null && root.picker === "icon"
        anchors { fill: parent; margins: root.pad; bottomMargin: bottomInset + root.pad }
        color: "white"; border.color: "black"; border.width: 3; radius: 12
        MouseArea { anchors.fill: parent }   // keep taps inside
        Text {
            id: iconTitle
            anchors { left: parent.left; top: parent.top; margins: 24 }
            text: "Icon for " + (root.menuApp ? root.menuApp.title : ""); font.pixelSize: 38; font.bold: true
        }
        Text {
            id: iconHint
            anchors { left: parent.left; right: parent.right; top: iconTitle.bottom; margins: 24 }
            wrapMode: Text.Wrap; font.pixelSize: 26; color: "#444"
            text: "PNG or BMP files from " + launcher.iconDir + ". A file named <name>_pressed (same type) next to it is used while the tile is pressed."
        }
        Grid {
            id: iconGrid
            anchors { left: parent.left; right: parent.right; top: iconHint.bottom; margins: 24 }
            columns: 5
            spacing: 16
            readonly property real cell: (width - (columns - 1) * spacing) / columns
            Repeater {
                model: root.picker === "icon" ? launcher.iconFiles() : []
                Rectangle {
                    width: iconGrid.cell; height: iconGrid.cell + 40
                    border.color: "black"; border.width: 2; radius: 8
                    Image {
                        anchors { top: parent.top; horizontalCenter: parent.horizontalCenter; topMargin: 8 }
                        width: iconGrid.cell - 24; height: width
                        sourceSize: Qt.size(width, height)
                        fillMode: Image.PreserveAspectFit
                        source: launcher.iconUrl(modelData)
                    }
                    Text {
                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 6 }
                        text: modelData; font.pixelSize: 20; elide: Text.ElideMiddle
                        horizontalAlignment: Text.AlignHCenter
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: { launcher.setIcon(root.menuApp.id, modelData); root.closeOverlays() }
                    }
                }
            }
        }
        Text {
            anchors.centerIn: parent
            visible: root.picker === "icon" && launcher.iconFiles().length === 0
            width: parent.width - 96; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter
            text: "No PNG or BMP files found. Copy them to " + launcher.iconDir + " over USB."
            font.pixelSize: 30
        }
        Tile {
            anchors { right: parent.right; bottom: parent.bottom; margins: 24 }
            width: 240; height: 90; fontSize: 30
            label: "Cancel"
            onClicked: root.closeOverlays()
        }
    }

    // Category picker
    Rectangle {
        visible: root.menuApp !== null && root.picker === "category"
        anchors.centerIn: parent
        width: 760
        height: catCol.height + 16
        color: "white"; border.color: "black"; border.width: 3; radius: 12
        MouseArea { anchors.fill: parent }
        Column {
            id: catCol
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
            Text {
                width: parent.width; height: 84; leftPadding: 24
                verticalAlignment: Text.AlignVCenter
                text: "Category for " + (root.menuApp ? root.menuApp.title : ""); font.pixelSize: 36; font.bold: true
                elide: Text.ElideRight
            }
            Repeater {
                model: root.picker === "category" ? launcher.categoryNames : []
                MenuItem {
                    width: catCol.width
                    label: (root.menuApp && root.categoryOf(root.menuApp.id) === modelData ? "✓ " : "") + modelData
                    onTriggered: { launcher.setCategory(root.menuApp.id, modelData); root.closeOverlays() }
                }
            }
            MenuItem {
                width: catCol.width
                label: "Other (no category)"
                onTriggered: { launcher.setCategory(root.menuApp.id, ""); root.closeOverlays() }
            }
            Row {   // new category
                width: parent.width; height: 96; spacing: 12
                leftPadding: 24
                Rectangle {
                    width: parent.width - 24 - 12 - 200; height: 80; anchors.verticalCenter: parent.verticalCenter
                    border.color: "black"; border.width: 2; radius: 8
                    TextInput {
                        id: newCat
                        anchors { fill: parent; margins: 16 }
                        font.pixelSize: 32
                        verticalAlignment: TextInput.AlignVCenter
                        Text {
                            visible: !newCat.text.length && !newCat.activeFocus
                            text: "New category"; color: "#888"; font.pixelSize: 32
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                }
                Tile {
                    width: 200; height: 80; fontSize: 30; anchors.verticalCenter: parent.verticalCenter
                    label: "Add"
                    onClicked: if (newCat.text.trim().length) {
                        launcher.setCategory(root.menuApp.id, newCat.text); newCat.text = ""; root.closeOverlays()
                    }
                }
            }
        }
    }

    // Weather details (M6): full page above the dock
    WeatherDetails {
        id: weatherPage
        visible: root.weatherDetails
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: dock.top; margins: root.pad; bottomMargin: 16 }
        onClosed: root.weatherDetails = false
        onSettingsRequested: root.weatherSettings = true
    }

    // Widget settings (M6): calendar range
    MouseArea { anchors.fill: parent; visible: root.widgetSettings !== ""; onClicked: root.widgetSettings = "" }
    WidgetSettings {
        visible: root.widgetSettings !== ""
        widget: root.widgetSettings
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: root.pad; topMargin: 160 }
        onClosed: root.widgetSettings = ""
    }

    // Weather settings (M5): from the weather details, the widget or "Settings…" in the editor
    MouseArea { anchors.fill: parent; visible: root.weatherSettings; onClicked: {} }
    WeatherSettings {
        visible: root.weatherSettings
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: root.pad; topMargin: 120 }
        anchors.bottom: dock.top; anchors.bottomMargin: 16
        onClosed: root.weatherSettings = false
    }
}
