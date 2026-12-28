import QtQuick
import QtQuick.Layouts
Column {
    id:page
    required property var panel
    readonly property var app:panel.app
    readonly property int uid:panel.uid
    readonly property bool bridge:["switch","ap"].includes(panel.dataMap.type)
    readonly property var info:{let t=app.heartbeat;return sim.monitoringInfo(uid)}
    readonly property var latest:info.latest||({})
    readonly property var events:info.notices||[]
    readonly property var rows:info.results||[]
    readonly property var cfg:panel.dataMap.monitoring||({})
    readonly property var pages:["poll","query","agent","events"]
    readonly property var tabNames:["Нагрузка","OID","Агент","События"]
    readonly property string part:app.study.part
    property int tab:0
    property bool details:false
    property bool fresh:false
    readonly property bool poll:tab===0
    readonly property bool query:tab===1
    readonly property bool running:!!info.polling
    readonly property bool live:poll&&running
    readonly property var peers:{
        let r=app.revision, agents=[]
        for(let dev of sim.devices){
            if(!dev.agent||dev.id===uid)continue
            let all=dev.managed?[{name:"Vlan",ip:dev.managed}]:(sim.info(dev.id).ports||[])
            for(let p of all)if(p.ip)agents.push({ip:p.ip,name:dev.name+"  "+p.ip})
        }
        return agents
    }
    readonly property var catalogue:[
        ["Имя узла","1.3.6.1.2.1.1.5.0"],["Место установки","1.3.6.1.2.1.1.6.0"],["Время работы","1.3.6.1.2.1.1.3.0"],
        ["Число интерфейсов","1.3.6.1.2.1.2.1.0"],["Имена всех портов","1.3.6.1.2.1.2.2.1.2"],["Состояние портов","1.3.6.1.2.1.2.2.1.8"],
        ["Получено байт","1.3.6.1.2.1.31.1.1.1.6"],["Передано байт","1.3.6.1.2.1.31.1.1.1.10"],
        ["Ошибки приёма","1.3.6.1.2.1.2.2.1.14"],["Сбросы очереди","1.3.6.1.2.1.2.2.1.19"],
        ["Широковещательные кадры","1.3.6.1.2.1.31.1.1.1.9"],["MTU интерфейсов","1.3.6.1.2.1.2.2.1.4"]
    ]
    spacing:9
    function open(){
        let pos=pages.indexOf(part)
        tab=pos>=0?pos:running?0:bridge?2:0
        let a=part?String(app.study.pointer.extra||"").split(" "):[]
        addr.text=a[0]||info.target||(peers.length===1?peers[0].ip:"")
        indexField.value=String(a[1]||info.index||1)
    }
    function run(action){
        let o={op:"snmp",action:action}
        if(action==="settings"){
            Object.assign(o,{enabled:listen.checked,receiver:listenEvents.checked,community:community.value,allowed:allowed.value,
                location:location.value,contact:contact.value,traps:to.value,inform:confirmEvents.checked})
            if(bridge)Object.assign(o,{vlan:vid.currentText,ip:ip.value,prefix:prefix.value,gateway:gateway.value})
            panel.apply(o);return
        }
        if(action==="query"||action==="start"){
            Object.assign(o,{address:addr.text,group:group.value,interval:interval.value,index:indexField.value,
                oid:path.value,method:method.currentIndex,rows:recordCount.value})
        }
        if(sim.configure(uid,o)){
            fresh=action==="query"
            if(action==="start")details=false
            if(!sim.running&&["query","start"].includes(action))app.message("Нажмите «Пуск», чтобы начался обмен пакетами.")
        }
    }
    function jump(i){tab=i;details=false}
    Component.onCompleted:open()
    onPartChanged:if(pages.includes(part))Qt.callLater(open)
    RowLayout{
        width:parent.width;spacing:4
        Txt {text:"SNMPv2c";strong:true;Layout.fillWidth:true;small:true}
        Txt {visible:!!page.info.enabled;text:"Агент включён";small:true;color:Theme.green}
        Btn {compact:true;text:"";symbol:"question";help:"Агент отвечает на вопросы об устройстве. Во вкладке «Нагрузка» можно измерить скорость его порта. Для отдельных значений используйте OID.";onClicked:page.app.openDictionary("SNMP")}
    }
    RowLayout {
        width:parent.width;spacing:2
        Repeater {
            model:page.tabNames
            Btn {required property int index;required property string modelData
                objectName:"snmpTab"+index;text:modelData;active:page.tab===index;compact:true;Layout.fillWidth:true
                onClicked:page.jump(index)}
        }
    }
    Column {
        visible:page.tab===2;width:parent.width;spacing:8
        Para {visible:page.bridge;text:"Выделите адрес для управления в той VLAN, откуда администратор сможет опрашивать устройство."}
        Column {
            visible:page.bridge;width:parent.width;spacing:8
            RowLayout {
                width:parent.width
                ConfigField {id:ip;label:"IPv4 управления";Layout.fillWidth:true;value:page.cfg.ip||"";placeholder:"10.19.0.2"}
                ConfigField {id:prefix;Layout.preferredWidth:78;label:"Префикс";value:String(page.cfg.prefix||24)}
            }
            RowLayout {
                width:parent.width
                Para {text:"VLAN управления";small:true;strong:true;Layout.fillWidth:true}
                Choice {id:vid;objectName:"snmpVlan";Layout.preferredWidth:98;model:page.info.vlans||["1"];currentIndex:Math.max(0,model.indexOf(String(page.cfg.vlan||1)))}
            }
            ConfigField {id:gateway;label:"Шлюз";value:page.cfg.gateway||"";placeholder:"Для других сетей"}
            Rule {}
        }
        Check {id:listen;objectName:"snmpEnabled";text:"Отвечать на опрос  ·  UDP 161";checked:!!page.cfg.enabled}
        Check {id:listenEvents;objectName:"snmpReceiver";text:"Принимать события  ·  UDP 162";checked:!!page.cfg.receiver}
        ConfigField {id:community;visible:listen.checked||listenEvents.checked;label:"Группа SNMP";value:page.cfg.community||"lab";hint:"Только учебное название. SNMPv2c передаёт его в открытом виде."}
        Para {visible:listen.checked||listenEvents.checked;small:true;text:"Только чтение. Имя группы передаётся открыто."}
        Column {
            visible:listen.checked;width:parent.width;spacing:8
            ConfigField {id:location;label:"Место установки";value:page.cfg.location||"";placeholder:"Офис, стойка 5"}
            Btn {id:extra;compact:true;checkable:true;checked:!!page.cfg.allowed||!!page.cfg.traps||!!page.cfg.contact;symbol:checked?"caret-down":"caret-right";text:"Доступ и уведомления"}
            Column {
                visible:extra.checked;spacing:8;width:parent.width
                ConfigField {id:allowed;label:"Принимать запросы от";value:page.cfg.allowed||"";placeholder:"Любой узел или сеть /24";hint:"Укажите IPv4, сеть с префиксом или оставьте поле пустым."}
                EndpointField {id:to;label:"Получатель событий";value:page.cfg.traps||""}
                Check {id:confirmEvents;objectName:"snmpInform";checked:!!page.cfg.inform;visible:!!to.value
                    text:"Ждать подтверждение Inform"
                    help:"Trap отправляется один раз. С Inform агент при потере ответа повторит сообщение, а получатель покажет событие один раз."}
                ConfigField {id:contact;label:"Контакт";value:page.cfg.contact||"";placeholder:"Дежурный инженер"}
            }
        }
        Para {visible:!!page.info.inform&&!!page.info.enabled;small:true;text:"Подтверждено   "+(page.info.confirmed||0)+"    Повторов   "+(page.info.noticeRetries||0)+"    Без ответа   "+(page.info.expired||0)}
        Btn {primary:true;objectName:"snmpSave";symbol:"check";width:parent.width;text:"Применить";onClicked:page.run("settings")}
        Para {visible:!!page.info.enabled;small:true;text:"Запросов    "+(page.info.accepted||0)+"    Отклонено    "+(page.info.filtered||0)+"\nОтправлено событий    "+(page.info.sent||0)}
    }
    Column {
        visible:page.poll||page.query;spacing:9;width:parent.width
        Para {visible:!page.live&&!page.query&&page.peers.length===0;text:"Включите агент SNMP на соседнем устройстве. Затем укажите здесь его адрес и номер порта."}
        Column {
            visible:!page.running;spacing:8;width:parent.width
            RowLayout{
                width:parent.width
                Field {id:addr;objectName:"snmpPeer";Layout.fillWidth:true;Layout.minimumWidth:90;placeholderText:"IPv4 агента";help:"Адрес устройства, с которого нужно получить данные"}
                Choice {id:devices;Layout.preferredWidth:Math.min(116,parent.width*.42);visible:count>0;model:page.peers.map(v=>v.name);displayText:"Агенты";onActivated:addr.text=page.peers[currentIndex].ip}
            }
            RowLayout {
                width:parent.width
                ConfigField {id:group;Layout.fillWidth:true;label:"Группа";value:"lab";hint:"Должна совпадать с именем группы агента. Передаётся открыто."}
                ConfigField {id:indexField;visible:page.poll;label:"Порт №";Layout.preferredWidth:72;value:"1";hint:"Индекс интерфейса в таблице агента. Счёт начинается с 1. Чтобы найти номер, запросите имена всех портов на вкладке OID."}
                ConfigField {id:interval;visible:page.poll;label:"Период, с";Layout.preferredWidth:78;value:String(page.info.interval||2)}
            }
            Column {
                visible:page.query;spacing:8;width:parent.width
                Choice {
                    id:preset;objectName:"oidCatalogue";width:parent.width;model:page.catalogue.map(c=>c[0])
                    onActivated:{path.value=page.catalogue[currentIndex][1];method.currentIndex=currentIndex>3?2:0}
                }
                ConfigField {id:path;label:"OID";value:"1.3.6.1.2.1.1.5.0";hint:"Числовой адрес значения в таблице агента."}
                Choice {id:method;width:parent.width;objectName:"oidMethod";model:["Get  ·  одно значение","GetNext  ·  следующее поле","GetBulk  ·  несколько полей","Walk  ·  вся ветвь OID"]}
                ConfigField {id:recordCount;label:method.currentIndex===3?"Строк в запросе":"Строк";visible:method.currentIndex>=2;value:"10"}
            }
            Btn {primary:true;objectName:"snmpRun";width:parent.width;enabled:!page.info.pending&&!!addr.text
                symbol:page.query?"arrow-right":"pulse";text:page.query?"Запросить":"Следить за портом";onClicked:page.run(page.query?"query":"start")}
        }
        RowLayout{
            width:parent.width;visible:page.running
            Para {text:(page.info.target||"")+"  ·  № "+page.info.index;Layout.fillWidth:true;strong:true;muted:false;mono:true;small:true}
            Btn {objectName:"snmpStop";compact:true;outline:true;text:"Остановить";onClicked:page.run("stop")}
        }
        Para {visible:page.query&&page.running;text:"Остановите регулярный опрос, чтобы отправить отдельный запрос."}
        Para {visible:!!text&&(!page.live||!page.latest.ok);text:page.info.state||"";small:true;color:page.info.good?Theme.green:page.info.pending?Theme.sub:Theme.red}
        Column {
            visible:page.poll&&(page.info.samples||[]).length>0;spacing:7;width:parent.width
            RowLayout {
                width:parent.width;visible:!!page.latest.ok
                Txt {text:(page.latest.host||"")+"   "+(page.latest.name||"");elide:Text.ElideRight;strong:true;Layout.fillWidth:true}
                Txt {strong:true;small:true;color:page.latest.oper===1?Theme.green:Theme.red;text:page.latest.oper===1?"Работает":page.latest.admin===2?"Выключен":"Нет сигнала"}
            }
            PortLoad {width:parent.width;values:page.info.samples||[]}
            Para {small:true;text:"Ответы    "+(page.info.replies||0)+"      Пропуски    "+(page.info.lost||0)+"      Каждые "+(page.info.interval||1)+" с"}
            Para {
                visible:!!page.latest.ok&&!!(page.latest.errors||page.latest.discards||page.latest.failed)
                small:true;color:Theme.amber
                text:"Ошибки приёма   "+page.latest.errors+"    Сбросы очереди   "+page.latest.discards+"    Ошибки передачи   "+page.latest.failed
            }
            Btn {visible:!!page.latest.ok;compact:true;symbol:page.details?"caret-down":"caret-right";text:"Счётчики и время работы";onClicked:page.details=!page.details}
            Para {visible:page.details&&!!page.latest.ok;small:true;text:"Принято    "+page.latest.rx+" Б\nПередано    "+page.latest.tx+" Б\nСкорость порта    "+page.latest.mbps+" Мбит/с\nMTU    "+page.latest.mtu+" Б\nШироковещательных    "+page.latest.broadcast+"\nМногоадресных    "+page.latest.multicast+"\nАгент запущен    "+page.latest.uptime+" с назад"}
        }
        Column {
            width:parent.width;spacing:8;visible:page.query&&!page.running&&page.rows.length>0&&page.fresh
            Repeater {
                model:parent.visible?page.rows:[]
                Column {
                    required property var modelData
                    spacing:4;width:parent.width
                    Rule {}
                    Para {text:modelData.name+"    "+(modelData.value||"—");strong:true;muted:false;define:false}
                    Para {text:modelData.oid;mono:true;small:true;define:false}
                }
            }
            Btn {compact:true;visible:page.rows.length>0&&!page.rows[page.rows.length-1]?.end;text:"Продолжить";symbol:"arrow-right";onClicked:{path.value=page.rows[page.rows.length-1].oid;if(!method.currentIndex)method.currentIndex=1;page.run("query")}}
        }
    }
    Column {
        visible:page.tab===3;width:parent.width;spacing:9
        Para {text:page.info.receiver?"Сюда приходят уведомления Trap и Inform. Укажите адрес этого устройства и ту же группу на агенте.":"Чтобы получать события, откройте «Агент» и включите приём событий."}
        Btn {visible:!page.info.receiver;outline:true;text:"Настроить приём";onClicked:page.jump(2)}
        Para {visible:!!page.info.receiver&&page.events.length===0;text:"Событий пока нет."}
        Btn {visible:page.events.length>0;compact:true;symbol:"trash";text:"Очистить журнал";onClicked:page.run("clear")}
        Repeater {
            model:page.tab===3?page.events:[]
            Column {
                required property var modelData
                width:parent.width;spacing:4
                Rule {}
                Para {text:Number(modelData.time).toFixed(2)+" с    "+modelData.address+(modelData.inform?"    Inform":"    Trap");mono:true;small:true}
                Para {text:(modelData.port?modelData.port+"   ":"")+(modelData.kind===3?"Связь потеряна":modelData.kind===4?"Связь восстановлена":"Запуск агента");strong:true;color:modelData.kind===3?Theme.red:Theme.green}
            }
        }
    }
}
