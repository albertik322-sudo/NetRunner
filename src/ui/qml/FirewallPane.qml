import QtQuick
import QtQuick.Layouts
Column {
    id:root
    required property var panel
    readonly property var app:panel.app
    readonly property int uid:panel.uid
    property int page:0
    property int editIndex:-1
    property int update:0
    readonly property var setup:{let sync=app.revision+update;return sim.firewallInfo(uid)}
    readonly property var rules:setup.rules||[]
    readonly property var zones:["Закрыто","LAN","WAN","DMZ","VPN","Гости"]
    readonly property var protocols:[0,1,6,17,47,50]
    readonly property var names:["Любой IP","ICMP","TCP","UDP","GRE","ESP"]
    readonly property var actions:["С ответом","Пропустить","Запретить"]
    property var live:({})
    property bool confirm:false
    spacing:10

    function reload(){let v=sim.firewallInfo(uid);if(JSON.stringify(v)!==JSON.stringify(live))live=v}
    function initial(){
        let chosen=app.study.pointer?.id===uid?app.study.part:""
        open(Math.max(0,["zones","rules","sessions","log","edit","test"].indexOf(chosen)))
    }
    function open(index){page=index;confirm=false;reload();app.revealInspector()}
    function save(values){
        let data={op:"firewall",enabled:setup.enabled,zones:setup.zones,timers:setup.timers,rules:rules.map(x=>Object.assign({},x))}
        if(sim.configure(uid,Object.assign(data,values))){
            update++
            reload()
            app.message(values.clear?"Журнал и сеансы очищены":"Настройки межсетевого экрана сохранены")
            return true
        }
        return false
    }
    function write(index,r){
        let list=rules.slice()
        if(index<0)list.unshift(r)
        else if(r)list[index]=r
        else list.splice(index,1)
        if(save({rules:list}))open(1)
    }
    function swap(a,b){
        let list=rules.slice()
        if(a<0||b<0||b>=list.length)return
        let v=list[a];list[a]=list[b];list[b]=v
        save({rules:list})
    }
    function edit(index){editIndex=index;open(4)}
    function title(r){return zones[r.from]+" → "+zones[r.to]+"    "+names[protocols.indexOf(r.proto)]+(r.port?" / "+r.port+(r.portEnd?"–"+r.portEnd:""):"")+(r.tftp?"   ·   TFTP":"")}
    Component.onCompleted:initial()
    onUidChanged:Qt.callLater(initial)
    Timer {interval:450;repeat:true;running:root.visible&&root.page<=3;onTriggered:root.reload()}
    SectionTabs {
        prefix:"fwTab";names:["Зоны","Правила","Сеансы","Журнал"]
        activeIndex:root.page>3?1:root.page
        onPicked:index=>root.open(index)
        hints:["Назначить зону каждому порту","Порядок разрешений и запретов","Кто ждёт ответа и сколько времени","Почему пакет прошёл или был остановлен"]
    }
    Loader {
        width:parent.width
        sourceComponent:[zonesView,policy,connections,history,form,form][root.page]
    }
    Component {
        id:zonesView
        Column {
            id:binding
            property var changes:({})
            property bool changed:Object.keys(changes).length>0||active.checked!==!!root.setup.enabled
            spacing:10
            Check {id:active;objectName:"fwEnabled";checked:!!root.setup.enabled;text:"Проверять транзитный трафик"}
            Para {
                small:true
                text:active.checked?"LAN — своя сеть, WAN — внешняя. В DMZ удобно разместить доступный извне сервер. Каждый порт относится к одной зоне.":"Проверка соединений отключена. Для быстрого старта назначьте зоны или выберите готовый профиль."
            }
            Repeater {
                model:root.setup.ports||[]
                delegate:RowLayout {
                    id:wire
                    required property var modelData
                    spacing:8;width:binding.width
                    Column {
                        Layout.fillWidth:true;spacing:2
                        Txt {text:wire.modelData.name;color:wire.modelData.up?Theme.green:Theme.sub;strong:true}
                        Txt {text:wire.modelData.ip||"Без адреса";muted:true;font.pixelSize:12}
                    }
                    Choice {
                        Layout.preferredWidth:Math.min(171,binding.width*0.5)
                        model:root.zones
                        objectName:"fwZone"+wire.modelData.name
                        currentIndex:wire.modelData.zone
                        help:"Для закрытого порта пересылка запрещена. Трафик из туннелей относится к зоне VPN."
                        onActivated:{let o=Object.assign({},binding.changes);o[wire.modelData.name]=currentIndex;binding.changes=o}
                    }
                }
            }
            Btn {
                visible:binding.changed;objectName:"saveZones";primary:true;text:"Применить";width:parent.width
                onClicked:if(root.save({enabled:active.checked,zones:Object.assign({},root.setup.zones,binding.changes)}))binding.changes=({})
            }
            Btn {
                visible:!root.rules.length&&!root.setup.enabled
                text:"Назначить зоны и правила";width:parent.width;outline:true;symbol:"shield-check"
                help:"Порт 0 — LAN, порт 1 — WAN, порт 2 — DMZ, порт 3 — гости. Только из LAN можно начинать сеансы в других зонах, кроме гостевой."
                onClicked:if(root.save({defaults:true}))root.open(1)
            }
            Para {visible:binding.changed;text:"При применении настроек список сеансов и счётчики сбросятся.";small:true}
            Rule {}
            Para {small:true;text:"Экран проверяет пакеты между сетями. Для ограничения доступа к самому устройству настройте входящий ACL."}
            Btn {objectName:"fwLimits";symbol:advanced.visible?"caret-down":"caret-right";text:"Таймеры и лимит сеансов";compact:true;onClicked:advanced.visible=!advanced.visible}
            Column {
                id:advanced;width:parent.width;spacing:7;visible:false
                property var t:root.setup.timers||({})
                Para {text:"Время без пакетов, с";strong:true;small:true}
                GridLayout {
                    width:parent.width;columns:2;rowSpacing:8;columnSpacing:8
                    ConfigField {id:handshake;Layout.fillWidth:true;label:"Начало TCP";value:String(advanced.t.handshake||240);hint:"Сколько ждать завершения рукопожатия."}
                    ConfigField {id:tcp;Layout.fillWidth:true;label:"Сеанс TCP";value:String(advanced.t.open||7440);hint:"Для установленного соединения, пока обе стороны не завершили передачу."}
                    ConfigField {id:finish;Layout.fillWidth:true;label:"Конец TCP";value:String(advanced.t.closing||30);hint:"После двух сообщений FIN. На RST экран закрывает сеанс сразу."}
                    ConfigField {id:ping;Layout.fillWidth:true;label:"Ожидание ping";value:String(advanced.t.icmp||60);hint:"До совпавшего ответа по идентификатору и номеру запроса."}
                    ConfigField {id:udp;Layout.fillWidth:true;label:"Запрос UDP";value:String(advanced.t.udp||300);hint:"Пока пакет прошёл только в одну сторону."}
                    ConfigField {id:exchange;Layout.fillWidth:true;label:"Обмен UDP";value:String(advanced.t.exchange||300);hint:"Для обмена в обе стороны, когда сервер уже ответил."}
                }
                ConfigField {id:limit;label:"Число сеансов";value:String(advanced.t.limit||4096);hint:"От 1 до 4096. При заполненной таблице новые отслеживаемые соединения останавливаются."}
                Para {small:true;text:"Сохранение сбросит сеансы и счётчики экрана. Таймеры NAT настраиваются отдельно."}
                Btn {objectName:"fwSaveTimers";text:"Применить таймеры";width:parent.width;primary:true;enabled:!binding.changed
                    onClicked:root.save({timers:{handshake:handshake.value,open:tcp.value,closing:finish.value,udp:udp.value,exchange:exchange.value,icmp:ping.value,limit:limit.value}})}
                Para {visible:binding.changed;text:"Сначала примените изменения зон.";small:true}
            }
            Btn {objectName:"fwGoTest";width:parent.width;outline:true;text:"Проверить пакет";onClicked:root.open(5)}
        }
    }
    Component {
        id:policy
        Column {
            spacing:10
            RowLayout {
                width:parent.width
                Btn {objectName:"fwAdd";Layout.fillWidth:true;primary:true;compact:true;symbol:"plus";text:"Правило";onClicked:root.edit(-1)}
                Btn {objectName:"fwTest";Layout.fillWidth:true;compact:true;outline:true;text:"Проверить пакет";onClicked:root.open(5)}
            }
            Para {text:root.setup.enabled?"Первое совпадение определяет действие. Без правила между разными зонами разрешены только ответы на отслеживаемые запросы.":"Экран выключен. Для применения правил включите проверку во вкладке «Зоны».";small:true}
            Repeater {
                model:root.rules
                delegate:Column {
                    id:entry
                    required property int index
                    required property var modelData
                    width:parent.width;spacing:4
                    Rule {}
                    RowLayout {
                        width:parent.width;spacing:3
                        Txt {text:"№ "+(entry.index+1);muted:true;font.pixelSize:12}
                        Txt {text:root.actions[entry.modelData.action];color:entry.modelData.action===2?Theme.red:Theme.green;strong:true}
                        Item {Layout.fillWidth:true}
                        Btn {objectName:"fwUp"+entry.index;symbol:"caret-up";enabled:entry.index>0;compact:true;help:"Выше по списку";onClicked:root.swap(entry.index,entry.index-1)}
                        Btn {symbol:"caret-down";enabled:entry.index<root.rules.length-1;compact:true;help:"Ниже по списку";onClicked:root.swap(entry.index,entry.index+1)}
                        Btn {objectName:"fwEdit"+entry.index;symbol:"pencil";compact:true;help:"Изменить или удалить правило";onClicked:root.edit(entry.index)}
                    }
                    Para {text:root.title(entry.modelData)+"    ·    "+(root.live.rules?.[entry.index]?.hits||0)+" пак.";muted:false;small:true}
                    Para {visible:!!entry.modelData.source||!!entry.modelData.target;text:(entry.modelData.source||"Любой")+" → "+(entry.modelData.target||"Любой");small:true}
                }
            }
            Para {text:"Запрет нового подключения не прерывает ответы в другом направлении. При изменении настроек открытые сеансы очищаются.";small:true}
        }
    }
    Component {
        id:form
        Column {
            id:editor
            property bool test:root.page===5
            property var rule:!test&&root.editIndex>=0?root.rules[root.editIndex]||{}:({})
            property int proto:(test?[1,6,17,47,50]:root.protocols)[service.currentIndex]||0
            property bool withPort:proto===6||proto===17
            property var result:({})
            property bool ask:false
            property var hosts:sim.devices.filter(d=>d.ip&&d.power)
            spacing:10
            function run(){
                let p=withPort?port.value.trim():""
                let pair=p.split(/\s*[-–]\s*/)
                if((test&&withPort&&!p)||p&&(pair.length>(test?1:2)||pair.some(x=>!/^\d{1,5}$/.test(x)||Number(x)>65535||!Number(x))||Number(pair[0])>Number(pair[1]))){
                    root.app.message(test?"Укажите один порт от 1 до 65535.":"Введите порт или диапазон, например 8000-8090.",true);return
                }
                let o={from:src.currentIndex+1,to:dst.currentIndex+1,source:source.value.trim(),target:target.value.trim(),proto:proto,
                    port:Number(pair[0]),portEnd:Number(pair[1]||0),action:act.currentIndex,tftp:helper.visible&&helper.checked}
                if(test){result=sim.firewallTest(root.uid,o);Qt.callLater(()=>root.app.revealGoal(report))}
                else root.write(root.editIndex,o)
            }
            RowLayout {
                width:parent.width
                Btn {symbol:"arrow-left";compact:true;help:"К правилам";onClicked:root.open(1)}
                Txt {text:editor.test?"Проверить фильтрацию":root.editIndex<0?"Новое правило":"Правило № "+(root.editIndex+1);strong:true}
                Item {Layout.fillWidth:true}
                Btn {visible:!editor.test&&root.editIndex>=0;symbol:"trash";danger:true;compact:true;help:"Удалить";onClicked:editor.ask=true}
            }
            Btn {visible:editor.ask;text:"Удалить правило № "+(root.editIndex+1);danger:true;width:parent.width;outline:true;onClicked:root.write(root.editIndex,null)}
            RowLayout {
                width:parent.width
                Choice {id:src;objectName:"fwFrom";Layout.fillWidth:true;Layout.preferredWidth:100;model:root.zones.slice(1);currentIndex:(editor.rule.from||2)-1;onActivated:editor.result=({})}
                Glyph {symbol:"arrow-right";size:19}
                Choice {id:dst;objectName:"fwTo";Layout.fillWidth:true;Layout.preferredWidth:100;model:root.zones.slice(1);currentIndex:(editor.rule.to||1)-1;onActivated:editor.result=({})}
            }
            RowLayout {
                width:parent.width
                Column {
                    Layout.fillWidth:true;spacing:5
                    Para {text:"Протокол";small:true;strong:true}
                Choice {
                    id:service;objectName:"fwService";width:parent.width
                    model:editor.test?root.names.slice(1):root.names
                    currentIndex:editor.test?1:Math.max(0,root.protocols.indexOf(editor.rule.proto??6))
                    onActivated:editor.result=({})
                }
                }
                ConfigField {id:port;visible:editor.withPort;label:"Порт назначения";Layout.preferredWidth:130;value:editor.test?"80":(editor.rule.port||"").toString()+(editor.rule.portEnd?"-"+editor.rule.portEnd:"");placeholder:editor.test?"Например, 80":"Порт или 80-90";hint:editor.test?"Один номер от 1 до 65535.":"Один номер, диапазон через дефис или пустое поле для всех портов.";onValueChanged:editor.result=({})}
            }
            ConfigField {id:source;label:"Отправитель";placeholder:editor.test?"IP-адрес":"Узел или сеть / префикс";hint:editor.test?"Для проверки укажите один IP.":"Оставьте поле пустым или укажите IP, 10.1.0.0/24 либо 2001:db8:1::/64.";value:editor.test?(editor.hosts[1]?.ip||""):(editor.rule.source||"");onValueChanged:editor.result=({})}
            ConfigField {id:target;label:"Получатель";placeholder:editor.test?"IP-адрес":"Узел или сеть / префикс";hint:editor.test?"Для проверки укажите один IP.":"Оставьте поле пустым или укажите IP, 10.1.0.0/24 либо 2001:db8:1::/64.";value:editor.test?(editor.hosts[0]?.ip||""):(editor.rule.target||"");onValueChanged:editor.result=({})}
            Choice {
                id:act;visible:!editor.test;width:parent.width;objectName:"fwAction"
                model:["Разрешить с ответом","Пропустить без отслеживания","Запретить"]
                currentIndex:editor.rule.action??0
            }
            Check {
                id:helper;width:parent.width;objectName:"fwTftp";text:"Отслеживать передачу TFTP"
                visible:!editor.test&&act.currentIndex===0&&editor.proto===17&&port.value.trim()==="69"
                checked:!!editor.rule.tftp
                help:"После запроса на UDP 69 принять первый подходящий ответ с нового порта этого сервера и запомнить порт для передачи."
            }
            Para {
                small:true
                text:editor.test?"Проверяются выбранные зоны и правила для нового соединения. Пакеты не отправляются. Маршрут, ACL и настройка службы здесь не проверяются.":act.currentIndex===0?"Разрешить запрос и запомнить, от кого ждать ответ. Подходит для TCP, UDP и ping.":act.currentIndex===1?"Пропустить пакеты в одну сторону. Для ответов потребуется обратное правило.":"Остановить все совпадающие пакеты."
            }
            Btn {objectName:"fwRun";primary:true;text:editor.test?"Проверить":root.editIndex<0?"Добавить первым":"Сохранить";width:parent.width;onClicked:editor.run()}
            Para {
                id:report;objectName:"fwReport";visible:!!text;strong:true
                color:editor.result.allowed?Theme.green:Theme.red
                text:editor.result.error||editor.result.result||""
            }
        }
    }
    Component {
        id:connections
        Column {
            spacing:10
            Para {text:"Активные сеансы    "+(root.live.total||0)+" / "+(root.live.timers?.limit||4096);strong:true;muted:false}
            Para {small:true;visible:!!root.live.expired||!!root.live.transfers;text:"Истекло "+(root.live.expired||0)+"   ·   Передачи TFTP "+(root.live.transfers||0)}
            Para {small:true;text:root.live.total?"По таймеру видно, сколько просуществует запись без новых пакетов." +(root.live.total>64?" Показаны первые 64.":""):"Откройте веб-сайт или запросите имя по DNS из внутренней сети. Запрос и ответ появятся здесь. Запись ping исчезнет сразу после ответа."}
            Repeater {
                model:root.live.sessions||[]
                delegate:Column {
                    id:row
                    required property var modelData
                    width:parent.width;spacing:5
                    Rule {}
                    Para {text:row.modelData.flow;small:true;mono:true;muted:false}
                    Para {small:true;text:row.modelData.state+"    ·    "+row.modelData.seconds+" с    ·    ↑ "+row.modelData.tx+"    ↓ "+row.modelData.rx}
                }
            }
        }
    }
    Component {
        id:history
        Column {
            id:journal
            spacing:8
            property int shown:10
            readonly property var events:(root.live.events||[]).filter(e=>!denied.checked||!e.pass)
            RowLayout {
                spacing:14
                width:parent.width
                Txt {text:"Прошло   "+(root.live.allowed||0);small:true;strong:true;color:Theme.green}
                Txt {text:"Запрет   "+(root.live.blocked||0);small:true;strong:true;color:Theme.red}
                Item {Layout.fillWidth:true}
                Btn {compact:true;symbol:"trash";help:"Сбросить счётчики, сеансы и журнал";onClicked:root.confirm=!root.confirm}
            }
            Btn {visible:root.confirm;width:parent.width;outline:true;danger:true;text:"Сбросить счётчики, сеансы и журнал";compact:true;onClicked:if(root.save({clear:true}))root.confirm=false}
            Check {id:denied;objectName:"fwDenied";text:"Только запреты"}
            Para {visible:!journal.events.length;text:denied.checked&&root.live.events?.length?"В последних записях нет запретов.":"Попробуйте отправить ping через экран. Здесь будет видна причина каждого решения."}
            Repeater {
                model:journal.events.slice(0,journal.shown)
                delegate:Column {
                    id:entry
                    required property var modelData
                    width:parent.width;spacing:4
                    Rule {}
                    Para {small:true;strong:true;color:entry.modelData.pass?Theme.green:Theme.red;text:(entry.modelData.pass?"Разрешено":"Запрет")+"    "+root.zones[entry.modelData.from]+" → "+root.zones[entry.modelData.to]+(entry.modelData.rule?"    № "+entry.modelData.rule:"")+"    "+(entry.modelData.time<1?(entry.modelData.time*1000).toFixed(2)+" мс":entry.modelData.time.toFixed(2)+" с")}
                    Para {small:true;mono:true;muted:false;text:entry.modelData.flow;define:false}
                    Para {small:true;text:entry.modelData.reason+(entry.modelData.repeat>1?" × "+entry.modelData.repeat:"")}
                }
            }
            Btn {visible:journal.shown<journal.events.length;text:"Более ранние события";onClicked:journal.shown+=10}
        }
    }
}

