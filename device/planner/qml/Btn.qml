import QtQuick

// Black-and-white button for E-Ink: inverts while pressed or when checked.
Rectangle {
    id: btn
    property string text
    property bool checked: false
    property int minWidth: 110
    signal clicked()
    width: Math.max(minWidth, label.implicitWidth + 40)
    height: 92
    radius: 10
    border.color: "black"; border.width: 3
    color: (checked || tap.pressed) ? "black" : "white"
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
