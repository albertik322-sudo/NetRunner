import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    required property var panel
    property var ports:panel.dataMap.ports||[]
    property var labels:ports.map(p=>p.name+"    "+(p.ip||"без адреса"))
    property var state:panel.dataMap.nat||({})
    property var live:panel.live.nat||({})
    property var modes:["pat","tcp","udp","static","pool"]
    property string mode:modes[choice.currentIndex]||"pat"
    property bool publication:mode==="tcp"||mode==="udp"
    property var internal:ports[lan.currentIndex]||({})
    property var external:ports[wan.currentIndex]||({})
    property bool adding:!state.dynamic&&!state.rules?.length
    property bool table:panel.app.sample?.key==="12-home"||panel.app.study.part==="table"
    spacing:10
    RowLayout{
        width:parent.width
        Txt {text:"Правила NAT";strong:true;Layout.fillWidth:true}
        Btn {compact:true;text:adding?"Скрыть":"Добавить";symbol:adding?"caret-up":"plus";onClicked:pane.adding=!pane.adding}
    }
    RowLayout {
        width:parent.width;visible:!!pane.state.dynamic
        Para {text:pane.state.dynamic||"";Layout.fillWidth:true;muted:false}
        Btn {symbol:"trash";danger:true;compact:true;help:"Выключить исходящую трансляцию. Пул и ACL сохранятся.";onClicked:{
            if(panel.apply("nat",{mode:"dynamic",remove:true}))pane.adding=true
        }}
    }
    Repeater {
        model:pane.state.rules||[]
        delegate:RowLayout {
            required property var modelData
            width:parent.width
            Column {
                Layout.fillWidth:true;spacing:4
                Txt {text:modelData.mode==="static"?"Один к одному":modelData.mode.toUpperCase()+"  ·  DNAT";small:true;strong:true}
                Para {text:modelData.global+(modelData.external?":"+modelData.external:"")+" → "+modelData.local+(modelData.internal?":"+modelData.internal:"");mono:true;muted:false}
            }
            Btn {symbol:"trash";danger:true;compact:true;help:"Снять правило трансляции";onClicked:panel.apply("nat",Object.assign({remove:true},modelData))}
        }
    }
    Column {
        visible:pane.adding;spacing:9;width:parent.width
        Choice {id:choice;objectName:"natAction";model:["Общий адрес  ·  PAT","Проброс TCP  ·  DNAT","Проброс UDP  ·  DNAT","Один к одному  ·  NAT","Пул адресов  ·  SNAT"];width:parent.width
            currentIndex:panel.app.study.part==="publish"||pane.state.dynamic?1:0
            onActivated:advertised.value=pane.publication?pane.external.ip||"":""
        }
        Para {text:pane.publication?"Откройте один порт внутреннего сервера для обращений из внешней сети. Другие порты этого сервера не изменятся.":
            pane.mode==="pat"?"Все устройства внутренней подсети смогут выходить под адресом внешнего порта.":
            pane.mode==="pool"?"Укажите диапазон внешних адресов. У каждого узла будет свой адрес до истечения записи.":
            "Внешний и внутренний адреса будут заменять друг друга в обоих направлениях для всех служб."}
        Para {text:"Внутренняя сеть";strong:true;small:true}
        Choice {id:lan;objectName:"natInside";width:parent.width;model:pane.labels;currentIndex:Math.max(0,pane.ports.findIndex(p=>p.nat===1))}
        Para {text:"Внешняя сеть";strong:true;small:true}
        Choice {id:wan;objectName:"natOutside";width:parent.width;model:pane.labels
            currentIndex:{let i=pane.ports.findIndex(p=>p.nat===2);return i>=0?i:lan.currentIndex===0?1:0}
            onActivated:if(pane.publication)advertised.value=pane.external.ip||""
        }
        RowLayout{
            visible:pane.publication||pane.mode==="static";width:parent.width;spacing:8
            ConfigField {id:advertised;label:"Внешний IPv4";value:pane.publication?pane.external.ip||"":"";placeholder:"Свободный адрес";Layout.fillWidth:true;hint:"Сюда обращаются внешние клиенты"}
            ConfigField {id:exposed;label:"Порт";visible:pane.publication;value:pane.mode==="udp"?"53":"8080";Layout.preferredWidth:76;hint:"Номер порта, который укажут клиенты"}
        }
        RowLayout{
            visible:pane.publication||pane.mode==="static";width:parent.width;spacing:8
            ConfigField {id:local;label:"Внутренний IPv4";placeholder:"Адрес сервера";Layout.fillWidth:true;hint:"Укажите адрес получателя в локальной сети"}
            ConfigField {id:service;label:"Порт";visible:pane.publication;value:pane.mode==="udp"?"53":"80";Layout.preferredWidth:76;hint:"Порт службы на внутреннем сервере"}
        }
        RowLayout{
            visible:pane.mode==="pool";width:parent.width;spacing:8
            ConfigField {id:first;label:"Начало пула";Layout.fillWidth:true;placeholder:"198.51.100.10"}
            ConfigField {id:last;label:"Конец пула";Layout.fillWidth:true;placeholder:"198.51.100.20"}
        }
        Check {id:overload;text:"Разделять адреса по портам";visible:pane.mode==="pool"}
        Check {
            id:routed;objectName:"routedNat";visible:pane.mode==="pat"||pane.mode==="pool"
            text:"Другая сеть отправителей";width:parent.width
            checked:pane.panel.app.study.part==="indirect"
            help:"Если компьютеры за другим роутером, укажите их сеть. Порт входа останется прежним."
        }
        RowLayout {
            visible:routed.visible&&routed.checked;width:parent.width;spacing:9
            ConfigField {id:source;label:"Сеть отправителей";placeholder:"10.0.0.0";Layout.fillWidth:true}
            ConfigField {id:sourcePrefix;label:"Префикс";value:"24";Layout.preferredWidth:76}
        }
        Para {visible:routed.visible;text:"Программа создаст или подберёт ACL для "+(routed.checked?(sim.calculate(source.value,sourcePrefix.value).network||"указанной сети"):(sim.calculate(pane.internal.ip||"",pane.internal.prefix||24).network||"внутренней подсети"))+". Обе роли NAT назначатся сразу."}
        Para {visible:pane.publication&&local.value.length>0&&advertised.value.length>0;text:advertised.value+":"+exposed.value+" → "+local.value+":"+service.value;mono:true;muted:false}
        Btn {width:parent.width;text:"Добавить правило";symbol:"check";primary:true;objectName:"newNatRule"
            onClicked:{
                if(panel.apply("nat",{mode:pane.mode,inside:pane.internal.name,outside:pane.external.name,first:first.value,last:last.value,
                                      routed:routed.visible&&routed.checked,sourceNetwork:source.value,sourcePrefix:sourcePrefix.value,
                                      overload:overload.checked,local:local.value,global:advertised.value,internal:service.value,external:exposed.value}))
                    pane.adding=false
            }
        }
    }
    Rule {}
    RowLayout {
        width:parent.width
        Btn {text:"Таблица  ·  "+(pane.live.count||0);compact:true;symbol:pane.table?"caret-down":"caret-right";onClicked:pane.table=!pane.table;help:"Динамические записи и счётчики трансляций"}
        Item {Layout.fillWidth:true}
        Txt {small:true;text:"↑ "+(pane.live.out||0)+"    ↓ "+(pane.live.in||0);mono:true}
    }
    Column {
        width:parent.width;spacing:8;visible:pane.table
        Para {text:"Всего пакетов с заменой источника "+(pane.live.out||0)+", назначения "+(pane.live.in||0)+"."}
        Para {visible:!!pane.live.dropped;text:"Нет свободных адресов или портов. Потеряно пакетов "+(pane.live.dropped||0)+".";color:Theme.amber}
        Para {visible:!pane.live.count;text:"Отправьте ping или откройте сайт из внутренней сети, чтобы увидеть записи PAT."}
        Repeater {
            model:pane.table?pane.live.table||[]:[]
            delegate:Para {required property var modelData;mono:true;small:true;muted:false;text:modelData.protocol+"   "+modelData.source+" → "+modelData.global}
        }
        Para {visible:pane.live.count>48;text:"Все записи доступны по команде show ip nat translations."}
    }
}
