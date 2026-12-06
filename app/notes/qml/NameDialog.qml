import QtQuick

// Asks for a name (new folder, new notebook, rename). Text comes from the
// PocketBook on-screen keyboard; the suggested name can be kept with OK.
Rectangle {
    id: dlg
    property string title: ""
    property alias text: input.text
    signal accepted(string text)
    visible: false
    anchors.fill: parent
    color: "#80ffffff"
    MouseArea { anchors.fill: parent }  // swallow taps outside the box

    function open(t, suggestion) {
        title = t
        input.text = suggestion
        visible = true
        input.forceActiveFocus()
        input.selectAll()
    }

    Rectangle {
        anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 160 }
        width: parent.width - 160
        height: col.implicitHeight + 64
        color: "white"; border.color: "black"; border.width: 3; radius: 8
        Column {
            id: col
            x: 32; y: 32; width: parent.width - 64; spacing: 20
            Text { text: dlg.title; font.pixelSize: 32; font.bold: true }
            Rectangle {
                width: parent.width; height: 90
                border.color: "black"; border.width: 2; radius: 6
                TextInput {
                    id: input
                    anchors { fill: parent; margins: 20 }
                    font.pixelSize: 32
                    clip: true
                    onActiveFocusChanged: if (activeFocus) Qt.inputMethod.show()
                    onAccepted: { dlg.visible = false; Qt.inputMethod.hide(); dlg.accepted(input.text) }
                }
                TapHandler { onTapped: { input.forceActiveFocus(); Qt.inputMethod.show() } }
            }
            Row {
                spacing: 14
                Btn { text: "OK"; onClicked: { dlg.visible = false; Qt.inputMethod.hide(); dlg.accepted(input.text) } }
                Btn { text: "Cancel"; onClicked: { dlg.visible = false; Qt.inputMethod.hide() } }
            }
        }
    }
}
