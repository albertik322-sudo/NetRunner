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
    RowLayout {
        Layout.fillWidth:true
        Txt {text:(view.record.from||"")+"  →  "+(view.record.to||"");strong:true;Layout.fillWidth:true;elide:Text.ElideRight}
        Btn {
            objectName:"followExchange";visible:app.modal==="packet"&&!!view.record.exchangeLabel
            compact:true;outline:true;symbol:"swap";text:"Показать обмен"
            help:(view.record.exchangeLabel||"")+"\nОтфильтровать кадры этого обмена. Нажмите «× Обмен», чтобы вернуть прежние фильтры."
            onClicked:app.followPacket(view.record.serial,view.record.wire)
        }
    }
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
            RowLayout {
                visible:view.mode===0&&!!view.timing.resolutionNs
                width:parent.width;spacing:16
                Para {
                    objectName:"lookupBeforeSend";Layout.fillWidth:true;small:true;muted:false
                    text:"До передачи пакет ждал MAC-адрес "+Theme.nsLabel(view.timing.resolutionNs||0)+". Это время учтено отдельно от работы порта."
                }
                Btn {objectName:"openResolution";visible:!!view.timing.resolvedBy
                    text:"Открыть "+(view.timing.resolution||"")+"  № "+(view.timing.resolvedBy||"")
                    compact:true;outline:true;symbol:"arrow-up-right";onClicked:app.switchPacket(view.timing.resolvedBy)}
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
                                [view.timing.radio?"Очередь, эфир и повторы":view.timing.attempts?"Очередь, паузы и повторы":view.timing.band!==undefined?["Очередь голоса","Видео и управление","Общая очередь","Фоновая очередь"][view.timing.band]:"Ожидание порта",view.timing.queuedNs],
                                ["Резервирование RTS/CTS",view.timing.rtsNs,true],
                                ["Передача битов",view.timing.serializationNs],
                                [view.timing.transitNs?"Медный участок":"Путь сигнала",view.timing.propagationNs-(view.timing.transitNs||0),false,"path"],
                                ["Канал провайдера",view.timing.transitNs,true,"path"],
                                [view.timing.lost?"Время до потери":view.timing.received?"Всего до приёма":"Расчётное время",view.timing.queuedNs+(view.timing.rtsNs||0)+view.timing.serializationNs+view.timing.propagationNs,false,"total"]].filter(r=>!r[2]||r[1])
                            delegate:RowLayout {
                                required property int index
                                required property var modelData
                                width:parent.width
                                Txt {text:modelData[0];Layout.fillWidth:true;strong:!!modelData[3];small:true}
                                Txt {text:Theme.nsLabel(modelData[1]);mono:true;strong:modelData[3]==="total";color:modelData[3]==="path"?Theme.accent:Theme.ink}
                            }
                        }
                    }
                    Column {
                        spacing:5;Layout.preferredWidth:310;Layout.fillWidth:true;Layout.alignment:Qt.AlignTop
                        Para {
                            strong:true;muted:false;color:view.timing.lost?Theme.red:Theme.accent
                            text:view.timing.radio?"Wi-Fi   ·   "+(view.timing.access||"DCF")+"   ·   Попыток "+(view.timing.attempts||1)+"   ·   Коллизий "+(view.timing.collisions||0):
                                "Ethernet   ·   FCS   "+(view.timing.fcs||"")
                        }
                        Para {
                            small:true;visible:!view.timing.radio&&view.timing.attempts>0
                            text:"CSMA/CD   ·   Попыток "+(view.timing.attempts||1)+"   ·   Коллизий "+(view.timing.collisions||0)
                        }
                        Para {
                            small:true;visible:!!(view.timing.rtsTries||view.timing.hidden||view.timing.captured)
                            text:[view.timing.rtsTries?"Запросов RTS "+view.timing.rtsTries+". Время последнего обмена с CTS показано отдельно.":"",
                                  view.timing.hidden?"Передачи скрытых станций совпали "+view.timing.hidden+" раз.":"",
                                  view.timing.captured?"Приёмник смог разобрать кадр на фоне другого сигнала.":""].filter(Boolean).join(" ")
                        }
                        Para {
                            visible:!!view.timing.otherAP;small:true;objectName:"packetOtherAir"
                            text:"На приём наложился сигнал "+(view.timing.otherTx||"")+
                                  (view.timing.otherTx!==view.timing.otherAP?" из сети "+(view.timing.otherAP||""):"")+
                                  ". Общее время наложения за все попытки "+Theme.nsLabel(view.timing.otherNs||0)+
                                  ". Минимальное SINR "+Number(view.timing.otherMin||0).toFixed(1)+" дБ."+
                                  (view.timing.otherLosses?" Ошибок из-за помех "+view.timing.otherLosses+".":"")
                        }
                        Para {
                            small:true
                            text:view.timing.radio?(view.timing.group?"Групповая передача точки доступа. Подтверждение и повторы не предусмотрены.":
                                "После передачи кадра канал занят ещё "+Theme.nsLabel(view.timing.ackNs)+" с учётом паузы и ожидания подтверждения ACK. Эта часть не входит во время до приёма.") :
                                view.timing.lost&&view.timing.collisions>=view.timing.attempts&&view.timing.attempts?"Встречная передача прервала приём кадра. Проверьте режим дуплекса на обоих концах линии.":
                                view.timing.lost?"Показана контрольная сумма отправителя. Приёмник обнаружил повреждение и отбросил кадр.":
                                view.timing.transitNs?"Канал провайдера учитывает путь по оптоволокну и задержку этого направления. Кадр уже вышел с порта, поэтому в это время можно передавать следующий.":
                                "Скорость портов и размер кадра задают время передачи. Путь по кабелю добавляет около 5 нс на метр. Длина зафиксирована при отправке."
                        }
                    }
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
