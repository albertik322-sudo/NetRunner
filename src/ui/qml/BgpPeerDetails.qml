import QtQuick
import QtQuick.Layouts

Column {
    id:details
    required property var controller
    required property var peer
    property bool online:peer.state==="Established"
    width:parent.width;spacing:7
    Para {small:true;text:(details.peer.client?"Клиент отражателя   ·   "+details.controller.state.clusterUsed+"\n":"")+
         "Наш адрес "+(details.peer.source||"не определён")+(details.peer.id?"\nRouter ID соседа "+details.peer.id:"")}
    Para {small:true;visible:details.online
        text:"Сеанс "+Theme.duration(details.peer.uptime)+"   ·   Hold "+(details.peer.hold?details.peer.holdLeft+" из "+details.peer.hold+" с":"выключен")+
            "\nСообщения   ↓ "+details.peer.in+"    ↑ "+details.peer.out+
            "\nПрефиксы   "+details.peer.received+" из "+details.peer.maximum+
            (details.peer.filtered?"   ·   Фильтр "+details.peer.filtered:"")+
            "\nRoute Refresh   "+(details.peer.refresh?"↓ "+details.peer.answered+"    ↑ "+details.peer.asked:"не поддерживается")}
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
            visible:!!details.peer.limitReached
            primary:true;compact:true;text:"Повторить подключение"
            help:"После исправления лимита или объявлений разрешить новый сеанс"
            onClicked:details.controller.apply({mode:"reset",address:details.peer.address})
        }
        Btn {text:"К путям";compact:true;symbol:"arrow-right";onClicked:details.controller.page=2}
    }
}
