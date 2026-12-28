import QtQuick
import QtQuick.Layouts

Column {
    id:routes
    property string gateway:""
    property string initial:""
    property alias value:list.text
    readonly property bool defaultSet:/(^|\n)\s*0\.0\.0\.0\/0\s+/.test(value)
    width:parent.width
    spacing:6
    function reset(text){
        list.text=text
        toggle.checked=!!text
    }
    Btn {
        id:toggle;objectName:"dhcpRoutesToggle"
        compact:true;checkable:true;checked:!!routes.initial
        symbol:checked?"caret-down":"caret-right"
        text:"Маршруты DHCP"+(routes.value.trim()?" · "+routes.value.trim().split("\n").filter(t=>t.trim()).length:"")
        help:"Опция 121 передаёт маршруты вместе с адресом. Обычно достаточно поля «Шлюз»."
    }
    Column {
        visible:toggle.checked
        width:parent.width;spacing:6
        Para {small:true;text:"По одной записи на строку. Укажите сеть с префиксом и адрес следующего узла в сети клиента."}
        Memo {
            id:list;objectName:"dhcpRoutes";mono:true;width:parent.width;height:86
            text:routes.initial;placeholderText:"10.56.0.0/16   "+(routes.gateway||"192.168.10.1")
        }
        Para {
            visible:!!routes.value.trim()
            small:true
            color:!routes.defaultSet&&routes.gateway?Theme.amber:Theme.sub
            text:routes.defaultSet?"Клиент возьмёт шлюз из строки 0.0.0.0/0.":
                 "Клиент с опцией 121 получит только эти маршруты. Для выхода в остальные сети добавьте 0.0.0.0/0."
        }
        Btn {
            visible:!!routes.gateway&&!routes.defaultSet
            compact:true;outline:true;symbol:"plus";objectName:"dhcpDefault"
            text:"Добавить путь по умолчанию"
            help:"Вставить 0.0.0.0/0 через "+routes.gateway+". Для сохранения примените параметры пула."
            onClicked:list.text=("0.0.0.0/0 "+routes.gateway+"\n"+list.text.trim()).trim()
        }
        Para {small:true;text:"Пустой список отключает опцию 121. Изменения придут при следующей выдаче или продлении."}
    }
}
