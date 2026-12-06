import QtQuick

// Black-and-white button for E-Ink: inverts while pressed or when checked.
Rectangle {
    id: btn
    property string text
    property string icon: ""     // name in icons/, shown instead of text
    property bool checked: false
    property int minWidth: 110
    signal clicked()
    width: icon !== "" ? minWidth : Math.max(minWidth, label.implicitWidth + 40)
    height: 92
    radius: 10
    border.color: "black"; border.width: 3
    // Icon buttons turn grey when pressed so the black icon stays visible.
    color: icon !== "" ? (tap.pressed ? "#d0d0d0" : "white") : (checked || tap.pressed) ? "black" : "white"
    Image {
        visible: btn.icon !== ""
        anchors.centerIn: parent
        width: 56; height: 56; sourceSize: Qt.size(56, 56)
        source: btn.icon !== "" ? "icons/" + btn.icon + ".svg" : ""
    }
    Text {
        id: label
        anchors.centerIn: parent
        text: btn.text
        font.pixelSize: 34
        font.bold: btn.checked
        color: (btn.checked || tap.pressed) ? "white" : "black"
    }
    // Ignore the tail of a tap that just closed a popup above this button.
    TapHandler { id: tap; onTapped: if (Date.now() - root.overlayClosedAt >= 600) btn.clicked() }
}
