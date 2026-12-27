import QtQuick
import QtQuick.Layouts

Column {
    id:rules
    required property var pane
    readonly property var cfg:pane.setup
    property bool editing:false
    spacing:9
    function fill(){
        paths.value=String(cfg.paths||4)
        forward.checked=!!cfg.connected
        statics.checked=!!cfg.statics
        gateway.currentIndex=cfg.gateway||0
        metric.value=String(cfg.metric||20)
        kind.currentIndex=(cfg.metricType||2)-1
    }
    function save(){
        if(pane.panel.apply("ospf",{action:"export",paths:paths.value,connected:forward.checked,
               statics:statics.checked,gateway:gateway.currentIndex,metric:metric.value,metricType:kind.currentIndex+1})){
            pane.page=0
            pane.poll()
        }
    }
    Component.onCompleted:fill()
    RowLayout {
        width:parent.width
        Btn {compact:true;text:"Назад";symbol:"caret-left";onClicked:rules.pane.page=0}
        Txt {text:"Обмен сетями";strong:true;Layout.fillWidth:true;horizontalAlignment:Text.AlignRight}
    }
    ConfigField {id:paths;label:"Равных путей (ECMP)";hint:"От 1 до 16. Для одной пары адресов сохраняется один путь. Поставьте 1, чтобы отключить распределение."}
    Para {strong:true;muted:false;text:"Что передавать соседям"}
    Check {id:forward;objectName:"ospfConnected";width:parent.width;text:"Другие подключённые сети";help:"Например, локальная сеть без OSPF. Участвуют только работающие порты общей таблицы."}
    Check {id:statics;objectName:"ospfStatic";width:parent.width;text:"Статические маршруты";help:"Включает сети с доступным следующим узлом. Выход по умолчанию выбирают отдельно."}
    Para {small:true;text:"Маршрут по умолчанию"}
    Choice {id:gateway;objectName:"ospfDefault";width:parent.width
        model:["Не объявлять","Если есть выход","Объявлять всегда"]
        help:"Если сосед не знает точного маршрута, он отправит трафик сюда. Выберите второй вариант для выхода через провайдера."}
    Para {visible:gateway.currentIndex===2;small:true;color:Theme.amber;text:"При обрыве внешней линии этот узел продолжит привлекать трафик. Нужен запасной выход."}
    Column {
        visible:forward.checked||statics.checked||gateway.currentIndex>0;width:parent.width;spacing:7
        RowLayout {
            width:parent.width
            ConfigField {id:metric;Layout.fillWidth:true;label:"Метрика";hint:"Стоимость внешнего пути от 1 до 16777214."}
            Column {
                Layout.preferredWidth:92;spacing:5
                Para {text:"Тип";font.pixelSize:12;strong:true}
                Choice {id:kind;objectName:"ospfKind";width:parent.width;model:["E1","E2"];help:"В E1 добавляется стоимость пути до узла, который объявил внешнюю сеть."}
            }
        }
        Para {small:true;text:kind.currentIndex===0?"E1 складывает метрику внешней сети и стоимость пути до выхода.":"E2 сначала сравнивает внешние метрики. При равенстве выигрывает более близкий выход."}
    }
    Btn {primary:true;objectName:"ospfPolicyApply";symbol:"check";text:"Применить";width:parent.width;onClicked:rules.save()}
    Rectangle {width:parent.width;height:1;color:Theme.edge}
    Btn {compact:true;objectName:"ospfRanges";text:"Суммарные маршруты";symbol:rules.editing?"caret-down":"caret-right";onClicked:rules.editing=!rules.editing}
    Column {
        width:parent.width;spacing:8;visible:rules.editing
        Para {text:"На границе областей ABR может объединить несколько сетей в одну запись. Стоимость равна наибольшей из входящих в неё.";small:true}
        ConfigField {id:area;label:"Исходная область";placeholder:"1";hint:"Номер области, в которой находятся объединяемые сети."}
        ConfigField {id:prefix;label:"Общий диапазон";placeholder:"10.3.0.0/16";hint:"Например, для 10.3.0.0/24 и 10.3.1.0/24 подойдёт 10.3.0.0/23."}
        Check {id:hide;width:parent.width;text:"Скрыть диапазон от других областей";help:"Внутри области сети останутся доступны. В другие области OSPF их не объявит."}
        Btn {
            outline:true;objectName:"ospfAddRange";text:"Добавить диапазон";symbol:"plus";onClicked:{
                if(rules.pane.panel.apply("ospf",{action:"range",prefix:prefix.value,area:area.value,advertise:!hide.checked})){
                    prefix.value="";hide.checked=false
                }
            }
        }
    }
    Repeater {
        model:rules.cfg.ranges||[]
        delegate:RowLayout {
            required property var modelData
            width:parent.width
            Column {
                Layout.fillWidth:true;Layout.preferredWidth:130;spacing:3
                Txt {text:modelData.prefix;mono:true;small:true}
                Para {text:"Область "+modelData.area+(modelData.advertise?"   ·   Объединить":"   ·   Скрыть");small:true}
            }
            Btn {symbol:"trash";danger:true;compact:true;help:"Удалить правило для "+modelData.prefix
                onClicked:rules.pane.panel.apply("ospf",{action:"range",remove:true,area:modelData.area,prefix:modelData.prefix})}
        }
    }
}
