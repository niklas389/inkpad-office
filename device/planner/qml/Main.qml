import QtQuick
import QtQuick.Window

// Root window. Sized explicitly (not FullScreen): see docs/phase0.md.
// E-Ink rules for all views: black on white, no animations, no flicking, large targets.
Window {
    id: root
    width: windowWidth
    height: windowHeight
    visible: true
    color: "white"
    title: "Planner"

    readonly property var loc: Qt.locale(uiLocale)
    readonly property int pad: 24
    readonly property int fontBody: 34
    readonly property int fontSmall: 28
    readonly property int fontTitle: 44

    property string view: startView          // "day", "week" or "month"
    property date anchor: startDate          // a date inside the shown period
    property var selected: null              // event shown in the detail overlay

    // ---- date helpers (local time) ----
    function dayStart(d) { return new Date(d.getFullYear(), d.getMonth(), d.getDate()); }
    function addDays(d, n) { return new Date(d.getFullYear(), d.getMonth(), d.getDate() + n); }
    function sameDay(a, b) {
        return a.getFullYear() === b.getFullYear() && a.getMonth() === b.getMonth()
            && a.getDate() === b.getDate();
    }
    // Locale first day of week: Qt uses 1 = Monday ... 7 = Sunday; JS uses 0 = Sunday.
    function weekStart(d) {
        const first = loc.firstDayOfWeek % 7;
        const diff = (d.getDay() - first + 7) % 7;
        return addDays(dayStart(d), -diff);
    }
    function isoWeek(d) {
        const t = new Date(Date.UTC(d.getFullYear(), d.getMonth(), d.getDate()));
        const day = t.getUTCDay() || 7;
        t.setUTCDate(t.getUTCDate() + 4 - day);
        const yearStart = new Date(Date.UTC(t.getUTCFullYear(), 0, 1));
        return Math.ceil(((t - yearStart) / 86400000 + 1) / 7);
    }
    function timeText(d) { return d.toLocaleTimeString(loc, "HH:mm"); }
    function rangeText(e) {
        if (e.allDay) return qsTr("All day");
        return timeText(e.start) + " – " + timeText(e.end);
    }

    function step(dir) {
        if (view === "day") anchor = addDays(anchor, dir);
        else if (view === "week") anchor = addDays(anchor, 7 * dir);
        else anchor = new Date(anchor.getFullYear(), anchor.getMonth() + dir, 1);
    }
    function openDay(d) { anchor = d; view = "day"; }

    readonly property string periodTitle: {
        if (view === "day")
            return anchor.toLocaleDateString(loc, Locale.LongFormat);
        if (view === "week") {
            const s = weekStart(anchor), e = addDays(s, 6);
            return qsTr("Week %1").arg(isoWeek(addDays(s, 3))) + " · "
                + s.toLocaleDateString(loc, "d MMM") + " – " + e.toLocaleDateString(loc, "d MMM yyyy");
        }
        return anchor.toLocaleDateString(loc, "MMMM yyyy");
    }

    // ---- header ----
    Column {
        id: header
        x: pad; y: pad
        width: parent.width - 2 * pad
        spacing: 16

        Item {
            width: parent.width; height: 92
            Row {
                spacing: 12
                Btn { text: qsTr("Day"); checked: root.view === "day"; onClicked: root.view = "day" }
                Btn { text: qsTr("Week"); checked: root.view === "week"; onClicked: root.view = "week" }
                Btn { text: qsTr("Month"); checked: root.view === "month"; onClicked: root.view = "month" }
            }
            Row {
                anchors.right: parent.right
                spacing: 12
                Btn { text: "◀"; minWidth: 92; onClicked: root.step(-1) }
                Btn { text: qsTr("Today"); onClicked: root.anchor = new Date() }
                Btn { text: "▶"; minWidth: 92; onClicked: root.step(1) }
                Btn { text: "⟳"; minWidth: 92; onClicked: calendar.refresh() }
                Btn { text: "✕"; minWidth: 92; onClicked: Qt.quit() }
            }
        }
        Text {
            text: root.periodTitle
            font.pixelSize: root.fontTitle
            font.bold: true
            width: parent.width
            elide: Text.ElideRight
        }
    }

    // ---- content ----
    Loader {
        id: content
        anchors { top: header.bottom; topMargin: 16; left: parent.left; right: parent.right;
                  bottom: statusBar.top; leftMargin: pad; rightMargin: pad }
        source: root.view === "day" ? "DayView.qml"
              : root.view === "week" ? "WeekView.qml" : "MonthView.qml"
    }

    // ---- status ----
    Rectangle {
        id: statusBar
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 64
        color: "white"
        Rectangle { width: parent.width; height: 2; color: "black" }
        Text {
            anchors { left: parent.left; leftMargin: pad; verticalCenter: parent.verticalCenter }
            font.pixelSize: root.fontSmall
            text: {
                let s = calendar.status;
                if (calendar.lastSync && !isNaN(calendar.lastSync.getTime()))
                    s += " · " + qsTr("synced %1").arg(calendar.lastSync.toLocaleString(root.loc, "d MMM HH:mm"));
                return s;
            }
        }
    }

    // ---- event detail ----
    Rectangle {
        anchors.fill: parent
        visible: root.selected !== null
        color: "#80ffffff"
        TapHandler { onTapped: root.selected = null }
        Rectangle {
            anchors.centerIn: parent
            width: parent.width - 160
            height: detail.implicitHeight + 2 * 40
            color: "white"; border.color: "black"; border.width: 4; radius: 12
            Column {
                id: detail
                x: 40; y: 40; width: parent.width - 80; spacing: 18
                Text { width: parent.width; wrapMode: Text.Wrap; font.pixelSize: root.fontTitle; font.bold: true
                       text: root.selected ? root.selected.title : "" }
                Text { width: parent.width; wrapMode: Text.Wrap; font.pixelSize: root.fontBody
                       text: root.selected ? root.selected.start.toLocaleDateString(root.loc, "dddd, d MMMM yyyy")
                                             + "\n" + root.rangeText(root.selected) : "" }
                Text { width: parent.width; wrapMode: Text.Wrap; font.pixelSize: root.fontBody
                       visible: text.length > 0; text: root.selected ? root.selected.location : "" }
                Text { width: parent.width; wrapMode: Text.Wrap; font.pixelSize: root.fontSmall
                       visible: text.length > 0; maximumLineCount: 18; elide: Text.ElideRight
                       text: root.selected ? root.selected.description : "" }
                Btn { text: qsTr("Close"); onClicked: root.selected = null }
            }
        }
    }
}
