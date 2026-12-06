import QtQuick
import QtQuick.Window

Window {
    id: root
    // Explicit size: FullScreen visibility without a size gives no drawable surface on the device.
    width: Screen.width
    height: Screen.height
    visible: true
    color: "white"
    title: "InkPad Notes"

    Library {
        anchors.fill: parent
        visible: !notes.isOpen
    }
    Editor {
        anchors.fill: parent
        visible: notes.isOpen
    }
}
