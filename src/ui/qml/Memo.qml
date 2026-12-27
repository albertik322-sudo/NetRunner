import QtQuick
import QtQuick.Controls
ScrollView {
    id: box
    property alias text: editor.text
    property alias placeholderText: editor.placeholderText
    property alias readOnly: editor.readOnly
    property bool mono: false
    property alias editor: editor
    clip: true
    contentWidth: availableWidth
    implicitHeight: 125
    background: Rectangle {color:Theme.desk;radius:5;border.color:editor.activeFocus?Theme.accent:Theme.edge}
    TextArea {
        id: editor
        textFormat: TextEdit.PlainText
        font.family: box.mono ? Theme.mono : Theme.family
        font.pixelSize: 13
        padding: 10
        color: Theme.ink;placeholderTextColor: Theme.sub
        selectionColor: Theme.action
        wrapMode: TextEdit.Wrap
        selectByMouse: true
        background: null
    }
}
