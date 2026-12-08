import QtQuick

// Flat, high-contrast button for e-ink: no animation, inverted when active.
// With `icon` set it shows icons/<icon>.svg (white variant when active),
// from the device theme (see themeicons.cpp), and `text` becomes a small caption under the icon (or is left out).
Rectangle {
    id: b
    property string text: ""
    property string icon: ""
    property bool active: false
    property bool enabledLook: true
    signal clicked()
    readonly property bool hasIcon: icon !== ""
    // icon buttons follow the stock look: no frame, round black disc when active
    implicitWidth: hasIcon ? Math.max(80, caption.implicitWidth + 8) : Math.max(label.implicitWidth + 28, 76)
    implicitHeight: hasIcon ? 84 : 76
    radius: 6
    border.width: hasIcon ? 0 : 2
    border.color: enabledLook ? "black" : "#aaaaaa"
    color: active && !hasIcon ? "black" : "white"
    Image {
        id: img
        visible: b.hasIcon
        source: b.hasIcon ? "image://theme/" + b.icon + (b.active ? "/inv" : "") : ""
        sourceSize: Qt.size(caption.text !== "" ? 62 : 76, caption.text !== "" ? 62 : 76)
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: caption.text !== "" ? -10 : 0
        opacity: b.enabledLook ? 1 : 0.3
        onStatusChanged: if (status === Image.Error) console.warn("icon failed to load:", source)
    }
    Text {
        id: caption
        visible: b.hasIcon && text !== ""
        text: b.hasIcon ? b.text : ""
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 0 }
        font.pixelSize: 15
        color: b.enabledLook ? "black" : "#aaaaaa"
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
