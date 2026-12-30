import QtQuick
import QtQuick.Layouts
Rectangle {
    id:tip
    required property var graph
    property int device:0
    property string port:""
    property string owner:""
    property point at
    property bool open:false
    property var record: {
        if(!open)return ({})
        let t=graph.app.heartbeat,r=graph.app.revision
        return sim.info(device)
    }
    readonly property var socket:(record.ports||[]).find(p=>p.name===port)||({})
    readonly property var line:graph.byWire[graph.linkIds[device+"-"+port]]||({})
    readonly property bool atStart:line.a===device&&line.pa===port
    readonly property string peerName:graph.nodes[atStart?line.b:line.a]?.name||socket.peer||""
    readonly property string peerPort:(atStart?line.pb:line.pa)||""
    readonly property bool free:!!socket.name&&!socket.used
    readonly property bool wifi:!!socket.radio
    readonly property bool up:socket.state==="forwarding"
    readonly property color lamp:free?"#b6c8d6":up?"#64ebbe":socket.state==="down"?"#ff9486":"#ffd385"
    readonly property string condition:Theme.socketStatus(socket,record.power,line.cut)
    function pointTo(id,name,p,token){
        if(!name||!id){hide(token);return}
        let changed=device!==id||port!==name||owner!==token
        device=id;port=name;at=p;owner=token
        if(changed&&!open)delay.restart()
    }
    function hide(token){
        if(token&&token!==owner)return
        delay.stop();open=false;owner="";port="";device=0
    }
    function why(){
        if(!record.power)return "Включите питание в разделе «Корпус»."
        if(socket.fault)return "Порт заблокирован защитой. Откройте настройки порта и проверьте причину."
        if(line.cut)return "Линия отключена вручную. Выберите кабель и нажмите «Восстановить линию»."
        if(!socket.up)return "Порт выключен в настройках. Включите его или выполните no shutdown."
        if(wifi)return socket.used?"Радиосоединение. Уровень сигнала и преграды видны на карте Wi-Fi.":"Откройте настройки Wi-Fi, выберите сеть и проверьте покрытие."
        if(graph.probing){
            const ip6=record.ipv6?sim.ipv6Info(device).ports?.find(p=>p.port===port)?.address:""
            return [socket.ip,ip6].filter(Boolean).join("   ·   ")||"На этом порту нет IP-адреса."
        }
        if(free)return "Кабеля нет. Этот порт можно выбрать для подключения."
        if(!up)return ({"pending":"Порт ждёт партнёра EtherChannel. Проверьте режимы агрегации.",
            "blocking":"STP заблокировал резервный путь, чтобы исключить петлю.",
            "listening":"Коммутатор сверяет дерево STP. Пользовательские кадры пока не проходят.",
            "learning":"Коммутатор изучает MAC-адреса перед пересылкой.",
            "down":"Кабель подключён. Проверьте питание и порт на другой стороне линии.",
            "joining":"Идёт подключение к точке доступа."})[socket.state]||"Порт недоступен."
        if(record.type==="switch")return (socket.trunk?"Trunk. Native VLAN "+socket.native+". Разрешены "+socket.allowed+".":"Порт Access в VLAN "+socket.vlan+".")+(socket.group?" Канал Po"+socket.group+".":"")
        if(Theme.routing(record.type)&&!socket.ip)return "Линия доступна. Для маршрутизации настройте IPv4 или подынтерфейс."
        return (socket.ip||record.ip)?"IPv4   "+(socket.ip||record.ip)+"/"+(socket.prefix||record.prefix):"Кабель занят. Линия готова к передаче."
    }
    Timer {id:delay;interval:175;onTriggered:tip.open=!!tip.port}
    visible:open&&!!socket.name&&!graph.app.modal&&!graph.app.quickActions.visible&&graph.visible&&(graph.app.tool==="select"||graph.cabling||graph.probing)
    z:35;objectName:"portTip"
    color:"#ed122431";radius:6;border.color:"#80577289"
    width:Math.min(295,graph.width-24);height:body.implicitHeight+24
    x:Math.max(10,Math.min(graph.width-width-10,at.x+width+28>graph.width?at.x-width-16:at.x+16))
    y:Math.max(8,Math.min(graph.height-height-8,at.y-height-12<8?at.y+18:at.y-height-12))
    Column {
        id:body
        x:14;y:12;width:parent.width-28;spacing:6
        RowLayout {
            width:parent.width
            Txt {text:tip.record.name||"";strong:true;color:"white";Layout.fillWidth:true;elide:Text.ElideMiddle}
            Txt {objectName:"tipLocalPort";text:tip.port;strong:true;mono:true;color:"white";Layout.minimumWidth:implicitWidth}
        }
        RowLayout {
            width:parent.width;visible:!!tip.peerName
            Txt {text:"↳";color:"#72e7ec"}
            Txt {text:tip.peerName;color:"#dce8f3";font.pixelSize:13;Layout.fillWidth:true;elide:Text.ElideMiddle}
            Txt {objectName:"tipPeerPort";text:tip.peerPort;mono:true;color:"#dce8f3";Layout.minimumWidth:implicitWidth}
        }
        RowLayout {
            width:parent.width
            Rectangle {implicitWidth:8;implicitHeight:8;radius:4;color:tip.lamp}
            Txt {text:tip.condition;small:true;strong:true;color:tip.lamp;Layout.fillWidth:true;elide:Text.ElideRight}
            Txt {text:(tip.line.speed||tip.socket.speed||0)+" Мбит/с";small:true;color:"#dce8f3"}
        }
        Para {text:tip.why();color:"#ebf3fa";font.pixelSize:13}
        Txt {visible:!tip.free;text:"RX  "+(tip.socket.rx||0)+"     TX  "+(tip.socket.tx||0)+"   кадров";small:true;mono:true;color:"#bcd1df"}
        Txt {
            text:graph.probing?(graph.app.sourceId?"ЛКМ · Получатель Ping":"ЛКМ · Отправитель Ping"):
                graph.cabling?"Выберите свободный порт":"ЛКМ · Настройки     ПКМ · Действия"
            small:true;color:"#a9c5d6"
        }
    }
}

