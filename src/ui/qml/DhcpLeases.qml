import QtQuick
import QtQuick.Layouts
Column {
    id:leases
    required property var app
    required property int uid
    property string pool:""
    property bool details:false
    property bool ranges:false
    property var current:({})
    property int limit:20
    property string filter:details?search.text.trim():""
    readonly property int now:Math.floor(sim.seconds)
    property int count:(current.bound||0)+(current.offers||0)+(current.blocked||0)
    width:parent.width
    spacing:8
    function refresh(){
        if(!visible)return
        let result=sim.dhcpInfo(uid,{name:pool,mode:"live",detail:details,search:filter,limit:limit})
        // Don't discard the pressed button when the simulator clock advances.
        if(JSON.stringify(result)!==JSON.stringify(current))current=result
    }
    function reset(){
        limit=20
        search.text=""
        ranges=false
        refresh()
    }
    onPoolChanged:Qt.callLater(reset)
    onVisibleChanged:if(visible)Qt.callLater(refresh)
    onDetailsChanged:Qt.callLater(refresh)
    onFilterChanged:{limit=20;Qt.callLater(refresh)}
    Component.onCompleted:refresh()
    Timer {interval:700;repeat:true;running:leases.visible;onTriggered:leases.refresh()}
    RowLayout {
        width:parent.width;spacing:4
        visible:leases.current.free!==undefined
        Txt {text:"В аренде   "+(leases.current.bound||0);strong:true;Layout.fillWidth:true}
        Txt {text:"Свободно   "+(leases.current.free||0);strong:true;color:leases.current.free?Theme.green:Theme.red}
    }
    Rectangle {
        width:parent.width;height:5;radius:2;color:Theme.line
        visible:leases.current.total>0
        Rectangle {
            height:parent.height;radius:2;color:Theme.green
            width:Math.max(leases.current.free<leases.current.total?3:0,parent.width*(1-(leases.current.free||0)/Math.max(1,leases.current.total||0)))
        }
    }
    Para {
        visible:!!leases.current.offers||!!leases.current.blocked||leases.current.free===0
        small:true;color:Theme.amber
        text:[leases.current.offers?"Предложено   "+leases.current.offers:"",leases.current.blocked?"Конфликтов   "+leases.current.blocked:"",leases.current.free===0?"Пул исчерпан":""].filter(Boolean).join("    ")
    }
    Column {
        visible:leases.details;width:parent.width;spacing:8
        RowLayout {
            width:parent.width;spacing:6
            Field {id:search;Layout.fillWidth:true;visible:leases.count>3||text!=="";placeholderText:"Узел, IPv4 или MAC";help:"Поиск по адресу и имени клиента в этом пуле."}
            Btn {
                text:"Журнал DHCP";compact:true;symbol:"list"
                help:"Показать запросы и ответы DHCP на всей схеме."
                onClicked:{app.beginSimulation(true);app.filterWire=0;app.protocol="DHCP"}
            }
        }
        Para {
            visible:!leases.current.records?.length
            text:leases.filter?"По этому запросу нет адресов.":"Запросите адрес на компьютере. Подтверждённая аренда появится здесь."
            small:true
        }
        Repeater {
            model:leases.current.records||[]
            delegate:Column {
                id:entry
                required property var modelData
                readonly property bool conflict:modelData.state==="conflict"
                width:parent.width;spacing:4
                Rule {}
                RowLayout {
                    width:parent.width;spacing:5
                    Txt {text:entry.modelData.ip;mono:true;strong:true;Layout.fillWidth:true}
                    Txt {text:entry.conflict?"Конфликт":entry.modelData.state==="offer"?"Предложен":"Выдан";small:true;color:entry.conflict?Theme.red:Theme.green}
                    Btn {
                        compact:true;visible:!!entry.modelData.device
                        symbol:"arrow-right";help:"Перейти к настройкам IPv4 этого устройства"
                        onClicked:app.select(entry.modelData.device,"config",entry.modelData.peer.split(" · ")[1]||"")
                    }
                }
                Para {text:entry.modelData.peer||"";visible:!!text;small:true;define:false}
                RowLayout {
                    width:parent.width
                    Txt {text:entry.modelData.mac||"Снова доступен через";small:true;mono:!entry.conflict;Layout.fillWidth:true;muted:true}
                    Txt {text:Theme.duration(entry.modelData.until-leases.now);small:true;muted:true}
                }
            }
        }
        Btn {visible:leases.limit<leases.current.matches;text:"Ещё адреса";compact:true;onClicked:{leases.limit+=30;leases.refresh()}}
    }
    Btn {
        visible:!leases.details&&leases.current.free>0
        text:"Свободные диапазоны";compact:true;symbol:leases.ranges?"caret-down":"caret-right"
        help:"Исключения, занятые адреса и действующие предложения уже вычтены."
        onClicked:leases.ranges=!leases.ranges
    }
    Para {
        visible:leases.ranges&&!leases.details
        text:(leases.current.ranges||[]).map(r=>r.label).join("\n")+(leases.current.rangeCount>32?"\nПоказаны первые 32 диапазона":"")
        mono:true;small:true;define:false
    }
}

