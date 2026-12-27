import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
ColumnLayout {
    id:view
    required property var app
    property var record:sim.details(app.packet)
    readonly property var timing:record.timing||({})
    property int mode:app.showComparison?1:0
    property bool hex:mode===2
    property bool comparing:mode===1
    property var previous:record.parent?sim.hop(record.parent):({})
    property var nextFrame:(record.children||[])[next.currentIndex]||({})
    property bool useInbound:!!previous.serial
    property var difference:comparing?sim.compareFrames(useInbound?(previous.serial||0):app.packet,useInbound?app.packet:(nextFrame.serial||0)):({})
    property bool canCompare:!!previous.serial||!!nextFrame.serial
    onRecordChanged:{useInbound=!!previous.serial;scroll.contentY=0}
    onModeChanged:scroll.contentY=0
    spacing:12
    RowLayout{
        Layout.fillWidth:true
        Txt {text:"#"+(view.record.serial||"")+"   "+(view.record.proto||"");font.pixelSize:17;font.weight:Font.Bold;color:Theme.protocol(view.record.proto)}
        Txt {text:(view.record.time||"")+" с";mono:true;muted:true;Layout.fillWidth:true}
        Btn {symbol:"stack";text:"Слои OSI";outline:true;active:view.mode===0;onClicked:view.mode=0}
        Btn {symbol:"swap";text:"Сравнить";enabled:view.canCompare;help:"Сравнить кадры на входе и выходе устройства";outline:true;active:view.comparing;onClicked:view.mode=1}
        Btn {symbol:"brackets-curly";text:"Байты";outline:true;active:view.hex;onClicked:view.mode=2}
    }
    Txt {text:(view.record.from||"")+"  →  "+(view.record.to||"");strong:true;Layout.fillWidth:true;elide:Text.ElideRight}
    Rectangle {
        Layout.fillWidth:true;implicitHeight:reason.height+24;radius:5;color:Theme.desk
        Para {id:reason;x:14;y:12;width:parent.width-28;text:(view.comparing?view.difference.reason:view.record.decision)||"Кадр отсутствует в журнале.";muted:false}
    }
    RowLayout {
        visible:view.comparing;Layout.fillWidth:true
        Txt {strong:true;text:"На устройстве "+(view.difference.node||"")+"   ·   Изменено полей: "+(view.difference.changed||0);Layout.fillWidth:true;elide:Text.ElideRight}
        Btn {visible:!!view.previous.serial&&!!view.nextFrame.serial;text:"С входящим";active:view.useInbound;compact:true;onClicked:view.useInbound=true}
        Btn {visible:!!view.previous.serial&&!!view.nextFrame.serial;text:"С исходящим";active:!view.useInbound;compact:true;onClicked:view.useInbound=false}
    }
    Flickable {
        id:scroll;Layout.fillHeight:true;Layout.fillWidth:true;clip:true;contentWidth:width;contentHeight:layers.height
        boundsBehavior:Flickable.StopAtBounds;ScrollBar.vertical: ScrollBar {}
        Column {
            id:layers;width:parent.width-12;spacing:16
            Txt {text:view.hex?view.record.hex||"":"";mono:true;visible:view.hex;font.pixelSize:15}
            Column {
                visible:view.comparing;width:parent.width
                Repeater {
                    model:view.comparing?[{name:"Поле",before:"Вход   #"+view.difference.in,after:"Выход   #"+view.difference.out}].concat(view.difference.rows||[]):[]
                    delegate:Rectangle {
                        required property var modelData
                        required property int index
                        width:parent.width;height:31;color:!index?Theme.desk:modelData.changed?Theme.tint:Theme.paper
                        Row {
                            x:10;anchors.verticalCenter:parent.verticalCenter;width:parent.width-20
                            Txt {text:modelData.name;width:parent.width*.32;strong:!index||!!modelData.changed;font.pixelSize:13}
                            Txt {text:modelData.before||"Нет";mono:index>0;width:parent.width*.34;strong:!index;font.pixelSize:14}
                            Txt {text:modelData.after||"Нет";mono:index>0;width:parent.width*.34;strong:!index||!!modelData.changed;color:modelData.changed?Theme.accent:Theme.ink;font.pixelSize:14}
                        }
                        Rule {anchors.bottom:parent.bottom;color:Theme.line}
                    }
                }
            }
            Column {
                objectName:"physicalTiming"
                visible:view.mode===0&&view.timing.metres!==undefined
                width:parent.width;spacing:9
                Txt {text:"1 · Физический уровень  ·  "+Theme.distanceLabel(view.timing.metres);strong:true;font.pixelSize:15}
                RowLayout {
                    width:parent.width;spacing:24
                    Column {
                        Layout.fillWidth:true;Layout.preferredWidth:390;Layout.alignment:Qt.AlignTop;spacing:6
                        Repeater {
                            model:[
                                ["Ожидание порта",view.timing.queuedNs],
                                ["Передача битов",view.timing.serializationNs],
                                ["Путь сигнала",view.timing.propagationNs],
                                [view.timing.received?"Всего до приёма":"Расчётное время",view.timing.queuedNs+view.timing.serializationNs+view.timing.propagationNs]]
                            delegate:RowLayout {
                                required property int index
                                required property var modelData
                                width:parent.width
                                Txt {text:modelData[0];Layout.fillWidth:true;strong:index===2||index===3;small:true}
                                Txt {text:Theme.nsLabel(modelData[1]);mono:true;strong:index===3;color:index===2?Theme.accent:Theme.ink}
                            }
                        }
                    }
                    Para {text:"Пока порт занят, кадр ждёт. Время передачи битов зависит от размера кадра и скорости портов. На каждый метр кабеля сигнал тратит около 5 нс. Здесь сохранена длина при отправке.";Layout.preferredWidth:310;Layout.fillWidth:true;Layout.alignment:Qt.AlignTop}
                }
                Rule {}
            }
            Repeater {
                model:view.mode!==0?[]:view.record.layers||[]
                delegate:Column{
                    required property var modelData
                    width:parent.width;spacing:9
                    Txt {text:modelData.name;strong:true;font.pixelSize:15}
                    RowLayout{
                        width:parent.width;spacing:24
                        Para {text:modelData.fields;mono:true;font.pixelSize:14;muted:false;Layout.fillWidth:true;Layout.preferredWidth:390;Layout.alignment:Qt.AlignTop}
                        Para {text:modelData.why;Layout.preferredWidth:310;Layout.fillWidth:true;Layout.alignment:Qt.AlignTop}
                    }
                    Rule {}
                }
            }
        }
    }
    RowLayout {
        Layout.fillWidth:true
        Btn {symbol:"arrow-left";text:"Входящий кадр";outline:true;enabled:!!view.previous.serial;onClicked:app.switchPacket(view.record.parent)}
        Item {Layout.fillWidth:true}
        Txt {text:"Исходящие";muted:true;visible:next.count>0}
        Choice {id:next;Layout.preferredWidth:288;visible:count>0;model:(view.record.children||[]).map(d=>d.name);onActivated:if(view.comparing)view.useInbound=false}
        Btn {symbol:"arrow-right";primary:true;visible:next.count>0;help:"Перейти к ответу или пересланному кадру";onClicked:app.switchPacket(view.nextFrame.serial)}
    }
}
