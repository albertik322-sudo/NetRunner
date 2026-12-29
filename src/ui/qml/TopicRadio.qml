pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Column {
    id:lab
    objectName:"radioDemo"
    required property string entry
    property bool spectrum:false
    property int chosenWidth:20
    readonly property int channelWidth:band===24?Math.min(chosenWidth,40):chosenWidth
    property int band:24
    property int offset:0
    property bool metal:true
    property real fraction:0.6
    readonly property var path:spectrum&&visible?topics.channelExample(band,offset,metal,channelWidth):topics.reflection(band,offset,metal)
    readonly property real travelled:fraction*path.echo
    function fmt(value,digits=1){return Number(value).toFixed(digits).replace(".",",")}
    onVisibleChanged:if(!visible)pulse.stop()
    spacing:6
    NumberAnimation {id:pulse;target:lab;property:"fraction";from:0;to:1;duration:2400;easing.type:Easing.Linear}
    Connections {target:Theme;function onMotionChanged(){if(!Theme.motion){pulse.stop();lab.fraction=.6}}}
    RowLayout {
        width:parent.width
        TabStrip {
            Repeater {
                model:[24,50,60]
                Btn {
                    required property int modelData;compact:true;active:lab.band===modelData
                    text:(modelData===24?"2,4":modelData/10)+" ГГц";objectName:"radioBand"+modelData
                    onClicked:lab.band=modelData
                }
            }
        }
        Item {Layout.fillWidth:true}
        TabStrip {
            Btn {compact:true;text:"Металл";active:lab.metal;objectName:"metalSurface";onClicked:lab.metal=true}
            Btn {compact:true;text:"Дерево";active:!lab.metal;objectName:"woodSurface";onClicked:lab.metal=false}
        }
        Btn {
            visible:Theme.motion;symbol:pulse.running&&!pulse.paused?"pause":"play";compact:true;objectName:"radioPulse"
            help:pulse.running&&!pulse.paused?"Остановить":"Показать ход сигнала в замедлении"
            onClicked:if(!pulse.running)pulse.restart();else if(pulse.paused)pulse.resume();else pulse.pause()
        }
    }
    RowLayout {
        width:parent.width;spacing:16
        Item {
            id:area
            Layout.fillWidth:true;Layout.preferredHeight:115
            readonly property point start:Qt.point(23,88)
            readonly property point finish:Qt.point(width-34+lab.offset*.4,88)
            readonly property point bounce:Qt.point((start.x+finish.x)*.5,12)
            Rectangle {y:7;height:5;width:parent.width;color:lab.metal?Theme.sub:Theme.amber;radius:2}
            Repeater {
                model:8
                Rectangle {required property int index;width:1;x:area.bounce.x;y:12+index*6;height:3;color:Theme.sub}
            }
            TopicLink {from:area.start;to:area.finish;pad:18;photon:true;showArrow:false;present:true;fraction:lab.travelled/lab.path.direct}
            TopicLink {from:area.start;to:area.bounce;pad:0;photon:true;showArrow:false;ink:Theme.amber;fraction:lab.fraction*2;present:true}
            TopicLink {from:area.bounce;to:area.finish;pad:0;photon:true;showArrow:false;ink:Theme.amber;fraction:lab.fraction*2-1;present:true}
            DeviceMark {kind:"ap";size:45;x:area.start.x-width/2;y:area.start.y-height/2}
            DeviceMark {kind:"laptop";size:44;x:area.finish.x-width/2;y:area.finish.y-height/2}
            Txt {text:lab.fmt(lab.path.angle,0)+"°";x:area.bounce.x+7;y:42;color:Theme.amber;font.pixelSize:12;strong:true}
            Txt {text:lab.fmt(lab.path.direct,2)+" м";x:area.bounce.x-width/2;y:95;strong:true;color:Theme.green;font.pixelSize:12}
        }
        Column {
            Layout.preferredWidth:216;spacing:5
            Repeater {
                model:[["Длина волны",lab.fmt(lab.path.wavelength)+" см"],["С отражением",lab.fmt(lab.path.echo,2)+" м"],
                       ["Эхо позже на",lab.fmt(lab.path.delay,2)+" нс"],["Разность фаз",lab.fmt(lab.path.phase,0)+"°"],
                       ["В точке приёма",lab.fmt(lab.path.power)+" дБм"]]
                RowLayout {
                    required property var modelData
                    width:parent.width
                    Txt {text:parent.modelData[0];font.pixelSize:13;muted:true;Layout.fillWidth:true}
                    Txt {text:parent.modelData[1];font.pixelSize:14;mono:true;strong:true}
                }
            }
        }
    }
    RowLayout {
        width:parent.width
        Btn {compact:true;outline:true;text:"−2 см";objectName:"waveCloser";enabled:lab.offset>-20;onClicked:lab.offset-=2}
        Btn {compact:true;outline:true;text:"+2 см";objectName:"waveFarther";enabled:lab.offset<20;onClicked:lab.offset+=2}
        Txt {
            text:lab.entry==="normal"||lab.entry==="reflection"?"Угол отсчитан от пунктира. Янтарная линия показывает путь после отражения.":"Сдвигайте ноутбук и следите, как прямой луч и эхо складываются в точке приёма."
            font.pixelSize:13;wrapMode:Text.Wrap;Layout.fillWidth:true;Layout.leftMargin:5
        }
    }
    RowLayout {
        visible:lab.spectrum;width:parent.width
        Txt {strong:true;small:true;text:"Ширина канала";Layout.fillWidth:true}
        TabStrip {
            Repeater {
                model:lab.spectrum?(lab.band===24?[20,40]:[20,40,80,160]):[]
                Btn {
                    required property int modelData
                    objectName:"spectrumWidth"+modelData
                    compact:true;text:modelData+" МГц";active:lab.channelWidth===modelData
                    onClicked:lab.chosenWidth=modelData
                }
            }
        }
    }
    Loader {
        width:parent.width;active:lab.visible&&lab.spectrum;visible:active
        sourceComponent:ChannelPlot {dataSet:lab.path.spectrum||({})}
    }
}
