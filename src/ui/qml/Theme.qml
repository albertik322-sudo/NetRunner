pragma Singleton
import QtQuick
QtObject {
    // The RF engine uses ten plan units per metre, independent of display DPI.
    readonly property real unitsPerMetre:10
    function distanceLabel(m){
        if(!isFinite(m)||m<0)return "—"
        if(m>0&&m<.995)return Math.round(m*100)+" см"
        if(m>=1000)return (Math.round(m)/1000).toString().replace(".",",")+" км"
        return (Math.round(m*10)/10).toString().replace(".",",")+" м"
    }
    function nsLabel(ns){
        ns=Math.round(Number(ns))
        if(!isFinite(ns)||ns<0)return "—"
        if(ns<1000)return ns+" нс"
        let unit=ns<1000000?1000:1000000
        return (ns/unit).toString().replace(".",",")+(unit===1000?" мкс":" мс")
    }
    function planMetres(a,b){
        return Math.hypot(a.x-b.x,a.y-b.y)/unitsPerMetre
    }
    property bool dark: false
    property bool definitions:true
    property bool examMode:false
    property var bubble:null
    property var tip:null
    function explainHover(source,message){
        if(!tip)return
        if(source.hovered&&message)tip.ask(source,message)
        else tip.leave(source)
    }
    property bool motion: true
    readonly property color paper: dark ? "#192337" : "#ffffff"
    readonly property color desk: dark ? "#10192b" : "#f3f6f9"
    readonly property color ink: dark ? "#f5f7f9" : "#172532"
    readonly property color sub: dark ? "#b6c6d9" : "#485c72"
    readonly property color edge: dark ? "#34435c" : "#d5dfe8"
    readonly property color line: dark ? "#222f47" : "#e4ebf1"
    readonly property color hover: dark ? "#2a3b54" : "#e5eef4"
    readonly property color accent: dark ? "#47ebdc" : "#006865"
    readonly property color action: "#006e70"
    readonly property color beacon: "#d7fc55"
    readonly property color trace: "#42f4dc"
    readonly property color starFill: dark ? "#54eaff" : "#f72783"
    readonly property color starOutline: dark ? "#ff58a6" : "#0085bc"
    readonly property color tint: dark ? "#153f46" : "#dbf6f2"
    readonly property color green: dark ? "#63dfba" : "#08765e"
    readonly property color success: dark ? "#153d37" : "#e1f4ec"
    readonly property color red: dark ? "#ff968c" : "#b92924"
    readonly property color amber: dark ? "#ffce77" : "#935800"
    readonly property color navy: "#101a30"
    readonly property string mono: "JetBrains Mono"
    readonly property string family: "Manrope"
    readonly property string logoFamily: "Exo 2"
    readonly property var labels: ({"ap":"Точка доступа","pc":"Компьютер","server":"Сервер","router":"Маршрутизатор","switch":"Коммутатор","laptop":"Ноутбук","printer":"Принтер","camera":"IP-камера","phone":"IP-телефон","iot":"Датчик IoT","firewall":"Межсетевой экран"})
    readonly property var icons: ({"ap":"broadcast","pc":"desktop","server":"hard-drives","router":"arrows-out-cardinal","switch":"arrows-left-right","laptop":"laptop","printer":"printer","camera":"security-camera","phone":"phone-call","iot":"cpu","firewall":"shield-check"})
    function duration(seconds){
        let s=Math.max(0,Math.ceil(seconds||0))
        if(s<60)return s+" с"
        let m=Math.floor(s/60),h=Math.floor(m/60),d=Math.floor(h/24)
        if(m<60)return m+" мин"+(s%60?" "+s%60+" с":"")
        if(h<24)return h+" ч"+(m%60?" "+m%60+" мин":"")
        return d+" дн."+(h%24?" "+h%24+" ч":"")
    }
    readonly property var hosts:["pc","laptop","server","phone","printer","camera","iot"]
    readonly property var peripherals:["phone","printer","camera","iot"]
    readonly property var palette:["pc","laptop","server","switch","router","ap","firewall","printer","phone","camera","iot"]
    function station(type){return type==="laptop"||peripherals.includes(type)}
    function routing(type){return type==="router"||type==="firewall"}
    function device(type) {
        if(type==="firewall")return dark?"#f1b08a":"#8c4023"
        if(type==="camera"||type==="iot")return dark?"#a0d4c7":"#24634f"
        if (type === "ap") return dark ? "#65d6dc" : "#056578"
        if (type === "router") return dark ? "#a4cbee" : "#264d6f"
        if (type === "switch") return dark ? "#88d6cb" : "#275e60"
        if (type === "server") return dark ? "#c4d2e0" : "#465b6e"
        return dark ? "#adc7da" : "#365875"
    }
    function status(s) {return s==="forwarding" ? green : s==="down" || s==="disabled" ? red : amber}
    // A vacant socket can still be administratively down. Keep the two
    // conditions distinct in the tooltip, the menu and the port overview.
    function socketStatus(jack,power,cut=false){
        if(!power)return "Нет питания"
        if(jack.fault)return "Блокировка защиты"
        if(cut)return "Линия отключена"
        if((jack.admin??jack.up)===false)return "Порт выключен"
        if(!jack.used)return jack.radio?"Нет соединения":"Свободен"
        return port(jack.state)||"Порт занят"
    }
    function port(s) {return ({"pending":"Ожидание канала","joining":"Подключение Wi-Fi","forwarding":"В работе","down":"Нет связи","disabled":"Отключён","blocking":"Блокировка STP","learning":"Обучение STP","listening":"Ожидание STP"})[s] || s}
    function protocol(p){return p==="EAPOL"?device("ap"):p==="ARP" ? amber : p==="ICMP" ? device("pc") : p==="STP" || p==="RSTP" ? sub : p==="TCP" ? accent : green}
}
