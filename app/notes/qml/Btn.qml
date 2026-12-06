import QtQuick

// Flat, high-contrast button for e-ink: no animation, inverted when active.
Rectangle {
    id: b
    property string text: ""
    property bool active: false
    property bool enabledLook: true
    signal clicked()
    implicitWidth: Math.max(label.implicitWidth + 28, 76)
    implicitHeight: 76
    radius: 6
    border.width: 2
    border.color: enabledLook ? "black" : "#aaaaaa"
    color: active ? "black" : "white"
    Text {
        id: label
        anchors.centerIn: parent
        text: b.text
        font.pixelSize: 26
        color: b.active ? "white" : (b.enabledLook ? "black" : "#aaaaaa")
    }
    MouseArea {
        anchors.fill: parent
        onClicked: if (b.enabledLook) b.clicked()
    }
}
