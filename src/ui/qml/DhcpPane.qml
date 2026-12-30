import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    objectName:"dhcpPane"
    required property var panel
    readonly property bool exam:Theme.examMode||panel.app.exam
    property string selected:""
    readonly property var setup:{let rev=panel.app.revision;return sim.dhcpInfo(panel.uid,{name:selected})}
    readonly property bool empty:!setup.name
    readonly property var interfaces:setup.ports||[]
    readonly property var port:interfaces[ports.currentIndex]||({})
    readonly property var plan:{
        let rev=panel.app.revision
        return !exam&&visible&&page===3&&port.name?sim.dhcpInfo(panel.uid,{mode:"suggest",port:port.name}):({})
    }
    property int page:0
    property bool details:false
    property bool confirmDelete:false
    property bool edit:false
    property int shown:20
    spacing:9
    function open(index){
        details=false;confirmDelete=false;page=index;shown=20
        panel.app.revealInspector()
        if(index<2)records.reset()
    }
    function create(){
        if(exam){manual(false);return}
        let index=interfaces.findIndex(p=>p.name===panel.app.desiredPort&&p.ip&&p.up&&!p.client)
        if(index<0)index=interfaces.findIndex(p=>p.up&&p.ip&&!p.helper&&!p.client)
        if(index<0)index=interfaces.findIndex(p=>p.ip)
        ports.currentIndex=Math.max(index,0)
        edit=false;open(3)
    }
    function manual(existing){
        edit=existing
        let p=existing?setup:exam?{}:plan
        key.value=p.name||setup.nextName||""
        network.value=p.network||""
        prefix.value=String(p.prefix||24)
        defaultGw.value=p.gateway||""
        dns.value=p.dns||""
        minutes.value=String(p.minutes||1440)
        leasePaths.reset(p.dhcpRoutes||"")
        open(4)
    }
    function change(v){
        if(exam&&v.action==="auto")return false
        if(!panel.apply("dhcp",v))return false
        if(v.action==="exclude"){
            start.value="";end.value="";records.refresh()
        }else{
            selected=v.action==="remove"?"":v.name
            if(empty)create()
            else open(0)
        }
        return true
    }
    Component.onCompleted:{
        if(empty){create();return}
        open(panel.app.study.part==="leases"?1:0)
    }
    RowLayout {
        width:parent.width;spacing:5;visible:pane.page<3&&!pane.empty
        Choice {
            id:pools;objectName:"dhcpPools";Layout.fillWidth:true;model:pane.setup.names||[]
            help:"Выберите пул на этом маршрутизаторе."
            currentIndex:Math.max(0,model.indexOf(pane.setup.name))
            onActivated:{pane.selected=currentText;pane.open(0)}
        }
        Btn {symbol:"plus";help:pane.exam?"Создать пул DHCP":"Подобрать или создать ещё один пул DHCP";onClicked:pane.create()}
    }
    SectionTabs {
        visible:pane.page<3&&!pane.empty;prefix:"dhcpTab"
        names:["Сеть","Аренды","Исключения"]
        hints:["Параметры, которые получит клиент","Выданные адреса, предложения и конфликты","Адреса, зарезервированные на маршрутизаторе"]
        activeIndex:pane.page;onPicked:index=>pane.open(index)
    }
    component ValueLine:RowLayout {
        property alias label:left.text
        property alias value:right.text
        width:parent.width;spacing:5
        Para {id:left;small:true;Layout.preferredWidth:78}
        Txt {id:right;mono:true;Layout.fillWidth:true;horizontalAlignment:Text.AlignRight}
    }
    Column {
        visible:!pane.exam&&pane.page===3;width:parent.width;spacing:9
        Para {text:"DHCP выдаёт устройствам свободные IP-адреса. Выберите порт со стороны клиентов, чтобы подобрать пул для их сети."}
        Choice {
            id:ports;objectName:"dhcpPort";width:parent.width
            model:pane.interfaces.map(p=>p.label)
            help:"Выберите интерфейс, который подключён к компьютерам напрямую или через коммутатор."
            onActivated:pane.details=false
        }
        Column {
            width:parent.width;visible:!!pane.plan.reason;spacing:7
            Para {text:pane.plan.reason||"";color:Theme.amber}
            Btn {
                text:"Открыть порт";symbol:"arrow-right";compact:true;visible:!!pane.port.name
                onClicked:panel.app.select(panel.uid,"config",pane.port.name)
            }
        }
        Column {
            width:parent.width;visible:!!pane.plan.guard;spacing:7
            Txt {text:"Предложение   ·   "+(pane.plan.name||"");strong:true}
            ValueLine {label:"Сеть";value:(pane.plan.network||"")+"/"+(pane.plan.prefix||"")}
            ValueLine {label:pane.plan.hsrp?"HSRP":"Шлюз";value:pane.plan.gateway||""}
            ValueLine {label:"DNS";value:pane.plan.dns||"Не задан"}
            Para {
                visible:!pane.plan.dns;small:true
                text:pane.plan.dnsCount>1?"Найдено несколько серверов DNS. При необходимости укажите нужный вручную.":"Нет сервера DNS в этом сегменте. Для доступа по IP он не требуется."
            }
            Rule {}
            RowLayout {
                width:parent.width
                Txt {text:"Свободно   "+(pane.plan.free||0);strong:true;color:Theme.green;Layout.fillWidth:true}
                Txt {text:"Запрашивают   "+(pane.plan.waiting||0);small:true;muted:true}
            }
            Para {
                text:"Первый адрес   "+(pane.plan.first||"")+". Срок аренды 24 часа. Адреса шлюза и интерфейсов исключены."
                small:true
            }
            Btn {
                visible:!!pane.plan.excluded?.length;compact:true
                text:"Дополнительные исключения   "+(pane.plan.excluded?.length||0)
                symbol:pane.details?"caret-down":"caret-right"
                help:"Проверить занятые адреса и резервы, которые попадут в настройки маршрутизатора."
                onClicked:pane.details=!pane.details
            }
            Para {
                visible:pane.details;small:true;define:false
                text:(pane.plan.details||[]).join("\n")+"\n\nДиапазоны для исключения\n"+(pane.plan.excluded||[]).map(r=>r.label).join("\n")
            }
            Btn {
                objectName:"autoPool";width:parent.width;text:"Добавить автоматически";primary:true;symbol:"plus"
                help:"Добавить пул и указанные исключения. Отменить всё действие можно сочетанием Ctrl+Z."
                onClicked:pane.change({action:"auto",port:pane.port.name,name:pane.plan.name,guard:pane.plan.guard})
            }
        }
        RowLayout {
            width:parent.width
            Btn {objectName:"manualPool";text:"Задать вручную";outline:true;Layout.fillWidth:true;onClicked:pane.manual(false)}
            Btn {visible:!pane.empty;text:"Отмена";onClicked:pane.open(0)}
        }
        Para {small:true;text:"Если сервер уже есть в другой сети, настройте DHCP Relay на порту со стороны клиентов."}
    }
    Column {
        width:parent.width;spacing:8;visible:pane.page===4
        ConfigField {id:key;label:"Имя пула";readOnly:pane.edit;hint:"Короткое имя для настроек и терминала. Например, OFFICE."}
        RowLayout {
            width:parent.width;spacing:7
            ConfigField {id:network;label:"Адрес сети";Layout.fillWidth:true;placeholder:"192.168.10.0";hint:"Сетевой адрес, без номера устройства. Для маски /24 это, например, 192.168.10.0."}
            ConfigField {id:prefix;label:"Префикс";Layout.preferredWidth:85;hint:"От 1 до 30. Префикс 24 соответствует маске 255.255.255.0."}
        }
        ConfigField {id:defaultGw;label:"Шлюз";placeholder:"Необязательно";hint:"IPv4 маршрутизатора в сети клиентов. Для HSRP укажите общий виртуальный адрес."}
        ConfigField {id:dns;label:"DNS для клиентов";placeholder:"Необязательно";hint:"IPv4 сервера имён. Местный или доступный через шлюз."}
        DhcpRoutes {id:leasePaths;gateway:defaultGw.value}
        ConfigField {id:minutes;label:"Аренда, мин";hint:"На половине срока клиент попробует продлить аренду. В сутках 1440 минут."}
        RowLayout {
            width:parent.width
            Btn {
                objectName:"savePool";text:pane.edit?"Сохранить":"Добавить пул";primary:true;Layout.fillWidth:true
                onClicked:pane.change({action:pane.edit?"edit":"add",name:key.value.trim(),network:network.value,prefix:prefix.value,gateway:defaultGw.value,dns:dns.value,minutes:minutes.value,dhcpRoutes:leasePaths.value})
            }
            Btn {
                text:"Отмена"
                onClicked:{
                    if(pane.edit||pane.exam&&!pane.empty)pane.open(0)
                    else if(pane.exam)pane.panel.app.section="config"
                    else pane.create()
                }
            }
        }
        Para {visible:pane.edit||!pane.exam;small:true;text:pane.edit?"Выданные адреса сохранятся. Новые параметры клиент получит при следующем запросе.":"В ручном режиме исключите адреса статических узлов самостоятельно. Для удалённой сети проверьте маршрут и ретранслятор DHCP."}
    }
    Column {
        width:parent.width;spacing:7;visible:pane.page===0&&!pane.empty
        Para {strong:true;muted:false;mono:true;text:pane.setup.network?pane.setup.network+"/"+pane.setup.prefix:"Сеть пока не задана";define:false}
        ValueLine {label:"Шлюз";value:pane.setup.gateway||"Не задан"}
        ValueLine {label:"DNS";value:pane.setup.dns||"Не задан"}
        ValueLine {label:"Аренда";value:Theme.duration((pane.setup.minutes||0)*60)}
        Para {visible:!!pane.setup.dhcpRoutes;small:true;strong:true;text:"Маршруты DHCP · 121"}
        Para {visible:!!text;mono:true;small:true;text:pane.setup.dhcpRoutes||""}
        Rule {}
    }
    DhcpLeases {
        id:records;visible:pane.page<2&&!pane.empty
        uid:panel.uid;app:panel.app;pool:pane.setup.name||"";details:pane.page===1
    }
    Column {
        visible:pane.page===0&&!pane.empty;width:parent.width;spacing:7
        RowLayout {
            width:parent.width
            Btn {text:"Изменить пул";objectName:"editPool";outline:true;Layout.fillWidth:true;onClicked:pane.manual(true)}
            Btn {symbol:"trash";danger:true;help:"Удалить выбранный пул DHCP";onClicked:pane.confirmDelete=!pane.confirmDelete}
        }
        Para {visible:pane.confirmDelete;small:true;text:"Сервер перестанет продлевать текущие аренды. Исключения сохранятся."}
        Btn {visible:pane.confirmDelete;text:"Удалить пул";danger:true;compact:true;onClicked:pane.change({action:"remove",name:pane.setup.name})}
    }
    Column {
        width:parent.width;spacing:9;visible:pane.page===2&&!pane.empty
        Para {text:"Исключения действуют для всех пулов маршрутизатора. Добавьте статический IP или весь диапазон. Текущие аренды действуют до следующего запроса."}
        ConfigField {id:start;label:"Исключить адрес";placeholder:"192.168.10.5"}
        ConfigField {id:end;label:"Конец диапазона";placeholder:"Для одного IP оставьте пустым"}
        Btn {
            width:parent.width;objectName:"excludeAddress";text:"Исключить из выдачи";symbol:"plus";primary:true;enabled:!!start.value.trim()
            onClicked:pane.change({action:"exclude",from:start.value,to:end.value})
        }
        Repeater {
            model:pane.page===2?(pane.setup.excluded||[]).slice(0,pane.shown):[]
            delegate:RowLayout {
                id:row
                required property var modelData
                width:parent.width;spacing:5
                Para {text:row.modelData.label;mono:true;Layout.fillWidth:true;define:false;small:true}
                Btn {symbol:"x";compact:true;help:"Удалить исключение. Адрес можно будет предложить клиентам.";onClicked:pane.change({action:"exclude",remove:true,from:row.modelData.from,to:row.modelData.to})}
            }
        }
        Btn {visible:pane.shown<(pane.setup.excluded?.length||0);text:"Ещё исключения";onClicked:pane.shown+=20}
    }
}

