import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    objectName:"access6Pane"
    required property var panel
    readonly property var app:panel.app
    property int page:0
    property string selected:""
    readonly property var setup:{let rev=app.revision;return sim.access6Info(panel.uid,selected,{})}
    readonly property bool empty:!setup.name
    readonly property var lines:setup.entries||[]
    property var counters:({})
    property var editing:({})
    property int shown:24
    property bool drop:false
    spacing:9
    function refresh(){
        if(!empty)counters=sim.access6Info(panel.uid,setup.name,{})
    }
    function open(index){
        page=index;shown=24;drop=false;refresh()
        app.revealInspector()
    }
    function save(edit,data){
        let command=Object.assign({op:"ipv6",action:"filter",edit:edit,name:setup.name},data||{})
        if(!sim.configure(panel.uid,command))return false
        if(edit==="create")selected=command.name.toUpperCase()
        if(edit==="drop")selected=""
        open(edit==="bind"?1:0)
        app.message(edit==="bind"?(command.remove?"Привязка снята":"Список применён"):edit==="clear"?"Счётчики обнулены":"Список IPv6 сохранён")
        return true
    }
    Timer {interval:660;running:pane.visible&&!pane.empty&&pane.page===0;repeat:true;onTriggered:pane.refresh()}
    RowLayout {
        width:parent.width;spacing:5;visible:!pane.empty&&pane.page<3
        Choice {objectName:"acl6Lists";Layout.fillWidth:true;model:pane.setup.names||[]
            currentIndex:Math.max(0,model.indexOf(pane.setup.name));help:"Именованные списки IPv6 на этом маршрутизаторе."
            onActivated:{pane.selected=currentText;pane.open(0)}}
        Btn {symbol:"plus";help:"Создать список доступа IPv6";onClicked:pane.open(3)}
    }
    SectionTabs {
        visible:!pane.empty&&pane.page<3
        names:["Правила","Порты","Проба"];prefix:"acl6Tab";activeIndex:pane.page
        hints:["Порядок проверки и счётчики","Где и в каком направлении проверяются пакеты","Проверить поля пакета без отправки по сети"]
        onPicked:index=>pane.open(index)
    }
    Loader {
        width:parent.width
        sourceComponent:pane.empty||pane.page===3?create:[rules,bindings,probe,create,editor][pane.page]
    }
    Component {
        id:create
        Column {
            spacing:9
            Para {text:"Правила проверяются сверху вниз. Первое совпадение решает судьбу пакета. До привязки к порту список не влияет на трафик."}
            ConfigField {id:name;label:"Имя списка IPv6";value:pane.empty?"GUEST6":"";placeholder:"Например, OFFICE6";hint:"До 64 знаков. Используйте латинские буквы и цифры, дефис, точку или подчёркивание."}
            RowLayout {
                width:parent.width
                Btn {visible:!pane.empty;text:"Назад";onClicked:pane.open(0)}
                Btn {primary:true;objectName:"acl6Create";text:"Создать список";Layout.fillWidth:true;onClicked:pane.save("create",{name:name.value.trim()})}
            }
        }
    }
    Component {
        id:rules
        Column {
            spacing:9
            RowLayout {
                width:parent.width
                Btn {text:"Добавить правило";primary:true;symbol:"plus";Layout.fillWidth:true;objectName:"acl6Add";onClicked:{pane.editing={};pane.open(4)}}
                Btn {symbol:"arrow-counter-clockwise";help:"Обнулить счётчики списка";onClicked:pane.save("clear")}
            }
            Para {
                visible:!pane.lines.length;small:true
                text:"Список пуст. Для начала разрешите нужные пакеты. После добавления первого правила остальные пакеты будут запрещены, кроме NS и NA."
            }
            Repeater {
                model:pane.lines.slice(0,pane.shown)
                delegate:Column {
                    id:row
                    required property var modelData
                    required property int index
                    width:parent.width;spacing:4
                    RowLayout {
                        width:parent.width
                        Txt {text:row.modelData.sequence;strong:true}
                        Txt {visible:!row.modelData.remark;text:row.modelData.permit?"Пропустить":"Запретить";small:true;color:row.modelData.permit?Theme.green:Theme.red}
                        Item {Layout.fillWidth:true}
                        Txt {visible:!row.modelData.remark;text:String(pane.counters.entries?.[row.index]?.hits||0);small:true;strong:true}
                        Btn {text:"Изменить";compact:true;outline:true;objectName:"acl6Line"+row.modelData.sequence;help:"Исправить строку или удалить её";onClicked:{pane.editing=row.modelData;pane.open(4)}}
                    }
                    Para {text:row.modelData.text;mono:true;small:true;muted:false}
                }
            }
            Btn {visible:pane.lines.length>pane.shown;compact:true;outline:true;text:"Дальше";onClicked:pane.shown+=24}
            Para {visible:pane.lines.some(e=>!e.remark);text:"Если совпадений нет";small:true;strong:true}
            Para {visible:pane.lines.some(e=>!e.remark);text:"NS и NA разрешены    "+(pane.counters.discovery||0)+"\nОстальное запрещено    "+(pane.counters.implicit||0);small:true}
            Para {visible:pane.lines.some(e=>e.text==="deny ipv6 any any"||e.text==="deny ipv6 any any log");text:"Явный запрет для всех сработает до автоматического разрешения NS и NA. Соседи могут перестать находить друг друга.";color:Theme.amber;small:true}
            Para {visible:pane.drop;small:true;text:"Привязки списка к портам тоже будут удалены."}
            RowLayout {
                width:parent.width
                Btn {text:pane.drop?"Удалить":"Удалить список";compact:true;outline:true;danger:true;onClicked:{if(pane.drop)pane.save("drop");else pane.drop=true}}
                Btn {visible:pane.drop;text:"Отмена";compact:true;onClicked:pane.drop=false}
            }
        }
    }
    Component {
        id:bindings
        Column {
            id:binding
            spacing:9
            property bool confirm:false
            readonly property var ports:pane.setup.ports||[]
            readonly property var port:ports[pick.currentIndex]||({})
            readonly property bool inbound:direction.currentIndex===0
            readonly property string current:(inbound?port["in"]:port.out)||""
            readonly property bool applied:current===pane.setup.name
            Choice {id:pick;objectName:"acl6Port";width:parent.width;model:binding.ports.map(p=>p.port);currentIndex:Math.max(0,model.indexOf(pane.app.desiredPort));onActivated:binding.confirm=false}
            Choice {id:direction;objectName:"acl6Dir";width:parent.width;model:["Входящие пакеты  ·  in","Исходящие пакеты  ·  out"];onActivated:binding.confirm=false}
            Para {small:true;text:binding.inbound?"Проверяются входящие пакеты, включая обращения к самому маршрутизатору.":"Проверяются пакеты, которые маршрутизатор пересылает из других сетей. Собственные сообщения маршрутизатора проходят отдельно."}
            Para {visible:!binding.port.enabled;small:true;text:"На этом порту пока не включён IPv6.";color:Theme.amber}
            Para {small:true;strong:true;text:binding.current?"Применён список  "+binding.current:"Здесь пока нет списка"}
            Btn {objectName:"acl6Bind";text:binding.applied?"Снять с порта":binding.confirm?"Заменить "+binding.current:"Применить к порту";primary:!binding.applied;danger:binding.applied;width:parent.width
                onClicked:{
                    if(binding.current&&!binding.applied&&!binding.confirm){binding.confirm=true;return}
                    pane.save("bind",{index:binding.port.index,"in":binding.inbound,remove:binding.applied})
                    binding.confirm=false
                }}
            Repeater {
                model:binding.ports.filter(p=>p["in"]===pane.setup.name||p.out===pane.setup.name)
                delegate:Para {required property var modelData;text:modelData.port+"   "+(modelData["in"]===pane.setup.name?"in  ":"")+(modelData.out===pane.setup.name?"out":"");small:true}
            }
        }
    }
    Component {
        id:editor
        Column {
            id:form
            spacing:9
            property bool manual:!!pane.editing.sequence
            readonly property string proto:["tcp","udp","icmp","ospf","ipv6"][protocol.currentIndex]||"ipv6"
            readonly property string autoLine:(action.currentIndex===0?"permit ":"deny ")+proto+" "+address(src.value)+" "+address(dst.value)+
                (port.visible&&port.value.trim()?" eq "+port.value.trim():"")+(icmp.visible&&icmp.currentIndex>0?" "+icmp.currentText:"")+(journal.checked?" log":"")
            function address(s){
                let a=s.trim()
                return !a||a==="any"?"any":a.includes("/")||a.startsWith("host ")?a:"host "+a
            }
            function apply(){
                let n=sequence.value.trim()
                let rule=manual?line.value.trim():autoLine
                if(!rule){pane.app.message("Введите правило IPv6.",true);return}
                pane.save(pane.editing.sequence?"replace":"add",{line:(n?n+" ":"")+rule})
            }
            RowLayout {
                width:parent.width
                Btn {text:"Правила";symbol:"arrow-left";compact:true;onClicked:pane.open(0)}
                Txt {text:pane.editing.sequence?"Изменить строку":"Новая строка";strong:true}
            }
            ConfigField {id:sequence;label:"Порядковый номер";readOnly:!!pane.editing.sequence;value:String(pane.editing.sequence||"");placeholder:"В конец списка";hint:"Сначала выполняются правила с меньшим номером. Например, 5 ставит строку перед 10."}
            Check {visible:!pane.editing.sequence;text:"Ввести команду вручную";checked:form.manual;onClicked:{if(checked)line.value=form.autoLine;form.manual=checked}}
            Column {
                width:parent.width;spacing:9;visible:!form.manual
                RowLayout {
                    width:parent.width
                    Choice {id:action;model:["Разрешить","Запретить"];Layout.fillWidth:true;Layout.preferredWidth:135}
                    Choice {id:protocol;model:["TCP","UDP","ICMPv6","OSPFv3","Весь IPv6"];Layout.fillWidth:true;Layout.preferredWidth:110}
                }
                ConfigField {id:src;label:"Отправитель";placeholder:"Любой адрес";hint:"Можно задать узел 2001:db8:20::8 или префикс 2001:db8:20::/64."}
                ConfigField {id:dst;label:"Получатель";placeholder:"Любой адрес";hint:"Оставьте пустым для любого получателя или задайте адрес узла или сети."}
                ConfigField {id:port;visible:form.proto==="tcp"||form.proto==="udp";label:"Порт получателя";placeholder:"Любой порт";hint:"Например, 443 для HTTPS или 53 для DNS. Диапазон задаётся вручную через range."}
                Choice {id:icmp;visible:form.proto==="icmp";width:parent.width;model:["Любой тип ICMPv6","echo-request","echo-reply","packet-too-big","unreachable","time-exceeded","router-solicitation","router-advertisement","nd-ns","nd-na"]}
                Check {id:journal;text:"Записывать в журнал";help:"Счётчик растёт при каждом совпадении. В журнале отображается до одной записи в секунду на правило."}
                Para {text:form.autoLine;mono:true;small:true;muted:false}
            }
            ConfigField {id:line;visible:form.manual;label:"Правило без номера";value:pane.editing.text||"";hint:"В терминале введите ipv6 access-list ? для подсказки по формату."}
            Para {visible:!pane.lines.length;small:true;color:Theme.amber;text:"Остальной трафик будет запрещён, кроме NS и NA. Если нужен только один запрет, добавьте после него permit ipv6 any any."}
            RowLayout {
                width:parent.width
                Btn {objectName:"acl6RuleSave";text:pane.editing.sequence?"Сохранить":"Добавить";symbol:"check";primary:true;Layout.fillWidth:true;onClicked:form.apply()}
                Btn {visible:!!pane.editing.sequence;text:"Удалить";danger:true;onClicked:pane.save("delete",{sequence:pane.editing.sequence})}
            }
        }
    }
    Component {
        id:probe
        Column {
            id:sample
            spacing:9
            property var result:({})
            readonly property bool transport:protocol.currentIndex<2
            function check(){
                result=sim.access6Info(pane.panel.uid,pane.setup.name,{
                    src:src.value.trim(),dst:dst.value.trim(),next:[6,17,58,89][protocol.currentIndex],
                    sport:transport?from.value:0,dport:transport?to.value:0,ack:ack.checked,
                    type:icmpType.visible?icmpType.value:0,code:code.visible?code.value:0,dscp:dscp.value,label:flow.value})
                revealResult.restart()
            }
            Timer {id:revealResult;interval:45;onTriggered:pane.app.revealGoal(resultLine)}
            Para {small:true;text:"Проверяется только выбранный список. Маршруты и состояние соединения не учитываются. Счётчики останутся без изменений."}
            Choice {id:protocol;model:["TCP","UDP","ICMPv6","OSPFv3"];width:parent.width;onActivated:sample.result={}}
            ConfigField {id:src;label:"IPv6 отправителя";value:"2001:db8:20::200";onValueChanged:sample.result={}}
            ConfigField {id:dst;label:"IPv6 получателя";value:"2001:db8:40::5";onValueChanged:sample.result={}}
            RowLayout {
                visible:sample.transport;width:parent.width
                ConfigField {id:from;label:"От порта";value:"50000";Layout.fillWidth:true;onValueChanged:sample.result={}}
                ConfigField {id:to;label:"К порту";value:"80";Layout.fillWidth:true;onValueChanged:sample.result={}}
            }
            Check {id:ack;text:"Флаг TCP ACK";visible:protocol.currentIndex===0;onClicked:sample.result={}}
            RowLayout {
                visible:protocol.currentIndex===2;width:parent.width
                ConfigField {id:icmpType;label:"Тип ICMPv6";value:"128";Layout.fillWidth:true;onValueChanged:sample.result={}}
                ConfigField {id:code;label:"Код";value:"0";Layout.fillWidth:true;onValueChanged:sample.result={}}
            }
            RowLayout {
                width:parent.width
                ConfigField {id:dscp;label:"DSCP";value:"0";Layout.fillWidth:true;onValueChanged:sample.result={}}
                ConfigField {id:flow;label:"Метка потока";value:"0";Layout.fillWidth:true;onValueChanged:sample.result={}}
            }
            Btn {objectName:"acl6Test";text:"Проверить поля";primary:true;width:parent.width;onClicked:sample.check()}
            Para {id:resultLine;objectName:"acl6Verdict";visible:!!text;strong:true;color:sample.result.permit?Theme.green:Theme.red
                text:sample.result.error||(!sample.result.reason?"":(sample.result.permit?"Пройдёт":"Не пройдёт")+"    ·    "+sample.result.reason)}
        }
    }
    function follow(){
        if(!panel||!app)return
        open(pane.app.study.part==="probe"?2:pane.app.study.part==="bind"?1:0)
    }
    Connections {target:pane.app.study;function onPointerChanged(){if(pane.app.study.pointer?.id===pane.panel.uid&&pane.app.protocolPage==="acl6")Qt.callLater(pane.follow)}}
    Component.onCompleted:follow()
}
