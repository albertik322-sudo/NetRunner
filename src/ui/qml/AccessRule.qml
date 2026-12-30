import QtQuick
import QtQuick.Layouts
Column {
    id:form
    required property var pane
    readonly property var draft:pane.editing||({})
    readonly property bool extended:!!pane.setup.extended
    readonly property var protocols:["ip","tcp","udp","icmp","gre","ospf","eigrp"]
    readonly property var kinds:["","echo","echo-reply","unreachable","time-exceeded","redirect"]
    readonly property string proto:protocols[protocol.currentIndex]||customProto.value
    readonly property string icmp:kinds[type.currentIndex]??customType.value
    readonly property bool transport:extended&&(proto==="tcp"||proto==="udp")
    property bool details:false
    property bool deleting:false
    spacing:9

    Component.onCompleted:{
        let d=draft
        action.currentIndex=d.permit===false?1:d.remark?2:0
        source.value=d.source||"";destination.value=d.destination||""
        let p=d.protocol||"ip",i=protocols.indexOf(p)
        customProto.value=i<0?p:""
        protocol.currentIndex=i<0?protocols.length:i
        let t=kinds.indexOf(d.icmp||"")
        customType.value=t<0?d.icmp:""
        type.currentIndex=t<0?kinds.length:t
        code.value=d.code||"";dscp.value=d.dscp||""
        fromPort.fill(d,"sport");toPort.fill(d,"dport")
        established.checked=!!d.established;logIt.checked=!!d.log
        order.value=d.sequence?String(d.sequence):""
        details=!!(d.log||d.established||d.sportOp||d.code||d.dscp)
        note.value=d.remark||""
    }
    function commit(){
        let isNote=action.currentIndex===2
        if(isNote&&!note.value.trim()){pane.panel.app.message("Введите комментарий.",true);return}
        let v={action:"save",sequence:draft.sequence||0,before:draft.text||"",order:order.value,remark:isNote?note.value:"",
               source:source.value,destination:destination.value,permit:action.currentIndex===0,protocol:proto,
               dportOp:toPort.op,dport:toPort.first,dportEnd:toPort.last,sportOp:fromPort.op,sport:fromPort.first,sportEnd:fromPort.last,
               established:established.checked,dscp:dscp.value,icmp:icmp,code:code.value,log:logIt.checked,otherwise:rest.visible&&rest.checked}
        if(pane.change(v))pane.open(0)
    }
    RowLayout {
        width:parent.width
        Btn {symbol:"arrow-left";compact:true;text:"К списку";onClicked:pane.open(0)}
        Item {Layout.fillWidth:true}
        Txt {strong:true;text:form.draft.sequence?"Правило "+form.draft.sequence:"Новое правило"}
    }
    Choice {id:action;width:parent.width;objectName:"aclVerdict";model:["Разрешить  ·  permit","Запретить  ·  deny","Комментарий  ·  remark"]}
    ConfigField {id:note;visible:action.currentIndex===2;label:"Что делает правило";placeholder:"Комментарий к настройке"}
    Column {
        visible:action.currentIndex!==2;width:parent.width;spacing:9
        Choice {id:protocol;visible:form.extended;width:parent.width;objectName:"aclProtocol";model:["Весь IPv4","TCP","UDP","ICMP","GRE","OSPF","EIGRP","Другой номер протокола"]}
        ConfigField {id:customProto;visible:protocol.visible&&protocol.currentIndex===form.protocols.length;label:"Номер протокола";hint:"Поле Protocol в заголовке IPv4, от 1 до 255."}
        EndpointField {id:source;network:true;label:"Отправитель"}
        EndpointField {id:destination;network:true;visible:form.extended;label:"Получатель"}
        Choice {
            id:type;visible:form.extended&&form.proto==="icmp";width:parent.width
            model:["Любой тип ICMP","Эхо-запрос  ·  8","Эхо-ответ  ·  0","Адрес недоступен  ·  3","Время истекло  ·  11","Перенаправление  ·  5","Указать номер типа"]
        }
        ConfigField {id:customType;visible:type.visible&&type.currentIndex===form.kinds.length;label:"Тип ICMP";hint:"Номер от 0 до 255"}
        PortCondition {id:toPort;visible:form.transport;label:"Порт назначения"}
        Check {
            id:rest;width:parent.width
            visible:!form.pane.exam&&!form.pane.setup.entries?.length&&action.currentIndex===1
            text:"Разрешить остальные пакеты"
            help:"Следом добавится правило permit для остальных адресов. Если оставить флажок снятым, их заблокирует неявный запрет."
        }
        Para {visible:rest.visible&&!rest.checked;small:true;color:Theme.amber;text:"Один запрет без разрешающих правил закроет весь IPv4-трафик на этом направлении."}
    }
    Btn {compact:true;text:"Дополнительно";symbol:form.details?"caret-down":"caret-right";onClicked:form.details=!form.details}
    Column {
        visible:form.details;width:parent.width;spacing:7
        ConfigField {id:order;label:"Номер строки";placeholder:"В конец списка";hint:"Правила проверяются по возрастанию номеров. Чтобы вставить правило между 10 и 20, укажите 15."}
        PortCondition {id:fromPort;visible:form.transport;label:"Порт отправителя"}
        Check {id:established;width:parent.width;visible:form.proto==="tcp";text:"Только TCP с ACK или RST";help:"Так работает established в ACL. Оно проверяет флаг в сегменте и не хранит состояние соединения."}
        ConfigField {id:code;visible:type.visible&&type.currentIndex>0;label:"Код ICMP";placeholder:"Любой код";hint:"От 0 до 255. Например, код 3 у сообщения недоступности означает недоступный порт."}
        ConfigField {id:dscp;visible:form.extended&&action.currentIndex!==2;label:"Метка DSCP";placeholder:"Любая";hint:"Сравнить метку пакета. Введите число от 0 до 63, EF для голоса, AF41 для видео или precedence 5 для всей группы 40–47."}
        Check {id:logIt;visible:action.currentIndex!==2;width:parent.width;text:"Отмечать в журнале";help:"Писать в CLI и на сервер Syslog, если он задан. Не чаще одного сообщения за пять секунд на правило."}
    }
    Btn {primary:true;objectName:"saveAclRule";width:parent.width;symbol:"check";text:form.draft.sequence?"Сохранить":"Добавить";onClicked:form.commit()}
    Btn {visible:!!form.draft.sequence&&!form.deleting;text:"Удалить строку";danger:true;symbol:"trash";compact:true;onClicked:form.deleting=true}
    Column {
        visible:form.deleting;width:parent.width;spacing:7
        Para {text:"Удалить правило "+form.draft.sequence+"?"+(form.pane.setup.filters===1&&!form.draft.remark?" Без правил список будет пропускать все пакеты.":"")}
        RowLayout{
            Btn {danger:true;outline:true;text:"Удалить";onClicked:if(pane.change({action:"delete",sequence:form.draft.sequence,before:form.draft.text}))pane.open(0)}
            Btn {text:"Отмена";onClicked:form.deleting=false}
        }
    }
}
