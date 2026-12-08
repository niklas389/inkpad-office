import QtQuick

// Overlay to add, change or remove a read-only calendar (ICS link) and its tag.
Rectangle {
    id: ed
    property var cal: null      // map from settings.calendars(); section "" for a new one
    signal closed()
    property string icon: ""
    readonly property var icons: ["work", "home", "family", "people", "birthday", "holiday", "travel",
                                  "sport", "school", "health", "food", "music", "car", "star"]

    onCalChanged: if (cal) {
        nameF.text = cal.name; urlF.text = cal.url; markerF.text = cal.marker; icon = cal.icon;
    }
    color: "#80ffffff"
    MouseArea { anchors.fill: parent }

    Rectangle {
        anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 20 }
        width: parent.width - 40; height: form.implicitHeight + 80
        color: "white"; border.color: "black"; border.width: 4; radius: 12
        Column {
            id: form
            x: 40; y: 40; width: parent.width - 80; spacing: 14
            Row {
                spacing: 20
                Text { text: ed.cal && ed.cal.section === "" ? root.t("Add calendar") : root.t("Calendar")
                       font.pixelSize: root.fontTitle; font.bold: true }
                Tag { size: 56; marker: markerF.text.trim(); icon: ed.icon; anchors.verticalCenter: parent.verticalCenter }
            }
            Text { text: root.t("Name"); font.pixelSize: root.fontSmall; font.bold: true }
            Field { id: nameF; width: parent.width }
            Text { text: root.t("Link (ICS or webcal)"); font.pixelSize: root.fontSmall; font.bold: true }
            Field { id: urlF; width: parent.width }
            Text { text: root.t("Tag text (optional, e.g. A)"); font.pixelSize: root.fontSmall; font.bold: true }
            Field { id: markerF; width: 300; input.maximumLength: 3 }
            Text { text: root.t("Tag icon"); font.pixelSize: root.fontSmall; font.bold: true }
            Flow {
                width: parent.width; spacing: 10
                Rectangle {
                    width: 96; height: 96; radius: 10; border.width: 3; border.color: "black"
                    color: ed.icon === "" ? "black" : "white"
                    Text { anchors.centerIn: parent; text: "—"; font.pixelSize: 40; color: ed.icon === "" ? "white" : "black" }
                    TapHandler { onTapped: ed.icon = "" }
                }
                Repeater {
                    model: ed.icons
                    Rectangle {
                        width: 96; height: 96; radius: 10; border.color: "black"
                        border.width: ed.icon === modelData ? 8 : 3
                        color: ed.icon === modelData ? "#d0d0d0" : "white"
                        Image { anchors.centerIn: parent; width: 60; height: 60; sourceSize: Qt.size(60, 60)
                                source: "icons/" + modelData + ".svg" }
                        TapHandler { onTapped: ed.icon = modelData }
                    }
                }
            }
            Item { width: 1; height: 6 }
            Row {
                spacing: 16
                Btn { text: root.t("Save"); checked: true
                      onClicked: {
                          if (urlF.text.trim() === "") return;
                          if (ed.cal.section === "")
                              settings.addCalendar(nameF.text, urlF.text, markerF.text, ed.icon);
                          else
                              settings.saveCalendar(ed.cal.section, nameF.text, urlF.text, markerF.text, ed.icon);
                          calendar.reloadConfig();
                          ed.closed();
                      } }
                Btn { text: root.t("Cancel"); onClicked: ed.closed() }
                Btn { text: root.t("Delete"); visible: ed.cal !== null && ed.cal.section !== ""
                      onClicked: { settings.removeCalendar(ed.cal.section); calendar.reloadConfig(); ed.closed(); } }
            }
        }
    }
}
