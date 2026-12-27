import QtQuick
import QtQuick.Layouts
Column {
    id:root
    required property var panel
    readonly property var app:panel.app
    readonly property int uid:panel.uid
    readonly property bool router:panel.router
    property int page:0
    property int idx:0
    property var setup:({})
    property var live:({})
    readonly property var config:setup.ports?.[idx]||({})
    readonly property var info:live.ports?.[idx]||({})
    readonly property string nic:config.port||""
    readonly property var modeCodes:router?[0,2,4]:[0,1,2,3,4]
    readonly property var modes:router?["Выключен","Вручную","Только link-local"]:["Выключен","Автоматически","Вручную","Запросить DHCPv6","Только link-local"]
    spacing:10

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
        if(!sim.configure(uid,data))return
        reload()
        if(["interface","route","forward"].includes(action))setup=live
        if(action==="interface"){
            app.message(data.mode?"Настройки IPv6 сохранены":"IPv6 выключен на порту")
            if(data.mode)open(1)
        }else if(action==="ping"||action==="trace"){
            if(!sim.running)app.message("Продолжите симуляцию для доставки пакета.")
        }else app.message(({release:"Отправлен Release",renew:"Параметры запрошены",flush:"Кэш соседей очищен",route:"Таблица обновлена",forward:"Пересылка изменена"})[action]||"Готово")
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
        visible:count>1;model:(root.setup.ports||[]).map(p=>p.port+(p.ip?"    "+p.ip:""))
        currentIndex:root.idx
        onActivated:root.editPort(currentIndex)
    }
    SectionTabs {
        names:["Адрес","Сводка","NDP","Пути","Ping"];activeIndex:root.page;prefix:"v6Tab"
        hints:["Способ получения адреса и выдача настроек","Адреса интерфейса и сроки действия","С какими соседями идёт обмен","Таблица и статические маршруты","Проверить связь и проследить путь"]
        onPicked:index=>root.open(index)
    }
    Loader {
        id:content;width:parent.width
        sourceComponent:[addressPage,summaryPage,neighborPage,routePage,pingPage][root.page]
    }
    Component {
        id:addressPage
        Column {
            id:form
            readonly property int mode:root.modeCodes[method.currentIndex]||0
            readonly property bool fixed:mode===2
            readonly property bool pool:fixed&&root.router&&ad.currentIndex===2
            spacing:10
            function save(){
                if(pool&&(!/^[a-f0-9]{1,4}$/i.test(first.value.trim())||!/^[a-f0-9]{1,4}$/i.test(last.value.trim()))){
                    root.app.message("Введите от одной до четырёх цифр 0–9 или букв a–f.",true);return
                }
                root.run("interface",{mode:mode,ip:ip.value.trim(),prefix:bits.value.trim(),gateway:gateway.value.trim(),
                    dns:dns.value.trim(),advertise:ad.currentIndex,first:pool?parseInt(first.value.trim(),16):256,
                    last:pool?parseInt(last.value.trim(),16):511,lifetime:lifetime.value.trim()})
            }
            Choice {
                id:method;objectName:"v6Mode";width:parent.width;model:root.modes
                currentIndex:Math.max(0,root.modeCodes.indexOf(root.config.mode||0))
            }
            Para {
                visible:!form.fixed;small:true
                text:form.mode===1?"Попросить маршрутизатор объявить сеть. По его ответу ПК выберет SLAAC или DHCPv6.":form.mode===3?"Запросить адрес у сервера DHCPv6. Чтобы попасть в другую сеть, дождитесь объявления шлюза RA.":form.mode===4?"Будет доступна связь только с соседями на этом канале.":"IPv6 работает вместе с IPv4. Чтобы начать, выберите "+(root.router?"«Вручную» и задайте адрес порта.":"«Автоматически». Маршрутизатор должен объявлять сеть.")
            }
            Column {
                visible:form.fixed;width:parent.width;spacing:9
                RowLayout {
                    width:parent.width
                    ConfigField {id:ip;Layout.fillWidth:true;label:"IPv6-адрес";placeholder:"2001:db8:1::1";value:root.config.ip||""}
                    ConfigField {id:bits;Layout.preferredWidth:74;label:"Префикс";value:String(root.config.prefix||64)}
                }
                ConfigField {id:gateway;visible:!root.router;label:"Шлюз";placeholder:"Например, fe80::1";value:root.config.gateway||""}
                Para {visible:root.router;small:true;strong:true;text:"Объявление сети RA"}
                Choice {
                    id:ad;objectName:"v6Advert";width:parent.width;visible:root.router
                    model:["Не объявлять","SLAAC  ·  адрес собирает сам ПК","DHCPv6  ·  адрес из пула","SLAAC и DNS по DHCPv6"]
                    currentIndex:root.config.advertise||0
                }
                Para {visible:ad.visible&&ad.currentIndex>0;small:true;text:form.pool?"Выдавать адреса из сети /64. Введите последние группы в шестнадцатеричном виде.":"Маршрутизатор разошлёт префикс /64 и свой адрес. Узлы смогут выбрать его шлюзом."}
                RowLayout {
                    width:parent.width;visible:form.pool
                    ConfigField {id:first;label:"От";value:(root.config.first||256).toString(16);Layout.fillWidth:true;Layout.preferredWidth:67}
                    ConfigField {id:last;label:"До";value:(root.config.last||511).toString(16);Layout.fillWidth:true;Layout.preferredWidth:67}
                    ConfigField {id:lifetime;label:"Аренда, с";value:String(root.config.lifetime||3600);Layout.fillWidth:true;Layout.preferredWidth:95}
                }
                ConfigField {id:dns;visible:!root.router||ad.currentIndex>0;label:"DNS  ·  необязательно";value:root.config.dns||"";placeholder:"2001:db8:2::53";hint:"Сохранить или передать адрес DNS-сервера в настройках IPv6."}
            }
            Btn {objectName:"v6Apply";primary:true;symbol:"check";text:"Применить";width:parent.width;onClicked:form.save()}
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
            Para {visible:!!root.info.gatewayActive;text:"Шлюз    "+(root.info.gatewayActive||"");small:true}
            Para {visible:!!root.info.dnsActive;text:"DNS    "+(root.info.dnsActive||"");small:true}
            Para {visible:!!root.info.leased;small:true;text:"Продление T1    "+root.duration(root.info.t1)+"\nПовторная привязка T2    "+root.duration(root.info.t2)}
            RowLayout {
                visible:!root.router&&[1,3].includes(root.info.mode)
                width:parent.width
                Btn {objectName:"v6Renew";text:"Запросить";symbol:"arrow-clockwise";outline:true;compact:true;Layout.fillWidth:true;onClicked:root.run("renew")}
                Btn {objectName:"v6Release";visible:!!root.info.leased;text:"Освободить";compact:true;Layout.fillWidth:true;onClicked:root.run("release")}
            }
            Para {visible:root.info.advertise===2;strong:true;text:"Пул DHCPv6    ·    "+(root.info.bound||0)+" записей"}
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
            Btn {symbol:paths.add?"arrow-left":"plus";text:paths.add?"К таблице":"Статический маршрут";outline:true;compact:true;width:parent.width;onClicked:paths.add=!paths.add}
            Column {
                visible:paths.add;width:parent.width;spacing:9
                Para {text:"Выходной порт    "+root.nic;small:true}
                RowLayout {
                    width:parent.width
                    ConfigField {id:subnet;label:"Сеть";value:"::";Layout.fillWidth:true}
                    ConfigField {id:prefix;label:"Префикс";value:"0";Layout.preferredWidth:78}
                }
                ConfigField {id:via;label:"Следующий узел";placeholder:"Адрес соседа"}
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
                    Para {text:route.modelData.port+"    "+({"A":"Объявление RA","C":"Прямое подключение","S":"Вручную"})[route.modelData.origin]+(route.modelData.hop?"\nЧерез "+route.modelData.hop:"");small:true}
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
            ConfigField {id:destination;label:"Адрес получателя";placeholder:"2001:db8:20::100";onValueChanged:if(value&&(test.choices[0]?.ip||"")!==value)test.custom=true}
            RowLayout {
                width:parent.width
                Btn {objectName:"v6Ping";text:"Ping";enabled:!test.reply.waiting;primary:true;Layout.fillWidth:true;onClicked:root.run("ping",{target:destination.value})}
                Btn {objectName:"v6Trace";text:"Трассировка";enabled:!test.reply.waiting;outline:true;Layout.fillWidth:true;onClicked:root.run("trace",{target:destination.value})}
            }
            Para {visible:!!test.reply.target;small:true;text:(test.reply.trace?"Путь до ":"Ping   ")+(test.reply.target||"");strong:true}
            Para {objectName:"v6Result";text:(test.reply.lines||[]).join("\n");visible:!!text;mono:true;small:true;color:test.reply.ok?Theme.green:test.reply.waiting?Theme.sub:Theme.red}
            Para {visible:!!test.reply.waiting;small:true;text:"Ожидаем ответ…"}
            Para {small:true;text:"Маршрутизатор уменьшает Hop Limit на единицу. Трассировка увеличивает исходный лимит до тех пор, пока пакет не дойдёт до цели."}
        }
    }
}

