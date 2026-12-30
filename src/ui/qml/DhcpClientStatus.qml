import QtQuick
import QtQuick.Layouts
Column {
    id:status
    required property var app
    readonly property bool exam:Theme.examMode||app.exam
    required property int uid
    required property string port
    property bool router:false
    property bool tracking:false
    readonly property var lease:{
        if(!visible&&!tracking)return {}
        let t=app.heartbeat,change=app.revision
        return (sim.info(uid).ports||[]).find(p=>p.name===port)||{}
    }
    readonly property int now:Math.floor(sim.seconds)
    readonly property int stage:lease.dhcpStage||0
    readonly property bool probing:tracking&&stage===3
    readonly property bool valid:[4,5,6].includes(stage)&&!!lease.ip
    property bool more:false
    spacing:4;width:parent.width
    function remainingText(deadline){return Theme.duration((deadline||0)-now)}
    RowLayout {
        width:parent.width;spacing:6
        Rectangle {width:7;height:7;radius:4;color:status.valid?Theme.green:status.stage===7?Theme.red:Theme.amber}
        Txt {small:true;strong:true;Layout.fillWidth:true
            text:["Адрес освобождён","Поиск сервера","Ожидание ACK","Проверка адреса","Аренда получена","Продление T1","Запрос всем серверам","Конфликт адреса","Проверка прежней аренды"][status.stage]}
        Btn {
            objectName:"leaseTimes";visible:status.valid;compact:true;symbol:status.more?"caret-down":"caret-right"
            text:status.remainingText(status.lease.leaseExpiry)
            help:"Оставшееся время аренды. Открыть сведения о сервере и таймерах T1 и T2."
            onClicked:status.more=!status.more
        }
    }
    Para {
        visible:!status.valid
        small:true
        text:status.lease.leaseIssue||(!status.lease.used?(status.exam?"Нет соединения.":"Проверьте подключение к сети."):status.router&&status.lease.state==="down"?
             (status.exam?"Порт неактивен.":"Включите порты на обоих концах кабеля."):status.stage===0?(status.exam?"Нет действующей аренды.":"Чтобы снова подключиться, запросите адрес."):status.stage===7?
             "Адрес "+status.lease.offered+" занят. Новый запрос через "+status.remainingText(status.lease.retryAt)+".":
             status.stage===3?"Свободен ли "+status.lease.offered+"? Отправлено проб ARP "+(status.lease.probes||0)+" из 3. "+
                 (status.lease.probes===3?"Ждём ответ перед настройкой.":"Проверка обычно занимает от 4 до 7 с."):
             status.stage===8?"После подключения клиент просит вернуть "+status.lease.offered+".":
             "Повтор через "+status.remainingText(status.lease.retryAt)+"."+(status.exam?"":" Если ответа нет, проверьте пул DHCP и VLAN."))
    }
    Btn {
        visible:status.router&&status.stage!==3&&status.stage!==7&&status.lease.state==="forwarding"
        objectName:"wanRenew";text:status.valid?"Продлить аренду":"Запросить адрес"
        compact:true;outline:true;symbol:"arrows-clockwise"
        help:"Отправить запрос на этом порту. Действующий адрес сохраняется до ответа или окончания аренды."
        onClicked:if(sim.configure(status.uid,{op:"wanLease",port:status.port,renew:true})&&!sim.running)
            app.message("Запрос отправлен. Продолжите симуляцию, чтобы увидеть ответ.")
    }
    Column {
        width:parent.width;spacing:4;visible:status.more&&status.valid
        Para {
            small:true
            text:"Сервер   "+(status.lease.dhcpServer||"")+"\nT1   "+status.remainingText(status.lease.t1)+"     T2   "+status.remainingText(status.lease.t2)
        }
        Para {visible:!!status.lease.dhcpRoutes;small:true;strong:true;text:"Маршруты от сервера · 121"}
        Para {visible:!!text;small:true;mono:true;text:status.lease.dhcpRoutes||""}
        RowLayout {
            width:parent.width
            Btn {
                text:"Освободить IP";objectName:"releaseLease";compact:true;danger:true
                help:"Отправить DHCP RELEASE. Устройство потеряет адрес до следующего запроса."
                onClicked:status.router?sim.configure(status.uid,{op:"wanLease",port:status.port,renew:false}):sim.execute(status.uid,"ipconfig /release "+status.port)
            }
            Btn {text:"Журнал DHCP";compact:true;onClicked:{app.beginSimulation(true);app.filterWire=0;app.protocol="DHCP"}}
        }
    }
}

