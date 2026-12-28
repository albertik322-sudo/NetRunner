import QtQuick
import QtQuick.Layouts

Column {
    id:rules
    required property var pane
    readonly property var kinds:["connected","static","bgp","default"]
    readonly property string source:kinds[choice.currentIndex]||"connected"
    readonly property var sources:pane.process.exports||({})
    readonly property bool saved:!!sources[source]
    spacing:10

    function loadFields(){
        let row=sources[source]||{}
        announce.checked=saved
        always.checked=!!row.always
        asn.value=row.asn||pane.process.asn||""
        metric.value=String(row.metric??(choice.currentIndex<2?20:1))
        tag.value=row.tag||""
        type.currentIndex=row.type===1?0:1
    }
    function apply(){
        let values=Object.assign({},sources)
        if(announce.checked){
            let next={metric:metric.value.trim(),type:type.currentIndex+1}
            if(tag.value.trim())next.tag=tag.value.trim()
            if(source==="default"&&always.checked)next.always=true
            if(source==="bgp")next.asn=asn.value.trim()
            values[source]=next
        }else delete values[source]
        pane.save({scope:"process",exports:values})
    }
    Component.onCompleted:{
        let index=kinds.findIndex(k=>sources[k])
        choice.currentIndex=index>=0?index:0
        loadFields()
    }
    RowLayout {
        width:parent.width
        Btn {compact:true;text:"Пути";symbol:"arrow-left";onClicked:rules.pane.open(1)}
        Txt {strong:true;text:"Внешние сети";Layout.fillWidth:true;horizontalAlignment:Text.AlignRight}
    }
    Choice {
        id:choice;width:parent.width;objectName:"o6Source"
        model:["Подключённые сети","Статические маршруты","Пути от провайдера BGP","Выход по умолчанию"]
        onActivated:rules.loadFields()
        help:"Выберите один источник. У каждого собственные настройки."
    }
    Para {
        small:true
        text:[
            "Соседи узнают о сетях активных портов вне OSPFv3. Устройства этих сетей не участвуют в обмене объявлениями.",
            "Сообщить другим роутерам о действующих статических путях. Для ::/0 выберите «Выход по умолчанию».",
            "Если провайдер отзовёт маршрут, его объявление исчезнет и внутри сети. Учитываются пути от внешних соседей BGP.",
            "Соседи смогут посылать сюда пакеты, если у них нет более точного маршрута. Нужен активный путь ::/0, заданный вручную или полученный от провайдера."
        ][choice.currentIndex]||""
    }
    Check {
        id:announce;objectName:"o6Announce";width:parent.width;text:"Объявлять в OSPFv3"
        help:"Маршрутизатор станет источником объявлений AS-External для выбранных сетей."
    }
    Column {
        visible:announce.checked;width:parent.width;spacing:9
        ConfigField {
            id:asn;visible:rules.source==="bgp";label:"Своя AS";placeholder:"65001"
            hint:"Номер локального процесса BGP на этом устройстве."
        }
        Para {
            visible:rules.source==="bgp"&&asn.value.trim()!==String(rules.pane.process.asn||0);small:true;color:Theme.amber
            text:rules.pane.process.asn?"У этого устройства другая AS. Проверьте номер.":"Сначала настройте соседство BGP с обменом IPv6."
        }
        Check {id:always;objectName:"o6Always";width:parent.width;visible:rules.source==="default";text:"Объявлять даже без пути"}
        Para {
            small:true;visible:always.visible&&always.checked;color:Theme.amber
            text:"При обрыве связи с провайдером соседи продолжат отправлять пакеты сюда."
        }
        Choice {
            id:type;width:parent.width;objectName:"o6ExternalType"
            model:["E1 · суммировать стоимость","E2 · сравнить выходы"]
        }
        Para {
            small:true
            text:type.currentIndex===0?"Пример. До выхода 6, дальше 20. Сосед сравнит сумму 26 с другими путями E1.":
                "Сначала сравнивается внешняя стоимость. Если у двух выходов она равна 20, победит ближайший."
        }
        RowLayout {
            width:parent.width;spacing:8
            ConfigField {id:metric;label:"Метрика";Layout.fillWidth:true;hint:"Внешняя стоимость от 0 до 16 777 214. Меньшее значение предпочтительнее."}
            ConfigField {id:tag;label:"Метка";Layout.fillWidth:true;placeholder:"Необязательно";hint:"Число от 0 до 4294967295. Помогает узнать источник в базе LSA и не влияет на стоимость."}
        }
    }
    Btn {
        objectName:"o6ApplySource";width:parent.width
        enabled:announce.checked||rules.saved
        primary:announce.checked;danger:!announce.checked&&rules.saved
        text:!announce.checked&&rules.saved?"Отозвать объявления":"Применить"
        onClicked:rules.apply()
    }
}
