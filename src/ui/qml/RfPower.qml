import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Column {
    id:power
    required property real dbm
    property string prefix:"tx"
    property string label:"Мощность с антенной"
    property color ink:Theme.device("ap")
    readonly property real lower:Math.max(-5,dbm-3)
    readonly property real upper:Math.min(32,dbm+3)
    function stepLabel(next){
        const d=Math.round((next-dbm)*10)/10
        return (d<0?"−":"+")+Math.abs(d).toString().replace(".",",")+" дБ"
    }
    signal adjusted(real next)
    spacing:1
    RowLayout {
        width:parent.width
        Txt {text:power.label;font.pixelSize:13;strong:true;Layout.fillWidth:true;elide:Text.ElideRight}
        Txt {
            text:(Math.round(power.dbm*10)/10).toString().replace(".",",")+" дБм"
            color:power.ink;strong:true;mono:true
        }
    }
    Slider {
        id:control
        objectName:power.prefix+"Power"
        width:parent.width;height:28;leftPadding:1;rightPadding:1
        from:-5;to:32;stepSize:1;value:power.dbm
        snapMode:Slider.SnapAlways;live:true
        focusPolicy:Qt.StrongFocus
        Accessible.name:power.label+" в дБм"
        Accessible.description:"Стрелки изменят мощность на один децибел"
        hoverEnabled:true
        onMoved:if(value!==power.dbm)power.adjusted(value)
        onPressedChanged:if(pressed)uiAudio.play("select")
        onHoveredChanged:Theme.explainHover(control,"EIRP — мощность с учётом усиления антенны. Прибавка в 3 дБ примерно удваивает мощность. Фоновый шум приёмника остаётся прежним.")
        background:Item {
            x:control.leftPadding+control.handle.width/2;width:control.availableWidth-control.handle.width;height:control.height
            Rectangle {y:12;width:parent.width;height:4;radius:2;color:Theme.edge}
            Rectangle {y:12;width:parent.width*control.visualPosition;height:4;radius:2;color:power.ink}
            Repeater {
                model:[0,5,10,15,20,25,30]
                Rectangle {
                    required property int modelData
                    x:Math.round((modelData+5)*parent.width/37)
                    y:11;height:modelData%10===0?7:5;width:1;color:Theme.paper
                }
            }
        }
        handle:Rectangle {
            x:control.leftPadding+control.visualPosition*(control.availableWidth-width)
            y:(control.height-height)/2
            width:16;height:16;radius:8;color:Theme.paper
            border.color:control.visualFocus?Theme.accent:power.ink;border.width:2
            scale:control.pressed?1.14:control.hovered?1.07:1
            Behavior on scale {enabled:Theme.motion;NumberAnimation {duration:88;easing.type:Easing.OutCubic}}
            Rectangle {anchors.centerIn:parent;width:6;height:6;radius:3;color:power.ink}
        }
        HoverHandler {cursorShape:Qt.PointingHandCursor}
    }
    RowLayout {
        width:parent.width
        Btn {compact:true;text:power.dbm<=-5?"−3 дБ":power.stepLabel(power.lower);objectName:power.prefix+"Half";outline:true;enabled:power.dbm>-5;onClicked:power.adjusted(power.lower);help:power.dbm< -2?"До нижней границы −5 дБм":"Примерно вдвое меньше мощности"}
        Txt {
            text:Math.pow(10,power.dbm/10).toFixed(power.dbm<20?1:0).replace(".",",")+" мВт"
            mono:true;muted:true;font.pixelSize:13;horizontalAlignment:Text.AlignHCenter;Layout.fillWidth:true
        }
        Btn {compact:true;text:power.dbm>=32?"+3 дБ":power.stepLabel(power.upper);objectName:power.prefix+"Double";outline:true;enabled:power.dbm<32;onClicked:power.adjusted(power.upper);help:power.dbm>29?"До верхней границы 32 дБм":"Примерно вдвое больше мощности"}
    }
}
