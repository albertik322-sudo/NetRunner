import QtQuick
import QtQuick.Controls

Switch {
    id:mode
    required property var app
    objectName:"themeSwitch"
    checked:Theme.dark
    text:"Тёмная тема"
    focusPolicy:Qt.StrongFocus
    hoverEnabled:true
    padding:0;spacing:0
    implicitWidth:66;implicitHeight:36
    readonly property string help:checked?"Перейти на светлую тему":"Перейти на тёмную тему"
    Accessible.name:text
    Accessible.description:help
    onHoveredChanged:Theme.explainHover(mode,help)
    onPressed:if(Theme.tip)Theme.tip.leave(mode)
    onToggled:{
        if(Theme.dark!==checked)app.toggleTheme()
        uiAudio.play("select")
    }
    Keys.onLeftPressed:if(checked)click()
    Keys.onRightPressed:if(!checked)click()
    Keys.onReturnPressed:click()
    HoverHandler {cursorShape:Qt.PointingHandCursor}
    contentItem:null
    background:null
    indicator:Rectangle {
        anchors.centerIn:parent
        implicitWidth:64;implicitHeight:30
        radius:15;color:mode.hovered?"#364b60":"#263947"
        border.width:mode.visualFocus?2:1
        border.color:mode.visualFocus?"#ffbb96":mode.hovered?"#97afbd":"#536775"
        Behavior on color {enabled:Theme.motion;ColorAnimation {duration:105}}
        Rectangle {
            objectName:"themeKnob"
            width:mode.pressed?32:29;height:24;radius:12
            anchors.verticalCenter:parent.verticalCenter
            x:3+mode.visualPosition*(parent.width-width-6)
            color:mode.checked?"#b8d8ff":"#ffdeb0"
            Behavior on x {enabled:Theme.motion&&!mode.pressed;NumberAnimation {duration:185;easing.type:Easing.OutCubic}}
            Behavior on width {enabled:Theme.motion;NumberAnimation {duration:85;easing.type:Easing.OutQuad}}
            Behavior on color {enabled:Theme.motion;ColorAnimation {duration:160}}
        }
        Glyph {symbol:"sun";size:18;x:9;anchors.verticalCenter:parent.verticalCenter;ink:mode.visualPosition<0.44?"#6b3811":"#d4e5ed"}
        Glyph {symbol:"moon";size:17;x:parent.width-26;anchors.verticalCenter:parent.verticalCenter;ink:mode.visualPosition>0.56?"#1b385c":"#d4e5ed"}
    }
}
