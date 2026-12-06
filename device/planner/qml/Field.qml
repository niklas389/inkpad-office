import QtQuick

// One-line text field for E-Ink. Tapping it opens the platform keyboard.
Rectangle {
    property alias input: inner
    property alias text: inner.text
    property bool secret: false
    height: 96
    border.color: "black"; border.width: 3; radius: 8
    TextInput {
        id: inner
        anchors { fill: parent; margins: 20 }
        font.pixelSize: root.fontBody
        clip: true
        echoMode: parent.secret ? TextInput.Password : TextInput.Normal
        inputMethodHints: parent.secret ? Qt.ImhSensitiveData | Qt.ImhNoPredictiveText : Qt.ImhNone
        onActiveFocusChanged: if (activeFocus) Qt.inputMethod.show()
    }
    TapHandler { onTapped: inner.forceActiveFocus() }
}
