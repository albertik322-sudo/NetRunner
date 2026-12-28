import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

Column {
    id:path
    required property var app
    required property var probe
    property bool opened:false
    property bool returning:false
    property var dataSet:({})
    readonly property var live:probe.pathTiming||({})
    readonly property bool inspectable:!!probe.canInspectPath
    readonly property bool expanded:visible&&opened
    readonly property string token:(probe.family||0)+"/"+(live.first||0)+"/"+(probe.ident||0)
    // The bridge updates the elapsed clock often. Keep delegates stable
    // under the pointer until this particular exchange actually changes.
    function read(){
        if(!live.first)return
        dataSet=live
    }
    onTokenChanged:Qt.callLater(read)
    onOpenedChanged:if(opened){returning=false;read()}
    Component.onCompleted:read()
    visible:!!live.first&&!!probe.received
    width:parent.width
    spacing:9
    readonly property var legs:dataSet.hops||[]
    readonly property int split:dataSet.outCount||0
    readonly property var route:!expanded?[]:returning?legs.slice(split):legs.slice(0,split)
    readonly property real total:(dataSet.outNs||0)+(dataSet.backNs||0)
    readonly property color search:Theme.dark?"#fabe62":"#ad590c"
    readonly property color busy:Theme.dark?"#c8afff":"#7450b4"
    readonly property color bits:Theme.dark?"#88b8ff":"#316bc2"
    readonly property color pulse:Theme.accent
    readonly property var portions:!expanded?[]:[
        ["Поиск MAC",dataSet.lookupNs,search,"Пока не известен MAC соседнего порта, пакет ждёт ответа ARP или NDP. Нажмите на время поиска под переходом."],
        [dataSet.radio?"Очередь и эфир":"Доступ к порту",dataSet.accessNs,busy,"Время до начала передачи, включая очередь, борьбу за эфир и повторы."],
        ["Передача битов",dataSet.bitsNs,bits,"Сколько времени заняла передача всех битов запроса и ответа на каждой линии."],
        ["Путь сигнала",dataSet.signalNs,pulse,"Распространение по линиям и задержка сети оператора."+(dataSet.transitNs?" На долю каналов провайдера приходится "+Theme.nsLabel(dataSet.transitNs)+".":"")],
        ["Другие задержки",dataSet.otherNs,Theme.sub,"Интервалы между переходами, которые не относятся к передаче или поиску адресов."]
    ].filter(r=>!!r[1])
    function shortTime(ns){
        if(!ns)return "0 нс"
        let unit=ns>=1000000?1000000:ns>=1000?1000:1
        return Number((ns/unit).toFixed(3)).toString().replace(".",",")+(unit===1?" нс":unit===1000?" мкс":" мс")
    }
    function open(id){
        if(!id||!sim.hop(id).serial){app.message("Кадр уже вышел из журнала. Повторите ping.");return}
        app.showPacket(id)
    }
    Btn {
        width:parent.width;objectName:"probeTiming"
        text:path.opened?"Свернуть замер":"Из чего сложился ping"
        symbol:path.opened?"caret-down":"caret-right";compact:true;alignLeft:true
        active:path.opened;iconInk:Theme.accent
        help:"Сравните путь запроса и ответа, время поиска адресов и передачи по линиям."
        onClicked:path.opened=!path.opened
    }
    Column {
        visible:path.opened;width:parent.width;spacing:7
        Row {
            width:parent.width;height:6;clip:true
            Repeater {
                model:path.portions
                delegate:Rectangle {
                    required property var modelData
                    height:6;width:parent.width*modelData[1]/Math.max(1,path.total);color:modelData[2]
                }
            }
        }
        Repeater {
            model:path.portions
            delegate:RowLayout {
                required property var modelData
                width:parent.width;spacing:7
                Rectangle {width:8;height:8;radius:2;color:modelData[2]}
                Txt {text:modelData[0];small:true;Layout.fillWidth:true;elide:Text.ElideRight}
                Txt {text:Theme.nsLabel(modelData[1]);small:true;mono:true;strong:true}
                readonly property bool hovered:explain.hovered
                HoverHandler {id:explain;onHoveredChanged:Theme.explainHover(parent,parent.modelData[3])}
            }
        }
        Para {
            visible:!!path.dataSet.wireNs&&path.dataSet.wireNs!==path.total
            small:true;objectName:"probeWireTime"
            text:"От первого бита запроса до конца ответа прошло "+Theme.nsLabel(path.dataSet.wireNs)+"."
        }
        Rule {}
        RowLayout {
            width:parent.width;spacing:5
            Repeater {
                model:["Запрос","Ответ"]
                delegate:Btn {
                    id:direction
                    required property int index
                    required property string modelData
                    readonly property real ns:index?path.dataSet.backNs||0:path.dataSet.outNs||0
                    objectName:index?"probeWayBack":"probeWayOut"
                    Layout.fillWidth:true;Layout.preferredWidth:1;height:51
                    implicitWidth:1;implicitHeight:51;active:!!index===path.returning;outline:!active
                    help:modelData+" за "+Theme.nsLabel(ns)+". Показать по переходам."
                    Accessible.name:modelData
                    onClicked:path.returning=!!index
                    contentItem:Column {
                        topPadding:Math.max(0,(height-33)/2);spacing:2
                        Txt {width:parent.width;horizontalAlignment:Text.AlignHCenter;small:true;strong:true;color:direction.active?Theme.accent:Theme.ink;text:direction.modelData}
                        Txt {width:parent.width;horizontalAlignment:Text.AlignHCenter;small:true;mono:true;text:path.shortTime(direction.ns)}
                    }
                }
            }
        }
        Repeater {
            model:path.route
            delegate:Column {
                id:leg
                required property var modelData
                required property int index
                readonly property var h:modelData
                width:parent.width;spacing:2
                Btn {
                    objectName:"probeLeg"+leg.index
                    width:parent.width;implicitWidth:1;implicitHeight:32;enabled:path.inspectable
                    help:leg.h.from+" → "+leg.h.to+"\n"+Theme.nsLabel(leg.h.elapsedNs)+
                         (leg.h.startNs?" с момента получения пакета.":" с начала ping.")+" Открыть кадр № "+leg.h.serial+"."
                    Accessible.name:leg.h.from+" → "+leg.h.to
                    onClicked:path.open(leg.h.serial)
                    contentItem:RowLayout {
                        spacing:5
                        Txt {Layout.fillWidth:true;elide:Text.ElideRight;small:true;strong:true
                            text:leg.h.from.split(" · ")[0]+" → "+leg.h.to.split(" · ")[0]}
                        Txt {text:path.shortTime(leg.h.elapsedNs);small:true;mono:true}
                        Glyph {symbol:"caret-right";ink:Theme.sub;size:13}
                    }
                }
                Btn {
                    objectName:"probeLookup"+leg.index
                    visible:!!leg.h.lookupNs
                    width:parent.width;alignLeft:true;compact:true;fg:path.search
                    text:"Поиск MAC · "+(leg.h.resolution||"")+"   "+Theme.nsLabel(leg.h.lookupNs||0)
                    enabled:!!leg.h.resolvedBy&&path.inspectable
                    help:"Пакет ждал MAC-адрес. Открыть кадр, по которому узел его узнал."
                    onClicked:path.open(leg.h.resolvedBy)
                }
                Rule {visible:leg.index!==path.route.length-1}
            }
        }
        Para {visible:!path.inspectable;small:true;text:"Начало обмена уже вышло из журнала. Повторите ping, чтобы открыть кадры."}
    }
}
