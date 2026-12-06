import QtQuick

// Round icon button for widget headers (M6): thin-line icon from :/launcher/ui/<icon>.png,
// white on black while pressed. busy: greyed out (an update is running).
Rectangle {
    id: b
    property string icon
    property bool busy: false
    signal clicked()
    width: 60; height: 60; radius: 30
    color: ma.pressed ? "black" : "white"
    border.color: enabled ? "black" : "#999999"; border.width: 2
    opacity: busy ? 0.4 : 1
    Image {
        anchors.centerIn: parent
        width: 40; height: 40
        sourceSize: Qt.size(64, 64)
        smooth: true
        source: "qrc:/launcher/ui/" + b.icon + (ma.pressed ? "_white" : "") + ".png"
    }
    MouseArea { id: ma; anchors.fill: parent; anchors.margins: -10; enabled: b.enabled && !b.busy; onClicked: b.clicked() }
}
