import QtQuick

// Template picker: a panel over the page with one button per template and
// the line spacing. Applies to the current page; new pages copy it.
Rectangle {
    id: picker
    signal done()
    color: "white"
    border.width: 3
    border.color: "black"
    radius: 8
    width: 760
    height: col.implicitHeight + 48
    readonly property var templates: [
        { id: "blank", label: "Blank" }, { id: "lined", label: "Lined" },
        { id: "margins", label: "Lined, both margins" }, { id: "dots", label: "Dot grid" },
        { id: "grid", label: "Grid" }, { id: "cornell", label: "Cornell" },
        { id: "weekly", label: "Weekly planner" }
    ]
    Column {
        id: col
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 24 }
        spacing: 14
        Text { text: "Page template"; font.pixelSize: 30; font.bold: true }
        // FineNotes' own templates for a notebook of the vault
        Repeater {
            model: notes.vaultNotebook ? notes.vaultTemplates : []
            Column {
                required property var modelData
                spacing: 8
                Text { text: modelData.title; font.pixelSize: 22; color: "#444444" }
                Flow {
                    width: col.width
                    spacing: 10
                    Repeater {
                        model: modelData.items
                        Btn {
                            required property var modelData
                            text: modelData.name
                            active: notes.templateName === modelData.kind
                            onClicked: notes.setTemplate(modelData.kind, notes.templateSpacing)
                        }
                    }
                }
            }
        }
        Flow {
            visible: !notes.vaultNotebook
            width: parent.width
            spacing: 10
            Repeater {
                model: picker.templates
                Btn {
                    text: modelData.label
                    active: notes.templateName === modelData.id
                    onClicked: notes.setTemplate(modelData.id, notes.templateSpacing)
                }
            }
        }
        Text { text: "Line spacing"; font.pixelSize: 26 }
        Row {
            spacing: 10
            Repeater {
                model: ["Small", "Medium", "Large"]
                Btn {
                    text: modelData
                    active: notes.templateSpacing === index
                    onClicked: notes.setTemplate(notes.templateName, index)
                }
            }
        }
        Text { text: "New notebooks start with the template picked last."; font.pixelSize: 22; color: "#444444" }
        Btn { text: "Done"; onClicked: picker.done() }
    }
}
