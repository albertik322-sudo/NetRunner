import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Column {
    id:lab
    objectName:"screenDemo"
    property int choice:0
    property int offset:0
    readonly property var sample:topics.screenEdge([24,50,60][choice],offset)
    readonly property color ink:Theme.dark?"#70d6ff":"#126591"
    spacing:8
    function fmt(a){return Number(a).toFixed(1).replace(".",",").replace("-","−")}
    RowLayout {
        width:parent.width;spacing:12
        Txt {text:"Экран на пути длиной 16 м";font.pixelSize:13;strong:true;Layout.fillWidth:true;elide:Text.ElideRight}
        SectionTabs {
            prefix:"fresnelBand";Layout.preferredWidth:222
            names:["2,4 ГГц","5 ГГц","6 ГГц"];activeIndex:lab.choice
            onPicked:i=>lab.choice=i
        }
    }
    RowLayout {
        width:parent.width;spacing:14
        Item {
            id:plan
            Layout.fillWidth:true;Layout.preferredWidth:260;Layout.preferredHeight:100
            readonly property real scaleM:(width-48)/16
            readonly property real tip:height*.5-lab.offset*.01*scaleM
            readonly property real radius:lab.sample.zone*.01*scaleM
            Canvas {
                id:field
                anchors.fill:parent
                property real y0:plan.tip
                property real r:plan.radius
                property color ink:lab.ink
                onY0Changed:requestPaint()
                onRChanged:requestPaint()
                onInkChanged:requestPaint()
                onPaint:{
                    const c=getContext("2d");c.reset()
                    c.beginPath();c.ellipse(24,height/2-r,width-48,2*r)
                    c.fillStyle=ink;c.globalAlpha=.16;c.fill()
                    c.strokeStyle=ink;c.globalAlpha=.87;c.lineWidth=1;c.stroke()
                    c.beginPath();c.moveTo(24,height/2);c.lineTo(width/2,y0);c.lineTo(width-24,height/2)
                    c.lineWidth=1.6;c.stroke()
                }
            }
            Rectangle {
                x:24;width:parent.width-48;y:49;height:2
                color:lab.sample.blocked?Theme.red:Theme.green;opacity:lab.sample.blocked?.52:1
            }
            DeviceMark {kind:"ap";size:45;x:1;y:27}
            DeviceMark {kind:"laptop";size:45;x:parent.width-46;y:27}
            Rectangle {x:parent.width/2-3;y:plan.tip;width:6;height:parent.height-y;radius:1;color:Theme.sub}
            Rectangle {x:parent.width/2-4;y:plan.tip-4;width:8;height:8;radius:4;color:lab.ink}
        }
        Column {
            Layout.preferredWidth:182;spacing:5
            Repeater {
                model:[["Радиус зоны",lab.fmt(lab.sample.zone)+" см"],
                       ["Без экрана",lab.fmt(lab.sample.free)+" дБм"],
                       ["С экраном",lab.fmt(lab.sample.signal)+" дБм"],
                       ["Разница",(lab.sample.change>0?"+":"")+lab.fmt(lab.sample.change)+" дБ"]]
                RowLayout {
                    required property var modelData
                    width:parent.width
                    Txt {text:parent.modelData[0];muted:true;font.pixelSize:12;Layout.fillWidth:true}
                    Txt {text:parent.modelData[1];mono:true;strong:true;font.pixelSize:13}
                }
            }
        }
    }
    RowLayout {
        width:parent.width;spacing:10
        Btn {compact:true;outline:true;text:"Открыть луч";objectName:"clearZone";onClicked:lab.offset=-110}
        Slider {
            id:handleSlider;objectName:"screenShift";Layout.fillWidth:true;Layout.preferredHeight:30
            from:-150;to:150;value:lab.offset;stepSize:1;snapMode:Slider.SnapAlways
            Accessible.name:"Насколько край металлического листа выше прямой линии, в сантиметрах"
            onMoved:lab.offset=value
            hoverEnabled:true
            background:Item {
                x:handleSlider.leftPadding;y:handleSlider.height/2-2
                width:handleSlider.availableWidth;height:4
                Rectangle {anchors.fill:parent;color:Theme.edge;radius:2}
                Rectangle {x:Math.min(.5,handleSlider.visualPosition)*parent.width;width:Math.abs(.5-handleSlider.visualPosition)*parent.width;height:4;color:lab.ink;radius:2}
                Rectangle {x:parent.width/2;y:-3;width:1;height:10;color:Theme.sub}
            }
            handle:Rectangle{
                x:handleSlider.leftPadding+handleSlider.visualPosition*(handleSlider.availableWidth-width);y:(handleSlider.height-height)*.5
                width:16;height:16;radius:8;color:Theme.paper;border.width:2;border.color:handleSlider.visualFocus?Theme.accent:lab.ink
                scale:handleSlider.pressed?1.12:handleSlider.hovered?1.05:1
                Behavior on scale {enabled:Theme.motion;NumberAnimation {duration:88}}
                Rectangle {anchors.centerIn:parent;width:6;height:6;radius:3;color:lab.ink}
            }
            HoverHandler {cursorShape:Qt.PointingHandCursor}
        }
        Btn {compact:true;outline:true;text:"Перекрыть";objectName:"coverZone";onClicked:lab.offset=110}
    }
    Para {
        small:true;muted:false
        text:(lab.offset===0?"Кромка точно на прямой. Приём примерно на 6 дБ слабее.":
              "Кромка на "+Math.abs(lab.offset)+" см "+(lab.offset>0?"выше":"ниже")+" прямой. "+
              (lab.sample.blocked?"Часть энергии огибает лист.":-lab.offset<lab.sample.zone?"Прямая открыта, но лист заходит в зону Френеля.":"Голубая зона свободна."))+
              " Подвигайте экран ползунком и сравните частоты."
    }
}
