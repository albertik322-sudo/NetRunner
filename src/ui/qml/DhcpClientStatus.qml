import QtQuick
import QtQuick.Layouts
Column {
    id:status
    required property var app
    required property int uid
    required property string port
    readonly property var lease:{
        let t=app.heartbeat
        if(!visible)return {}
        return (sim.info(uid).ports||[]).find(p=>p.name===port)||{}
    }
    readonly property int now:Math.floor(sim.seconds)
    readonly property int stage:lease.dhcpStage||0
    readonly property bool valid:[4,5,6].includes(stage)&&!!lease.ip
    property bool more:false
    spacing:4;width:parent.width
    function remainingText(deadline){return Theme.duration((deadline||0)-now)}
    RowLayout {
        width:parent.width;spacing:6
        Rectangle {width:7;height:7;radius:4;color:status.valid?Theme.green:status.stage===7?Theme.red:Theme.amber}
        Txt {small:true;strong:true;Layout.fillWidth:true
            text:["Адрес освобождён","Поиск сервера","Ожидание ACK","Проба ARP","Аренда получена","Продление T1","Запрос всем серверам","Конфликт адреса"][status.stage]}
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
        text:!status.lease.used?"Проверьте подключение к сети.":status.stage===0?"Чтобы снова подключиться, запросите адрес.":status.stage===7?
             "Адрес "+status.lease.offered+" занят. Новый запрос через "+status.remainingText(status.lease.retryAt)+".":
             status.stage===3?"Клиент проверяет, свободен ли адрес "+status.lease.offered+".":
             "Повтор через "+status.remainingText(status.lease.retryAt)+". Если ответа нет, проверьте пул DHCP и VLAN."
    }
    Column {
        width:parent.width;spacing:4;visible:status.more&&status.valid
        Para {
            small:true
            text:"Сервер   "+(status.lease.dhcpServer||"")+"\nT1   "+status.remainingText(status.lease.t1)+"     T2   "+status.remainingText(status.lease.t2)
        }
        RowLayout {
            width:parent.width
            Btn {
                text:"Освободить IP";objectName:"releaseLease";compact:true;danger:true
                help:"Отправить DHCP RELEASE. Устройство потеряет адрес до следующего запроса."
                onClicked:sim.execute(status.uid,"ipconfig /release "+status.port)
            }
            Btn {text:"Журнал DHCP";compact:true;onClicked:{app.beginSimulation(true);app.filterWire=0;app.protocol="DHCP"}}
        }
    }
}

