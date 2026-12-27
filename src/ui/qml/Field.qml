import QtQuick
import QtQuick.Controls
TextField {
    id: input
    property string help: ""
    implicitHeight: 36
    implicitWidth: 140
    color: Theme.ink
    placeholderTextColor: Theme.sub
    font.family: Theme.family
    font.pixelSize: 14
    selectByMouse: true
    leftPadding: 10;rightPadding: 8
    selectionColor: Theme.action
    selectedTextColor: "white"
    hoverEnabled: true
    Accessible.name: help || placeholderText
    Accessible.description: help
    onHoveredChanged:Theme.explainHover(input,activeFocus?"":help)
    onActiveFocusChanged:if(activeFocus&&Theme.tip)Theme.tip.leave(input)
    background: Rectangle {
        color: Theme.desk; radius: 5
        border.color: input.activeFocus ? Theme.accent : input.hovered ? Theme.sub : Theme.edge
        border.width: input.activeFocus ? 2 : 1
    }
}
