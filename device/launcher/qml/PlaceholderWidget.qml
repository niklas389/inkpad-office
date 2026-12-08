import QtQuick

// Calendar and task widgets come in milestone 3 (planner data); this keeps their place.
Rectangle {
    property string text
    border.color: "black"; border.width: 2; radius: 12
    Text {
        anchors.centerIn: parent
        width: parent.width - 48
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        text: parent.text
        font.pixelSize: 30; color: "#444"
    }
}
