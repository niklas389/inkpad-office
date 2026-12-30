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

    // the PocketBook status bar covers the bottom panelHeight pixels
    Library {
        anchors { fill: parent; bottomMargin: panelHeight }
        visible: !notes.isOpen && notes.docPath === ""
    }
    Editor {
        anchors { fill: parent; bottomMargin: panelHeight }
        visible: notes.isOpen
    }
    NoteView {
        anchors { fill: parent; bottomMargin: panelHeight }
        visible: !notes.isOpen && notes.docPath !== ""
    }
}
