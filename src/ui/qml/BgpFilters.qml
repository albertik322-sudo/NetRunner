import QtQuick
import QtQuick.Layouts

Column {
    id:filters
    required property var controller
    property string editing:""
    width:parent.width;spacing:9
    readonly property bool ip6:controller.show6
    readonly property var lists:(ip6?controller.setup.filters6:controller.setup.filters)||[]
    function load(row){
        editing=row?.name||""
        title.value=editing
        rules.text=row?.body||""
    }
    function fill(){
        let name="LAN",n=1
        while(lists.some(f=>f.name===name))name="LAN"+(++n)
        if(!title.value)title.value=name
        rules.text=ip6?"permit 2001:db8::/32 le 64":"permit 10.0.0.0/8 le 24"
    }
    Para {text:"Фильтр определяет, какие сети принимать от соседа или сообщать ему. Первое совпадение решает судьбу объявления."}
    Repeater {
        model:filters.lists
        delegate:RowLayout {
            required property var modelData
            width:parent.width
            Txt {text:modelData.name;strong:true;Layout.fillWidth:true;elide:Text.ElideRight}
            Txt {text:"Правил "+modelData.count;small:true;muted:true}
            Btn {symbol:"pencil-simple";compact:true;help:"Открыть список";onClicked:filters.load(modelData)}
            Btn {symbol:"trash";danger:true;compact:true;help:"Удалить свободный список"
                onClicked:if(filters.controller.apply({mode:"prefix-list",ipv6:filters.ip6,name:modelData.name,remove:true}))filters.load(null)}
        }
    }
    ConfigField {id:title;label:"Имя списка";placeholder:"LAN";readOnly:!!filters.editing;hint:"В политике соседа выберите этот список для входящих или исходящих сетей."}
    RowLayout {
        width:parent.width
        Txt {text:"Правила по порядку";small:true;muted:true;strong:true;Layout.fillWidth:true}
        Btn {compact:true;text:"Пример";visible:!rules.text;objectName:"bgpFilterExample";help:filters.ip6?"Пример для подсетей 2001:db8::/32 длиной до /64":"Подставить пример для сетей 10.0.0.0/8 с префиксом до /24";onClicked:filters.fill()}
    }
    Memo {id:rules;objectName:"bgpRules";mono:true;width:parent.width;height:90;placeholderText:filters.ip6?"deny 2001:db8:1::/48 le 128\npermit ::/0 le 128":"deny 10.1.0.0/16 le 32\npermit 0.0.0.0/0 le 32"}
    Para {text:"Формат строки — permit или deny и сеть. Без le или ge нужна точная длина. В конце списка все остальные сети отклоняются.";small:true}
    Btn {compact:true;symbol:explained.visible?"caret-down":"caret-right";text:"Как задать диапазон";onClicked:explained.visible=!explained.visible}
    Para {id:explained;visible:false;text:filters.ip6?"permit 2001:db8::/32 ge 48 le 64 разрешит только сети длиной от /48 до /64 внутри 2001:db8::/32. Чем меньше seq, тем раньше проверяется правило.":"permit 10.0.0.0/8 ge 16 le 24 разрешит подсети внутри 10.0.0.0/8 длиной от /16 до /24. Запись seq 5 ставит строку перед seq 10. Без номера программа пронумерует строки сама.";small:true}
    RowLayout {
        width:parent.width
        Btn {text:filters.editing?"Обновить список":"Создать список";primary:true;objectName:"bgpFilterApply";symbol:"check";Layout.fillWidth:true
            onClicked:{
                if(!filters.controller.apply({mode:"prefix-list",ipv6:filters.ip6,name:title.value,body:rules.text}))return
                filters.load(null)
                filters.controller.panel.app.message("Список сохранён. Выберите его в политике соседа.")
            }}
        Btn {text:"Отмена";visible:!!filters.editing;onClicked:filters.load(null)}
    }
    Btn {text:"Перейти к соседям";symbol:"arrow-right";compact:true;onClicked:filters.controller.page=0}
}
