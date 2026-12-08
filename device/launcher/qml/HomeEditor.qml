import QtQuick

// On-device editing of the home page grid (M4). Works on a copy of the layout; Main.qml
// saves it with launcher.saveHome() on "Done" and drops it on "Cancel".
//
// Tap an empty cell: add a widget or app there. Tap an item: select it; then tap an empty
// cell to move it there, or use the buttons (move, resize, icon, remove).
Item {
    id: ed

    property int columns: 4
    property int rows: 6
    property var items: []            // [{widget | id, col, row, cols, rows}]
    property int selected: -1
    property var addCell: null        // {col,row} while the add picker is open
    property bool pickApp: false      // add picker shows apps
    property bool dockSelected: false  // a dock app is selected (Main.qml shows its buttons)
    property bool forDock: false      // picker adds an app to the dock
    signal iconRequested(var entry)
    signal dockAppPicked(var entry)
    signal settingsRequested(string widget)

    readonly property var widgetNames: ({
        continue_reading: "Continue reading", calendar: "Calendar", tasks: "Tasks", notes: "Notes",
        clock_analog: "Clock (analog)", clock_digital: "Clock (digital)", weather: "Weather"
    })
    readonly property var widgetSizes: ({
        continue_reading: [4, 1], calendar: [2, 2], tasks: [2, 2], notes: [2, 2],
        clock_analog: [2, 2], clock_digital: [2, 1], weather: [2, 2]
    })

    function load() {
        columns = launcher.homeColumns
        rows = launcher.homeRows
        items = launcher.homeItems.map(e => e.widget !== undefined
            ? ({ widget: e.widget, col: e.col, row: e.row, cols: e.cols, rows: e.rows })
            : ({ id: e.id, col: e.col, row: e.row, cols: e.cols, rows: e.rows }))
        selected = -1; addCell = null; pickApp = false
    }
    function entryOf(id) {
        const all = launcher.allAppsWithHidden
        for (let i = 0; i < all.length; ++i)
            if (all[i].id === id) return all[i]
        return { id: id, title: id }
    }
    function label(it) { return it.widget !== undefined ? widgetNames[it.widget] || it.widget : entryOf(it.id).title }

    // true if item `skip` (or a new item, skip = -1) fits at the given place
    function fits(skip, c, r, w, h) {
        if (c < 0 || r < 0 || w < 1 || h < 1 || c + w > columns || r + h > rows) return false
        for (let i = 0; i < items.length; ++i) {
            if (i === skip) continue
            const o = items[i]
            if (c < o.col + o.cols && o.col < c + w && r < o.row + o.rows && o.row < r + h) return false
        }
        return true
    }
    function occupied(c, r) {
        for (let i = 0; i < items.length; ++i) {
            const o = items[i]
            if (c >= o.col && c < o.col + o.cols && r >= o.row && r < o.row + o.rows) return i
        }
        return -1
    }
    function setItem(i, change) {
        const copy = items.slice()
        copy[i] = Object.assign({}, copy[i], change)
        items = copy
    }
    function tryPlace(i, c, r, w, h) {
        if (!fits(i, c, r, w, h)) { launcher.notify("No room there"); return false }
        setItem(i, { col: c, row: r, cols: w, rows: h })
        return true
    }
    function add(base, prefW, prefH) {
        const c = addCell.col, r = addCell.row
        // largest size up to the preferred one that fits at the tapped cell
        for (let h = prefH; h >= 1; --h)
            for (let w = Math.min(prefW, columns - c); w >= 1; --w)
                if (fits(-1, c, r, w, h)) {
                    items = items.concat([Object.assign({}, base, { col: c, row: r, cols: w, rows: h })])
                    selected = items.length - 1
                    addCell = null; pickApp = false
                    return
                }
        launcher.notify("No room there")
        addCell = null; pickApp = false
    }
    function remove(i) {
        items = items.filter((_, k) => k !== i)
        selected = -1
    }
    function setGrid(c, r) {
        c = Math.max(1, Math.min(8, c)); r = Math.max(1, Math.min(12, r))
        for (let i = 0; i < items.length; ++i)
            if (items[i].col + items[i].cols > c || items[i].row + items[i].rows > r) {
                launcher.notify("Move or shrink the items at the edge first")
                return
            }
        columns = c; rows = r
    }

    // ---------------- grid size ----------------
    Row {
        id: sizeBar
        anchors { left: parent.left; top: parent.top }
        spacing: 12
        height: 64
        component Stepper: Row {
            property string name
            property int value
            signal step(int d)
            spacing: 8
            Text { anchors.verticalCenter: parent.verticalCenter; text: parent.name; font.pixelSize: 28 }
            SmallButton { text: "−"; onClicked: parent.step(-1) }
            Text { anchors.verticalCenter: parent.verticalCenter; text: parent.value; font.pixelSize: 30; font.bold: true; width: 40; horizontalAlignment: Text.AlignHCenter }
            SmallButton { text: "+"; onClicked: parent.step(1) }
        }
        Stepper { name: "Columns"; value: ed.columns; onStep: d => ed.setGrid(ed.columns + d, ed.rows) }
        Item { width: 24; height: 1 }
        Stepper { name: "Rows"; value: ed.rows; onStep: d => ed.setGrid(ed.columns, ed.rows + d) }
    }

    // ---------------- grid ----------------
    Item {
        id: area
        anchors { left: parent.left; right: parent.right; top: sizeBar.bottom; bottom: actions.top; topMargin: 16; bottomMargin: 16 }
        readonly property real g: 16
        readonly property real cw: (width - (ed.columns - 1) * g) / ed.columns
        readonly property real ch: (height - (ed.rows - 1) * g) / ed.rows

        Repeater {   // empty cells
            model: ed.columns * ed.rows
            Rectangle {
                readonly property int c: index % ed.columns
                readonly property int r: Math.floor(index / ed.columns)
                x: c * (area.cw + area.g); y: r * (area.ch + area.g)
                width: area.cw; height: area.ch; radius: 10
                color: ed.addCell && ed.addCell.col === c && ed.addCell.row === r ? "#cccccc" : "white"
                border.color: "#aaaaaa"; border.width: 2
                Text { anchors.centerIn: parent; text: "+"; font.pixelSize: 40; color: "#aaaaaa" }
                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        if (ed.occupied(c, r) >= 0) return
                        if (ed.selected >= 0) {
                            const it = ed.items[ed.selected]
                            ed.tryPlace(ed.selected, c, r, it.cols, it.rows)
                        } else {
                            ed.addCell = { col: c, row: r }
                            ed.pickApp = false
                        }
                    }
                }
            }
        }
        Repeater {   // items
            model: ed.items
            Rectangle {
                readonly property bool sel: index === ed.selected
                x: modelData.col * (area.cw + area.g); y: modelData.row * (area.ch + area.g)
                width: modelData.cols * area.cw + (modelData.cols - 1) * area.g
                height: modelData.rows * area.ch + (modelData.rows - 1) * area.g
                radius: 12
                color: sel ? "black" : "white"
                border.color: "black"; border.width: 3
                Column {
                    anchors.centerIn: parent
                    width: parent.width - 24
                    spacing: 4
                    Text {
                        width: parent.width; horizontalAlignment: Text.AlignHCenter
                        text: ed.label(modelData); font.pixelSize: 30; font.bold: true
                        color: sel ? "white" : "black"; elide: Text.ElideRight
                    }
                    Text {
                        width: parent.width; horizontalAlignment: Text.AlignHCenter
                        text: (modelData.widget !== undefined ? "Widget" : "App") + "  ·  " + modelData.cols + " × " + modelData.rows
                        font.pixelSize: 22; color: sel ? "white" : "#555"
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: { ed.addCell = null; ed.selected = sel ? -1 : index }
                }
            }
        }
    }

    // ---------------- actions for the selected item ----------------
    Flow {
        id: actions
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        spacing: 12
        readonly property var it: ed.selected >= 0 && ed.selected < ed.items.length ? ed.items[ed.selected] : null
        Text {
            height: 56; verticalAlignment: Text.AlignVCenter
            text: "Tap an empty cell to add something, or an item or dock app to change it."
            visible: !actions.it && !ed.dockSelected
            font.pixelSize: 26; color: "#444"
        }
        component Act: SmallButton { visible: actions.it !== null }
        Act { text: "◀"; onClicked: { const i = actions.it; ed.tryPlace(ed.selected, i.col - 1, i.row, i.cols, i.rows) } }
        Act { text: "▲"; onClicked: { const i = actions.it; ed.tryPlace(ed.selected, i.col, i.row - 1, i.cols, i.rows) } }
        Act { text: "▼"; onClicked: { const i = actions.it; ed.tryPlace(ed.selected, i.col, i.row + 1, i.cols, i.rows) } }
        Act { text: "▶"; onClicked: { const i = actions.it; ed.tryPlace(ed.selected, i.col + 1, i.row, i.cols, i.rows) } }
        Act { text: "Wider"; onClicked: { const i = actions.it; ed.tryPlace(ed.selected, i.col, i.row, i.cols + 1, i.rows) } }
        Act { text: "Narrower"; onClicked: { const i = actions.it; ed.tryPlace(ed.selected, i.col, i.row, i.cols - 1, i.rows) } }
        Act { text: "Taller"; onClicked: { const i = actions.it; ed.tryPlace(ed.selected, i.col, i.row, i.cols, i.rows + 1) } }
        Act { text: "Shorter"; onClicked: { const i = actions.it; ed.tryPlace(ed.selected, i.col, i.row, i.cols, i.rows - 1) } }
        SmallButton {
            visible: actions.it !== null && actions.it.id !== undefined
            text: "Icon…"
            onClicked: ed.iconRequested(ed.entryOf(actions.it.id))
        }
        SmallButton {
            visible: actions.it !== null && (actions.it.widget === "weather" || actions.it.widget === "calendar")
            text: "Settings…"
            onClicked: ed.settingsRequested(actions.it.widget)
        }
        Act { text: "Remove"; onClicked: ed.remove(ed.selected) }
    }

    // ---------------- add picker ----------------
    Rectangle {
        visible: ed.addCell !== null || ed.forDock
        anchors.centerIn: parent
        width: parent.width - 40
        height: Math.min(parent.height - 40, pickCol.height + 40)
        color: "white"; border.color: "black"; border.width: 3; radius: 12
        Flickable {
            anchors.fill: parent; anchors.margins: 20
            contentHeight: pickCol.height; clip: true
            boundsBehavior: Flickable.StopAtBounds
            Column {
                id: pickCol
                width: parent.width
                spacing: 16
                Item {
                    width: parent.width; height: 64
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: ed.forDock ? "Add to the dock" : ed.pickApp ? "Add an app" : "Add to the home screen"
                        font.pixelSize: 34; font.bold: true
                    }
                    SmallButton {
                        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                        text: ed.pickApp && !ed.forDock ? "Back" : "Cancel"
                        onClicked: {
                            if (ed.forDock) ed.forDock = false
                            else if (ed.pickApp) ed.pickApp = false
                            else ed.addCell = null
                        }
                    }
                }
                Flow {
                    visible: !ed.pickApp && !ed.forDock
                    width: parent.width
                    spacing: 16
                    Repeater {
                        model: ["calendar", "tasks", "notes", "continue_reading", "weather", "clock_digital", "clock_analog"]
                        Tile {
                            width: 300; height: 110; fontSize: 30
                            label: ed.widgetNames[modelData]
                            onClicked: ed.add({ widget: modelData }, ed.widgetSizes[modelData][0], ed.widgetSizes[modelData][1])
                        }
                    }
                    Tile {
                        width: 300; height: 110; fontSize: 30
                        label: "App…"
                        onClicked: ed.pickApp = true
                    }
                }
                Grid {
                    id: appGrid
                    visible: ed.pickApp || ed.forDock
                    width: parent.width
                    columns: 4; spacing: 16
                    readonly property real cell: (width - 3 * spacing) / 4
                    Repeater {
                        model: ed.pickApp || ed.forDock ? launcher.allAppsWithHidden : []
                        Tile {
                            width: appGrid.cell; height: 170
                            entry: modelData
                            label: modelData.title
                            onClicked: {
                                if (ed.forDock) { ed.forDock = false; ed.dockAppPicked(modelData) }
                                else ed.add({ id: modelData.id }, 1, 1)
                            }
                        }
                    }
                }
            }
        }
    }
}
