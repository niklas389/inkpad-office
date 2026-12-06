import QtQuick

// App tile: text only (no icons yet), black on white, large touch target.
// dimmed: hidden app shown on the All apps page while "Show hidden apps" is on.
Rectangle {
    id: tile
    property string label
    property bool inverted: false
    property bool dimmed: false
    property int fontSize: 34
    property int borderWidth: 3
    signal clicked()
    signal pressAndHold()

    color: inverted ? "black" : "white"
    border.color: dimmed ? "#999999" : "black"
    border.width: borderWidth
    radius: 12

    Text {
        anchors.fill: parent
        anchors.margins: 12
        text: tile.label
        color: tile.inverted ? "white" : (tile.dimmed ? "#888888" : "black")
        font.pixelSize: tile.fontSize
        font.bold: true
        font.strikeout: tile.dimmed
        wrapMode: Text.Wrap
        elide: Text.ElideRight
        maximumLineCount: 2
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    MouseArea {
        anchors.fill: parent
        pressAndHoldInterval: 700
        onClicked: tile.clicked()
        onPressAndHold: tile.pressAndHold()
    }
}
