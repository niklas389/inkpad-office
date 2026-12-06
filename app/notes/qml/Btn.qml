import QtQuick

// Flat, high-contrast button for e-ink: no animation, inverted when active.
// With `icon` set it shows icons/<icon>.svg (white variant when active),
// and `text` becomes a small caption under the icon (or is left out).
Rectangle {
    id: b
    property string text: ""
    property string icon: ""
    property bool active: false
    property bool enabledLook: true
    signal clicked()
    readonly property bool hasIcon: icon !== ""
    implicitWidth: hasIcon ? Math.max(76, caption.implicitWidth + 16) : Math.max(label.implicitWidth + 28, 76)
    implicitHeight: 76
    radius: 6
    border.width: 2
    border.color: enabledLook ? "black" : "#aaaaaa"
    color: active ? "black" : "white"
    Image {
        id: img
        visible: b.hasIcon
        source: b.hasIcon ? "qrc:/notes/icons/" + b.icon + (b.active ? "-w" : "") + ".svg" : ""
        sourceSize: Qt.size(caption.text !== "" ? 40 : 48, caption.text !== "" ? 40 : 48)
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: caption.text !== "" ? -9 : 0
        opacity: b.enabledLook ? 1 : 0.3
        onStatusChanged: if (status === Image.Error) console.warn("icon failed to load:", source)
    }
    Text {
        id: caption
        visible: b.hasIcon && text !== ""
        text: b.hasIcon ? b.text : ""
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 4 }
        font.pixelSize: 15
        color: b.active ? "white" : (b.enabledLook ? "black" : "#aaaaaa")
    }
    Text {
        id: label
        visible: !b.hasIcon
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
