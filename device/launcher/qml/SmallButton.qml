import QtQuick

// Compact outlined button for widget headers; black when selected or pressed.
Rectangle {
    id: b
    property alias text: label.text
    property bool selected: false
    signal clicked()
    readonly property bool dark: selected || ma.pressed
    width: label.implicitWidth + 32; height: 56; radius: 28
    color: dark ? "black" : "white"
    border.color: enabled ? "black" : "#999"; border.width: 2
    Text {
        id: label
        anchors.centerIn: parent
        font.pixelSize: 24; font.bold: b.selected
        color: b.dark ? "white" : (b.enabled ? "black" : "#999")
    }
    MouseArea { id: ma; anchors.fill: parent; anchors.margins: -6; enabled: b.enabled; onClicked: b.clicked() }
}
