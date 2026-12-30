import QtQuick
import QtQuick.Layouts

Column {
    id:shared
    required property var panel
    required property var signalsList
    property var result:null
    property int localId:panel.stations[local.currentIndex]?.id||0
    property int rivalId:signalsList[peer.currentIndex]?.id||0
    readonly property var neighbor:panel.app.board.nodes[signalsList[peer.currentIndex]?.ap]||({})
    property int testChannel:Number(next.currentText)||0
    property bool down:direction.currentIndex===1
    readonly property var stats:{
        let t=panel.app.heartbeat
        return visible&&details.checked?(sim.info(panel.uid).radio||{}):({})
    }
    function clear(){result=null}
    function init(){
        const list=panel.rfChannels
        if(panel.exam){
            next.currentIndex=list.indexOf(panel.setup.channel)
            clear()
            return
        }
        const their=neighbor.channel||panel.setup.channel
        const lower=panel.chosenBand===24?1:panel.chosenBand===50?36:5
        const upper=panel.chosenBand===24?11:panel.chosenBand===50?149:225
        let n=their<(lower+upper)/2?upper:lower
        if(!list.includes(n))n=list[list.length-1]
        next.currentIndex=Math.max(0,list.indexOf(n))
        clear()
    }
    function name(id){return panel.app.board.nodes[id]?.name||"устройство "+id}
    Component.onCompleted:init()
    onLocalIdChanged:clear()
    onRivalIdChanged:clear()
    onTestChannelChanged:clear()
    onDownChanged:clear()
    Connections {target:sim;function onChanged(){shared.clear()}}
    spacing:7
    Btn {
        id:details;objectName:"sharedSpectrum";compact:true;checkable:true
        text:"Эфир с соседями";symbol:checked?"caret-down":"caret-right"
        help:"Какие кадры совпали во времени и стоит ли менять канал. Можно сравнить два варианта на копии сети."
        onClicked:if(checked)shared.init()
    }
    Column {
        visible:details.checked;width:parent.width;spacing:7
        Para {
            small:true;strong:true;muted:false;objectName:"overlapCounts"
            text:shared.stats.sharedAir?"Рядом есть сеть, способная повлиять на приём.":"Сейчас каналы разнесены."
        }
        Para {
            small:true
            text:"За всё время на этой точке и её клиентах\nОжиданий  "+(shared.stats.foreignWait||0)+
                "    ·    Наложений  "+(shared.stats.foreignOverlaps||0)+
                "\nОшибок из-за помех  "+(shared.stats.foreignLosses||0)
        }
        Para {
            visible:!!shared.stats.worstTx;small:true
            text:"Самое низкое SINR при наложении  "+Number(shared.stats.worstSinr||0).toFixed(1).replace(".",",")+" дБ. В это время передавал "+shared.name(shared.stats.worstTx)+"."
        }
        Para {
            small:true;visible:!!shared.stats.ackLoss
            text:"Пропущено ACK  "+(shared.stats.ackLoss||0)+"    ·    Отброшено копий  "+(shared.stats.duplicates||0)+"."
        }
        Rectangle {width:parent.width;height:1;color:Theme.edge}
        Para {strong:true;muted:false;text:"Проба на копии"}
        Para {small:true;text:"Две пары передадут по 64 кадра с данными по 1500 Б. Сравним их общую скорость, изменив канал этой точки только в копии."}
        Txt {small:true;muted:true;strong:true;text:"Клиент этой точки"}
        Choice {
            id:local;objectName:"sharedLocal";width:parent.width;model:shared.panel.stations.map(s=>s.name)
            help:"Участник первого обмена. Приёмник и передатчик используют настройки с вашей схемы."
        }
        Txt {small:true;muted:true;strong:true;text:"Клиент соседней точки"}
        Choice {
            id:peer;objectName:"sharedPeer";width:parent.width
            model:shared.signalsList.map(s=>s.name+"   ·   "+shared.name(s.ap))
            help:"Устройство другой точки в том же диапазоне."
            onActivated:shared.init()
        }
        RowLayout {
            width:parent.width;spacing:6
            Choice {id:direction;objectName:"sharedDirection";Layout.preferredWidth:154;Layout.fillWidth:true
                model:["К точкам","От точек"];help:"В одну сторону мешать могут ноутбуки, в другую сами точки доступа."}
            Choice {id:next;objectName:"sharedChannel";Layout.preferredWidth:78
                model:shared.panel.rfChannels.map(n=>String(n));help:"Другой канал для пробы на этой точке. Ширина остаётся прежней."}
        }
        Para {small:true;text:"Канал этой точки  "+(shared.panel.setup.channel||"")+"  →  "+shared.testChannel+
            "\nУ соседей остаётся  "+(shared.neighbor.channel||"")}
        Btn {
            width:parent.width;id:compare;objectName:"sharedRun";compact:true;outline:true;symbol:"play";text:"Сравнить каналы"
            enabled:!!shared.localId&&!!shared.rivalId&&!!shared.testChannel
            onClicked:{
                shared.result=sim.compareCells(shared.panel.uid,shared.localId,shared.rivalId,shared.testChannel,shared.down)
                Qt.callLater(function(){
                    if(shared&&shared.result&&shared.visible)shared.panel.app.revealGoal(compare)
                })
            }
        }
        Para {visible:!!shared.result&&!shared.result?.current;small:true;color:Theme.amber;text:"Ожидаем подключения обоих клиентов. Проверьте связь и повторите."}
        Column {
            width:parent.width;spacing:8;visible:!!shared.result?.current;objectName:"sharedResults"
            Repeater {
                model:shared.result?.current?["current","trial"]:[]
                delegate:Column {
                    id:row
                    required property string modelData
                    readonly property var dataRow:shared.result?.[modelData]||({})
                    width:parent.width;spacing:3
                    RowLayout {
                        width:parent.width
                        Txt {strong:true;small:true;text:"Канал "+(row.dataRow.channel||shared.testChannel);Layout.fillWidth:true}
                        Txt {strong:true;small:true;mono:true;text:row.dataRow.offline?"Нет связи":Number(row.dataRow.mbps||0).toFixed(1).replace(".",",")+" Мбит/с"}
                    }
                    Rectangle {
                        visible:!row.dataRow.offline;width:parent.width;height:5;radius:2;color:Theme.edge
                        Rectangle {
                            height:parent.height;radius:2;color:row.modelData==="current"?Theme.sub:Theme.accent
                            width:parent.width*(row.dataRow.mbps||0)/Math.max(.001,shared.result?.current?.mbps||0,shared.result?.trial?.mbps||0)
                        }
                    }
                    Para {
                        small:true;objectName:"sharedCount"+row.modelData
                        text:row.dataRow.offline?shared.name(row.dataRow.offline)+" потеряет связь.":
                             "Доставлено  "+(row.dataRow.total||0)+" / 128    ·    Повторов  "+(row.dataRow.tries||0)+
                             "\nОжиданий  "+(row.dataRow.deferred||0)+"    ·    Ошибок от помех  "+(row.dataRow.losses||0)+
                             (row.dataRow.acks?"\nНе получено ACK  "+row.dataRow.acks:"")
                    }
                }
            }
            Para {
                small:true
                text:shared.result?.current?.offline?"Один из клиентов потерял сеть.":
                    shared.result?.current?.hear===2?"Оба отправителя слышат друг друга и обычно ждут своей очереди.":
                    shared.result?.current?.hear===1?"Только один отправитель распознаёт сигнал другого.":
                    shared.result?.current?.overlaps?"Отправители не слышат друг друга, но у получателя их сигналы накладываются.":
                    "В этой серии взаимных помех не обнаружено."
            }
            Btn {
                objectName:"sharedUse";width:parent.width;compact:true;outline:true
                visible:!!shared.result?.trial&&!shared.result?.trial?.offline&&shared.testChannel!==shared.panel.setup.channel
                text:"Подставить канал "+shared.testChannel
                help:"Только выберет канал вверху. Сеть изменится после нажатия «Применить»."
                onClicked:shared.panel.previewChannel(shared.testChannel)
            }
        }
    }
}
