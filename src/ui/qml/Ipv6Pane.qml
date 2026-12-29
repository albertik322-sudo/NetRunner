import QtQuick
import QtQuick.Layouts
Column {
    id:root
    required property var panel
    readonly property var app:panel.app
    readonly property int uid:panel.uid
    readonly property bool router:panel.router
    readonly property bool canServe:router||panel.dataMap.type==="server"
    property int page:0
    property int idx:0
    property var setup:({})
    property var live:({})
    readonly property var config:setup.ports?.[idx]||({})
    readonly property var info:live.ports?.[idx]||({})
    readonly property string nic:config.port||""
    readonly property var modeCodes:config.loopback?[0,2]:router?[0,2,4,1,4]:[0,1,2,3,4]
    readonly property var modes:config.loopback?["Выключен","Вручную"]:router?["Выключен","Вручную","Только link-local","Получить блок · DHCPv6-PD","Подсеть из блока · LAN"]:["Выключен","Автоматически","Вручную","Запросить DHCPv6","Только link-local"]
    spacing:10

    component AddressField: ConfigField {
        id:entry
        FontMetrics {id:measure;font.family:Theme.family;font.pixelSize:14}
        // A full IPv6 literal may need more room than a compact inspector provides.
        valueFont.pixelSize:{
            if(entry.value.length<20||entry.value.length>48)return 14
            const natural=measure.advanceWidth(entry.value)
            const available=entry.width-20
            return natural>available?Math.max(11,Math.floor(14*available/Math.max(1,natural))):14
        }
    }
    component PrefixPoolEditor: Column {
        id:editor
        property var settings:({})
        property bool controlled:false
        property bool relayed:false
        property bool durationNeeded:false
        readonly property bool active:!relayed&&supply.checked
        readonly property bool guarded:controlled&&(relayed||active)&&guard.checked
        readonly property string pool:active?block.value.trim():""
        readonly property string length:portion.value.trim().replace(/^\//,"")
        readonly property string lifetime:lease.value.trim()
        spacing:8
        function load(row){
            supply.checked=!!row.pdPool
            block.value=row.pdPool||""
            portion.value=String(row.pdLength||56)
            lease.value=String(row.lifetime||3600)
            guard.checked=!!row.pdGuard
        }
        Check {
            id:supply;checked:!!editor.settings.pdPool;visible:!editor.relayed;objectName:"v6PdSupply"
            text:"Выдавать блоки DHCPv6-PD"
            help:"Провайдер выделяет каждому подключённому роутеру свой диапазон адресов для внутренних сетей."
        }
        AddressField {
            id:block;value:editor.settings.pdPool||"";visible:editor.active;label:"Сеть для выдачи блоков";placeholder:"2001:db8:500::/48"
            hint:"Выберите диапазон, который не пересекается с сетями портов."
        }
        RowLayout {
            visible:editor.active;width:parent.width
            ConfigField {id:portion;label:"Длина блока";value:String(editor.settings.pdLength||56);Layout.fillWidth:true;hint:"В /48 помещается 256 блоков /56. В одном /56 можно завести 256 сетей /64."}
            ConfigField {id:lease;visible:editor.durationNeeded;label:"Срок блока, с";value:String(editor.settings.lifetime||3600);Layout.fillWidth:true;hint:"От 30 секунд до недели."}
        }
        Para {
            visible:editor.active;small:true
            text:{
                let size=Number(editor.pool.split("/")[1]),part=Number(editor.length)
                if(!Number.isInteger(size)||!Number.isInteger(part)||size<32||part<size||part>64||part-size>12)
                    return "Задайте до 4096 блоков. Например, сеть /48 можно разбить на 256 блоков /56."
                return "Блоков в пуле    "+Math.pow(2,part-size)+"\nСетей /64 на роутер    "+Math.pow(2,64-part)
            }
        }
        Check {
            id:guard;checked:!!editor.settings.pdGuard;visible:editor.controlled&&(editor.active||editor.relayed);objectName:"v6PdGuard"
            text:"Проверять адрес источника"
            help:"Для трафика из внутренних сетей проверяются выделенный блок и MAC роутера. Адреса самой линии остаются доступны."
        }
    }
    component PrefixRows: Column {
        required property var entry
        width:parent.width;spacing:5
        visible:!!entry.pdPool||!!entry.pdCount||!!entry.pdGuard
        Para {strong:true;small:true;visible:!!entry.pdPool;text:"Блоки /"+(entry.pdLength||"")+"    ·    "+(entry.pdPool||"")}
        Para {small:true;visible:!!entry.pdGuard;text:"Отклонено проверкой адреса    "+(entry.pdDrops||0)}
        Repeater {
            model:entry.pdLeases||[]
            delegate:Column {
                id:leaseRow
                required property var modelData
                spacing:3;width:parent.width
                Rule {}
                Para {text:leaseRow.modelData.block;mono:true;small:true;muted:false;define:false}
                Para {visible:!!leaseRow.modelData.hop;text:"Через "+(leaseRow.modelData.hop||"");small:true}
                Para {text:leaseRow.modelData.offer?"Предложение":"Осталось "+root.duration(leaseRow.modelData.seconds);small:true}
            }
        }
        Para {visible:(entry.pdCount||0)>(entry.pdLeases?.length||0);small:true;text:"Все записи доступны по команде show ipv6 dhcp binding."}
    }
    function reload(){
        let state=sim.ipv6Info(uid)
        if(JSON.stringify(live)!==JSON.stringify(state))live=state
    }
    function editPort(i){
        idx=i
        content.active=false;content.active=true
        app.revealInspector()
    }
    function begin(){
        if(!panel||!uid)return
        reload();setup=live
        idx=Math.max(0,setup.ports?.findIndex(p=>p.port===app.desiredPort)??0)
        let part=app.study.part
        open(Math.max(0,["address","status","neighbors","routes","ping"].indexOf(part)))
    }
    function open(index){page=index;reload();app.revealInspector()}
    function run(action,fields){
        let data=Object.assign({op:"ipv6",action:action,index:idx},fields||{})
        if(!sim.configure(uid,data))return false
        reload()
        if(["interface","route","forward","pool"].includes(action))setup=live
        if(action==="interface"){
            app.message(data.mode?"Настройки IPv6 сохранены":"IPv6 выключен на порту")
            if(data.mode)open(1)
        }else if(action==="ping"||action==="trace"){
            if(!sim.running)app.message("Продолжите симуляцию для доставки пакета.")
        }else app.message(({pool:data.remove?"Пул удалён":"Пул DHCPv6 сохранён",release:"Отправлен Release",renew:"Параметры запрошены",flush:"Кэш соседей очищен",route:"Таблица обновлена",forward:"Пересылка изменена"})[action]||"Готово")
        return true
    }
    function duration(n){
        if(n===undefined||n<0)return "бессрочно"
        return n>=3600?Math.floor(n/3600)+" ч "+Math.floor(n%3600/60)+" мин":n>90?Math.floor(n/60)+" мин "+n%60+" с":n+" с"
    }
    Connections {target:root.app.study;function onPointerChanged(){if(root.app.study.pointer?.id===root.uid&&root.app.study.pointer?.section==="ipv6")Qt.callLater(root.begin)}}
    Component.onCompleted:begin()
    onUidChanged:Qt.callLater(begin)
    Timer {interval:330;running:root.visible&&!!root.uid;repeat:true;onTriggered:root.reload()}
    RowLayout {
        width:parent.width
        Btn {compact:true;symbol:"arrow-left";text:root.router?"Порты":"IPv4";help:"Вернуться к настройкам IPv4";onClicked:{root.app.desiredPort=root.nic;root.app.section="config"}}
        Txt {text:"IPv6";strong:true}
        Item {Layout.fillWidth:true}
        Txt {text:root.info.online?"Есть связь":root.info.up?"Нет связи":"Порт выключен";color:root.info.online?Theme.green:Theme.amber;small:true}
    }
    Choice {
        id:nicPicker;objectName:"v6Port";width:parent.width
        visible:count>1&&root.page!==5;model:(root.setup.ports||[]).map(p=>p.port+(p.ip?"    "+p.ip:""))
        currentIndex:root.idx
        onActivated:root.editPort(currentIndex)
    }
    SectionTabs {
        visible:root.page!==5
        names:["Адрес","Сводка","NDP","Пути","Ping"];activeIndex:root.page;prefix:"v6Tab"
        hints:["Способ получения адреса и выдача настроек","Адреса интерфейса и сроки действия","С какими соседями идёт обмен","Таблица и статические маршруты","Проверить связь и проследить путь"]
        onPicked:index=>root.open(index)
    }
    Loader {
        id:content;width:parent.width
        sourceComponent:[addressPage,summaryPage,neighborPage,routePage,pingPage,poolPage][root.page]
    }
    Component {
        id:addressPage
        Column {
            id:form
            readonly property bool wan:root.router&&!root.config.loopback&&method.currentIndex===3
            readonly property bool lan:root.router&&!root.config.loopback&&method.currentIndex===4
            readonly property var names:(root.setup.ports||[]).filter(p=>p.pdName&&p.index!==root.idx).map(p=>p.pdName)
            readonly property string defaultName:names[0]||"HOME"
            readonly property int freeIndex:{
                let indexes=(root.setup.ports||[]).filter(p=>p.pdFrom===defaultName).map(p=>p.pdIndex)
                let i=0
                while(indexes.includes(i))++i
                return i
            }
            readonly property int mode:wan&&requestAddress.checked?3:root.modeCodes[method.currentIndex]||0
            readonly property bool fixed:mode===2
            property bool advanced:false
            readonly property bool relay:fixed&&root.router&&!root.config.loopback&&agent.checked
            readonly property bool pool:fixed&&root.router&&ad.currentIndex===2&&!relay
            spacing:10
            function save(){
                if((wan||lan)&&!name.value.trim()){root.app.message("Введите имя блока. На внешнем и внутренних портах оно должно совпадать.",true);return}
                if(fixed&&root.router&&blocks.active&&!blocks.pool){root.app.message("Укажите отдельную сеть для выдачи блоков.",true);return}
                if(relay&&!destination.value.trim()){root.app.message("Укажите IPv6-адрес сервера или следующего агента.",true);return}
                if(pool&&(!/^[a-f0-9]{1,4}$/i.test(first.value.trim())||!/^[a-f0-9]{1,4}$/i.test(last.value.trim()))){
                    root.app.message("Введите от одной до четырёх цифр 0–9 или букв a–f.",true);return
                }
                root.run("interface",{mode:mode,ip:ip.value.trim(),prefix:bits.value.trim(),gateway:gateway.value.trim(),
                    dns:lan?lanDns.value.trim():dns.value.trim(),relay:relay?destination.value.trim():"",advertise:lan?1:fixed?ad.currentIndex:0,
                    pdName:wan?name.value.trim():"",pdFrom:lan?name.value.trim():"",pdHint:hint.value.trim().replace(/^\//,""),
                    pdIndex:subnumber.value.trim(),pdPool:fixed&&root.router?blocks.pool:"",pdLength:blocks.length,pdGuard:fixed&&blocks.guarded,
                    first:pool?parseInt(first.value.trim(),16):256,last:pool?parseInt(last.value.trim(),16):511,
                    lifetime:pool?lifetime.value.trim():blocks.lifetime,
                    mtu:mtu6.value.trim(),routerLife:routerLife.value.trim(),preference:priority.currentIndex-1,
                    dhcpPreference:serverPriority.value.trim(),reachableMs:root.config.reachableMs||0,
                    retransmitMs:root.config.retransmitMs||0})
            }
            Choice {
                id:method;objectName:"v6Mode";width:parent.width;model:root.modes
                currentIndex:root.config.pdName?3:root.config.pdFrom?4:Math.max(0,root.modeCodes.indexOf(root.config.mode||0))
            }
            Column {
                visible:form.wan||form.lan;width:parent.width;spacing:9
                Para {
                    small:true
                    text:form.wan?"Провайдер выдаст блок IPv6. Выберите это же имя на портах внутренних сетей.":
                        "Каждой сети нужен свой номер. ПК получат адреса через SLAAC, когда придёт блок от провайдера."
                }
                ConfigField {
                    id:name;label:"Имя блока";value:root.config.pdName||root.config.pdFrom||form.defaultName
                    hint:"Это имя связывает порты внутри одного маршрутизатора. По сети оно не передаётся."
                }
                Para {small:true;visible:form.lan&&form.names.length>0;text:"Доступные блоки    "+form.names.join(" · ")}
                ConfigField {
                    id:hint;visible:form.wan;label:"Желаемая длина";value:String(root.config.pdHint??56)
                    hint:"Обычно 56. Укажите 0, чтобы оставить выбор за провайдером. Фактическая длина может отличаться."
                }
                Check {id:requestAddress;visible:form.wan;objectName:"v6PdManaged";text:"Запросить и адрес WAN";checked:root.config.mode===3;help:"Включает IA_NA вместе с IA_PD. При выключенной опции режим адреса подскажет объявление провайдера."}
                ConfigField {
                    id:subnumber;visible:form.lan;label:"Номер подсети /64";value:String(root.config.pdIndex??form.freeIndex)
                    hint:"В блоке /56 доступны номера 0–255. Введите десятичное число. В IPv6 оно отобразится в шестнадцатеричном виде."
                }
                AddressField {id:lanDns;visible:form.lan;label:"DNS для сети  ·  необязательно";value:root.config.dns||"";placeholder:"2001:db8:20::53";hint:"Укажите доступный с этого порта сервер. Его адрес получат ПК из объявления RA."}
            }
            Para {
                visible:!form.fixed&&!form.wan&&!form.lan;small:true
                text:form.mode===1?"Попросить маршрутизатор объявить сеть. По его ответу ПК выберет SLAAC или DHCPv6.":form.mode===3?"Запросить адрес у сервера DHCPv6. Чтобы попасть в другую сеть, дождитесь объявления шлюза RA.":form.mode===4?"Будет доступна связь только с соседями на этом канале.":"IPv6 работает вместе с IPv4. Чтобы начать, выберите "+(root.router?"«Вручную» и задайте адрес порта.":"«Автоматически». Маршрутизатор должен объявлять сеть.")
            }
            Column {
                visible:form.fixed;width:parent.width;spacing:9
                GridLayout {
                    id:manualAddress;width:parent.width;columns:width<388?1:2;rowSpacing:9
                    AddressField {id:ip;Layout.fillWidth:true;label:"IPv6-адрес";placeholder:"2001:db8:1::1";value:root.config.ip||""}
                    ConfigField {id:bits;Layout.preferredWidth:74;Layout.fillWidth:manualAddress.columns===1;label:"Префикс";readOnly:!!root.config.loopback;value:root.config.loopback?"128":String(root.config.prefix||64)}
                }
                AddressField {id:gateway;visible:!root.router;label:"Шлюз";placeholder:"Например, fe80::1";value:root.config.gateway||""}
                Para {visible:!!root.config.loopback;small:true;text:"Префикс /128 задаёт адрес самого маршрутизатора. Loopback не рассылает объявления сети."}
                Para {visible:root.router&&!root.config.loopback;small:true;strong:true;text:"Объявление сети RA"}
                Choice {
                    id:ad;objectName:"v6Advert";width:parent.width;visible:root.router&&!root.config.loopback
                    model:["Не объявлять","SLAAC  ·  адрес собирает сам ПК","DHCPv6  ·  адрес из пула","SLAAC и DNS по DHCPv6"]
                    currentIndex:root.config.advertise||0
                }
                Check {
                    id:agent;objectName:"v6Relay";checked:!!root.config.relay
                    visible:ad.visible&&(ad.currentIndex>=2||form.advanced||checked)
                    text:"Пересылать запросы DHCPv6"
                    help:"Локальный пул заменит удалённый сервер. Объявление RA и выбор шлюза останутся на этом порту."
                }
                AddressField {
                    id:destination;visible:form.relay;label:"Сервер или следующий агент"
                    value:root.config.relay||"";placeholder:"2001:db8:40::5"
                    hint:"На сервере нужен пул для сети этого порта и маршрут до агента."
                }
                Para {visible:form.relay;small:true;text:ad.currentIndex===2?"Адреса выдаёт сервер. Пул должен совпадать с сетью этого порта /64.":ad.currentIndex===3?"Клиент соберёт адрес сам и запросит DNS у сервера.":"Промежуточный агент. Для автоматической выдачи на ПК выберите объявление DHCPv6."}
                Para {visible:ad.visible&&ad.currentIndex>0&&!form.relay;small:true;text:form.pool?"Выдавать адреса из сети /64. Введите последние группы в шестнадцатеричном виде.":"Маршрутизатор разошлёт префикс /64 и свой адрес. Узлы смогут выбрать его шлюзом."}
                RowLayout {
                    width:parent.width;visible:form.pool
                    ConfigField {id:first;label:"От";value:(root.config.first||256).toString(16);Layout.fillWidth:true;Layout.preferredWidth:67}
                    ConfigField {id:last;label:"До";value:(root.config.last||511).toString(16);Layout.fillWidth:true;Layout.preferredWidth:67}
                    ConfigField {id:lifetime;label:"Аренда, с";value:String(root.config.lifetime||3600);Layout.fillWidth:true;Layout.preferredWidth:95}
                }
                PrefixPoolEditor {
                    id:blocks;visible:root.router&&!root.config.loopback;width:parent.width
                    controlled:true;relayed:form.relay;durationNeeded:!form.pool
                    settings:root.config
                }
                AddressField {id:dns;visible:!root.router||ad.currentIndex>0;label:"DNS  ·  необязательно";value:root.config.dns||"";placeholder:"2001:db8:2::53";hint:"Сохранить или передать адрес DNS-сервера в настройках IPv6."}
            }
            Btn {
                visible:form.mode>0&&!root.config.loopback;objectName:"v6Advanced";compact:true;outline:true;width:parent.width
                text:root.router?"MTU и приоритеты":"MTU интерфейса"
                symbol:form.advanced?"caret-down":"caret-right"
                help:"Размер пакета на этом участке. При автоматической настройке маршрутизатор может объявить меньший MTU."
                onClicked:form.advanced=!form.advanced
            }
            Column {
                visible:form.advanced&&form.mode>0;spacing:8;width:parent.width
                ConfigField {id:mtu6;label:"MTU IPv6, байт";value:String(root.config.mtu||1500);hint:"Для Ethernet выберите от 1280 до 1500 байт, включая заголовок IPv6."}
                Column {
                    visible:form.fixed&&root.router&&ad.currentIndex>0;spacing:6;width:parent.width
                    Para {small:true;text:"Приоритет шлюза"}
                    Choice {id:priority;width:parent.width;objectName:"v6Preference";model:["Низкий","Обычный","Высокий"];currentIndex:(root.config.preference||0)+1}
                    ConfigField {id:routerLife;label:"Срок действия шлюза, с";value:String(root.config.routerLife??1800);hint:"От 200 до 9000 с. Значение 0 отзывает маршрут по умолчанию."}
                    ConfigField {id:serverPriority;visible:form.pool;label:"Приоритет DHCPv6";value:String(root.config.dhcpPreference||0);hint:"От 0 до 255. Клиент сравнит предложения серверов. Приоритет 255 позволяет выбрать сервер сразу."}
                    Para {small:true;text:"Шлюз выбирает маршрут по умолчанию. Приоритет DHCPv6 влияет только на выбор сервера адресов.";visible:form.pool}
                }
            }
            Btn {objectName:"v6Apply";primary:true;symbol:"check";text:"Применить";width:parent.width;onClicked:form.save()}
            Btn {visible:root.canServe&&form.fixed;objectName:"v6EditPools";compact:true;outline:true;width:parent.width;text:"Пулы для удалённых сетей";help:"Выдавать адреса клиентам за маршрутизатором по запросу агента DHCPv6.";onClicked:root.open(5)}
            Para {visible:!!root.config.mode;muted:false;small:true;text:root.info.status||""}
            Para {visible:!root.info.up&&root.router;small:true;text:"Включите порт на вкладке «Порты» и нажмите «Применить». Настройки IPv6 сохранятся.";color:Theme.amber}
        }
    }
    Component {
        id:summaryPage
        Column {
            spacing:9
            Para {text:root.info.status||"";muted:false}
            Repeater {
                model:root.info.addresses||[]
                delegate:Column {
                    id:record
                    required property var modelData
                    width:parent.width;spacing:4
                    Rule {}
                    Para {text:record.modelData.origin+"    ·    "+record.modelData.state;color:record.modelData.ready?Theme.green:record.modelData.duplicate?Theme.red:Theme.amber;strong:true;small:true}
                    Para {text:record.modelData.ip+"/"+record.modelData.prefix;mono:true;muted:false;small:true;define:false}
                    Para {visible:record.modelData.valid>=0;small:true;text:"Действует ещё "+root.duration(record.modelData.valid)}
                }
            }
            Para {visible:!!root.info.activeMtu;small:true;text:"MTU    "+(root.info.activeMtu||0)+" байт"+(root.info.activeMtu<root.info.mtu?"  ·  из RA":"")}
            Para {visible:!!root.info.gatewayActive;text:"Шлюз    "+(root.info.gatewayActive||"");small:true}
            Para {visible:!!root.info.dnsActive;text:"DNS    "+(root.info.dnsActive||"");small:true}
            Para {visible:!!root.info.block;small:true;strong:true;text:(root.info.pdName||"")+"    "+(root.info.block||"")}
            Para {visible:!!root.info.block;small:true;text:"Для новых адресов    "+root.duration(root.info.pdPreferred)+"\nСрок действия    "+root.duration(root.info.pdValid)}
            PrefixRows {entry:root.info}
            Para {visible:!!root.info.leased;small:true;text:"Продление T1    "+root.duration(root.info.t1)+"\nПовторная привязка T2    "+root.duration(root.info.t2)}
            RowLayout {
                visible:!!root.info.pdName||(!root.router&&[1,3].includes(root.info.mode))
                width:parent.width
                Btn {objectName:"v6Renew";text:"Запросить";symbol:"arrow-clockwise";outline:true;compact:true;Layout.fillWidth:true;onClicked:root.run("renew")}
                Btn {objectName:"v6Release";visible:!!root.info.leased;text:"Освободить";compact:true;Layout.fillWidth:true;onClicked:root.run("release")}
            }
            Para {visible:!!root.info.relay;strong:true;text:"Агент DHCPv6    →    "+(root.info.relay||"")}
            Para {visible:!!root.info.relay;small:true;text:"На устройстве переслано запросов  "+(root.live.relayRequests||0)+"    ответов  "+(root.live.relayReplies||0)}
            Para {visible:!!root.live.relayReason;small:true;color:Theme.amber;text:"Последний отказ  ·  "+(root.live.relayReason||"")}
            Btn {visible:root.canServe;compact:true;outline:true;objectName:"v6Pools";width:parent.width;text:"Пулы для удалённых сетей"+(root.live.pools?.length?"    "+root.live.pools.length:"");help:"Список подсетей и выданных адресов DHCPv6.";onClicked:root.open(5)}
            Para {visible:root.info.advertise===2&&!root.info.relay;strong:true;text:"Пул DHCPv6    ·    "+(root.info.bound||0)+" записей"}
            Repeater {
                model:root.info.leases||[]
                delegate:Column {
                    id:binding
                    required property var modelData
                    width:parent.width;spacing:4
                    Para {text:binding.modelData.ip+"    "+(binding.modelData.offer?"Предложение":root.duration(binding.modelData.seconds));small:true;muted:false}
                    Para {text:"DUID    "+binding.modelData.duid;mono:true;small:true}
                }
            }
        }
    }
    Component {
        id:poolPage
        Column {
            id:pools
            spacing:9
            property string selected:""
            readonly property var rows:root.setup.pools||[]
            readonly property var current:(root.live.pools||[]).find(p=>p.network===selected)||({})
            function edit(i){
                let row=rows[i-1]||{}
                selected=row.network||""
                subnet.value=selected
                rangeFirst.value=(row.first||256).toString(16)
                rangeLast.value=(row.last||511).toString(16)
                duration.value=String(row.lifetime||3600)
                dnsServer.value=row.dns||""
                preference.value=String(row.dhcpPreference||0)
                remoteBlocks.load(row)
            }
            function save(){
                if(!/^[a-f0-9]{1,4}$/i.test(rangeFirst.value.trim())||!/^[a-f0-9]{1,4}$/i.test(rangeLast.value.trim())){
                    root.app.message("Введите от одной до четырёх цифр 0–9 или букв a–f.",true);return
                }
                let net=subnet.value.trim().replace(/\/64$/,"")
                if(remoteBlocks.active&&!remoteBlocks.pool){root.app.message("Введите отдельную сеть для делегирования.",true);return}
                let old=rows.map(p=>p.network)
                if(!root.run("pool",{network:net,first:parseInt(rangeFirst.value,16),last:parseInt(rangeLast.value,16),
                    lifetime:duration.value.trim(),dns:dnsServer.value.trim(),dhcpPreference:preference.value.trim(),
                    pdPool:remoteBlocks.pool,pdLength:remoteBlocks.length}))return
                let pos=rows.findIndex(p=>p.network===net.toLowerCase()||!old.includes(p.network))
                if(pos<0)pos=rows.findIndex(p=>p.network===selected)
                pools.edit(pos+1)
            }
            RowLayout {
                width:parent.width
                Btn {text:"Сводка";compact:true;symbol:"arrow-left";onClicked:root.open(1)}
                Txt {text:"Пулы DHCPv6";strong:true}
            }
            Choice {
                width:parent.width;objectName:"v6PoolSelect"
                model:["Новая сеть"].concat(pools.rows.map(p=>p.network+"/64"))
                currentIndex:1+pools.rows.findIndex(p=>p.network===pools.selected)
                onActivated:pools.edit(currentIndex)
            }
            Para {
                visible:!pools.selected;small:true
                text:"Укажите сеть клиентов. Для шлюза 2001:db8:10::1 это 2001:db8:10::/64. На самом шлюзе включите пересылку запросов на этот сервер."
            }
            AddressField {id:subnet;label:"Сеть клиентов /64";readOnly:!!pools.selected;placeholder:"2001:db8:10::";hint:"Сервер ищет эту сеть по адресу клиентского порта агента, Link-address."}
            RowLayout {
                width:parent.width
                ConfigField {id:rangeFirst;label:"От";value:"100";Layout.fillWidth:true;Layout.preferredWidth:65;hint:"Последняя группа адреса в шестнадцатеричном виде."}
                ConfigField {id:rangeLast;label:"До";value:"1ff";Layout.fillWidth:true;Layout.preferredWidth:65;hint:"Не более 4096 адресов, от 1 до ffff."}
                ConfigField {id:duration;label:"Аренда, с";value:"3600";Layout.fillWidth:true;Layout.preferredWidth:94;hint:"От 30 секунд до недели."}
            }
            AddressField {id:dnsServer;label:"DNS  ·  необязательно";placeholder:"2001:db8:40::53"}
            ConfigField {id:preference;label:"Приоритет DHCPv6";value:"0";hint:"От 0 до 255. При 255 клиент примет предложение сразу."}
            PrefixPoolEditor {id:remoteBlocks;width:parent.width}
            RowLayout {
                width:parent.width
                Btn {objectName:"v6PoolSave";primary:true;symbol:"check";Layout.fillWidth:true;text:pools.selected?"Сохранить":"Добавить пул";onClicked:pools.save()}
                Btn {objectName:"v6PoolRemove";visible:!!pools.selected;danger:true;text:"Удалить";onClicked:{if(root.run("pool",{network:pools.selected,remove:true}))pools.edit(0)}}
            }
            PrefixRows {entry:pools.current}
            Para {visible:!!pools.selected;small:true;strong:true;text:"Ответов  "+(pools.current.answers||0)+"    Занято  "+(pools.current.bound||0)}
            Para {visible:!!pools.selected&&!pools.current.answers;small:true;text:"Если запросы не доходят, проверьте маршруты в обе стороны. Порт UDP 547 должен быть доступен между агентом и сервером."}
            Para {visible:!!root.live.relayReason;small:true;color:Theme.amber;text:"Последний отказ  ·  "+(root.live.relayReason||"")}
            Repeater {
                model:pools.current.leases||[]
                delegate:Column {
                    id:lease
                    required property var modelData
                    spacing:4;width:parent.width
                    Para {text:lease.modelData.ip+"    "+(lease.modelData.offer?"Предложение":root.duration(lease.modelData.seconds));small:true;muted:false}
                    Para {text:"DUID    "+lease.modelData.duid;mono:true;small:true}
                }
            }
            Para {visible:(pools.current.bound||0)>32;small:true;text:"Показаны первые 32 записи. В терминале доступны все по команде show ipv6 dhcp binding."}
            Component.onCompleted:edit(rows.length?1:0)
        }
    }
    Component {
        id:neighborPage
        Column {
            spacing:10
            Para {text:"Соседи на "+root.nic;strong:true;muted:false}
            Para {text:"Здесь видны устройства в пределах одного канала. Для удалённой сети ищите MAC ближайшего маршрутизатора.";small:true}
            Repeater {
                model:root.info.neighbors||[]
                delegate:Column {
                    id:item
                    required property var modelData
                    spacing:4;width:parent.width
                    Rule {}
                    Para {text:item.modelData.ip;mono:true;small:true;muted:false}
                    Para {text:(item.modelData.mac||"Ищем адрес")+"    "+item.modelData.state;small:true;color:item.modelData.state==="REACHABLE"?Theme.green:Theme.sub}
                    Para {small:true;text:({"REACHABLE":"Недавно получен ответ.","STALE":"Запись сохранена. При следующем обращении начнётся проверка.","DELAY":"Ждём подтверждения доступности.","PROBE":"Отправляем запрос соседу.","INCOMPLETE":"MAC ещё неизвестен."})[item.modelData.state]||""}
                }
            }
            Btn {visible:!!root.info.neighbors?.length;objectName:"v6Flush";text:"Очистить кэш NDP";outline:true;width:parent.width;onClicked:root.run("flush")}
            Btn {visible:!root.info.neighbors?.length;text:"Отправить ping";outline:true;width:parent.width;onClicked:root.open(4)}
        }
    }
    Component {
        id:routePage
        Column {
            id:paths
            property bool add:false
            spacing:10
            Check {visible:root.router;text:"Пересылать пакеты IPv6";checked:!!root.setup.forward;onClicked:root.run("forward",{forward:checked})}
            Btn {
                visible:root.router&&!paths.add;objectName:"v6OpenOspf";width:parent.width;compact:true
                text:root.live.ospf?.process?"OSPFv3    ·    "+(root.live.ospf.full||0)+" Full":"Настроить OSPFv3"
                help:"Обменяться сетями IPv6 с соседними маршрутизаторами и выбрать лучший путь"
                onClicked:root.app.trySample(["","","ospf6",root.uid,root.live.ospf?.process?"neighbors":"ports",root.nic])
            }
            Btn {
                visible:root.router&&!paths.add;objectName:"v6OpenAcl";width:parent.width;compact:true;outline:true
                text:"Правила доступа IPv6"+(root.live.filterCount?"    "+root.live.filterCount:"")
                help:"Проверять адрес, протокол и порт до или после выбора маршрута."
                onClicked:root.app.trySample(["","","acl6",root.uid,"rules",root.nic])
            }
            Btn {symbol:paths.add?"arrow-left":"plus";text:paths.add?"К таблице":"Статический маршрут";outline:true;compact:true;width:parent.width;onClicked:paths.add=!paths.add}
            Column {
                visible:paths.add;width:parent.width;spacing:9
                Para {text:"Выходной порт    "+root.nic;small:true}
                GridLayout {
                    id:routeAddress;width:parent.width;columns:width<388?1:2;rowSpacing:9
                    AddressField {id:subnet;label:"Сеть";value:"::";Layout.fillWidth:true}
                    ConfigField {id:prefix;label:"Префикс";value:"0";Layout.preferredWidth:78;Layout.fillWidth:routeAddress.columns===1}
                }
                AddressField {id:via;label:"Следующий узел";placeholder:"Адрес соседа"}
                ConfigField {id:distance;label:"Административная дистанция";value:"1"}
                Btn {objectName:"v6Route";width:parent.width;primary:true;text:"Добавить";onClicked:root.run("route",{network:subnet.value,prefix:prefix.value,hop:via.value,distance:distance.value})}
            }
            Para {small:true;visible:!(root.live.table?.length||root.live.routes?.length);text:"Активных маршрутов пока нет."}
            Repeater {
                model:(root.live.table||[]).filter(r=>r.origin!=="L"&&r.origin!=="S").concat(root.live.routes||[])
                delegate:Column {
                    id:route
                    required property var modelData
                    width:parent.width;spacing:4
                    Rule {}
                    Para {text:route.modelData.network+"/"+route.modelData.prefix;mono:true;muted:false;small:true}
                    Para {text:route.modelData.port+"    "+({"A":"Объявление RA","C":"Прямое подключение","S":"Вручную","O":"OSPFv3","I":"OSPFv3 IA","E1":"OSPFv3 E1","E2":"OSPFv3 E2","P":"Блок DHCPv6-PD","B":"MP-BGP"})[route.modelData.origin]+(["O","I","E1","E2","B"].includes(route.modelData.origin)?"  ["+route.modelData.distance+"/"+route.modelData.metric+"]":"")+(route.modelData.hop?"\nЧерез "+route.modelData.hop:"");small:true}
                    Btn {visible:route.modelData.origin==="S";text:"Удалить маршрут";danger:true;compact:true;onClicked:root.run("route",Object.assign({},route.modelData,{remove:true}))}
                }
            }
        }
    }
    Component {
        id:pingPage
        Column {
            id:test
            property var choices:[]
            property var reply:root.live.ping||({})
            property bool custom:false
            spacing:10
            function refresh(){
                let options=[]
                for(let d of sim.devices)if(d.power&&d.id!==root.uid&&d.ipv6){
                    for(let p of sim.ipv6Info(d.id).ports||[])if(p.address)options.push({ip:p.address,name:d.name+"   ·   "+p.address})
                }
                if(JSON.stringify(options)!==JSON.stringify(choices)){
                    choices=options
                    if(!custom)destination.value=choices[0]?.ip||""
                }
            }
            Component.onCompleted:{
                if(root.app.study.part==="ping"&&root.app.study.pointer.extra){custom=true;destination.value=root.app.study.pointer.extra}
                refresh()
            }
            Timer {running:test.visible;interval:1200;repeat:true;onTriggered:test.refresh()}
            Para {text:"Отправить с "+root.nic;small:true}
            Choice {
                objectName:"v6Target";width:parent.width;visible:count>0
                model:test.choices.map(d=>d.name)
                currentIndex:test.choices.findIndex(d=>d.ip===destination.value)
                displayText:currentIndex<0?"Выбрать узел":currentText
                onActivated:{test.custom=true;destination.value=test.choices[currentIndex].ip}
            }
            AddressField {id:destination;label:"Адрес получателя";placeholder:"2001:db8:20::100";onValueChanged:if(value&&(test.choices[0]?.ip||"")!==value)test.custom=true}
            ConfigField {id:payload6;label:"Данные Ping, байт";value:"32";hint:destOpts.checked?"До 65 519 байт данных. Заголовки занимают 56 байт.":"От 0 до 65 527 байт. К данным добавляются 40 байт IPv6 и 8 байт ICMPv6."}
            Check {
                id:destOpts;objectName:"v6DestOptions";text:"Destination Options  +8 Б"
                help:"Добавить к ping заголовок с заполнителем PadN. При том же MTU для данных останется на 8 байт меньше. Дополнительный заголовок разбирает получатель."
            }
            Para {
                readonly property var path:(root.info.paths||[]).find(p=>p.target===destination.value)
                small:true;visible:!!root.info.activeMtu
                text:(path?"MTU пути  "+path.mtu:"MTU порта  "+root.info.activeMtu)+" байт. Без фрагментации до "+((path?.mtu||root.info.activeMtu||1500)-(destOpts.checked?56:48))+" байт данных."
            }
            RowLayout {
                width:parent.width
                Btn {objectName:"v6Ping";text:"Ping";enabled:!test.reply.waiting;primary:true;Layout.fillWidth:true;onClicked:root.run("ping",{target:destination.value,bytes:payload6.value.trim(),destinationOptions:destOpts.checked})}
                Btn {objectName:"v6Trace";text:"Трассировка";enabled:!test.reply.waiting;outline:true;Layout.fillWidth:true;onClicked:root.run("trace",{target:destination.value})}
            }
            Para {visible:!!test.reply.target;small:true;text:(test.reply.trace?"Путь до ":"Ping   ")+(test.reply.target||"");strong:true}
            Para {objectName:"v6Result";text:(test.reply.lines||[]).join("\n");visible:!!text;mono:true;small:true;color:test.reply.ok?Theme.green:test.reply.waiting?Theme.sub:Theme.red}
            Para {visible:!!test.reply.waiting;small:true;text:"Ожидаем ответ…"}
            Para {small:true;text:"Маршрутизатор уменьшает Hop Limit на единицу. Трассировка увеличивает исходный лимит до тех пор, пока пакет не дойдёт до цели."}
        }
    }
}

