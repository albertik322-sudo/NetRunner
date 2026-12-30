import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
Column {
    id:panel
    required property var app
    required property real space
    property int uid:app.selected
    property var dataMap:app.info
    // A real-time link-state update can arrive while a choice popup is
    // open. Rebuild the edit buffer on edits and selection changes only.
    // The status labels below continue to follow the live simulation.
    property int settingsRevision:0
    readonly property var portSettings:{
        const revision=settingsRevision
        return page==="config"&&uid?sim.info(uid).ports||[]:[]
    }
    Connections {
        target:sim
        function onEdited(){panel.settingsRevision++}
    }
    property bool host:Theme.hosts.includes(dataMap.type)
    property bool router:Theme.routing(dataMap.type)
    property bool sw:dataMap.type==="switch"
    property string page:app.section
    function reportTab(){return ["protocols","services"].includes(page)?deviceSelector.item?.kind||"":""}
    function reportStep(){return page==="protocols"?deviceSelector.item?.reportStep()||0:0}
    function reportPort(){return page==="config"?deviceSelector.item?.reportPort||0:0}
    readonly property bool guided:app.study.focusForm
    readonly property var targetFields:app.study.pointer.form||({})
    spacing:guided?9:12
    component LabelText: Para {font.pixelSize:12;strong:true;muted:true}
    component Apply: Btn {width:parent.width;primary:true;text:"Применить";symbol:"check"}
    component FormField: Column {
        property alias label:fieldName.text
        property alias value:input.text
        property alias hint:input.help
        property alias placeholder:input.placeholderText
        property alias readOnly:input.readOnly
        Layout.preferredWidth:140
        width:parent.width;spacing:5
        LabelText {id:fieldName}
        Field {id:input;objectName:"field"+fieldName.text;Accessible.name:fieldName.text||help||placeholderText;width:parent.width}
    }
    function apply(options){
        if(!sim.configure(uid,options))return
        if(guided)app.study.saved=true
        if(options.op==="host"&&options.dhcp){
            if(guided&&app.study.feedback?.button)app.message(app.study.feedback.text,true)
            else if(!dataMap.power)app.message("Включите питание устройства для запроса DHCP.",true)
            else if(!sim.running)app.message("Сеть на паузе. Продолжите симуляцию для обмена DHCP.")
            else app.message("Запрос DHCP запущен. Ждём ответа сервера.")
            return
        }
        app.message(guided?"Настройки сохранены. Сверьте результат под кнопкой.":"Настройки сохранены в схеме")
    }
    Rectangle {
        id:directions
        property var tip:app.study.pointer
        property bool filled:false
        readonly property bool canFill:visible&&!!tip.form&&!!deviceSelector.item&&typeof deviceSelector.item.fillExample==="function"
                                      &&(!tip.port||tip.port===app.desiredPort)
                                      &&(tip.section!=="services"||tip.part===deviceSelector.item.kind)
        readonly property real textHeight:Math.max(guideText.height,20)+(pinned.visible?pinned.height+8:0)
        width:parent.width;height:textHeight+(again.visible||example.visible?55:21);color:Theme.desk;radius:5
        onTipChanged:{filled=false;lamp.checked=false}
        visible:!!tip.text&&app.selected===tip.id&&app.section===tip.section&&(!tip.port||app.desiredPort===tip.port)
        Para {
            id:guideText;x:10;y:9;width:parent.width-(lamp.visible?80:45);muted:false
            text:directions.visible?directions.tip.text:""
            font.pixelSize:13
        }
        Btn {
            id:lamp;objectName:"formExampleTip";symbol:"lightbulb";compact:true;checkable:true;active:checked||hovered
            x:parent.width-width-37;y:3
            visible:!!directions.tip.example
            help:directions.tip.example||""
            Accessible.name:"Показать пример настройки"
        }
        Para {
            id:pinned;objectName:"formPinnedTip";visible:lamp.visible&&lamp.checked
            x:10;y:Math.max(guideText.height,20)+17;width:parent.width-20;font.pixelSize:13
            text:visible?[directions.tip.example,directions.tip.detail].filter(Boolean).join("\n\n"):""
            muted:false;selectByMouse:true
        }
        Btn {
            id:example;objectName:"fillExample";visible:directions.canFill
            x:5;y:directions.textHeight+14;compact:true;active:true;symbol:"note-pencil"
            text:directions.filled?"Заполнить ещё раз":"Подставить пример"
            help:directions.tip.example||"Заполнить поля для этого шага. Сначала проверьте значения, затем примените настройки."
            onClicked:{
                if(!directions.canFill)return
                if(deviceSelector.item.fillExample(directions.tip.form)===false)return
                directions.filled=true
                let section=panel.page
                let what=section==="routes"?"Добавить маршрут":section==="radio"?"Подключиться":directions.tip.form.dhcp&&section==="config"?"Запросить адрес":"Применить"
                app.message("Проверьте поля и нажмите «"+what+"».")
            }
        }
        Btn {id:again;objectName:"recheckProblem";compact:true;text:"Проверить ещё раз";symbol:"arrows-clockwise";x:5;y:directions.textHeight+14;visible:!!directions.tip.diagnosis;onClicked:panel.app.diagnose()}
        Btn {compact:true;text:"";symbol:"x";x:parent.width-width-3;y:3;help:"Скрыть пояснение";onClicked:app.study.pointer={}}
    }
    Rectangle {
        width:parent.width;visible:!panel.dataMap.power&&(!panel.guided||panel.page!=="physical");height:76;radius:5;color:Theme.tint
        Column {x:10;y:8;spacing:4
            Txt {text:"Питание выключено";strong:true}
            Btn {symbol:"power";text:"Включить";compact:true;onClicked:sim.configure(panel.uid,{op:"power"})}
        }
    }
    Loader {
        id:deviceSelector
        readonly property var owner:panel
        // A jack on the canvas can change while this device and tab stay open.
        // Only a different port needs a fresh form, including any fields that
        // were filled imperatively by a lesson or a previous adapter choice.
        property string editPort:""
        function requestedPort(){return panel.app.desiredPort||panel.portSettings[0]?.name||""}
        onLoaded:if(panel.page==="config")editPort=requestedPort()
        function choosePort(name){
            editPort=name
            panel.app.desiredPort=name
        }
        Connections {
            target:panel.app
            function onDesiredPortChanged(){
                if(panel.page!=="config"||!panel.uid||!deviceSelector.item||
                   deviceSelector.editPort===deviceSelector.requestedPort())return
                deviceSelector.active=false
                deviceSelector.active=true
                panel.app.revealInspector()
            }
        }
        width:parent.width
        sourceComponent:panel.page==="snmp"?monitor:panel.page==="ipv6"?ipv6:panel.page==="equipment"?equipment:panel.page==="tools"?tools:panel.page==="switching"?switching:panel.page==="subinterfaces"?tagged:panel.page==="protection"?protection:panel.page==="protocols"?protocols:panel.page==="radio"?radio:panel.page==="files"?files:panel.page==="cli"?terminal:panel.page==="proxy"?proxyConfig:panel.page==="web"?browser:panel.page==="physical"?physical:panel.page==="services"?services:panel.page==="table"?tables:panel.page==="routes"?routes:panel.host?computer:ports
    }
    Para {
        objectName:"savedStudyStatus"
        visible:panel.guided&&!!text
        text:panel.guided&&(app.study.feedback?.ok||app.study.feedback?.waiting||app.study.feedback?.button||app.study.saved)?app.study.feedback?.text||"":""
        strong:true;font.pixelSize:13
        color:app.study.feedback?.ok?Theme.green:app.study.feedback?.waiting?Theme.sub:Theme.amber
    }
    Btn {
        id:repair
        objectName:"dhcpFix";width:parent.width;compact:true;outline:true;symbol:"arrow-up-right"
        visible:panel.guided&&!!app.study.feedback?.button
        text:app.study.feedback?.button||""
        onVisibleChanged:if(visible)showRepair.restart()
        onYChanged:if(visible)showRepair.restart()
        onClicked:app.study.fixDhcp()
    }
    // Let the explanation wrap and the inspector settle before revealing its action.
    Timer {
        id:showRepair
        interval:40
        onTriggered:if(repair.visible&&panel.guided)panel.app.revealGoal(repair)
    }
    Component {id:monitor;MonitorPane {panel:deviceSelector.owner}}
    Component {id:ipv6;Ipv6Pane {panel:deviceSelector.owner}}
    Component {
        id:computer
        Column {
            id:interfaces
            readonly property int reportPort:cardChoice.currentIndex+1
            property var list:panel.portSettings
            property var card:list[cardChoice.currentIndex]||({})
            readonly property var live:panel.dataMap.ports?.[cardChoice.currentIndex]||card
            property bool multiple:list.length>1
            readonly property var fields:panel.targetFields
            readonly property bool guided:panel.guided&&!multiple&&!!panel.app.study.pointer.form
            readonly property bool autoStep:guided&&fields.dhcp===true
            readonly property bool editable:!guided||!!fields.ip||autoStep||method.currentIndex===1
            readonly property string proposal:{
                let t=panel.app.study.pointer
                return t.diagnosis&&t.id===panel.uid&&t.port===card.name&&method.currentIndex===0?t.extra||"":""
            }
            function fillExample(v){
                if(!!directions.tip.port?card.name!==directions.tip.port:cardChoice.currentIndex>0){
                    panel.app.message("Выберите нужную сетевую карту.",true);return false
                }
                method.currentIndex=v.dhcp?1:0
                if(v.ip!==undefined)ip.value=v.ip
                if(v.prefix!==undefined)prefix.value=String(v.prefix)
                if(v.gateway!==undefined)gateway.value=v.gateway
                if(v.dns!==undefined)dns.value=v.dns
            }
            function display(){
                const data=card.dhcp?live:card
                ip.value=data.ip||""
                prefix.value=String(data.prefix||24)
                gateway.value=data.gateway||""
                dns.value=data.dns||""
                metric.value=String(card.metric||10)
                method.currentIndex=card.dhcp?1:0
            }
            spacing:guided?7:10
            Choice {
                id:cardChoice;objectName:"adapterChoice";width:parent.width
                visible:interfaces.multiple
                model:interfaces.list.map(p=>p.name+"    "+(p.peer||"без кабеля"))
                currentIndex:Math.max(0,interfaces.list.findIndex(p=>p.name===app.desiredPort))
                onActivated:{deviceSelector.choosePort(interfaces.card.name||"");interfaces.display()}
            }
            RowLayout {
                width:parent.width;visible:!interfaces.guided||!interfaces.fields.ip
                LabelText {text:interfaces.guided&&interfaces.live.ip?"IPv4   "+interfaces.live.ip:"IPv4";Layout.fillWidth:true}
                Btn {visible:!interfaces.guided;objectName:"host6";text:"IPv6";compact:true;outline:true;help:"Настроить IPv6, SLAAC и DHCPv6. Открыть соседей и маршруты.";onClicked:{app.desiredPort=interfaces.card.name||"";app.section="ipv6"}}
                Txt {text:panel.dataMap.radio?.enabled?panel.dataMap.radio?.state||"Wi-Fi":interfaces.card.used?"Подключён":"Без кабеля";small:true;color:interfaces.card.used?Theme.green:Theme.amber}
            }
            Choice {id:method;visible:!interfaces.guided||interfaces.autoStep||!!interfaces.card.dhcp;objectName:"addressMethod";help:"Вручную вы выбираете адрес сами. DHCP запрашивает его у сервера в сети.";width:parent.width;model:["Вручную","Автоматически (DHCP)"];currentIndex:interfaces.card.dhcp?1:0}
            RowLayout {
                width:parent.width;spacing:9;visible:interfaces.editable&&(!interfaces.autoStep||method.currentIndex===1&&!!interfaces.card.dhcp)&&(!leaseStatus.probing||method.currentIndex===0)
                FormField {id:ip;label:"IPv4";placeholder:method.currentIndex===1?"От сервера":interfaces.guided?"Введите адрес":"192.168.1.10";value:interfaces.card.ip||"";Layout.fillWidth:true;readOnly:method.currentIndex===1;hint:"Уникальный адрес этого устройства"}
                FormField {id:prefix;label:"Префикс";value:String(interfaces.card.prefix||24);Layout.preferredWidth:78;readOnly:method.currentIndex===1;hint:"Число сетевых битов. 24 соответствует 255.255.255.0"}
            }
            DhcpClientStatus {
                id:leaseStatus
                app:panel.app;uid:panel.uid;port:interfaces.card.name||""
                tracking:method.currentIndex===1&&!!interfaces.card.dhcp
                visible:tracking&&!interfaces.guided
            }
            Para {visible:!interfaces.guided&&(method.currentIndex!==1||!interfaces.card.dhcp);text:method.currentIndex===1?"Для получения адреса нужен доступный сервер DHCP.":(sim.calculate(ip.value||"1.2.3.4",prefix.value).mask?"Маска  "+sim.calculate(ip.value||"1.2.3.4",prefix.value).mask:"Проверьте адрес и префикс.");font.pixelSize:12}
            FormField {id:gateway;visible:!interfaces.guided||interfaces.fields.gateway!==undefined;label:"Основной шлюз";placeholder:"Для доступа к другим сетям";value:interfaces.card.gateway||"";readOnly:method.currentIndex===1;hint:"IPv4 порта маршрутизатора в этой же подсети"}
            Btn {visible:panel.app.study.part==="gateway"&&!!interfaces.proposal&&interfaces.proposal!==gateway.value;objectName:"suggestGateway";compact:true;outline:true;text:"Подставить "+interfaces.proposal;symbol:"arrow-right";help:"Подставить адрес шлюза в поле. Перед сохранением проверьте его.";onClicked:gateway.value=interfaces.proposal}
            FormField {id:dns;visible:!interfaces.guided||interfaces.fields.dns!==undefined;label:"DNS-сервер";placeholder:interfaces.guided?"IPv4 сервера":"Необязательно";value:interfaces.card.dns||"";readOnly:method.currentIndex===1;hint:"Сервер, который преобразует имя сайта в IPv4"}
            Btn {visible:panel.app.study.part==="dns"&&!!interfaces.proposal&&interfaces.proposal!==dns.value;objectName:"suggestDns";compact:true;outline:true;text:"Подставить "+interfaces.proposal;symbol:"arrow-right";help:"Вставить адрес активного DNS из этого сегмента.";onClicked:dns.value=interfaces.proposal}
            FormField {id:metric;visible:interfaces.multiple;label:"Метрика интерфейса";value:String(interfaces.card.metric||10);hint:"Если два пути имеют одинаковый префикс, система выбирает меньшее число. Диапазон 1–9999."}
            Para {visible:interfaces.multiple;text:"У каждой карты собственный адрес. Команда route get с адресом назначения покажет выбор пути.";small:true}
            Rectangle {
                objectName:"addressCheck"
                visible:leaseStatus.probing&&sim.running
                color:Theme.desk;width:parent.width;height:36;radius:5
                Txt {
                    anchors.centerIn:parent;strong:true;font.pixelSize:13
                    color:Theme.accent
                    text:"Проверка адреса   "+(leaseStatus.lease.probes||0)+" из 3"
                }
                Rectangle {
                    anchors.bottom:parent.bottom;height:3;radius:1.5;color:Theme.accent
                    width:parent.width*(leaseStatus.lease.probes||0)/3
                    Behavior on width {enabled:Theme.motion;NumberAnimation {duration:160;easing.type:Easing.OutCubic}}
                }
            }
            Apply {
                visible:(!interfaces.autoStep||method.currentIndex===1)&&(!leaseStatus.probing||!sim.running)
                objectName:method.currentIndex?"requestLease":"Применить"
                text:leaseStatus.probing?"Продолжить проверку":method.currentIndex?"Запросить адрес":"Применить"
                symbol:leaseStatus.probing?"play":"check"
                onClicked:{
                    if(leaseStatus.probing){sim.play(true,sim.speed);return}
                    panel.apply({op:"host",port:interfaces.card.name||"",metric:metric.value,dhcp:method.currentIndex===1,
                                 ip:ip.value,prefix:prefix.value,gateway:gateway.value,dns:dns.value})
                }
            }
            Connections {
                target:panel
                function onDataMapChanged(){
                    if(method.currentIndex===1&&interfaces.card.dhcp)Qt.callLater(interfaces.renew)
                }
            }
            function renew(){
                if(method.currentIndex===1&&card.dhcp)display()
            }
            Rule {visible:!interfaces.guided}
            Btn {visible:!interfaces.guided&&!Theme.peripherals.includes(panel.dataMap.type)&&sim.devices.some(d=>Theme.peripherals.includes(d.type));objectName:"stationClients";text:"Устройства";symbol:"printer";width:parent.width;outline:true;help:"Отправить документ на печать, открыть камеру, позвонить или проверить датчик.";onClicked:panel.app.section="equipment"}
            Txt {visible:!interfaces.guided;text:"Проверка связи";strong:true}
            RowLayout {
                width:parent.width;visible:!interfaces.guided
                Field {id:target;Layout.fillWidth:true;placeholderText:"IPv4 или имя";onAccepted:runPing.clicked()}
                Btn {id:runPing;text:"Ping";symbol:"pulse";outline:true;enabled:target.text.trim().length>0;onClicked:{
                    let cmd="ping "+target.text.trim()
                    sim.execute(panel.uid,cmd);app.section="cli"
                }}
            }
            Para {visible:!interfaces.guided;text:"MAC   "+(interfaces.card.mac||"");mono:true;small:true;font.pixelSize:13}
            Btn {visible:!panel.guided;text:"Удалить устройство";symbol:"trash";danger:true;compact:true;sound:"";onClicked:app.remove()}
        }
    }
    Component {
        id:ports
        Column {
            id:portPage
            readonly property int reportPort:choose.currentIndex+1
            readonly property bool guided:panel.guided&&!!app.study.pointer.port&&app.study.pointer.port===app.desiredPort
            function fillExample(v){
                if(current.name!==app.desiredPort){
                    panel.app.message("Вернитесь к заданию и откройте нужный порт.",true)
                    return false
                }
                if(v.up!==undefined)up.checked=v.up
                if(v.ip!==undefined)ip.value=v.ip
                if(v.prefix!==undefined)prefix.value=String(v.prefix)
                if(v.vlan!==undefined){mode.currentIndex=0;vlan.value=String(v.vlan)}
            }
            spacing:10
            property var list:panel.portSettings
            property var current:list[choose.currentIndex]||({})
            readonly property bool canLease:panel.router&&!current.gre&&!current.loopback&&!current.vrf&&(!current.sub||current.vlan>0)
            readonly property bool dynamicIP:canLease&&wanMethod.checked
            property bool trunk:mode.currentIndex===1
            property bool negotiate:mode.currentIndex>=2
            property var channelModes:["","active","passive","desirable","auto","on"]
            property bool advanced:["relay","lacp","nat"].includes(app.study.part)||app.fullPanel||!!current.helper||!!current.trustCircuit||!!current.nat||!!current.edge||!!current.guard||!!current.secure||!!current.group||!!current.storm||[12,17,18,20,22,23].includes(sim.lesson.code)
            property bool more:app.study.part==="lacp"||!!current.group||!!current.storm
            property var live:{let t=app.heartbeat;return sim.info(panel.uid).ports?.[choose.currentIndex]||({})}
            RowLayout {
                width:parent.width
                LabelText {text:portPage.guided?choose.currentText:"Порт";Layout.fillWidth:true}
                Btn {visible:panel.router&&!portPage.guided;objectName:"router6";text:"IPv6";compact:true;outline:true;help:"Настроить IPv6, разослать префикс или выдать адреса DHCPv6";onClicked:{app.desiredPort=portPage.current.name||"";app.section="ipv6"}}
            }
            Choice {
                id:choose;visible:!portPage.guided;help:"У занятого порта указано устройство на другом конце кабеля.";objectName:"portChoice";width:parent.width;model:portPage.list.map(p=>p.name+(p.peer?"   →   "+p.peer:p.gre?"   ·   GRE":p.loopback?"   ·   виртуальный":p.sub?"   ·   подынтерфейс":"   ·   свободен"))
                function restorePort(){
                    let idx=portPage.list.findIndex(p=>p.name===app.desiredPort)
                    if(count>0)currentIndex=Math.max(0,idx)
                }
                Component.onCompleted:restorePort()
                onModelChanged:Qt.callLater(restorePort)
                onActivated:deviceSelector.choosePort(portPage.current.name||"")
            }
            RowLayout {
                width:parent.width
                Check {id:up;help:portPage.current.gre?"Разрешить обмен через GRE. Для работы нужен внешний маршрут к соседу.":portPage.current.loopback?"Адрес доступен при включённом питании даже без подключённого кабеля.":"Снять административное отключение. Для связи нужен и активный сосед.";text:"Включён";checked:!!(portPage.current.admin??portPage.current.up);Layout.fillWidth:true}
                Txt {text:Theme.port(portPage.live.state)||"";small:true;strong:true;color:Theme.status(portPage.live.state)}
            }
            Btn {visible:panel.sw&&!!portPage.live.fault;symbol:"shield-check";text:"Порт заблокирован. Открыть защиту";width:parent.width;help:"Сверьте причину и журнал перед повторным включением.";onClicked:{app.desiredPort=portPage.current.name;app.section="protection"}}
            Para {visible:!portPage.guided&&!portPage.live.fault&&!(portPage.current.admin??portPage.current.up);text:"Порт отключён. Включите его и примените настройки.";color:Theme.amber}
            Check {
                id:wanMethod;objectName:"wanMethod";width:parent.width
                visible:portPage.canLease&&(!portPage.guided||!!portPage.current.dhcp)
                text:"Получать IPv4 по DHCP"
                checked:!!portPage.current.dhcp
                help:"Порт сам попросит адрес у провайдера. Сервер может также выдать маршруты или шлюз."
            }
            Column {
                width:parent.width;spacing:6;visible:portPage.dynamicIP
                Para {
                    visible:!portPage.current.dhcp;small:true
                    text:"При применении порт запросит адрес. Для этого в сети нужен DHCP-сервер."+
                        (portPage.current.helper?" Пересылка DHCP на этом порту отключится.":"")
                }
                Para {visible:!!portPage.current.dhcp&&!!portPage.live.ip;strong:true;mono:true
                    text:(portPage.live.ip||"")+"/"+(portPage.live.prefix||"")+(portPage.live.gateway?"   →   "+portPage.live.gateway:"")}
                DhcpClientStatus {app:panel.app;uid:panel.uid;port:portPage.current.name||"";visible:!!portPage.current.dhcp;router:true}
                FormField {label:"Дистанция маршрута DHCP";id:distanceWan;visible:portPage.advanced||!!portPage.current.dhcp&&portPage.current.leaseDistance!==254
                    hint:"От 1 до 254. При равной длине префикса меньшее число предпочтительнее. С 254 можно оставить DHCP в резерве."
                    value:String(portPage.current.leaseDistance||254)}
            }
            RowLayout {
                width:parent.width;visible:panel.router&&!portPage.dynamicIP
                FormField {id:ip;label:"IPv4";readOnly:!!portPage.current.gre;value:portPage.current.dhcp?"":portPage.current.ip||"";placeholder:portPage.guided?"Введите адрес":"192.168.1.1";Layout.fillWidth:true}
                FormField {id:prefix;label:"Префикс";value:portPage.current.loopback?"32":String(portPage.current.prefix||24);readOnly:!!portPage.current.loopback||!!portPage.current.gre;Layout.preferredWidth:78;hint:portPage.current.loopback?"Префикс /32 обозначает один адрес.":"Для маски 255.255.255.0 введите 24"}
            }
            Btn {
                visible:!!portPage.current.gre;width:parent.width;compact:true;outline:true
                text:"Адреса и состояние GRE";objectName:"portGreSetup"
                help:"Внутренний IPv4 этого порта меняется в параметрах туннеля."
                onClicked:app.gotoIssue({id:panel.uid,section:"protocols",protocol:"tunnel",pointer:{id:panel.uid,section:"protocols",part:"info",text:"",extra:String(portPage.current.gre)}})
            }
            Para {
                visible:!!portPage.current.loopback;small:true
                text:"Это адрес самого маршрутизатора. Добавьте его в OSPF, чтобы при обрыве кабеля соседи нашли к нему другой путь."
            }
            RowLayout {
                visible:panel.router&&!portPage.guided;width:parent.width
                Btn {visible:!portPage.current.gre&&!portPage.current.loopback;compact:true;symbol:"arrows-left-right";text:"802.1Q";objectName:"taggedTab";help:"Подынтерфейсы 802.1Q. Подключить несколько VLAN к одному физическому порту";onClicked:app.select(panel.uid,"subinterfaces",portPage.current.parent||portPage.current.name)}
                Btn {
                    objectName:"addLoopback";compact:true;symbol:"plus";text:"Loopback"
                    help:"Создать постоянный IPv4-адрес маршрутизатора. Для него не нужен кабель. Удобно для OSPF и BGP."
                    onClicked:{
                        let number=0
                        while(portPage.list.some(p=>p.name==="Loopback"+number))++number
                        if(!sim.configure(panel.uid,{op:"loopback",number:number}))return
                        app.desiredPort="Loopback"+number
                        app.message("Введите IPv4 для "+app.desiredPort+" и нажмите «Применить».")
                    }
                }
            }
            Btn {
                visible:panel.router&&!portPage.guided&&!!(portPage.current.vrf||portPage.current.mpls)
                symbol:"stack";compact:true;text:portPage.current.vrf?"VRF "+String(portPage.current.vrf).slice(0,19):portPage.current.ldp?"MPLS и LDP":"MPLS вручную"
                help:"Таблица и способ пересылки для "+portPage.current.name
                onClicked:{app.protocolPage="mpls";app.section="protocols"}
            }
            Btn {visible:panel.router&&!portPage.guided&&!portPage.current.loopback&&!portPage.current.vrf;compact:true;symbol:portPage.advanced?"caret-down":"caret-right";text:portPage.dynamicIP?"Дистанция DHCP и NAT":"DHCP Relay и NAT";help:portPage.dynamicIP?"Изменить приоритет полученного маршрута и роль порта для трансляции.":"Передать запросы к удалённому серверу и указать роль порта для трансляции";onClicked:portPage.advanced=!portPage.advanced}
            FormField {id:relay;visible:panel.router&&!portPage.dynamicIP&&!portPage.guided&&!portPage.current.loopback&&!portPage.current.vrf&&portPage.advanced;label:"DHCP Relay";value:portPage.current.helper||"";placeholder:"IPv4 сервера, если он в другой сети";hint:"Ретрансляция запросов DHCP, ip helper-address"}
            Check {id:trustAgent;objectName:"trustRelay82";width:parent.width;visible:relay.visible
                text:"Принимать опцию 82 от коммутатора";checked:!!portPage.current.trustCircuit
                help:"Только для порта к доверенному коммутатору. Его метка с номером порта клиента проходит до DHCP-сервера и возвращается обратно."}
            LabelText {visible:panel.router&&!portPage.guided&&!portPage.current.loopback&&!portPage.current.vrf&&portPage.advanced;text:"Роль NAT"}
            Choice {visible:panel.router&&!portPage.guided&&!portPage.current.loopback&&!portPage.current.vrf&&portPage.advanced;id:nat;help:"Внутренний порт обращён к вашей сети, внешний обычно ведёт к провайдеру.";width:parent.width;model:["Без NAT","Внутренняя (inside)","Внешняя (outside)"];currentIndex:portPage.current.nat||0}
            LabelText {visible:panel.sw;text:"Режим порта"}
            Choice {id:mode;objectName:"switchMode";help:"Access обычно подключает ПК. Trunk нужен между устройствами, которые передают несколько VLAN.";visible:panel.sw;width:parent.width;model:["Access · одна VLAN","Trunk · несколько VLAN","DTP · desirable","DTP · auto"];currentIndex:portPage.current.dynamic==="desirable"?2:portPage.current.dynamic==="auto"?3:portPage.current.trunk?1:0}
            Para {visible:panel.sw&&portPage.negotiate;text:"Рабочий режим  "+(portPage.live.trunk?"Trunk":"Access")+". Чтобы согласовать транк, выберите desirable хотя бы на одном конце."}
            FormField {id:vlan;visible:panel.sw;label:portPage.trunk?"Native VLAN":"VLAN";value:String((portPage.trunk?portPage.current.native:portPage.current.vlan)||1);hint:"Номер сети от 1 до 4094. Отсутствующая VLAN создаётся автоматически."}
            FormField {id:allowed;visible:panel.sw&&portPage.trunk;label:"Разрешённые VLAN";value:portPage.current.allowed||"all";placeholder:"all или 10,20-30"}
            Btn {visible:panel.sw&&!portPage.guided;compact:true;text:"Защита и дополнительные параметры";symbol:portPage.advanced?"caret-down":"caret-right";onClicked:portPage.advanced=!portPage.advanced;help:"Настроить PortFast, защиту портов, ограничения и объединение кабелей"}
            Check {id:edge;visible:panel.sw&&!portPage.guided&&portPage.advanced;help:"Сразу пропускает данные после подключения компьютера. Для связи коммутаторов используйте обычный режим.";text:"PortFast для конечного узла";checked:!!portPage.current.edge}
            Check {id:guard;visible:panel.sw&&!portPage.guided&&portPage.advanced;help:"Отключить порт при получении управляющего кадра STP. Обычно включают у конечных устройств.";text:"BPDU Guard";checked:!!portPage.current.guard}
            Check {id:secure;visible:panel.sw&&!portPage.guided&&portPage.advanced;help:"Ограничить число разрешённых MAC-адресов на порту.";text:"Защита порта по MAC";checked:!!portPage.current.secure}
            Column {
                width:parent.width;spacing:7;visible:panel.sw&&!portPage.guided&&portPage.advanced&&secure.checked
                FormField {id:maximum;label:"Лимит MAC-адресов";value:String(portPage.current.maximum||1);hint:"Сколько адресов разрешить на этом порту. Диапазон от 1 до 128."}
                LabelText {text:"Если лимит превышен"}
                Choice {id:violation;width:parent.width;model:["Заблокировать порт","Отбросить и учесть","Отбросить молча"];currentIndex:Math.max(0,["shutdown","restrict","protect"].indexOf(portPage.current.violation))}
                Check {id:sticky;checked:!!portPage.current.sticky;text:"Запоминать MAC в конфигурации";width:parent.width}
                Para {text:"Занято мест  "+(portPage.current.learned||[]).length+"  ·  Нарушений  "+(portPage.current.violations||0)}
                Para {visible:!!portPage.current.fixedMac?.length;small:true;text:"Закреплены вручную  "+(portPage.current.fixedMac||[]).join(", ")}
                Check {id:forget;visible:(portPage.current.learned||[]).length>(portPage.current.fixedMac||[]).length;checked:false;text:"Забыть выученные MAC при сохранении";width:parent.width}
            }
            Check {id:nonegate;visible:panel.sw&&!portPage.guided&&portPage.advanced&&!portPage.negotiate;checked:!!portPage.current.nonegotiate;text:"Не отправлять DTP";help:"Не предлагать соседу сменить режим соединения."}
            FormField {id:voice;visible:panel.sw&&!portPage.guided&&portPage.advanced&&!portPage.trunk;label:"Голосовая VLAN";value:String(portPage.current.voice||0);hint:"Задайте тег для IP-телефона. 0 отключает голосовую VLAN."}
            Btn {visible:panel.sw&&!portPage.guided&&portPage.advanced;text:"EtherChannel и лимиты";compact:true;symbol:portPage.more?"caret-down":"caret-right";onClicked:portPage.more=!portPage.more}
            LabelText {visible:panel.sw&&!portPage.guided&&portPage.advanced&&portPage.more;text:"Объединение линий"}
            Choice {id:bundle;help:"Согласуйте режим объединения на обоих коммутаторах.";visible:panel.sw&&!portPage.guided&&portPage.advanced&&portPage.more;width:parent.width
                model:["Без объединения","LACP · active","LACP · passive","PAgP · desirable","PAgP · auto","Статически · on"]
                currentIndex:Math.max(0,portPage.channelModes.indexOf(portPage.current.channelMode))
            }
            FormField {id:group;visible:bundle.visible&&bundle.currentIndex>0;label:"Группа  ·  1–64";value:String(portPage.current.group||1);hint:"Одинаковый номер на портах одного коммутатора. На соседнем коммутаторе номер может отличаться."}
            Para {visible:group.visible;text:bundle.currentIndex<=2?"Настройте LACP на обоих концах. Хотя бы один порт должен быть active.":bundle.currentIndex<=4?"Для PAgP нужен сосед с режимом desirable или два порта desirable.":"Выберите on на обоих концах каждой линии. При ошибке возможна петля."}
            FormField {id:storm;visible:bundle.visible;label:"Лимит Broadcast  ·  кадров/с";value:String(portPage.current.storm||0);hint:"0 снимает ограничение. Сверх лимита широковещательные кадры будут отброшены."}
            Para {visible:bundle.visible&&!!portPage.live.stormDrops;text:"Отброшено кадров  "+(portPage.live.stormDrops||0);color:Theme.amber}
            Apply {onClicked:panel.apply({op:"port",port:portPage.current.name,up:up.checked,ip:ip.value,prefix:portPage.current.loopback?32:prefix.value,dhcp:portPage.dynamicIP,leaseDistance:distanceWan.value,helper:portPage.current.loopback||portPage.dynamicIP?"":relay.value,trustCircuit:!portPage.dynamicIP&&trustAgent.checked,nat:portPage.current.loopback?0:nat.currentIndex,vlan:vlan.value,dynamic:mode.currentIndex===2?"desirable":mode.currentIndex===3?"auto":"",group:group.value,channelMode:portPage.channelModes[bundle.currentIndex]||"",storm:storm.value,trunk:portPage.trunk,allowed:allowed.value,edge:edge.checked,guard:guard.checked,secure:secure.checked,voice:voice.value,nonegotiate:nonegate.checked,maximum:maximum.value,violation:["shutdown","restrict","protect"][violation.currentIndex],sticky:sticky.checked,forget:forget.checked})}
            Para {visible:!portPage.guided;text:panel.router?"Шлюз для нескольких VLAN можно добавить через «Подынтерфейсы 802.1Q».":portPage.trunk?"Trunk переносит кадры разных VLAN. Для Native VLAN тег не добавляется.":"Порт Access передаёт нетегированные кадры одной VLAN. Для связи внутри сети укажите один номер на обоих портах."}
            Rule {visible:!portPage.guided}
            Para {visible:!portPage.guided;mono:true;text:(portPage.current.mac||"")+"    "+(portPage.current.speed||0)+" Мбит/с"}
            Para {visible:!portPage.guided;text:"Принято  "+(portPage.live.rx||0)+"    Передано  "+(portPage.live.tx||0)}
            Btn {visible:!panel.guided;text:"Удалить устройство";symbol:"trash";danger:true;compact:true;sound:"";onClicked:app.remove()}
        }
    }
    Component {id:switching;SwitchPane {panel:deviceSelector.owner}}
    Component {id:tagged;TaggedPane {panel:deviceSelector.owner}}
    Component {id:protection;ProtectionPane {inspector:panel}}
    Component {
        id:protocols
        ProtocolPanel {app:panel.app}
    }
    Component {
        id:routes
        Column {
            function fillExample(v){
                network.value=v.network;prefix.value=String(v.prefix);hop.value=v.hop;distance.value="1"
            }
            spacing:10
            Txt {text:"Статический маршрут";strong:true}
            RowLayout{
                width:parent.width
                FormField {id:network;label:"Сеть";placeholder:"0.0.0.0";Layout.fillWidth:true}
                FormField {id:prefix;label:"Префикс";value:"24";Layout.preferredWidth:80}
            }
            RowLayout{
                width:parent.width
                FormField {id:hop;label:"Следующий узел";placeholder:"192.168.1.1";Layout.fillWidth:true}
                FormField {id:distance;label:"Дистанция";value:"1";Layout.preferredWidth:80;hint:"Меньше означает предпочтительнее. Диапазон 1–254."}
            }
            Apply {objectName:"Добавить маршрут";text:"Добавить маршрут";onClicked:panel.apply({op:"route",network:network.value,prefix:prefix.value,hop:hop.value,distance:distance.value})}
            Para {text:"Для маршрута по умолчанию укажите сеть 0.0.0.0 и префикс 0."}
            Repeater {
                model:panel.dataMap.routes||[]
                delegate:RowLayout{
                    required property var modelData
                    width:parent.width
                    Para {Layout.fillWidth:true;mono:true;text:modelData.network+"/"+modelData.prefix+" → "+modelData.hop+"  ["+modelData.distance+"]"}
                    Btn {compact:true;symbol:"trash";danger:true;help:"Удалить маршрут";onClicked:sim.configure(panel.uid,Object.assign({op:"route",remove:true},modelData))}
                }
            }
            Rule {}
            Para {text:{let rev=app.heartbeat;return sim.info(panel.uid).table||""} mono:true;muted:false}
        }
    }
    Component {
        id:tables
        Column {
            spacing:10
            Para {text:{let t=app.heartbeat;return sim.info(panel.uid).table||""} mono:true;muted:false}
        }
    }
    Component {id:equipment;StationPane {panel:deviceSelector.owner}}
    Component {id:tools;UtilityPane {panel:deviceSelector.owner}}
    Component {id:services;ServicePane {panel:deviceSelector.owner}}
    Component {
        id:radio
        WirelessPanel {app:panel.app}
    }
    Component {
        id:files
        FileShelf {app:panel.app}
    }
    Component {
        id:terminal
        ConsolePane {
            id:terminalPane
            app:panel.app;uid:panel.uid;host:panel.host;space:panel.space-(directions.visible?directions.height+12:0)
            // Reusing an open console must return the caret without replacing its draft.
            Connections {target:terminalPane.app;function onTerminalRequested(){terminalPane.closeTools()}}
        }
    }
    Component {id:browser;WebPane {app:panel.app}}
    Component {id:proxyConfig;ProxyPane {app:panel.app}}
    Component {
        id:physical
        Column {
            spacing:12
            Txt {text:Theme.labels[panel.dataMap.type]||"";strong:true;font.pixelSize:16}
            Rectangle {
                width:parent.width;height:Math.max(132,sockets.y+sockets.implicitHeight+12);radius:6;color:Theme.navy
                Row {
                    id:nameplate;x:14;y:14;width:parent.width-28;spacing:10
                    DeviceMark {id:mark;kind:panel.dataMap.type||"";size:32;hardware:panel.dataMap.equipment||({});radio:!!panel.dataMap.wireless}
                    Txt {
                        width:nameplate.width-mark.width-nameplate.spacing;wrapMode:Text.Wrap
                        text:panel.dataMap.name||"";color:"white";strong:true;anchors.verticalCenter:parent.verticalCenter
                    }
                }
                Flow {
                    id:sockets;x:12;y:nameplate.y+nameplate.height+6;width:parent.width-24;spacing:6
                    readonly property var jacks:(panel.dataMap.ports||[]).filter(p=>!p.sub&&!p.loopback&&!p.radio&&!p.gre)
                    Repeater {
                        // Keep the pressed MouseArea alive across live port updates.
                        model:sockets.jacks.length
                        delegate:Rectangle {
                            id:jack
                            required property int index
                            readonly property var inspector:panel
                            readonly property var modelData:sockets.jacks[index]||({})
                            width:26;height:23;color:"#0c151d";border.color:"#8394a6";radius:2
                            Row {anchors.top:parent.top;anchors.topMargin:3;anchors.horizontalCenter:parent.horizontalCenter;spacing:1
                                Repeater {model:8;Rectangle {color:"#e5bc7b";width:1.5;height:6}}
                            }
                            Rectangle {x:4;y:15;width:7;height:4;color:jack.inspector.dataMap.power?Theme.status(jack.modelData.state):"#46515d"}
                            MouseArea {
                                id:portClick;objectName:"casePort"+jack.inspector.uid+"-"+jack.modelData.name
                                anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                                acceptedButtons:Qt.LeftButton|Qt.RightButton
                                onClicked:e=>{
                                    const panel=jack.inspector
                                    if(e.button===Qt.RightButton)panel.app.quickActions.present(portClick,e.x,e.y,panel.uid,jack.modelData.name)
                                    else panel.app.select(panel.uid,"config",jack.modelData.name)
                                }
                            }
                            ToolTip.visible:portClick.containsMouse&&!jack.inspector.app.quickActions.visible;ToolTip.delay:190
                            ToolTip.text:modelData.name+" · "+(modelData.used?modelData.peer:"Свободный порт")+"\n"+(modelData.ip?modelData.ip+" / "+modelData.prefix+"    ":"")+Theme.port(modelData.state)+"\nЛКМ · Настроить порт\nПКМ · Действия с портом"
                        }
                    }
                }
            }
            Btn {width:parent.width;outline:true;symbol:"power";text:panel.dataMap.power?"Выключить питание":panel.guided?"Включить":"Включить питание";onClicked:sim.configure(panel.uid,{op:"power"})}
            Para {text:"При выключении соединения и кэши сбрасываются. Настройки остаются в проекте."}
            Rule {visible:!panel.guided&&!Theme.station(panel.dataMap.type)&&panel.dataMap.type!=="ap"}
            Txt {visible:!panel.guided&&!Theme.station(panel.dataMap.type)&&panel.dataMap.type!=="ap";text:"Модули  ·  "+(panel.dataMap.modules||0)+" / 4";strong:true}
            Para {visible:!panel.guided&&!Theme.station(panel.dataMap.type)&&panel.dataMap.type!=="ap";text:panel.host?"Сетевая карта добавит порт Ethernet на 1 Гбит/с. Выключите питание, установите карту и включите устройство. Адрес новой карты задаётся на вкладке IPv4.":"NM-1FE добавляет один порт Fast Ethernet на 100 Мбит/с. Выключите питание перед установкой."}
            Btn {visible:!panel.guided&&!Theme.station(panel.dataMap.type)&&panel.dataMap.type!=="ap";width:parent.width;enabled:!panel.dataMap.power&&panel.dataMap.modules<4;objectName:"addCard";text:panel.host?"Добавить порт Ethernet":"Установить NM-1FE";help:panel.dataMap.power?"Для установки выключите питание.":"Добавить один порт";symbol:"plus";primary:true;onClicked:panel.apply({op:"module"})}
        }
    }
}
