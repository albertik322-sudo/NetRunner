import QtQuick
import QtQuick.Controls
CheckBox {
    id: control
    property string help:""
    property string sound:"select"
    onClicked:{incident.control(control,"check");if(sound)uiAudio.play(sound)}
    hoverEnabled:true
    Accessible.description:help
    onHoveredChanged:Theme.explainHover(control,help)
    onPressed:if(Theme.tip)Theme.tip.leave(control)
    padding: 0;spacing: 8;implicitHeight: 30
    indicator: Rectangle {
        width: 18;height: 18;radius: 4;anchors.verticalCenter:parent.verticalCenter
        border.color: control.checked||control.activeFocus ? Theme.accent : Theme.sub
        color:control.checked ? Theme.action : Theme.paper
        Glyph {symbol:control.checked?"check":"";size:16;ink:"white";anchors.centerIn:parent}
    }
    contentItem: Txt {leftPadding: 27;text:control.text;font.pixelSize: 13;wrapMode:Text.Wrap}
}
