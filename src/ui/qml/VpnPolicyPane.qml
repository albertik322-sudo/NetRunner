import QtQuick
import QtQuick.Layouts

Column {
    id:pane
    required property var provider
    readonly property string name:provider.editing.name||""
    readonly property var saved:(provider.live.policies||[]).find(v=>v.name===name)
    property bool confirmOff:false
    spacing:10
    Txt {width:parent.width;strong:true;text:"VPNv4   ·   "+pane.name;elide:Text.ElideRight}
    Para {small:true;text:"Две фирмы могут использовать одну подсеть. RD различает их маршруты, а RT определяет, какая таблица их примет."}
    ConfigField {
        id:rd;objectName:"vpnRd";label:"RD этой VRF";placeholder:"65000:101";value:pane.saved?.rd||""
        hint:"Уникальный номер этой таблицы, например 65000:101. На втором краю выберите другой RD, например 65000:102."
    }
    ConfigField {
        id:outgoing;objectName:"vpnExport";label:"RT экспорта";placeholder:"65000:10";value:pane.saved?.exports||""
        hint:"Метки для отправляемых маршрутов. Несколько значений разделите запятыми. Пустое поле запрещает отправку."
    }
    ConfigField {
        id:incoming;objectName:"vpnImport";label:"RT импорта";placeholder:"65000:10";value:pane.saved?.imports||""
        hint:"Достаточно совпадения с одной меткой из объявления. Пустое поле отключает приём сетей из VPNv4."
    }
    Btn {
        compact:true;outline:true;enabled:!!outgoing.value&&incoming.value!==outgoing.value
        text:"Принимать те же RT";objectName:"vpnMirror"
        help:"Для филиалов одной фирмы можно использовать одинаковые RT экспорта и импорта на обоих краях."
        onClicked:incoming.value=outgoing.value
    }
    Para {
        small:true;visible:!!incoming.value&&!!outgoing.value
        text:incoming.value===outgoing.value?"У второго филиала укажите такие же RT и свой RD.":"Для обратной связи соседу нужен RT импорта, совпадающий с вашим RT экспорта."
    }
    RowLayout {
        width:parent.width
        Btn {text:"Назад";onClicked:pane.provider.open(8)}
        Btn {
            objectName:"vpnSave";Layout.fillWidth:true;primary:true;text:"Применить";enabled:!!rd.value
            onClicked:pane.provider.save("vpn",{vrf:pane.name,rd:rd.value,imports:incoming.value,exports:outgoing.value},8)
        }
    }
    Btn {
        compact:true;danger:true;visible:!!pane.saved;width:parent.width
        text:pane.confirmOff?"Подтвердить отключение":"Отключить VPNv4 для этой VRF"
        help:"Снимет обмен маршрутами только для этой таблицы. Порты и статические настройки сохранятся."
        onClicked:if(!pane.confirmOff)pane.confirmOff=true;else pane.provider.save("vpn",{vrf:pane.name,remove:true},8)
    }
}
