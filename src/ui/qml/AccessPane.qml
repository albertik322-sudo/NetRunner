import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    objectName:"accessPane"
    required property var panel
    readonly property bool exam:Theme.examMode||panel.app.exam
    property string selected:""
    readonly property var setup:{let rev=panel.app.revision;return sim.accessInfo(panel.uid,selected,{})}
    readonly property var hosts:exam?[]:sim.devices.filter(d=>d.ip&&d.power)
    readonly property bool empty:!setup.name
    readonly property var lines:setup.entries||[]
    property int page:0
    property int shown:24
    property bool confirmDelete:false
    property bool expanded:false
    property bool aware:false
    property var editing:({})
    property var counters:({})
    spacing:10

    function refresh(){
        if(setup.name)counters=sim.accessInfo(panel.uid,setup.name,{mode:"counters"})
    }
    function open(index){
        page=index;shown=24;confirmDelete=false;expanded=false;refresh()
        panel.app.revealInspector()
    }
    function create(){
        name.value=(setup.names||[]).includes("OFFICE")?"":"OFFICE"
        kind.currentIndex=0;example.checked=false
        source.value=hosts[0]?.ip||"";target.value=hosts[1]?.ip||""
        open(3)
    }
    function edit(entry){
        editing=entry||{}
        open(4)
    }
    function change(values){
        if(!values.name)values.name=setup.name
        values.aware=aware
        if(!panel.apply("acl",values))return false
        refresh()
        return true
    }
    function shift(entry,step){
        change({action:"move",sequence:entry.sequence,before:entry.text,step:step})
    }
    function describe(entry){
        if(entry.remark)return entry.remark
        let host=entry.source||"Любой адрес"
        let target=entry.destination||"любой"
        if(!setup.extended)return host
        function range(op,a,b){
            return op===0?"":op===4?"  ["+a+"–"+b+"]":"  ["+["",""," > "," < ",""," ≠ "][op]+a+"]"
        }
        let via=host+range(entry.sportOp,entry.sport,entry.sportEnd)+" → "+target+range(entry.dportOp,entry.dport,entry.dportEnd)
        let extra=({"echo":"Эхо-запрос","echo-reply":"Эхо-ответ","unreachable":"Адрес недоступен","time-exceeded":"Время истекло","redirect":"Перенаправление"})[entry.icmp]||entry.icmp
        return via+(extra?"\n"+extra+(entry.code?"   ·   код "+entry.code:""):"")+(entry.established?"   ·   ACK или RST":"")+(entry.dscp?"   ·   "+(entry.dscp.startsWith("precedence ")?entry.dscp:"DSCP "+entry.dscp.toUpperCase()):"")
    }
    Component.onCompleted:{
        selected=panel.app.desiredAcl
        panel.app.desiredAcl=""
        if(empty){create();return}
        const part=panel.app.study.part
        open(part==="probe"?2:part==="bind"?1:0)
    }
    Timer {running:pane.visible&&!pane.empty&&pane.page===0;interval:600;repeat:true;onTriggered:pane.refresh()}

    RowLayout {
        width:parent.width;spacing:5
        visible:pane.page!==3&&!pane.empty&&pane.page!==4
        Choice {id:lists;objectName:"aclLists";Layout.fillWidth:true;model:pane.setup.names||[]
            currentIndex:Math.max(0,model.indexOf(pane.setup.name));help:"Выберите список доступа на этом маршрутизаторе."
            onActivated:{pane.selected=currentText;pane.aware=false;pane.open(0)}}
        Btn {symbol:"plus";help:"Создать ещё один список доступа";onClicked:pane.create()}
    }
    SectionTabs {
        visible:pane.page<3&&!pane.empty
        prefix:"aclTab";names:["Правила","Порты","Проба"]
        hints:["Порядок проверок и число совпадений","Выбрать порт и направление фильтрации","Проверить пакет без отправки по схеме"]
        activeIndex:pane.page
        onPicked:index=>pane.open(index)
    }
    Check {visible:!!pane.setup.nat&&pane.page!==3;width:parent.width;text:"Разрешить правку списка NAT";checked:pane.aware;onClicked:pane.aware=checked
        help:"Этот ACL одновременно выбирает источники для NAT. Изменения повлияют на новые трансляции."}
    Column {
        visible:pane.page===3||pane.empty
        width:parent.width;spacing:9
        Para {visible:!pane.exam;text:"ACL решает, какие пакеты пройдут через маршрутизатор. Сначала составьте правила, затем проверьте их и примените к порту."}
        ConfigField {id:name;label:"Имя или номер ACL";hint:"Для начала укажите короткое имя без пробелов. Расширенным спискам подходят номера 100–199 и 2000–2699."}
        Choice {id:kind;width:parent.width;model:["Расширенный  ·  адреса и протокол","Стандартный  ·  отправитель"]}
        Check {id:example;visible:!pane.exam&&kind.currentIndex===0;objectName:"exampleAcl";width:parent.width;text:"Пример с запретом ping";help:"Создать две строки. Первая блокирует эхо-запрос в одном направлении, вторая разрешает остальной IPv4-трафик."}
        Column {
            width:parent.width;visible:example.visible&&example.checked;spacing:7
            EndpointField {id:source;label:"Отправитель"}
            EndpointField {id:target;label:"Получатель"}
            Para {text:"Эхо-запросы от этого отправителя к получателю будут отклонены. Остальные пакеты IPv4 будут разрешены.";small:true}
        }
        RowLayout {
            width:parent.width
            Btn {objectName:"createAcl";primary:true;Layout.fillWidth:true;text:example.checked&&example.visible?"Создать два правила":"Создать список";enabled:!!name.value.trim()
                onClicked:{
                    let key=name.value.trim()
                    if(pane.change({action:"create",name:key,extended:kind.currentIndex===0,echo:example.checked&&example.visible,source:source.value,destination:target.value})){
                        pane.selected=key;pane.aware=false;pane.open(0)
                    }
                }}
            Btn {text:"Отмена";visible:!pane.empty;onClicked:pane.open(0)}
        }
        Para {visible:!pane.exam;small:true;text:"Пока список не назначен порту, правила не будут влиять на передачу пакетов."}
    }
    Column {
        visible:pane.page===0&&!pane.empty
        width:parent.width;spacing:9
        Para {small:true;text:pane.setup.bound?.length?pane.setup.bound.join("    "):"Список не применяется к портам."+(pane.setup.nat?" Он выбирает адреса для NAT.":pane.exam?"":" Привяжите его во вкладке «Порты».")}
        RowLayout {
            width:parent.width
            Btn {text:"Добавить правило";objectName:"newAclRule";symbol:"plus";compact:true;outline:true;enabled:!pane.setup.nat||pane.aware;onClicked:pane.edit(null)}
            Item {Layout.fillWidth:true}
            Btn {compact:true;symbol:"arrow-counter-clockwise";help:"Обнулить счётчики совпадений";onClicked:{if(sim.configure(panel.uid,{op:"protocol",kind:"acl",name:pane.setup.name,action:"clear"}))pane.refresh()}}
        }
        Para {visible:!pane.setup.filters;text:"Пустой список пропускает пакеты. После первого правила в конце появится неявный запрет."}
        Repeater {
            model:pane.page===0?pane.lines.slice(0,pane.shown):[]
            delegate:Column {
                id:entry
                required property int index
                required property var modelData
                readonly property bool edit:!pane.setup.nat||pane.aware
                width:parent.width;spacing:4
                Rule {}
                RowLayout {
                    width:parent.width;spacing:3
                    Txt {text:entry.modelData.sequence;small:true;mono:true;muted:true;Layout.minimumWidth:18}
                    Txt {text:entry.modelData.remark?"Заметка":entry.modelData.permit?"Разрешить":"Запретить";small:true;strong:true;color:entry.modelData.remark?Theme.sub:entry.modelData.permit?Theme.green:Theme.red}
                    Txt {text:entry.modelData.remark?"":entry.modelData.protocol.toUpperCase();small:true;mono:true;Layout.fillWidth:true}
                    Btn {compact:true;symbol:"caret-up";enabled:entry.index>0&&entry.edit;help:"Проверять раньше";onClicked:pane.shift(entry.modelData,-1)}
                    Btn {compact:true;symbol:"caret-down";enabled:entry.index<pane.lines.length-1&&entry.edit;help:"Проверять позже";onClicked:pane.shift(entry.modelData,1)}
                    Btn {compact:true;symbol:"pencil-simple";enabled:entry.edit;objectName:"editAcl"+entry.index;help:entry.modelData.text;onClicked:pane.edit(entry.modelData)}
                }
                Para {text:pane.describe(entry.modelData);muted:false}
                Para {small:true;visible:!!entry.modelData.shadow;text:"Не сработает. Выше уже подходит правило "+entry.modelData.shadow+".";color:Theme.amber}
                Para {small:true;visible:!entry.modelData.remark;text:"Совпадений   "+(pane.counters.hits?.[entry.index]||0)+(entry.modelData.log?"    ·    Журнал включён":"")}
            }
        }
        Btn {visible:pane.lines.length>pane.shown;compact:true;text:"Следующие правила";onClicked:pane.shown+=24}
        Rule {}
        Para {small:true;visible:!!pane.setup.filters;text:"Неявный запрет   "+(pane.counters.implicitHits||0)+"\nЕсли не подошло ни одно правило, пакет будет отброшен."}
        Btn {compact:true;symbol:pane.expanded?"caret-down":"caret-right";text:"Команды и параметры";onClicked:pane.expanded=!pane.expanded}
        Column {
            width:parent.width;visible:pane.expanded;spacing:8
            Para {mono:true;small:true;define:false;text:"ip access-list "+(pane.setup.extended?"extended ":"standard ")+(pane.setup.name||"")+"\n"+pane.lines.slice(0,pane.shown).map(l=>l.sequence+" "+l.text).join("\n")}
            Btn {visible:!pane.confirmDelete;compact:true;symbol:"trash";danger:true;text:"Удалить список";onClicked:pane.confirmDelete=true}
            Para {visible:pane.confirmDelete;text:"Удалить ACL "+(pane.setup.name||"")+" вместе со всеми правилами?"}
            RowLayout {
                visible:pane.confirmDelete
                Btn {text:"Удалить";danger:true;outline:true;onClicked:if(pane.change({action:"remove"})){pane.selected="";if(pane.empty)pane.create();else pane.open(0)}}
                Btn {text:"Отмена";onClicked:pane.confirmDelete=false}
            }
        }
    }
    Loader {
        width:parent.width;active:pane.page===1&&!pane.empty
        sourceComponent:Component {
            Column {
                id:binding
                property var ports:pane.setup.ports||[]
                property var port:ports[pick.currentIndex]||({})
                property string direction:directionPick.currentIndex?"out":"in"
                property string current:port[direction]||""
                property bool applied:current===pane.setup.name
                property bool confirm:false
                spacing:9
                readonly property string suggested:pane.exam?"":pane.setup.suggested||""
                function select(n){pick.currentIndex=Math.max(0,ports.findIndex(p=>p.name===n));confirm=false}
                Component.onCompleted:{
                    let selected=ports.find(p=>p.name===panel.app.desiredPort)
                    let bound=ports.find(p=>p.in===pane.setup.name||p.out===pane.setup.name)
                    let name=selected?.ip?selected.name:bound?.name||suggested||ports.find(p=>p.ip)?.name||selected?.name||""
                    select(name)
                    if(bound&&bound.name===name&&bound.in!==pane.setup.name)directionPick.currentIndex=1
                }
                Choice {id:pick;objectName:"aclPort";width:parent.width;model:binding.ports.map(p=>p.name+(p.ip?"    "+p.ip:""));onActivated:binding.confirm=false}
                Choice {id:directionPick;objectName:"aclDirection";width:parent.width;model:["Входящие пакеты  ·  in","Исходящие пакеты  ·  out"];onActivated:binding.confirm=false}
                Para {visible:!binding.port.ip;color:Theme.amber;small:true;text:"На этом порту нет IPv4. Список не сможет фильтровать обычный трафик, пока вы не настроите порт."}
                Column {
                    visible:!!binding.suggested&&!pane.setup.bound?.length;width:parent.width;spacing:4
                    Para {small:true;text:"Указанный в правилах отправитель подключён к сети "+binding.suggested+". Его пакеты поступают на этот вход."}
                    Btn {visible:binding.suggested!==binding.port.name||binding.direction!=="in";text:"Выбрать вход "+binding.suggested;compact:true;outline:true;onClicked:{binding.select(binding.suggested);directionPick.currentIndex=0}}
                }
                Para {text:binding.direction==="in"?"Проверка сразу при получении пакета с этой линии, до маршрутизации и NAT.":"Проверка перед передачей на эту линию, после маршрутизации и NAT."}
                Para {visible:!!binding.current;text:"Действующий ACL   "+binding.current;strong:true;muted:false}
                Para {visible:!pane.setup.filters;color:Theme.amber;small:true;text:"В списке пока нет правил. Он пропустит все пакеты."}
                Para {visible:binding.confirm;color:Theme.amber;text:"На этом направлении можно применить один ACL. Заменить "+binding.current+" на "+pane.setup.name+"?"}
                Btn {
                    objectName:"bindAcl";width:parent.width
                    primary:!binding.applied;outline:binding.applied
                    text:binding.applied?"Снять с порта":binding.confirm?"Заменить список":"Применить к порту"
                    onClicked:{
                        if(!binding.applied&&binding.current&&!binding.confirm){binding.confirm=true;return}
                        let i=pick.currentIndex
                        if(pane.change({action:"bind",port:binding.port.name,direction:binding.direction,off:binding.applied,replace:binding.confirm?binding.current:""})){
                            binding.confirm=false;pick.currentIndex=i
                        }
                    }
                }
                Btn {visible:binding.confirm;text:"Отмена";onClicked:binding.confirm=false}
                Para {small:true;text:pane.setup.bound?.length?"Применяется на   "+pane.setup.bound.join(", "):"Связанных портов пока нет."}
            }
        }
    }
    Loader {id:probePane;property var owner:pane;width:parent.width;active:pane.page===2&&!pane.empty;sourceComponent:Component {AccessProbe {pane:probePane.owner}}}
    Loader {id:rulePane;property var owner:pane;width:parent.width;active:pane.page===4&&!pane.empty;sourceComponent:Component {AccessRule {pane:rulePane.owner}}}
}
