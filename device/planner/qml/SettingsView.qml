import QtQuick

// On-device settings. Every change is written to config.ini at once.
Item {
    id: sv
    readonly property var cals: { settings.revision; calendar.revision; return settings.calendars(); }
    property var editingCal: null      // calendar map being edited, {} for a new one
    property bool editingServer: false

    function closeOverlay() { editingCal = null; editingServer = false; root.overlayClosedAt = Date.now(); }
    function setInt(key, def, step, lo, hi) {
        const v = Math.max(lo, Math.min(hi, Number(settings.value(key, def)) + step));
        settings.setValue(key, v);
        return v;
    }

    component Label: Text { font.pixelSize: root.fontSmall; font.bold: true; topPadding: 12 }
    component Stepper: Row {
        property string key; property int def; property int step: 1; property int lo; property int hi
        property string suffix: ""
        signal stepped()
        spacing: 12
        Btn { text: "−"; minWidth: 92; onClicked: { sv.setInt(key, def, -step, lo, hi); stepped(); } }
        Text { width: 160; height: 92; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
               font.pixelSize: root.fontBody
               text: { settings.revision; return settings.value(key, def) + suffix; } }
        Btn { text: "+"; minWidth: 92; onClicked: { sv.setInt(key, def, step, lo, hi); stepped(); } }
    }

    Column {
        width: parent.width; spacing: 12

        Label { text: root.t("Language") }
        Flow {
            width: parent.width; spacing: 12
            readonly property string cur: { settings.revision; return String(settings.value("ui/locale", "auto")); }
            Btn { text: root.t("Device language"); checked: parent.cur === "" || parent.cur === "auto"; onClicked: settings.setValue("ui/locale", "auto") }
            Btn { text: "English"; checked: parent.cur.startsWith("en"); onClicked: settings.setValue("ui/locale", "en_GB") }
            Btn { text: "Deutsch"; checked: parent.cur.startsWith("de"); onClicked: settings.setValue("ui/locale", "de_DE") }
        }

        Label { text: root.t("Start view") }
        Flow {
            width: parent.width; spacing: 12
            Repeater {
                model: [["day", "Day"], ["week", "Week"], ["month", "Month"], ["tasks", "Tasks"]]
                Btn { text: root.t(modelData[1]); checked: settings.defaultView === modelData[0]
                      onClicked: settings.setValue("ui/default_view", modelData[0]) }
            }
        }

        Label { text: root.t("Week view hours") }
        Row {
            spacing: 40
            Stepper { key: "ui/day_start_hour"; def: 7; lo: 0; hi: 12; suffix: ":00" }
            Stepper { key: "ui/day_end_hour"; def: 22; lo: 13; hi: 24; suffix: ":00" }
        }

        Label { text: root.t("Calendars") }
        Repeater {
            model: sv.cals
            Rectangle {
                width: parent.width; height: 100; color: "white"
                Rectangle { width: parent.width; height: 2; anchors.bottom: parent.bottom; color: "black" }
                Row {
                    anchors.verticalCenter: parent.verticalCenter; spacing: 16
                    Tag { size: 48; marker: modelData.marker; icon: modelData.icon; anchors.verticalCenter: parent.verticalCenter }
                    Text { font.pixelSize: root.fontBody; anchors.verticalCenter: parent.verticalCenter
                           // Unnamed: the name the calendar feed gives itself.
                           text: { const c = calendar.calendars(); return modelData.name !== "" ? modelData.name
                                   : (index < c.length ? c[index].name : modelData.section); } }
                }
                Btn { anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                      text: root.t("Edit"); onClicked: sv.editingCal = modelData }
            }
        }
        Row {
            spacing: 12
            Btn { text: "+ " + root.t("Add calendar"); visible: sv.cals.length < 21
                  onClicked: sv.editingCal = { section: "", name: "", url: "", marker: "", icon: "" } }
        }
        Row {
            spacing: 20
            Text { height: 92; verticalAlignment: Text.AlignVCenter; font.pixelSize: root.fontSmall
                   text: root.t("Update every") }
            Stepper { key: "proton/refresh_minutes"; def: 30; step: 15; lo: 15; hi: 240; suffix: " min"
                      onStepped: calendar.reloadConfig() }
        }

        Label { text: root.t("Task server") }
        Row {
            spacing: 20
            Text { height: 92; verticalAlignment: Text.AlignVCenter; font.pixelSize: root.fontBody
                   width: sv.width - serverBtn.width - 20; elide: Text.ElideMiddle
                   text: { settings.revision; const u = String(settings.value("caldav/url", "")); return u !== "" ? u : root.t("Not set"); } }
            Btn { id: serverBtn; text: root.t("Edit"); onClicked: sv.editingServer = true }
        }
    }

    // ---- calendar editor ----
    CalendarEditor {
        anchors.fill: parent
        visible: sv.editingCal !== null
        cal: sv.editingCal
        onClosed: sv.closeOverlay()
    }

    // ---- task server editor ----
    Rectangle {
        anchors.fill: parent
        visible: sv.editingServer
        color: "#80ffffff"
        MouseArea { anchors.fill: parent }
        onVisibleChanged: if (visible) {
            urlF.text = settings.value("caldav/url", "");
            userF.text = settings.value("caldav/username", "");
            pwF.text = settings.value("caldav/password", "");
        }
        Rectangle {
            anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 40 }
            width: parent.width - 40; height: srv.implicitHeight + 80
            color: "white"; border.color: "black"; border.width: 4; radius: 12
            Column {
                id: srv
                x: 40; y: 40; width: parent.width - 80; spacing: 16
                Text { text: root.t("Task server"); font.pixelSize: root.fontTitle; font.bold: true }
                Text { width: parent.width; wrapMode: Text.Wrap; font.pixelSize: root.fontSmall
                       text: root.t("Address of your CalDAV home folder, e.g. https://dav.example.org/niklas/") }
                Field { id: urlF; width: parent.width }
                Text { text: root.t("User name"); font.pixelSize: root.fontSmall; font.bold: true }
                Field { id: userF; width: parent.width }
                Text { text: root.t("Password"); font.pixelSize: root.fontSmall; font.bold: true }
                Field { id: pwF; width: parent.width; secret: true }
                Text { width: parent.width; wrapMode: Text.Wrap; font.pixelSize: root.fontSmall; color: "#555555"
                       text: root.t("Changing the address removes tasks not yet sent.") }
                Row {
                    spacing: 16
                    Btn { text: root.t("Save"); checked: true
                          onClicked: {
                              settings.setValue("caldav/url", urlF.text.trim());
                              settings.setValue("caldav/username", userF.text.trim());
                              settings.setValue("caldav/password", pwF.text);
                              tasks.reloadConfig();
                              sv.closeOverlay();
                          } }
                    Btn { text: root.t("Cancel"); onClicked: sv.closeOverlay() }
                }
            }
        }
    }
}
