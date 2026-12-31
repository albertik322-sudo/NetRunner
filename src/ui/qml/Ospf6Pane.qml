pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Column {
    id:root
    required property var panel
    readonly property var app:panel.app
    readonly property int uid:panel.uid
    property int page:0
    property var live:({})
    property var editing:({})
    property int limit:16
    readonly property var process:live.ospf||({})
    readonly property var lines:process.lines||[]
    readonly property var ports:live.ports||[]
    readonly property var peers:process.neighbors||[]
    readonly property var areaIds:{
        const ids=Object.assign({},process.stubs||{})
        for(const line of lines)if(Number(line.area)>0)ids[line.area]=true
        return Object.keys(ids).sort((a,b)=>Number(a)-Number(b))
    }
    readonly property var paths:(live.table||[]).filter(r=>["O","I","E1","E2"].includes(r.origin))
    readonly property string problem:!live.forward?"Пересылка IPv6 отключена":!process.process?"OSPFv3 выключен":!lines.length?"Выберите порты для обмена маршрутами":""
    spacing:10

    function reload(){
        if(!uid)return
        let now=sim.ipv6Info(uid)
        if(JSON.stringify(now)!==JSON.stringify(live))live=now
    }
    function initial(){
        reload()
        let part=app.study.pointer?.id===uid?app.study.part:""
        let tab=["neighbors","routes","ports","database","process","port","exports"].indexOf(part)
        let wanted=ports.find(p=>p.port===app.desiredPort)
        if(tab===5&&wanted)edit(wanted)
        else open(tab===5?2:tab>=0?tab:process.process?0:2)
    }
    function open(index){
        reload();limit=16;page=index
        Qt.callLater(app.revealInspector)
    }
    function edit(p){
        let cfg=lines.find(l=>l.index===p.index)
        editing={nic:p,exists:!!cfg,line:cfg||{},rid:process.routerId,num:process.process||1}
        open(5)
    }
    function ipv6(p,part){
        app.gotoIssue({id:uid,section:"ipv6",port:p||"",pointer:{id:uid,section:"ipv6",part:part||"address",text:""}})
    }
    function save(fields){
        if(!sim.configure(uid,Object.assign({op:"ipv6",action:"ospf"},fields)))return
        app.message(fields.remove?(fields.scope==="port"?"Порт исключён из OSPFv3":"OSPFv3 выключен"):"Настройки OSPFv3 сохранены")
        open(fields.exports?3:2)
    }
    function caption(p){
        if(!p.mode)return "IPv6 выключен"
        if(!p.up)return "Порт выключен"
        if(!p.online)return "Нет связи"
        return p.ip?p.ip+"/"+p.prefix:"Только link-local"
    }
    onUidChanged:Qt.callLater(initial)
    Component.onCompleted:initial()
    Connections {
        target:root.app.study
        function onPointerChanged(){
            const s=root.app.study.pointer
            if(s?.id===root.uid&&s?.section==="protocols")Qt.callLater(root.initial)
        }
    }
    Timer {interval:450;repeat:true;running:root.visible&&!!root.uid;onTriggered:root.reload()}
    RowLayout {
        width:parent.width
        Btn {
            objectName:"ospf6Process";text:root.process.process?"ID  "+root.process.routerId:"Настроить процесс"
            compact:true;active:root.page===4;help:"Router ID обозначает маршрутизатор. Номер процесса действует только на этом устройстве."
            onClicked:root.open(4)
        }
        Item {Layout.fillWidth:true}
        Txt {small:true;text:"Full   "+(root.process.full||0)+" / "+root.peers.length;color:root.process.full?Theme.green:Theme.sub}
    }
    SectionTabs {
        names:["Соседи","Пути","Порты","LSA"];prefix:"o6Tab"
        hints:["Состояние обмена с соседями","Маршруты к сетям IPv6","Область, тип сети, стоимость и таймеры","Объявления о связях и префиксах"]
        activeIndex:root.page===5||root.page===7?2:root.page
        onPicked:index=>root.open(index)
    }
    Para {
        small:true;visible:!!text&&root.page<=3;text:root.problem
        color:root.live.forward?Theme.sub:Theme.amber
    }
    Btn {
        visible:!root.live.forward&&root.page<=3;compact:true;width:parent.width
        text:"Перейти к пересылке IPv6";onClicked:root.ipv6("","routes")
    }
    Loader {
        width:parent.width
        sourceComponent:[neighbors,routes,interfaces,database,settings,portSettings,redistribute,areas][root.page]
    }
    Component {
        id:neighbors
        Column {
            width:parent.width;spacing:10
            Para {
                small:true
                text:root.peers.length?"Full означает, что соседи сверили базы объявлений. На общей линии два обычных участника могут остаться в 2-Way.":"Включите IPv6 на обоих концах линии, укажите одну область и одинаковые Hello и Dead. Для прямого кабеля выберите «Точка — точка»."
            }
            Repeater {
                model:root.lines.filter(l=>l.note||l.wait)
                delegate:Para {
                    required property var modelData
                    small:true;color:Theme.amber
                    text:modelData.port+"   "+(modelData.note||"Выбор DR и BDR через "+modelData.wait+" с")
                }
            }
            Repeater {
                model:root.peers.slice(0,root.limit)
                delegate:Column {
                    id:neighbor
                    required property var modelData
                    width:parent.width;spacing:3
                    Para {strong:true;small:true;muted:false;text:neighbor.modelData.id+"    "+neighbor.modelData.state+" / "+neighbor.modelData.role}
                    Para {small:true;text:neighbor.modelData.port+"    Dead "+neighbor.modelData.seconds+" с    MTU "+(neighbor.modelData.mtu||"…")}
                    Para {small:true;mono:true;text:neighbor.modelData.address}
                    Para {small:true;visible:!!neighbor.modelData.wanted||!!neighbor.modelData.retry;text:"Запрошено "+neighbor.modelData.wanted+"    Ждут ACK "+neighbor.modelData.retry}
                    Para {small:true;text:neighbor.modelData.history}
                }
            }
            Btn {visible:root.peers.length>root.limit;compact:true;text:"Ещё соседи";onClicked:root.limit+=16}
            Btn {
                objectName:"o6Inspect";text:"Пакеты OSPFv3";compact:true;width:parent.width
                help:"Показать обмен Hello, описаниями базы и объявлениями на схеме"
                onClicked:root.app.trySample(["","","traffic","OSPFv3"])
            }
        }
    }
    Component {
        id:routes
        Column {
            width:parent.width;spacing:10
            Para {
                small:true;text:root.paths.length?"Сначала учитывается длина префикса. Среди равноценных маршрутов внутри области выбирается меньшая сумма стоимостей.":"Здесь появятся префиксы, полученные по OSPFv3. Проверьте соседей и включите в процесс локальную сеть на другом конце."
            }
            Btn {
                objectName:"o6Exports";width:parent.width;compact:true;visible:!!root.process.process
                text:"Внешние сети"+(root.process.exports?"  ·  "+Object.keys(root.process.exports).length:"")
                help:"Сообщить соседям о сетях вне OSPFv3. Например, о пути от провайдера BGP."
                onClicked:root.open(6)
            }
            Repeater {
                model:root.paths.slice(0,root.limit)
                delegate:Column {
                    id:route
                    required property var modelData
                    width:parent.width;spacing:3
                    Para {strong:true;small:true;muted:false;text:route.modelData.network+"/"+route.modelData.prefix}
                    Para {small:true;text:({"I":"Из другой области","O":"Внутри области","E1":"Внешний E1","E2":"Внешний E2"})[route.modelData.origin]+"    Стоимость "+route.modelData.metric}
                    Para {
                        small:true;visible:route.modelData.internal!==undefined
                        text:(route.modelData.origin==="E1"?"В том числе до выхода ":"До выхода ")+(route.modelData.internal||0)+(route.modelData.tag?"    Метка "+route.modelData.tag:"")
                    }
                    Para {small:true;mono:true;text:route.modelData.port+(route.modelData.hop?" → "+route.modelData.hop:"")}
                }
            }
            Btn {visible:root.paths.length>root.limit;compact:true;text:"Ещё маршруты";onClicked:root.limit+=16}
            Btn {objectName:"o6AllRoutes";compact:true;text:"Все пути IPv6";width:parent.width;onClicked:root.ipv6("","routes")}
        }
    }
    Component {
        id:interfaces
        Column {
            width:parent.width;spacing:10
            Para {visible:!root.lines.length;small:true;text:"Выберите порт между маршрутизаторами. На порту к компьютерам достаточно объявлять сеть без обмена Hello."}
            Btn {
                visible:root.areaIds.length>0;objectName:"o6Areas";width:parent.width
                compact:true;text:"Тип области"
                help:"Выберите обычную или тупиковую область. Режим действует на всех её портах."
                onClicked:root.open(7)
            }
            Repeater {
                model:root.ports
                delegate:Column {
                    id:line
                    required property var modelData
                    readonly property var cfg:root.lines.find(l=>l.index===modelData.index)
                    width:parent.width;spacing:4
                    RowLayout {
                        width:parent.width
                        Txt {strong:true;small:true;text:line.modelData.port}
                        Item {Layout.fillWidth:true}
                        Btn {
                            objectName:"o6Edit"+line.modelData.index
                            compact:true;text:!line.modelData.mode?"Включить IPv6":line.cfg?"Изменить":"Добавить"
                            help:!line.modelData.mode?"Для соседства с другим маршрутизатором достаточно адреса канала.":"Изменить участие порта в OSPFv3"
                            onClicked:line.modelData.mode?root.edit(line.modelData):root.ipv6(line.modelData.port)
                        }
                    }
                    Para {small:true;text:root.caption(line.modelData)}
                    Para {small:true;visible:!!line.cfg;text:line.cfg?"Область "+line.cfg.area+(line.cfg.stub?" · тупиковая":"")+"    "+line.cfg.role+"    Стоимость "+line.cfg.actualCost:""}
                    Para {small:true;visible:!!line.cfg?.dr;text:"DR "+(line.cfg?.dr||"—")+"    BDR "+(line.cfg?.bdr||"—")}
                    Para {small:true;visible:!!text;text:line.cfg?.note||"";color:Theme.amber}
                }
            }
        }
    }
    Component {
        id:database
        Column {
            width:parent.width;spacing:10
            Para {small:true;text:"Объявлений  "+(root.process.total||0)+"    Расчётов SPF  "+(root.process.spf||0)+"    Повторов  "+(root.process.retry||0)}
            Para {small:true;text:"Link остаётся на своём канале. Router описывает связи, Intra-Area-Prefix содержит сети IPv6. На границе области появляется Inter-Area-Prefix."}
            Repeater {
                model:(root.process.database||[]).slice(0,root.limit)
                delegate:Column {
                    id:entry
                    required property var modelData
                    spacing:3;width:parent.width
                    Para {strong:true;small:true;muted:false;text:entry.modelData.type+"    "+entry.modelData.router}
                    Para {small:true;visible:!!text;text:entry.modelData.description||""}
                    Para {small:true;text:(entry.modelData.external?"Все области":"Область "+entry.modelData.area)+"    ID "+entry.modelData.id+(entry.modelData.port?"    "+entry.modelData.port:"")}
                    Para {small:true;mono:true;text:"0x"+entry.modelData.seq+"    "+entry.modelData.age+" с"}
                }
            }
            Btn {visible:(root.process.database||[]).length>root.limit;compact:true;text:"Ещё объявления";onClicked:root.limit+=16}
            Para {visible:root.process.total>256;small:true;text:"В списке доступны первые 256 записей."}
        }
    }
    Component {id:redistribute;Ospf6Policy {pane:root}}
    Component {id:areas;Ospf6Areas {pane:root}}
    Component {
        id:settings
        Column {
            width:parent.width;spacing:10
            property bool confirm:false
            ConfigField {id:identifier;label:"Router ID";value:root.process.routerId||"";placeholder:"1.1.1.1";hint:"32-битный идентификатор. В сети он должен быть уникальным. Адрес IPv4 на порту для этого не нужен."}
            ConfigField {id:processNumber;label:"Номер процесса";value:String(root.process.process||1);hint:"От 1 до 65535. Соседи могут выбрать разные номера."}
            Para {small:true;text:root.process.process?"Изменение идентификатора перезапустит обмен с соседями. Настройки портов сохранятся.":"После запуска выберите порты, которые будут обмениваться маршрутами."}
            Btn {
                objectName:"o6SaveProcess";width:parent.width;primary:true;text:root.process.process?"Применить":"Запустить"
                onClicked:root.save({scope:"process",routerId:identifier.value.trim(),process:processNumber.value.trim()})
            }
            Btn {
                visible:!!root.process.process;width:parent.width;text:"Внешние сети";compact:true
                onClicked:root.open(6)
            }
            Btn {visible:!!root.process.process;danger:true;compact:true;width:parent.width;text:parent.confirm?"Удалить процесс и его настройки":"Выключить OSPFv3"
                onClicked:if(parent.confirm)root.save({scope:"process",remove:true});else parent.confirm=true}
        }
    }
    Component {
        id:portSettings
        Column {
            id:form
            readonly property var cfg:root.editing.line||({})
            readonly property var nic:root.editing.nic||({})
            readonly property bool passive:!!nic.loopback||mode.currentIndex===2
            property bool advanced:false
            spacing:10;width:parent.width
            RowLayout {
                width:parent.width
                Btn {text:"Порты";compact:true;symbol:"arrow-left";onClicked:root.open(2)}
                Txt {text:form.nic.port||"";strong:true}
                Item {Layout.fillWidth:true}
            }
            Choice {
                id:mode;objectName:"o6Mode";visible:!form.nic.loopback;width:parent.width
                model:["Общий сегмент","Точка — точка","Только объявлять сеть"]
                currentIndex:form.cfg.passive?2:form.nic.gre||form.cfg.point?1:0
                onActivated:if(form.nic.gre&&currentIndex===0)currentIndex=1
            }
            Para {
                small:true
                text:form.nic.loopback?"Адрес /128 будет объявлен со стоимостью 0.":form.passive?"Для сети с клиентами. Порт объявляет её остальным маршрутизаторам и не ищет соседей.":
                    form.nic.gre?"GRE соединяет ровно два конца. На этом интерфейсе OSPFv3 работает в режиме «Точка — точка».":mode.currentIndex===1?"Прямое соединение двух маршрутизаторов. На втором конце выберите тот же режим.":"Для нескольких маршрутизаторов за коммутатором. Они выберут главного участника DR и резервного BDR."
            }
            RowLayout {
                width:parent.width
                ConfigField {id:area;label:"Область";value:String(form.cfg.area??0);Layout.fillWidth:true;hint:"У соседей должна совпадать. Магистральная область имеет номер 0."}
                ConfigField {id:cost;visible:!form.nic.loopback;label:"Стоимость";value:String(form.cfg.cost??0);Layout.fillWidth:true;hint:"0 для расчёта по скорости линии. Меньшая стоимость делает путь предпочтительнее."}
            }
            Para {visible:!form.nic.loopback&&cost.value==="0";small:true;text:"При 0 стоимость определяется скоростью линии."}
            Btn {
                visible:!form.passive;compact:true;symbol:form.advanced?"caret-down":"caret-right";text:"Интервалы и приоритет"
                objectName:"o6Advanced";onClicked:form.advanced=!form.advanced
            }
            Column {
                visible:!form.passive&&form.advanced;spacing:9;width:parent.width
                RowLayout {
                    width:parent.width
                    ConfigField {id:hello;label:"Hello, с";value:String(form.cfg.hello??10);Layout.fillWidth:true;hint:"Как часто сообщать соседям о себе."}
                    ConfigField {id:dead;label:"Dead, с";value:String(form.cfg.dead??40);Layout.fillWidth:true;hint:"Сколько ждать без Hello, прежде чем считать соседа недоступным."}
                }
                RowLayout {
                    width:parent.width
                    ConfigField {id:retry;label:"Повтор, с";value:String(form.cfg.retry??5);Layout.fillWidth:true;hint:"Интервал повторной отправки неподтверждённых записей."}
                    ConfigField {id:instance;label:"Instance ID";value:String(form.cfg.instance??0);Layout.fillWidth:true;hint:"0–31. У соседей в одном процессе значение должно совпадать."}
                }
                ConfigField {id:priority;visible:mode.currentIndex===0;label:"Приоритет DR";value:String(form.cfg.priority??1);hint:"0 исключает узел из выборов. Из остальных предпочтительнее больший приоритет."}
                Para {small:true;text:"Сверьте Hello, Dead и Instance ID на обоих концах линии."}
            }
            Btn {
                objectName:"o6Save";primary:true;text:"Применить";width:parent.width
                onClicked:root.save({scope:"port",index:form.nic.index,area:area.value.trim(),cost:cost.value.trim(),
                    point:mode.currentIndex===1,passive:form.passive,priority:priority.value.trim(),
                    hello:hello.value.trim(),dead:dead.value.trim(),retry:retry.value.trim(),instance:instance.value.trim()})
            }
            Btn {
                visible:!!root.editing.exists;compact:true;danger:true;text:"Исключить порт из OSPFv3";width:parent.width
                help:"Удалить участие этого порта в OSPFv3. Адрес и параметры IPv6 сохранятся."
                onClicked:root.save({scope:"port",index:form.nic.index,remove:true})
            }
        }
    }
}
