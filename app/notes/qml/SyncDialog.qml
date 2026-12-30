import QtQuick

// Self-hosted LiveSync: what it is doing, and the first set-up. The setup URI
// is far too long to type here, so it comes in a small text file.
Rectangle {
    id: dlg
    color: "white"
    MouseArea { anchors.fill: parent }
    onVisibleChanged: if (visible) sync.check()
    Column {
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 40 }
        spacing: 26
        Text { text: "Sync with Obsidian (Self-hosted LiveSync)"; font.pixelSize: 38; font.bold: true }
        Text { text: "Now: " + sync.state; font.pixelSize: 30; width: parent.width; wrapMode: Text.WordWrap }
        Text {
            visible: !sync.installed
            width: parent.width; wrapMode: Text.WordWrap; font.pixelSize: 26; lineHeight: 1.2
            text: "Copy the folder \"inkpad-livesync\" from the download into \"applications\" on the InkPad, then start InkPad Notes again."
        }
        Text {
            visible: sync.installed && !sync.configured
            width: parent.width; wrapMode: Text.WordWrap; font.pixelSize: 26; lineHeight: 1.2
            text: "Set up once:\n\n" +
                  "1. In Obsidian on another device, run the command \"Copy settings as a new setup URI\" choose a passphrase for it, then \"Compatible (no time limit)\".\n\n" +
                  "2. On a computer, make a plain text file with the setup URI on the first line and that passphrase on the second.\n\n" +
                  "3. Save it on the InkPad as\n" + sync.setupFile + "\n\n" +
                  "4. Disconnect the computer, turn Wi-Fi on and tap \"Set up now\". The file is deleted once it has been read."
        }
        Text {
            visible: sync.installed && sync.configured
            width: parent.width; wrapMode: Text.WordWrap; font.pixelSize: 26; lineHeight: 1.2
            text: "To save battery, changes are sent and fetched only while you use InkPad Notes with Wi-Fi on. " +
                  "Two minutes without a touch, the lock or another app pause it; what you wrote last is still sent first, for at most 45 seconds. " +
                  "The InkPad then switches Wi-Fi off by itself, so it may have to be connected again when you return.\n\n" +
                  "Close the app a minute before you connect the InkPad to a computer as storage.\n\n" +
                  "The server's address and password are kept on this InkPad in inkpad-office/livesync/settings.json, only lightly scrambled: anyone with the device can read them."
        }
        Row {
            spacing: 16
            Btn {
                visible: sync.installed && (!sync.configured || sync.setupFileFound)
                enabledLook: sync.setupFileFound
                text: sync.setupFileFound ? "Set up now" : "Setup file not found yet"
                onClicked: sync.setUp()
            }
            Btn { visible: sync.installed && !sync.online; text: "Connect Wi-Fi"; onClicked: sync.connectWifi() }
            Btn { text: "Check again"; onClicked: sync.check() }
            Btn { text: "Close"; onClicked: dlg.visible = false }
        }
    }
}
