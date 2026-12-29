import QtQuick
import QtQuick.Layouts

Column {
    id:pane
    objectName:"interiorPane"
    required property var panel
    readonly property string kind:panel.kind
    readonly property bool ospf:kind==="ospf"
    readonly property bool rip:kind==="rip"
    readonly property bool enhanced:kind==="eigrp"
    readonly property string title:rip?"RIPv2":ospf?"OSPF":"EIGRP"
    readonly property var setup:{let rev=panel.app.revision;return sim.routingInfo(panel.uid,kind,false)}
    readonly property var ports:setup.ports||[]
    readonly property var entry:ports[port.currentIndex]||({})
    property var live:({})
    property var details:({})
    property int databaseType:0
    property int databasePage:0
    property string databaseArea:""
    property string expandedPeer:""
    property bool tuning:false
    property bool confirmStop:false
    property int page:0
    property bool ready:false
    spacing:10

    function poll(){
        if(!visible||!setup.process)return
        if(ospf&&page===3){
            details=sim.routingInfo(panel.uid,"ospf-db/"+databaseType+"/"+databasePage+(databaseArea?"/"+databaseArea:""),true)
            databasePage=details.page||0
        }
        else if(page===0||page===2)live=sim.routingInfo(panel.uid,kind,true)
    }
    function syncStub(){
        let text=area.value.trim()
        let n=text.includes(".")?text.split(".").reduce((v,s)=>256*v+Number(s),0):Number(text)
        let options=setup.nssa?.[String(n)]
        areaKind.currentIndex=options?2:(setup.stubs||[]).includes(String(n))?1:0
        nssaDefault.currentIndex=options?.noSummary?2:options?.defaultRoute?1:0
        translateAlways.checked=!!options?.always
    }
    function explain(state,role){
        if(state==="Full")return "Сведения о связях синхронизированы. Откройте «База LSA», чтобы сравнить версии."
        if(state==="2-Way"&&role==="DROTHER")return "Оба участника видят друг друга. На общей сети полная синхронизация нужна только с DR и BDR."
        if(state==="2-Way")return "Участники видят друг друга. На общей линии подождите выборов DR и BDR."
        if(state==="ExStart")return "Участники выбирают ведущего. Если ожидание затянулось, проверьте тип сети и Router ID."
        if(state==="Exchange")return "Соседи сравнивают заголовки LSA и определяют, какие записи нужно запросить."
        if(state==="Loading")return "Идёт запрос недостающих объявлений. После получения всех записей появится Full."
        return "Получено первое Hello. Ждём, когда сосед укажет наш Router ID в своём ответе."
    }
    function fill(){
        let a=entry
        pid.value=String(setup.process||(enhanced?100:1))
        rid.value=setup.rid||""
        area.value=String(a.area||0)
        cost.value=a.autoCost?"":String(a.cost||1)
        mtu.value=String(a.mtu||1500)
        priority.value=String(a.priority??1)
        media.currentIndex=a.media||0
        hello.value=String(a.hello||10)
        dead.value=String(a.dead||40)
        retry.value=String(a.retransmit||5)
        syncStub()
        delay.value=a.delay?String(a.delay):""
        bandwidth.value=a.bandwidth?String(a.bandwidth):""
        eiHello.value=String(a.eiHello||5)
        eiHold.value=String(a.eiHold||15)
        passive.checked=!!a.passive
        reverse.currentIndex=a.horizon||0
        confirmStop=false
    }
    function init(){
        if(!ready)return
        live={};details={};databaseType=0;databasePage=0;databaseArea="";expandedPeer="";tuning=false;lastSample=0
        let first=ports.findIndex(p=>p.name===panel.app.desiredPort)
        if(first<0)first=ports.findIndex(p=>!p.enabled&&p.used)
        port.currentIndex=ports.length?Math.max(0,first):-1
        let part=panel.app.study.part
        page=ospf&&part==="database"?3:(ospf||rip)&&part==="routes"?2:rip&&part==="policy"&&setup.process?4:part==="ports"?1:setup.process&&!panel.app.desiredPort?(part==="dual"&&enhanced?2:0):1
        fill();poll()
    }
    function save(){
        let v={action:"port",process:pid.value,port:entry.name,passive:passive.checked}
        if(rip)v.horizon=entry.loopback?0:reverse.currentIndex
        if(ospf)Object.assign(v,{area:area.value,cost:cost.value,mtu:mtu.value,priority:priority.value,rid:rid.value,media:media.currentIndex,hello:hello.value,dead:dead.value,retransmit:retry.value,
            stub:areaKind.currentIndex===1,nssa:areaKind.currentIndex===2,nssaDefault:nssaDefault.currentIndex,translateAlways:translateAlways.checked})
        if(enhanced){
            Object.assign(v,{bandwidth:bandwidth.value,delay:delay.value})
            if(Number(pid.value)===setup.process||!setup.process||eiHello.value!==String(entry.eiHello)||eiHold.value!==String(entry.eiHold))
                Object.assign(v,{eiHello:eiHello.value,eiHold:eiHold.value})
        }
        if(panel.apply(kind,v)){
            let other=ports.findIndex(p=>!p.enabled&&p.used)
            if(other!==-1)port.currentIndex=other
            fill();page=0;poll()
        }
    }
    // Publish the first adjacency as soon as the engine advances. Bound
    // table updates during sustained traffic and show every paused step.
    property double lastSample:0
    Connections {
        target:sim
        function onTick(){
            if(!pane.visible||!pane.setup.process||pane.page===1||pane.page===4)return
            let now=Date.now()
            if(!sim.running||sim.paced||now-pane.lastSample>=320||(pane.page===0&&!pane.live.neighbors?.length&&now-pane.lastSample>=100)){
                pane.lastSample=now;pane.poll()
            }
        }
        function onPlayback(){if(!sim.running)pane.poll()}
    }
    Component.onCompleted:{ready=true;init()}
    onKindChanged:if(ready)Qt.callLater(init)
    onPageChanged:if(ready)poll()
    Connections {target:pane.panel;function onUidChanged(){Qt.callLater(pane.init)}}
    RowLayout {
        width:parent.width
        visible:!!pane.setup.process
        spacing:3
        Btn {compact:true;objectName:"igpOverview";text:"Обзор";active:pane.page===0;Layout.fillWidth:true;onClicked:pane.page=0}
        Btn {compact:true;objectName:"igpEdit";text:"Порты";active:pane.page===1;Layout.fillWidth:true;onClicked:pane.page=1}
        Btn {compact:true;objectName:"igpRoutes";text:pane.enhanced?"DUAL":"Маршруты";active:pane.page===2;Layout.fillWidth:true;onClicked:pane.page=2}
    }
    Loader {width:parent.width;active:pane.ospf&&pane.page===3;visible:active;sourceComponent:Component {OspfDatabase {pane:paneRoot}}}
    Loader {width:parent.width;active:pane.ospf&&pane.page===4;visible:active;sourceComponent:Component {OspfPolicy {pane:paneRoot}}}
    Loader {width:parent.width;active:pane.enhanced&&pane.page===4;visible:active;sourceComponent:Component {EigrpPolicy {pane:paneRoot}}}
    Loader {width:parent.width;active:pane.rip&&pane.page===4;visible:active;sourceComponent:Component {RipPolicy {pane:paneRoot}}}
    readonly property var paneRoot:pane
    Column {
        visible:pane.page===1||!pane.setup.process
        width:parent.width;spacing:9
        Para {
            visible:!pane.setup.process
            text:pane.rip?"RIPv2 рассылает соседям список сетей. Самым коротким считается путь с наименьшим числом переходов."
                :pane.ospf?"Включите OSPF на портах обоих маршрутизаторов. На общей линии укажите одну область. Для первой сети подойдёт область 0."
                :"EIGRP сравнивает пропускную способность и задержку линий. Задайте одинаковый номер AS на соседних маршрутизаторах."
        }
        Para {visible:!pane.ports.length;text:"Чтобы обмениваться маршрутами, сначала укажите IPv4 на порту и включите его."}
        Btn {visible:!pane.ports.length;primary:true;text:"Настроить порт";onClicked:panel.app.select(panel.uid,"config")}
        Column {
            width:parent.width;visible:!!pane.ports.length;spacing:8
            Choice {id:port;objectName:"igpPort";width:parent.width;model:pane.ports.map(p=>p.name+"    "+p.ip+"/"+p.prefix+(p.enabled?"    ✓":""))
                onActivated:pane.fill();help:"Галочка отмечает порты, для которых уже настроен обмен маршрутами."}
            Para {visible:!!pane.entry.name&&!pane.entry.used;small:true;color:Theme.amber;text:pane.entry.loopback?"Включите Loopback на вкладке «Порты».":"Линия сейчас не работает. Проверьте кабель и состояние порта."}
            RowLayout {
                visible:!pane.rip;width:parent.width
                ConfigField {id:pid;Layout.fillWidth:true;label:pane.ospf?"Номер процесса":"AS"
                    hint:pane.ospf?"Местный номер от 1 до 65535. У соседа он может быть другим.":"От 1 до 65535. Изменение номера на этом устройстве перезапустит соседство на всех портах EIGRP."}
                ConfigField {id:area;Layout.fillWidth:true;label:"Область OSPF";visible:pane.ospf;onValueChanged:if(pane.ready)pane.syncStub();hint:"Соседи в одной сети должны находиться в одной области."}
            }
            Column {
                id:areaOptions;width:parent.width;spacing:6
                visible:pane.ospf&&!!area.value&&area.value!=="0"&&area.value!=="0.0.0.0"
                Timer {id:revealArea;interval:45;onTriggered:pane.panel.app.revealGoal(areaOptions)}
                Para {text:"Тип области";small:true;strong:true}
                Choice {
                    id:areaKind;onActivated:revealArea.restart();objectName:"ospfAreaKind";width:parent.width
                    model:["Обычная","Тупиковая · stub","NSSA"]
                    help:"Выберите один тип на всех маршрутизаторах области. Для магистрали 0 доступна только обычная область."
                }
                Para {
                    visible:areaKind.currentIndex>0;small:true
                    text:areaKind.currentIndex===2?"Филиал не получает внешние сети из центра, но может сообщить о своей сети через LSA 7.":
                        "Внешние сети заменит один маршрут по умолчанию от ABR."
                }
                Choice {
                    id:nssaDefault;objectName:"ospfNssaDefault";width:parent.width
                    visible:areaKind.currentIndex===2
                    model:["Межобластные сети","Сети и выход через LSA 7","Только выход через LSA 3"]
                    help:"На границе NSSA можно оставить список сетей, добавить путь по умолчанию или заменить список одним выходом. Внутреннему маршрутизатору для LSA 7 нужен действующий внешний выход."
                }
                Check {
                    id:translateAlways;objectName:"ospfNssaAlways";width:parent.width
                    visible:areaKind.currentIndex===2
                    text:"Всегда переводить LSA 7 в 5"
                    help:"Работает на границе с областью 0. Обычно один ABR выбирается автоматически. Оставьте флажок снятым, чтобы увидеть выборы."
                }
            }
            Para {
                small:true
                text:(pane.rip?"RIPv2 охватит сеть ":"Сеть ")+(pane.entry.network||"")+(pane.rip?"":"  ·  wildcard "+(pane.entry.wild||""))+"\nПорты  "+(pane.entry.names||"")
            }
            Para {visible:!!pane.entry.loopback;small:true;text:pane.ospf?"Loopback объявляет один адрес /32 со стоимостью 0. Приветствия на него не отправляются.":"Loopback объявляет адрес /32 через соседей на других портах."}
            Check {id:passive;visible:!pane.entry.loopback;objectName:"igpPassive";width:parent.width;text:"Пассивный интерфейс";help:"Другие соседи узнают об этой сети. На самом порту маршрутизатор не будет рассылать служебные сообщения. Подходит для линии к компьютеру."}
            Column {
                visible:pane.rip&&!pane.entry.loopback&&!passive.checked;width:parent.width;spacing:5
                Para {text:"Обратное объявление";small:true;strong:true}
                Choice {
                    id:reverse;objectName:"ripHorizon";width:parent.width
                    model:["Вернуть метрику 16","Не объявлять обратно","Повторять путь"]
                    help:"Что сообщить на порт, откуда пришёл маршрут. Для первого опыта оставьте метрику 16."
                }
                Para {small:true;color:reverse.currentIndex===2?Theme.amber:Theme.sub
                    text:reverse.currentIndex===0?"Poison reverse. Сосед увидит, что обратного пути через нас нет.":
                         reverse.currentIndex===1?"Split horizon. В обратном направлении сеть не войдёт в список.":
                         "Расщеплённый горизонт выключен. При отказе есть риск петли."}
            }
            Btn {visible:!pane.rip&&!pane.entry.loopback;objectName:"igpAdvanced";compact:true;symbol:pane.tuning?"caret-down":"caret-right";text:pane.ospf?"Дополнительные параметры":"Метрика и таймеры";onClicked:pane.tuning=!pane.tuning}
            Column {
                width:parent.width;visible:pane.tuning&&!pane.entry.loopback&&pane.ospf;spacing:8
                RowLayout {
                    width:parent.width
                    ConfigField {id:cost;Layout.fillWidth:true;label:"Стоимость";placeholder:"Авто · "+(pane.entry.cost||1);hint:"Оставьте поле пустым для расчёта по скорости порта либо задайте число от 1 до 65535. OSPF выбирает путь с меньшей суммой."}
                    ConfigField {id:priority;Layout.fillWidth:true;label:"Приоритет";hint:"От 1 до 255. При 0 порт не участвует в выборах DR и BDR."}
                }
                ConfigField {id:mtu;objectName:"ospfMtu";label:"MTU порта, байт";hint:"От 576 до 1500. Это предел для всех IPv4-пакетов на порту. При разных MTU соседство OSPF может застрять на ExStart или Exchange."}
                Para {text:"Тип сети";strong:true;small:true}
                Choice {id:media;width:parent.width;objectName:"ospfMedia";model:["Авто","Общая сеть","Точка — точка"]
                    help:"На прямом кабеле два маршрутизатора обмениваются напрямую. В общей сети через коммутатор выбираются DR и BDR."}
                Para {visible:media.currentIndex===0;small:true;text:pane.entry.point?"На прямой линии выборов DR нет.":"В общей сети приоритет влияет на выборы DR и BDR."}
                RowLayout {
                    width:parent.width
                    ConfigField {id:hello;Layout.fillWidth:true;label:"Hello, с";hint:"Как часто отправлять приветствие. На одной линии у соседей интервалы должны совпадать."}
                    ConfigField {id:dead;Layout.fillWidth:true;label:"Dead, с";hint:"Сколько ждать без Hello до потери соседства. Выберите больше интервала Hello, обычно в четыре раза."}
                    ConfigField {id:retry;Layout.fillWidth:true;label:"Повтор, с";hint:"Через сколько секунд повторять запрос или не подтверждённое соседом объявление."}
                }
                ConfigField {id:rid;label:"Router ID";placeholder:pane.setup.automatic||"Автоматически";hint:"Уникальный идентификатор маршрутизатора. Оставьте поле пустым для автоматического выбора."}
            }
            Column {
                visible:pane.tuning&&!pane.entry.loopback&&pane.enhanced;width:parent.width;spacing:8
                ConfigField {id:bandwidth;label:"Полоса, кбит/с";placeholder:"По скорости порта";hint:"Для метрики используется самое узкое звено пути. Физическая скорость кабеля останется прежней."}
                ConfigField {id:delay;label:"Задержка в десятках мкс";placeholder:"По типу порта";hint:"Задержки портов по пути складываются. Например, значение 10 добавляет к расчёту 100 мкс. Физическое время передачи останется прежним."}
                RowLayout {
                    width:parent.width;visible:!passive.checked
                    ConfigField {id:eiHello;Layout.fillWidth:true;label:"Hello EIGRP, с";hint:"Интервал приветствий на этой линии. Обычно 5 секунд. Интервал у соседей может различаться."}
                    ConfigField {id:eiHold;Layout.fillWidth:true;label:"Hold, с";hint:"Как долго сосед будет ждать сообщений от этого порта. Обычно в три раза дольше Hello."}
                }
                Para {visible:!passive.checked&&Number(eiHold.value)<=Number(eiHello.value);small:true;color:Theme.amber
                    text:"Сосед может потерять связь до следующего приветствия. Увеличьте Hold."}
            }
            Btn {width:parent.width;objectName:"igpApply";primary:true;symbol:"check";text:pane.entry.enabled?"Сохранить изменения":"Включить "+pane.title;onClicked:pane.save()}
        }
        Column {
            width:parent.width;visible:!!pane.setup.process;spacing:6
            Txt {strong:true;text:"Объявления сетей"}
            Repeater {
                model:pane.setup.selectors||[]
                delegate:RowLayout {
                    required property var modelData
                    width:parent.width
                    Column {
                        Layout.fillWidth:true;Layout.preferredWidth:140;spacing:2
                        Txt {width:parent.width;wrapMode:Text.Wrap;text:modelData.network+(pane.ospf?"   ·   "+modelData.area:"");mono:true;font.pixelSize:13}
                        Para {text:(modelData.names||"Нет портов")+(pane.rip?"":"   ·   "+modelData.wild);small:true;define:false}
                    }
                    Btn {compact:true;symbol:"trash";danger:true;help:"Прекратить объявление этой сети на всех подходящих портах";onClicked:if(panel.apply(pane.kind,{action:"remove",network:modelData.network,wild:modelData.wild,area:modelData.area}))pane.fill()}
                }
            }
            Btn {visible:!pane.confirmStop;compact:true;danger:true;text:"Отключить "+pane.title;onClicked:pane.confirmStop=true}
            Para {visible:pane.confirmStop;text:"Удалить все настройки "+pane.title+" на этом маршрутизаторе?"}
            RowLayout {
                visible:pane.confirmStop
                Btn {danger:true;outline:true;text:"Удалить";onClicked:if(panel.apply(pane.kind,{action:"stop"}))pane.init()}
                Btn {text:"Отмена";onClicked:pane.confirmStop=false}
            }
        }
    }
    Column {
        visible:pane.page===0&&!!pane.setup.process;width:parent.width;spacing:8
        RowLayout {
            width:parent.width
            Txt {strong:true;text:pane.ospf?"ID   "+pane.setup.automatic:pane.rip?"RIPv2":"AS   "+pane.setup.process}
            Item {Layout.fillWidth:true}
            Txt {small:true;muted:true;text:"Маршрутов   "+(pane.live.count||0)}
        }
        Repeater {
            model:pane.ospf&&pane.page===0?(pane.live.translators?.length||0):0
            Para {
                required property int index
                objectName:"nssaRole"+index
                readonly property var t:pane.live.translators?.[index]||({})
                small:true
                text:"NSSA "+t.area+"   ·   "+(t.always?"Постоянный перевод LSA 7 в 5":t.seconds?
                    "Перевод ещё "+t.seconds+" с. Выбран "+t.winner:t.active?"Этот ABR переводит LSA 7 в 5":"LSA 7 переводит "+t.winner)
            }
        }
        Column {
            visible:pane.rip;width:parent.width;spacing:7
            Para {objectName:"ripFull";small:true;text:"Полных рассылок  "+(pane.live.full||0)+"    ·    По изменению  "+(pane.live.triggered||0)+
                "\nДо следующей полной рассылки  "+(pane.live.next||0)+" с"}
            Btn {compact:true;outline:true;width:parent.width;objectName:"ripRules"
                text:"Пути и таймеры";help:"Сколько путей оставить, когда их удалять и какие сети объявлять";onClicked:pane.page=4}
            Para {text:"От кого пришли обновления";strong:true;muted:false}
            Para {visible:!pane.live.sources?.length;small:true;text:"Обновлений пока нет. Проверьте адреса и включите обмен на порту соседнего роутера."}
            Repeater {
                model:pane.rip&&pane.page===0?(pane.live.sources?.length||0):0
                delegate:Column {
                    id:source
                    width:parent.width;spacing:2
                    required property int index
                    readonly property var row:pane.live.sources?.[index]||({})
                    Txt {mono:true;small:true;strong:true;text:(source.row.from||"")+"   "+(source.row.port||"");objectName:"ripSpeaker"+source.index}
                    Para {small:true;text:"Последнее  "+(source.row.age||0)+" с назад    ·    Ответов  "+(source.row.responses||0)}
                }
            }
        }
        Para {
            visible:!pane.rip&&!pane.live.neighbors?.length
            text:!pane.ports.some(p=>p.used&&p.enabled&&!p.passive)?"Нет активной линии для обмена. Включите протокол на порту к соседу и снимите отметку «Пассивный интерфейс»."
                :"Пока нет соседей. Запустите симуляцию и сверьте "+(pane.ospf?"область и маску":"номер AS")+" на обоих концах линии."
        }
        Repeater {
            // Stable delegates keep the press and keyboard focus while the timer updates.
            model:pane.page===0?(pane.live.neighbors?.length||0):0
            delegate:Column {
                id:peer
                required property int index
                readonly property var item:pane.live.neighbors?.[index]||({})
                readonly property string key:(item.port||"")+"@"+(item.ip||"")
                width:parent.width;spacing:3
                Rectangle {width:parent.width;height:1;color:Theme.edge}
                RowLayout {
                    width:parent.width;spacing:3
                    Btn {visible:pane.ospf;objectName:"ospfPeer"+peer.index;compact:true;alignLeft:true;Layout.fillWidth:true;Layout.preferredWidth:145
                        symbol:pane.expandedPeer===peer.key?"caret-down":"caret-right";text:peer.item.ip||""
                        help:"Как установилось соседство и что значит текущее состояние"
                        onClicked:pane.expandedPeer=pane.expandedPeer===peer.key?"":peer.key}
                    Txt {visible:!pane.ospf;text:peer.item.ip||"";mono:true;Layout.fillWidth:true}
                    Txt {text:peer.item.state||"";strong:true;small:true;color:["Full","Up","2-Way"].includes(text)?Theme.green:Theme.amber}
                }
                Para {text:(peer.item.port||"")+"   ·   "+(peer.item.note||"")+"   ·   "+(peer.item.hold||0)+" с";small:true}
                Para {visible:pane.enhanced;small:true;text:"SRTT  "+(peer.item.srtt||0)+" мс   ·   Повтор через "+(peer.item.rto||0)+" мс"}
                Column {
                    visible:pane.ospf&&pane.expandedPeer===peer.key;width:parent.width;spacing:6
                    Para {small:true;strong:true;muted:false;text:peer.item.history||""}
                    Para {small:true;text:pane.explain(peer.item.state,peer.item.role)}
                    Para {small:true;text:"Запросов  "+(peer.item.requests||0)+"   ·   Без ACK  "+(peer.item.pending||0)+"\nДо потери связи  "+(peer.item.hold||0)+" из "+(peer.item.dead||0)+" с"}
                }
            }
        }
        RowLayout {
            visible:pane.ospf;width:parent.width;spacing:4
            Btn {compact:true;Layout.fillWidth:true;objectName:"ospfDatabase";text:"База LSA   "+(pane.live.lsa||0);outline:true
                help:"Объявления по областям, версии записей и счётчики обмена";onClicked:pane.page=3}
            Btn {compact:true;Layout.fillWidth:true;objectName:"ospfRules";text:"Обмен сетями";outline:true
                help:"Выбор равных путей, передача внешних сетей и суммарные маршруты";onClicked:pane.page=4}
        }
        Btn {visible:pane.enhanced;compact:true;outline:true;width:parent.width;objectName:"eiRules"
            text:"Пути и роль роутера";help:"Как делить трафик между линиями и ограничить работу филиала";onClicked:pane.page=4}
        Txt {strong:true;text:"Порты"}
        Repeater {
            model:pane.ports
            delegate:Btn {
                required property int index
                required property var modelData
                width:parent.width;alignLeft:true;compact:true
                symbol:modelData.enabled?"check":"plus"
                iconInk:modelData.enabled&&modelData.used?Theme.green:Theme.sub
                readonly property var line:pane.live.interfaces?.[modelData.name]||({})
                text:modelData.name+"   "+(modelData.enabled?(modelData.passive?"Пассивный":!modelData.used?"Нет связи":pane.ospf?"Область "+modelData.area+(line.wait?"   ·   "+line.wait+" с":line.role?"   ·   "+line.role:""):"Включён"):"Подключить")
                help:modelData.ip+"/"+modelData.prefix+"    "+(modelData.enabled?"Изменить параметры":"Включить обмен маршрутами")+
                    (line.dr?"\nDR "+line.dr+"    BDR "+(line.bdr||"нет"):line.wait?"\nОжидание выборов DR и BDR.":line.role==="P2P"?"\nПрямой обмен без выборов DR.":"")
                onClicked:{port.currentIndex=index;pane.fill();pane.page=1}
            }
        }
        Btn {visible:pane.enhanced;outline:true;objectName:"inspectDual";text:"Как выбран путь";symbol:"arrows-out-cardinal";onClicked:pane.page=2}
    }
    Column {
        visible:pane.page===2&&!!pane.setup.process;width:parent.width;spacing:9
        Para {text:pane.enhanced?"DUAL может сразу перейти на запасной путь, если RD соседа меньше FD. Иначе он сначала запросит путь у соседей.":pane.ospf?"Сначала OSPF ищет путь внутри области, затем через другие области и внешние сети. Несколько строк для одной сети показывают равные пути.":"Чем меньше число переходов, тем ближе сеть. При 16 переходах путь недоступен."}
        Para {visible:pane.enhanced;small:true;text:"Запросы   "+(pane.live.queries||0)+"     Ответы   "+(pane.live.replies||0)+"     Повторы   "+(pane.live.retries||0)}
        Para {visible:pane.enhanced&&!!(pane.live.probes||pane.live.answers||pane.live.resets);small:true
            text:"SIA   "+(pane.live.probes||0)+" запросов, "+(pane.live.answers||0)+" ответов. Сбросов соседства   "+(pane.live.resets||0)}
        Repeater {
            model:pane.rip&&pane.page===2?(pane.live.database?.length||0):0
            delegate:Column {
                id:rib
                required property int index
                readonly property var row:pane.live.database?.[index]||({})
                width:parent.width;spacing:4
                Rectangle {width:parent.width;height:1;color:Theme.edge}
                RowLayout {
                    width:parent.width;spacing:3
                    Txt {text:rib.row.prefix||"";mono:true;strong:true;small:true;Layout.fillWidth:true;objectName:"ripNetwork"+rib.index}
                    Txt {text:rib.row.gone?"16 · Отозван":"Метрика  "+(rib.row.metric||0);small:true;color:rib.row.gone?Theme.amber:Theme.sub}
                }
                Para {
                    small:true;muted:false
                    text:!rib.row.from?"Своя сеть больше не объявляется.":
                         (rib.row.gone?"От ":rib.row.next!==rib.row.from?"Через "+rib.row.next+"   ·   От ":"Через ")+rib.row.from+"   ·   "+rib.row.port+
                         (rib.row.tag?"    ·    Метка "+rib.row.tag:"")
                }
                Para {small:true;objectName:"ripTime"+rib.index
                    text:rib.row.gone?"До удаления  "+(rib.row.seconds||0)+" с"+(rib.row.hold?"   ·   Удержание  "+rib.row.hold+" с":""):
                        "Обновлён "+(rib.row.age||0)+" с назад    ·    Ещё "+(rib.row.seconds||0)+" с"}
                Rectangle {
                    width:parent.width;height:3;radius:1;color:Theme.edge
                    Rectangle {height:parent.height;radius:1;color:rib.row.gone?Theme.amber:Theme.accent
                        width:parent.width*Math.min(1,(rib.row.seconds||0)/Math.max(1,rib.row.gone?pane.setup.flush-pane.setup.invalid:pane.setup.invalid)||0)}
                }
            }
        }
        Para {visible:!pane.live.count&&!pane.live.alternatives?.length&&!pane.live.entries;text:"Удалённых сетей пока нет. Проверьте, объявлены ли сети за соседним маршрутизатором."}
        Repeater {
            model:pane.page===2&&!pane.rip?(pane.enhanced?pane.live.alternatives:pane.live.learned)||[]:[]
            delegate:Column {
                id:route
                required property var modelData
                width:parent.width;spacing:5
                Rectangle {width:parent.width;height:1;color:Theme.edge}
                RowLayout {
                    width:parent.width
                    Txt {text:route.modelData.prefix;mono:true;strong:true;Layout.fillWidth:true}
                    Txt {text:pane.enhanced?(route.modelData.active?"Поиск":"FD  "+route.modelData.fd):"Метрика  "+route.modelData.metric;small:true;color:route.modelData.active?Theme.amber:Theme.sub}
                }
                Para {visible:pane.enhanced&&!!route.modelData.waiting;small:true;color:Theme.amber;text:"Ожидаем ответ\n"+(route.modelData.waiting||"")}
                Para {visible:!pane.enhanced;small:true;text:(route.modelData.code?route.modelData.code+"   ·   ":"")+"Через "+(route.modelData.next||"")+"   ·   AD  "+(route.modelData.distance||0)}
                Repeater {
                    model:route.modelData.paths||[]
                    delegate:Column {
                        required property var modelData
                        width:parent.width;spacing:2
                        RowLayout {
                            width:parent.width
                            Txt {text:modelData.ip;mono:true;Layout.fillWidth:true}
                            Txt {text:modelData.role;small:true;strong:true;color:modelData.role==="Основной"?Theme.green:Theme.sub}
                        }
                        Para {text:"RD   "+modelData.rd+"     С учётом линии   "+modelData.total;small:true}
                        Para {visible:route.modelData.shares>1&&modelData.share>0;small:true;color:Theme.green
                            text:"Доля потоков   "+(modelData.share||0)+" из "+(route.modelData.shares||0)}
                    }
                }
            }
        }
        Para {visible:pane.rip?pane.live.entries>64:pane.live.count>(pane.enhanced?40:64);small:true;text:"Весь список доступен через "+(pane.rip?"show ip rip database":"show ip route")+" в терминале."}
    }
}
