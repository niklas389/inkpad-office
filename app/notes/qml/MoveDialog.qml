import QtQuick

// "Move to": every folder in the library, indented by depth.
Rectangle {
    id: dlg
    property string path: ""      // item being moved
    property string itemTitle: ""
    visible: false
    anchors.fill: parent
    color: "#80ffffff"
    MouseArea { anchors.fill: parent }

    function open(p, t) {
        path = p
        itemTitle = t
        list.model = notes.allFolders()
        visible = true
    }

    Rectangle {
        anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 120 }
        width: parent.width - 160
        height: Math.min(parent.height - 240, 200 + list.contentHeight)
        color: "white"; border.color: "black"; border.width: 3; radius: 8
        Text {
            id: head
            x: 32; y: 28; width: parent.width - 64
            text: "Move \"" + dlg.itemTitle + "\" to"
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
                width: list.width; height: 76
                readonly property bool self: modelData.folder === dlg.path || modelData.folder.startsWith(dlg.path + "/")
                border.width: 2; border.color: self ? "#aaaaaa" : "black"; radius: 6
                Text {
                    anchors { left: parent.left; leftMargin: 20 + modelData.depth * 40; verticalCenter: parent.verticalCenter }
                    text: modelData.title
                    font.pixelSize: 28
                    color: parent.self ? "#aaaaaa" : "black"
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: if (!parent.self) { notes.moveItem(dlg.path, modelData.folder); dlg.visible = false }
                }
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
