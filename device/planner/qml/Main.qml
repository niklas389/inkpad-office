import QtQuick
import QtQuick.Window
import "Strings.js" as Strings

// Root window. Sized explicitly (not FullScreen): see docs/phase0.md.
// E-Ink rules for all views: black on white, no animations, no flicking, large targets.
Window {
    id: root
    width: windowWidth
    height: windowHeight
    visible: true
    color: "white"
    title: "Planner"

    readonly property string uiLocale: settings.locale
    readonly property var loc: Qt.locale(uiLocale)
    readonly property int pad: 24
    readonly property int fontBody: 34
    readonly property int fontSmall: 28
    readonly property int fontTitle: 44

    property string view: startView          // "day", "week", "month" or "tasks"
    property date anchor: startDate          // a date inside the shown period
    property var selected: null              // event shown in the detail overlay
    property var editing: null               // task being edited ({} with listId for a new task)
    property string taskList: ""             // selected task list in the tasks view

    function t(s) { return Strings.tr(uiLocale, s); }
    function refreshAll() { calendar.refresh(); tasks.sync(); }
    // PLANNER_VIEW=newtask opens the task editor (used for screenshots).
    // --task <id>: open that task (from a link in the notes app).
    Component.onCompleted: {
        if (view === "newtask") { view = "tasks"; newTask("", root.dayStart(anchor)); }
        if (startEvent !== "") {
            // --event <uid> --date D: open the day with that event's popup.
            const evs = calendar.eventsBetween(root.dayStart(anchor), root.addDays(root.dayStart(anchor), 1));
            for (let i = 0; i < evs.length; ++i)
                if (evs[i].uid === startEvent) { selected = evs[i]; break; }
        }
        if (startTask !== "") {
            const t = tasks.taskById(startTask);
            view = "tasks";
            if (t.id !== undefined) { taskList = t.listId; editing = t; }
        }
    }
    function newTask(listId, due) {
        editing = { id: "", listId: listId || taskList || (tasks.lists.length ? tasks.lists[0].id : ""),
                    title: "", notes: "", hasDue: !!due, due: due || null };
    }

    // ---- date helpers (local time) ----
    // German dates put a period after the day number ("7. Dez.").
    function df(f) { return uiLocale.startsWith("de") ? f.replace(/\bd /, "d. ") : f; }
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
        if (e.allDay) return root.t("All day");
        return timeText(e.start) + " – " + timeText(e.end);
    }

    function step(dir) {
        if (view === "day") anchor = addDays(anchor, dir);
        else if (view === "week") anchor = addDays(anchor, 7 * dir);
        else anchor = new Date(anchor.getFullYear(), anchor.getMonth() + dir, 1);
    }
    // Taps that close a popup must not also act on the view below it. Pointer
    // handlers do not stop a tap from reaching items underneath, so views ignore
    // taps for a short time after a popup closed.
    property double overlayClosedAt: 0
    onSelectedChanged: if (selected === null) overlayClosedAt = Date.now()
    onEditingChanged: if (editing === null) overlayClosedAt = Date.now()
    function tapBlocked() { return selected !== null || editing !== null || Date.now() - overlayClosedAt < 600; }
    function openDay(d) { if (tapBlocked()) return; anchor = d; view = "day"; }
    function showEvent(e) { if (tapBlocked()) return; selected = e; }

    readonly property string periodTitle: {
        if (view === "tasks")
            return t("Tasks");
        if (view === "settings")
            return t("Settings");
        if (view === "day")
            return anchor.toLocaleDateString(loc, Locale.LongFormat);
        if (view === "week") {
            const s = weekStart(anchor), e = addDays(s, 6);
            return root.t("Week %1").arg(isoWeek(addDays(s, 3))) + " · "
                + s.toLocaleDateString(loc, root.df("d MMM")) + " – " + e.toLocaleDateString(loc, root.df("d MMM yyyy"));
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
                // Back to the home screen, like the PocketBook apps (house, top left).
                Btn { icon: "home"; minWidth: 92; onClicked: Qt.quit() }
                Btn { text: root.t("Day"); checked: root.view === "day"; onClicked: root.view = "day" }
                Btn { text: root.t("Week"); checked: root.view === "week"; onClicked: root.view = "week" }
                Btn { text: root.t("Month"); checked: root.view === "month"; onClicked: root.view = "month" }
                Btn { text: root.t("Tasks"); checked: root.view === "tasks"; onClicked: root.view = "tasks" }
            }
            Row {
                anchors.right: parent.right
                spacing: 12
                Btn { text: "◀"; minWidth: 92; visible: root.view !== "tasks" && root.view !== "settings"; onClicked: root.step(-1) }
                Btn { text: root.t("Today"); visible: root.view !== "tasks" && root.view !== "settings"; onClicked: root.anchor = new Date() }
                Btn { text: "▶"; minWidth: 92; visible: root.view !== "tasks" && root.view !== "settings"; onClicked: root.step(1) }
                Btn { text: "⟳"; minWidth: 92; onClicked: root.refreshAll() }
                Btn { text: "⚙"; minWidth: 92; checked: root.view === "settings"
                      onClicked: root.view = root.view === "settings" ? settings.defaultView : "settings" }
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
              : root.view === "week" ? "WeekView.qml"
              : root.view === "tasks" ? "TasksView.qml"
              : root.view === "settings" ? "SettingsView.qml" : "MonthView.qml"
    }

    // ---- status ----
    Rectangle {
        id: statusBar
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 64
        color: "white"
        Rectangle { width: parent.width; height: 2; color: "black" }
        Text {
            anchors { left: parent.left; leftMargin: pad; right: tasksStatus.left; rightMargin: pad
                      verticalCenter: parent.verticalCenter }
            elide: Text.ElideRight
            font.pixelSize: root.fontSmall
            text: {
                let s = root.t(calendar.status);
                if (calendar.lastSync && !isNaN(calendar.lastSync.getTime()))
                    s += " · " + root.t("synced %1").arg(calendar.lastSync.toLocaleString(root.loc, root.df("d MMM HH:mm")));
                return s;
            }
        }
        Text {
            id: tasksStatus
            anchors { right: parent.right; rightMargin: pad; verticalCenter: parent.verticalCenter }
            width: Math.min(implicitWidth, parent.width / 2)
            elide: Text.ElideRight
            font.pixelSize: root.fontSmall
            text: root.t(tasks.status) + (tasks.pending ? " · " + root.t("%1 not sent").arg(tasks.pending) : "")
        }
    }

    // ---- event detail ----
    Rectangle {
        anchors.fill: parent
        visible: root.selected !== null
        color: "#80ffffff"
        // A MouseArea, not a TapHandler: it accepts the tap, so it cannot fall
        // through to the view below (e.g. open a day after closing the popup).
        MouseArea { anchors.fill: parent; onClicked: root.selected = null }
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
                       text: root.selected ? root.selected.start.toLocaleDateString(root.loc, root.df("dddd, d MMMM yyyy"))
                                             + "\n" + root.rangeText(root.selected) : "" }
                Text { width: parent.width; wrapMode: Text.Wrap; font.pixelSize: root.fontBody
                       visible: text.length > 0; text: root.selected ? root.selected.location : "" }
                Row {
                    spacing: 12
                    visible: root.selected !== null && (calendar.calendars().length > 1 || root.selected.marker !== "" || root.selected.icon !== "")
                    Tag { size: 40; anchors.verticalCenter: parent.verticalCenter
                          marker: root.selected ? root.selected.marker : ""; icon: root.selected ? root.selected.icon : "" }
                    Text { font.pixelSize: root.fontSmall; anchors.verticalCenter: parent.verticalCenter
                           text: root.selected ? root.t("Calendar") + ": " + root.selected.calendar : "" }
                }
                Text { width: parent.width; wrapMode: Text.Wrap; font.pixelSize: root.fontSmall
                       visible: text.length > 0; maximumLineCount: 18; elide: Text.ElideRight
                       text: root.selected ? root.selected.description : "" }
                Btn { text: root.t("Close"); onClicked: Qt.callLater(() => root.selected = null) }
            }
        }
    }

    // ---- task editor ----
    TaskEditor {
        anchors.fill: parent
        visible: root.editing !== null
        task: root.editing
        onClosed: root.editing = null
    }
}
