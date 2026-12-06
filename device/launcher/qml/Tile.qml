import QtQuick

// App tile: text only (no icons yet), black on white, large touch target.
Rectangle {
    id: tile
    property string label
    property bool inverted: false
    signal clicked()

    color: inverted ? "black" : "white"
    border.color: "black"
    border.width: 3
    radius: 12

    Text {
        anchors.fill: parent
        anchors.margins: 12
        text: tile.label
        color: tile.inverted ? "white" : "black"
        font.pixelSize: 34
        font.bold: true
        wrapMode: Text.Wrap
        elide: Text.ElideRight
        maximumLineCount: 2
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    MouseArea { anchors.fill: parent; onClicked: tile.clicked() }
}
