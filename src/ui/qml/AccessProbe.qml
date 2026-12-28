import QtQuick
import QtQuick.Layouts
Column {
    id:form
    required property var pane
    property var samples:[
        ["Эхо-запрос  ·  ping","icmp","echo"],["Эхо-ответ","icmp","echo-reply"],
        ["Сайт  ·  TCP 80","tcp","80"],["Защищённый сайт  ·  TCP 443","tcp","443"],
        ["Запрос DNS  ·  UDP 53","udp","53"],["TCP","tcp",""],["UDP","udp",""],["OSPF","ospf",""],["EIGRP","eigrp",""],["GRE","gre",""]
    ]
    property var sample:samples[choose.currentIndex]||samples[0]
    property var answer:{
        let t=pane.panel.app.revision
        if(!visible||!pane.setup.name)return {}
        return sim.accessInfo(pane.panel.uid,pane.setup.name,{mode:"probe",source:sender.value,destination:receiver.value,
            protocol:sample[1],icmp:sample[2],sport:sport.value,dport:dport.value,dscp:dscp.value,ack:reply.checked})
    }
    spacing:9
    Component.onCompleted:{
        let hosts=pane.hosts
        sender.value=hosts[0]?.ip||""
        receiver.value=hosts[1]?.ip||""
    }
    Para {text:"Проверьте, как список обработает один пакет. Проба не отправляет трафик и не меняет счётчики.";small:true}
    Choice {id:choose;objectName:"aclProbeKind";width:parent.width;model:form.samples.map(s=>s[0])
        onCurrentIndexChanged:if(currentIndex>=0&&dport){dport.value=form.samples[currentIndex][2];reply.checked=false}}
    RowLayout {
        width:parent.width
        Column {
            Layout.fillWidth:true;Layout.preferredWidth:180;spacing:8
            EndpointField {id:sender;label:"Отправитель"}
            EndpointField {id:receiver;label:"Получатель"}
        }
        Btn {compact:true;symbol:"arrows-left-right";help:"Поменять адреса и порты местами";onClicked:{
            let a=sender.value;sender.value=receiver.value;receiver.value=a
            if(sport.visible){a=dport.value;dport.value=sport.value;sport.value=a;if(form.sample[1]==="tcp")reply.checked=!reply.checked}
            else if(choose.currentIndex<2)choose.currentIndex=1-choose.currentIndex
        }}
    }
    RowLayout {
        width:parent.width;visible:["tcp","udp"].includes(form.sample[1])
        ConfigField {id:sport;Layout.fillWidth:true;label:"Из порта";value:"50000"}
        ConfigField {id:dport;Layout.fillWidth:true;label:"В порт";value:"80"}
    }
    Check {id:reply;visible:form.sample[1]==="tcp";text:"Установлен флаг ACK";help:"При снятой отметке проверяется начало соединения с флагом SYN."}
    ConfigField {id:dscp;visible:!!form.pane.setup.extended;label:"DSCP пакета";placeholder:"0";hint:"Например, EF или 46 для голосового трафика. При пустом поле используется 0."}
    Rectangle {
        objectName:"aclResult";width:parent.width;height:verdict.implicitHeight+20;radius:5
        readonly property string label:form.answer.error?"Проверьте поля":form.answer.permit?"Пройдёт":"Будет отклонён"
        color:form.answer.error?Theme.desk:form.answer.permit?Theme.success:Theme.tint
        Column {
            id:verdict;x:11;y:10;width:parent.width-22;spacing:4
            Txt {strong:true;text:parent.parent.label;color:form.answer.error?Theme.sub:form.answer.permit?Theme.green:Theme.red}
            Para {text:form.answer.error||(form.answer.sequence?"Правило "+form.answer.sequence+"   ·   "+form.answer.text:form.answer.empty?"Список пуст. На порту фильтрации пока нет.":"Ни одно правило не подошло. Действует неявный запрет.");muted:false;small:true}
        }
    }
    Btn {visible:!!form.answer.sequence;compact:true;symbol:"pencil-simple";text:"Открыть правило "+(form.answer.sequence||"");onClicked:pane.edit(pane.setup.entries.find(e=>e.sequence===form.answer.sequence))}
    Para {small:true;text:pane.setup.bound?.length?"Проверяется только этот ACL. Для проверки всего пути запустите реальный обмен на схеме.":"Этот список ещё не привязан к порту. Чтобы начать фильтрацию, откройте «Порты»."}
}
