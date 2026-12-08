import QtQuick

// Import a PDF from the device storage as a new notebook to write on.
Rectangle {
    id: dlg
    visible: false
    anchors.fill: parent
    color: "#80ffffff"
    MouseArea { anchors.fill: parent }

    function open() { list.model = notes.pdfFiles(); visible = true }

    Rectangle {
        anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 80 }
        width: parent.width - 120
        height: parent.height - 160
        color: "white"; border.color: "black"; border.width: 3; radius: 8
        Text {
            id: head
            x: 32; y: 28; width: parent.width - 64
            text: "Import PDF (a copy becomes a notebook)"
            font.pixelSize: 32; font.bold: true; elide: Text.ElideRight
        }
        ListView {
            id: list
            anchors { left: parent.left; right: parent.right; top: head.bottom; bottom: cancel.top; margins: 24 }
            clip: true
            spacing: 8
            boundsBehavior: Flickable.StopAtBounds
            delegate: Rectangle {
                required property var modelData
                width: list.width; height: 96
                border.width: 2; border.color: "black"; radius: 6
                Column {
                    anchors { left: parent.left; leftMargin: 20; right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
                    Text { text: modelData.name; font.pixelSize: 28; elide: Text.ElideRight; width: parent.width }
                    Text { text: modelData.where === "." ? "/" : modelData.where; font.pixelSize: 20; color: "#444444"; elide: Text.ElideLeft; width: parent.width }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: { dlg.visible = false; notes.importPdf(modelData.path) }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                text: "No PDF files found on the device storage."
                font.pixelSize: 28; color: "#444444"
            }
        }
        Btn {
            id: cancel
            anchors { left: parent.left; bottom: parent.bottom; margins: 24 }
            text: "Cancel"
            onClicked: dlg.visible = false
        }
    }
}
