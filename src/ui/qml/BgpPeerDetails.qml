import QtQuick
import QtQuick.Layouts

Column {
    id:details
    required property var controller
    required property var peer
    property bool online:peer.state==="Established"
    readonly property string hopField:peer.native6?"Hop Limit":"TTL"
    width:parent.width;spacing:7
    Para {small:true;text:(details.peer.client?"Клиент отражателя   ·   "+details.controller.state.clusterUsed+"\n":"")+
         "Наш адрес "+(details.peer.source||"не определён")+(details.peer.id?"\nRouter ID соседа "+details.peer.id:"")}
    Para {small:true;visible:details.online
        text:"Сеанс "+Theme.duration(details.peer.uptime)+"   ·   Hold "+(details.peer.hold?details.peer.holdLeft+" из "+details.peer.hold+" с":"выключен")+
            "\nСообщения   ↓ "+details.peer.in+"    ↑ "+details.peer.out+
            "\nПрефиксы   "+(details.peer.received+(details.peer.vpnReceived||0)+(details.peer.received6||0))+" из "+details.peer.maximum+
            (details.peer.filtered?"   ·   Фильтр "+details.peer.filtered:"")+
            "\nНомера AS   "+(details.peer.as4?"4 байта":"2 байта · режим совместимости")+
            "\nRoute Refresh   "+(details.peer.refresh?"↓ "+details.peer.answered+"    ↑ "+details.peer.asked:"не поддерживается")}
    Para {
        small:true;visible:details.online&&!!details.peer.ipv6&&(!details.peer.family6||!!details.peer.missing6)
        color:Theme.amber
        text:!details.peer.family6?"У соседа включите «Передавать маршруты IPv6».":"В строгом режиме нужны оба фильтра IPv6."
    }
    Para {
        small:true;visible:!!details.peer.vpnv4
        color:details.peer.vpnActive?Theme.green:Theme.amber
        text:details.peer.vpnActive?"VPNv4   ↓ "+details.peer.vpnReceived+"    ↑ "+details.peer.vpnSent:
            details.online?"Сосед не предложил VPNv4. Включите обмен у него в разделе «Политика выбора пути».":"VPNv4 ждёт установления сеанса."
    }
    Para {
        small:true
        text:(details.peer.passive?"Пассивный режим":details.online?details.peer.initiated?"Исходящий TCP":"Входящий TCP":"TCP 179")+
            "   ·   "+details.hopField+" "+(details.peer.sentTtl||1)+(details.peer.gtsm?"   ·   Приём от "+details.peer.minTtl:"")+
            (details.peer.ttlDrops?"\nОтброшено по "+details.hopField+"   "+details.peer.ttlDrops:"")+
            (details.peer.collisions?"\nЗакрыто дублирующих сеансов "+details.peer.collisions:"")
    }
    Para {
        visible:!!details.peer.missingIn||!!details.peer.missingOut;color:Theme.amber;small:true
        text:"Требуется политика eBGP. Выберите "+(details.peer.missingIn&&details.peer.missingOut?"входной и выходной списки.":details.peer.missingIn?"входной список.":"выходной список.")
    }
    Para {small:true;visible:!!text;color:Theme.amber;text:details.peer.lastReject||""}
    Flow {
        width:parent.width;spacing:4
        Btn {
            visible:details.online;enabled:!!details.peer.refresh
            text:"Запросить пути";symbol:"arrows-clockwise";compact:true;outline:true
            objectName:"bgpRefresh-"+details.peer.address
            help:"Попросить соседа повторить объявления без разрыва сеанса TCP"
            onClicked:if(details.controller.apply({mode:"refresh",address:details.peer.address}))
                details.controller.panel.app.message("Отправлен ROUTE-REFRESH. Откройте журнал BGP, чтобы увидеть ответ.")
        }
        Btn {
            visible:!!details.peer.limitReached||!!details.peer.capabilityBlocked
            primary:true;compact:true;text:"Повторить подключение"
            help:"После исправления настроек соседей разрешить новый сеанс"
            onClicked:details.controller.apply({mode:"reset",address:details.peer.address})
        }
        Btn {
            text:"К путям";objectName:"bgpOpenPaths-"+details.peer.address;compact:true;symbol:"arrow-right"
            onClicked:{
                if(details.peer.native6||(!details.peer.received&&details.peer.received6))details.controller.family(true)
                else if(!details.peer.ipv6)details.controller.family(false)
                details.controller.page=2
            }
        }
    }
}
