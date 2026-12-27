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
    property string expandedPeer:""
    property bool tuning:false
    property bool confirmStop:false
    property int page:0
    property bool ready:false
    spacing:10

    function poll(){
        if(!visible||!setup.process)return
        if(ospf&&page===3)details=sim.routingInfo(panel.uid,"ospf-db",true)
        else if(page===0||page===2)live=sim.routingInfo(panel.uid,kind,true)
    }
    function syncStub(){
        let text=area.value.trim()
        let n=text.includes(".")?text.split(".").reduce((v,s)=>256*v+Number(s),0):Number(text)
        stub.checked=(setup.stubs||[]).includes(String(n))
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
        cost.value=String(a.cost||1)
        priority.value=String(a.priority??1)
        media.currentIndex=a.media||0
        hello.value=String(a.hello||10)
        dead.value=String(a.dead||40)
        retry.value=String(a.retransmit||5)
        syncStub()
        delay.value=a.delay?String(a.delay):""
        bandwidth.value=a.bandwidth?String(a.bandwidth):""
        passive.checked=!!a.passive
        confirmStop=false
    }
    function init(){
        if(!ready)return
        live={};details={};expandedPeer="";tuning=false;lastSample=0
        let first=ports.findIndex(p=>p.name===panel.app.desiredPort)
        if(first<0)first=ports.findIndex(p=>!p.enabled&&p.used)
        port.currentIndex=ports.length?Math.max(0,first):-1
        let part=panel.app.study.part
        page=ospf&&part==="database"?3:ospf&&part==="routes"?2:part==="ports"?1:setup.process&&!panel.app.desiredPort?(part==="dual"&&enhanced?2:0):1
        fill();poll()
    }
    function save(){
        let v={action:"port",process:pid.value,port:entry.name,passive:passive.checked}
        if(ospf)Object.assign(v,{area:area.value,cost:cost.value,priority:priority.value,rid:rid.value,media:media.currentIndex,hello:hello.value,dead:dead.value,retransmit:retry.value,stub:stub.checked})
        if(enhanced)Object.assign(v,{bandwidth:bandwidth.value,delay:delay.value})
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
            Para {visible:!!pane.entry.name&&!pane.entry.used;small:true;color:Theme.amber;text:"Линия сейчас не работает. Проверьте кабель и состояние порта."}
            RowLayout {
                visible:!pane.rip;width:parent.width
                ConfigField {id:pid;Layout.fillWidth:true;label:pane.ospf?"Номер процесса":"AS"
                    hint:pane.ospf?"Местный номер от 1 до 65535. У соседа он может быть другим.":"От 1 до 65535. Изменение номера на этом устройстве перезапустит соседство на всех портах EIGRP."}
                ConfigField {id:area;Layout.fillWidth:true;label:"Область OSPF";visible:pane.ospf;onValueChanged:if(pane.ready)pane.syncStub();hint:"Соседи в одной сети должны находиться в одной области."}
            }
            Para {
                small:true
                text:(pane.rip?"RIPv2 охватит сеть ":"Сеть ")+(pane.entry.network||"")+(pane.rip?"":"  ·  wildcard "+(pane.entry.wild||""))+"\nПорты  "+(pane.entry.names||"")
            }
            Check {id:passive;objectName:"igpPassive";width:parent.width;text:"Пассивный интерфейс";help:"Другие соседи узнают об этой сети. На самом порту маршрутизатор не будет рассылать служебные сообщения. Подходит для линии к компьютеру."}
            Btn {visible:!pane.rip;objectName:"igpAdvanced";compact:true;symbol:pane.tuning?"caret-down":"caret-right";text:pane.ospf?"Дополнительные параметры":"Параметры метрики";onClicked:pane.tuning=!pane.tuning}
            Column {
                width:parent.width;visible:pane.tuning&&pane.ospf;spacing:8
                RowLayout {
                    width:parent.width
                    ConfigField {id:cost;Layout.fillWidth:true;label:"Стоимость";hint:"От 1 до 65535. OSPF предпочитает путь с наименьшей суммой стоимостей."}
                    ConfigField {id:priority;Layout.fillWidth:true;label:"Приоритет";hint:"От 1 до 255. При 0 порт не участвует в выборах DR и BDR."}
                }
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
                Check {id:stub;visible:!!area.value&&area.value!=="0"&&area.value!=="0.0.0.0";objectName:"ospfStub";width:parent.width;text:"Тупиковая область";help:"Включите на всех участниках этой области. Внешние сети заменит один маршрут по умолчанию от ABR."}
                ConfigField {id:rid;label:"Router ID";placeholder:pane.setup.automatic||"Автоматически";hint:"Уникальный идентификатор маршрутизатора. Оставьте поле пустым для автоматического выбора."}
            }
            Column {
                visible:pane.tuning&&pane.enhanced;width:parent.width;spacing:8
                ConfigField {id:bandwidth;label:"Полоса, кбит/с";placeholder:"По скорости порта";hint:"Для метрики используется самое узкое звено пути. Физическая скорость кабеля останется прежней."}
                ConfigField {id:delay;label:"Задержка в десятках мкс";placeholder:"По типу порта";hint:"Задержки портов по пути складываются. Например, значение 10 добавляет к расчёту 100 мкс."}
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
                        Txt {text:modelData.network+(pane.ospf?"   ·   "+modelData.area:"");mono:true;font.pixelSize:13}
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
        Para {visible:pane.rip;text:"Список соседей для RIPv2 не ведётся. В разделе «Маршруты» видно, откуда пришло обновление."}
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
        Para {visible:!pane.live.count&&!pane.live.alternatives?.length;text:"Удалённых сетей пока нет. Проверьте, объявлены ли сети за соседним маршрутизатором."}
        Repeater {
            model:pane.page===2?(pane.enhanced?pane.live.alternatives:pane.live.learned)||[]:[]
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
                    }
                }
            }
        }
        Para {visible:pane.live.count>(pane.enhanced?40:64);small:true;text:"Весь список доступен через show ip route в терминале."}
    }
}
