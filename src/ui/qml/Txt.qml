import QtQuick
Text {
    property bool small: false
    property bool muted: false
    property bool mono: false
    property bool strong: false
    color: muted ? Theme.sub : Theme.ink
    font.family: mono ? Theme.mono : Theme.family
    font.pixelSize: small ? 12 : 14
    font.weight: strong ? Font.DemiBold : Font.Normal
    textFormat: Text.PlainText
    verticalAlignment: Text.AlignVCenter
    renderType: Text.QtRendering
}
