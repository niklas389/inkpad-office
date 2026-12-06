import QtQuick

// Copied from the planner (device/planner/qml/Tag.qml, 1482446).
// The tag of an event's calendar: a light grey chip with the calendar's icon and/or
// marker text. Zero width when the calendar has neither.
Rectangle {
    id: tag
    property string marker: ""
    property string icon: ""
    property int size: 32            // chip height in pixels
    readonly property bool shown: marker !== "" || icon !== ""
    visible: shown
    width: shown ? row.implicitWidth + size / 3 : 0
    height: size
    radius: size / 4
    color: "#d0d0d0"
    Row {
        id: row
        anchors.centerIn: parent
        spacing: 2
        Image {
            visible: tag.icon !== ""
            source: tag.icon !== "" ? "icons/" + tag.icon + ".svg" : ""
            width: tag.size - 6; height: tag.size - 6
            sourceSize: Qt.size(width, height)
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            visible: tag.marker !== ""
            text: tag.marker
            font.pixelSize: Math.round(tag.size * 0.72); font.bold: true
            anchors.verticalCenter: parent.verticalCenter
        }
    }
}
