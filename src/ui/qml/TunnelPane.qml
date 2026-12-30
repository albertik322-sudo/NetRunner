import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    required property var panel
    readonly property bool exam:Theme.examMode||panel.app.exam
    property var setup:panel.dataMap.tunnels||({})
    property var status:panel.live.tunnels||setup
    property var saved:setup.profiles||[]
    property var routers:exam?[]:sim.devices.filter(d=>Theme.routing(d.type)&&d.id!==panel.uid)
    property var peer:routers[remoteChoice.currentIndex-1]||({})
    property int chosen:0
    property var entry:(status.profiles||[]).find(p=>p.id===chosen)||({})
    property bool editing:false
    property bool detail:false
    property bool explain:false
    property bool advanced:false
    property int format:setup.available?1:0
    property string protocol:["gre","wireguard","awg2","ipsec"][format]
    property bool creating:chosen===0
    readonly property bool numbered:format===0&&routeMode.checked
    property int extra:format===3?(mapped.value.trim()?62:54):format===0?(Number(pair.value)?28:24):60+(format===2?(Number(pad.value)||0):0)
    property string advice:""
    spacing:11
    function open(index){
        chosen=index;editing=!index;advanced=false;detail=false;explain=false;advice=""
        if(!index)begin({})
    }
    function begin(t){
        format=t.protocol?["gre","wireguard","awg2","ipsec"].indexOf(t.protocol):setup.available?1:0
        routeMode.checked=!!t.routed
        miss.value=String(t.checks??3)
        ds.value=t.outerDscp==="inherit"?"":(t.outerDscp||"")
        mapped.value=t.publicIp||""
        src.value=t.source||"";dst.value=t.endpoint||"";lan.value=t.local||"";remote.value=t.remote||""
        pair.value=String(t.pair??1);listen.value=String(t.listen??51820);port.value=String(t.port??51820)
        pad.value=String(t.padding??32);keep.value=String(t.keepalive??0)
        limit.value=String(t.mtu??(format===0?1472:1420))
        clamp.checked=t.clamp??true;enable.checked=t.enabled??true
        remoteChoice.currentIndex=0;mirror.checked=false;editing=true;advanced=false;advice=""
    }
    function suggest(){
        if(exam)return
        let m=sim.tunnelSuggestion(panel.uid,peer.id,numbered)
        if(m.reason){advice=m.reason;return}
        if(m.publicIp&&format===0){advice="У провайдера есть NAT. Для этой линии выберите IPsec или WireGuard.";return}
        src.value=m.source;dst.value=m.endpoint;lan.value=m.local;remote.value=m.remote
        mapped.value=m.publicIp||""
        if(numbered)pair.value=String(m.pair)
        if(m.publicIp){
            advanced=true
            if(format===3&&Number(limit.value)>1438)limit.value="1438"
            advice="Провайдер меняет ваш адрес на "+m.publicIp+". Проверьте его в параметрах. Первым начните обмен с этой стороны."
        }else advice="Проверьте адреса ниже. Настройки ещё не изменены."
    }
    function save(){
        let id=chosen||setup.free
        let config={id:id,protocol:protocol,publicIp:format===0?"":mapped.value,source:src.value,endpoint:dst.value,local:lan.value,remote:remote.value,
            pair:pair.value,listen:listen.value,port:port.value,padding:pad.value,mtu:limit.value,
            routed:numbered,checks:miss.value,outerDscp:format===0||format===3?ds.value:"",
            keepalive:format===0&&!numbered?0:keep.value,enabled:enable.checked,clamp:clamp.checked,mirror:!exam&&mirror.checked&&creating&&!!peer.id,peerId:peer.id||0}
        if(panel.apply("tunnel",config))open(id)
    }
    function inspect(proto,part=""){
        // A router may have more than one tunnel. Match the addresses on
        // its own wire before opening a captured frame.
        const entry=pane.entry
        const packet=sim.events(proto,0).find(e=>{
            if(part&&!e.summary.startsWith(part))return false
            const hop=sim.hop(e.serial)
            if(proto==="GRE"&&hop.greKey!==undefined&&Number(hop.greKey)!==Number(entry.pair))return false
            return (hop.a===panel.uid||hop.b===panel.uid)&&(
                (hop.source===entry.source&&hop.destination===entry.endpoint)||
                (hop.destination===entry.source&&hop.source===entry.endpoint))
        })
        if(!packet){
            panel.app.message(proto==="NAT-T"?"Оставьте туннель без трафика на 20 секунд.":
                proto==="GRE"?"Журнал пока пуст. Запустите проверку GRE или выполните ping через Tunnel"+chosen+".":
                proto==="ESP"?"Для появления ESP отправьте ping между компьютерами площадок.":
                "В журнале нет этого этапа. Запустите согласование IKEv2 на первом конце.",true)
            return
        }
        panel.app.beginSimulation(true)
        panel.app.protocol=proto;panel.app.filterWire=0
        panel.app.showPacket(packet.serial)
    }
    function label(t){
        if(!t.enabled||(t.routed&&!t.admin))return "Выключен"
        if(t.holdLeft)return "Маршрут зациклился"
        if(!t.path)return "Нет внешнего маршрута"
        if(t.routed&&!t.line)return "Линия недоступна"
        if(t.issue)return "Потери"
        if(t.routed&&t.line)return t.ready?"Линия работает":"Линия включена"
        if(t.protocol==="ipsec"&&t.phase&&t.phase!=="ESP"&&t.phase!=="Нет сеанса")return t.phase
        if(t.ready)return t.protocol==="gre"?"Принимает пакеты":"Сеанс установлен"
        return t.transmitted?"Ждём ответ":"Готов к проверке"
    }
    function explainState(t){
        if(t.routed){
            if(!t.enabled)return "Профиль выключен. Для включения откройте «Изменить», затем «Параметры»."
            if(!t.admin)return "Включите Tunnel"+t.id+" в разделе портов или введите no shutdown."
            if(t.holdLeft)return "Маршрут к "+t.endpoint+" указывает на туннель. Задайте путь /32 через провайдера. Повтор через "+t.holdLeft+" с."
            if(t.issue)return t.issue
            if(!t.path)return "Проверьте внешний адрес "+t.source+" и путь к "+t.endpoint+" через провайдера."
            if(!t.line)return "Запустите время, чтобы проверить внешний маршрут."
            if(t.ospfPeer)return "OSPF   ·   "+t.ospfPeer+"   ·   Стоимость "+t.ospfCost
            if(!t.ready)return "Пакетов от соседа пока нет. Проверьте связь командой ping "+String(t.remote).split("/")[0]+"."
            return "Сосед "+String(t.remote).split("/")[0]+" доступен. Для связи офисов проверьте маршруты на обоих концах."
        }
        if(!t.enabled)return "Связь между площадками приостановлена. Трафик этих сетей не уйдёт через обычный маршрут."
        if(!t.path)return "Проверьте внешний адрес "+t.source+" и маршрут до "+t.endpoint+"."
        if(t.issue)return t.issue
        if(t.protocol==="ipsec"){
            if(t.phase==="IKE_SA_INIT")return "Соседи выбирают параметры защиты. До ответа пакеты остаются в очереди."
            if(t.phase==="IKE_AUTH")return "Проверяем учебную пару и сети, которым разрешён обмен."
            if(t.natTraversal&&t.ready)return (t.localNat?"Провайдер изменил ваш адрес или порт.":"У соседа изменился адрес или порт.")+" NAT-T переносит ESP в UDP 4500. Откройте этап, чтобы увидеть пакет."
            if(t.ready)return "Сеанс IPsec установлен "+t.age+" с назад. Внутренние адреса скрыты в ESP. Сравните пакеты до и после входа в туннель."
            if(t.publicIp)return "Начните обмен с этой стороны. Провайдер должен заменить "+t.source+" на "+t.publicIp+"."
            return "Запустите согласование IKEv2 или отправьте первый пакет между площадками."
        }
        if(!t.ready)return t.transmitted?"Нет ответа от второго конца. Сверьте номер пары и профиль на обоих устройствах.":"Отправьте ping между компьютерами двух площадок. Сеанс открывается, когда появляется трафик."
        if(t.protocol==="gre")return "GRE переносит исходный пакет без шифрования. На линии провайдера видны оба заголовка."
        return "Последнее рукопожатие "+t.age+" с назад. На линии провайдера видны только внешние адреса и защищённое содержимое."
    }
    function init(){
        let wanted=Number(panel.app.study.pointer.extra)
        let match=saved.find(t=>t.id===wanted)||saved[0]
        open(match?match.id:0)
        if(panel.app.study.part==="mss"&&match){begin(match);advanced=true}
        if(panel.app.study.part==="ike-detail"&&match)detail=true
        if(panel.app.study.part==="ike-form"&&match){begin(match);advanced=true}
    }
    Connections {target:panel;function onUidChanged(){Qt.callLater(pane.init)}}
    Component.onCompleted:init()
    RowLayout {
        width:parent.width;visible:!pane.editing
        Choice {
            Layout.fillWidth:true;Layout.preferredWidth:100
            model:pane.saved.map(t=>"Tunnel"+t.id+"   ·   "+t.label)
            currentIndex:Math.max(0,pane.saved.findIndex(t=>t.id===pane.chosen))
            onActivated:pane.open(pane.saved[currentIndex].id)
        }
        Btn {symbol:"plus";help:"Создать новый туннель";onClicked:pane.open(0)}
    }
    Column {
        visible:!pane.editing&&pane.chosen>0;width:parent.width;spacing:10
        RowLayout {
            width:parent.width
            Rectangle {width:8;height:8;radius:4;color:pane.entry.ready&&pane.entry.path&&!pane.entry.issue?Theme.green:Theme.amber}
            Txt {text:pane.label(pane.entry);strong:true;Layout.fillWidth:true}
        }
        Para {text:pane.explainState(pane.entry);color:pane.entry.issue?Theme.red:Theme.sub}
        Para {visible:!!pane.entry.routed&&!!pane.entry.keepalive;small:true
            text:"Интервал "+(pane.entry.keepalive||0)+" с   ·   Ответов "+(pane.entry.returned||0)+" из "+(pane.entry.probes||0)+
              (pane.entry.missed?"   ·   В ожидании "+pane.entry.missed:"")}
        TabStrip {
            objectName:"ikeSteps";width:parent.width;height:34;visible:pane.entry.protocol==="ipsec"
            Btn {
                objectName:"ikeInspect";text:"IKE_SA_INIT";compact:true;Layout.fillWidth:true
                active:pane.entry.phase==="IKE_SA_INIT"
                help:"Первый обмен. Сравните адреса и порты до и после NAT, посмотрите параметры согласования."
                onClicked:pane.inspect("IKEv2","IKE_SA_INIT")
            }
            Btn {
                objectName:"authInspect";text:"IKE_AUTH";compact:true;Layout.fillWidth:true
                active:pane.entry.phase==="IKE_AUTH"
                help:"Второй обмен. Каждый шлюз подтверждает свою личность и согласует защищённые сети."
                onClicked:pane.inspect("IKEv2","IKE_AUTH")
            }
            Btn {
                objectName:"espInspect";text:"ESP";compact:true;Layout.fillWidth:true
                active:pane.entry.phase==="ESP"||pane.entry.phase==="Проверка связи"
                help:"Открыть последний защищённый пакет именно этого туннеля. Для появления данных выполните ping между площадками."
                onClicked:pane.inspect("ESP")
            }
        }
        Rectangle {
            width:parent.width;height:routeInfo.height+20;radius:5;color:Theme.desk
            Column {
                id:routeInfo;x:11;y:10;width:parent.width-22;spacing:7
                Repeater {
                    model:[[pane.entry.routed?"Здесь    ·    GRE и внешний IP":"Здесь",pane.entry.local,pane.entry.source],
                           [pane.entry.routed?"У соседа    ·    GRE и внешний IP":"На другом конце",pane.entry.remote,pane.entry.endpoint]]
                    delegate:Column {
                        required property var modelData
                        width:parent.width;spacing:3
                        Txt {text:modelData[0];muted:true;small:true}
                        RowLayout {
                            width:parent.width
                            Txt {text:modelData[1]||"";mono:true;Layout.fillWidth:true}
                            Txt {text:modelData[2]||"";mono:true;muted:true}
                        }
                    }
                }
            }
        }
        RowLayout {
            width:parent.width
            Repeater {
                model:[["Отправлено",pane.entry.transmitted],["Принято",pane.entry.received],["Потери",pane.entry.drops]]
                delegate:Column {
                    required property var modelData
                    Layout.fillWidth:true;spacing:3
                    Txt {text:modelData[0];small:true;muted:true}
                    Txt {text:String(modelData[1]||0);font.pixelSize:17;strong:true;color:modelData[0]==="Потери"&&modelData[1]?Theme.red:Theme.ink}
                }
            }
        }
        RowLayout {
            visible:pane.entry.protocol==="gre";width:parent.width
            Btn {objectName:"greInspect";outline:true;compact:true;text:"Пакет GRE";Layout.fillWidth:true
                help:"Открыть последнее сообщение на внешней линии этого туннеля.";onClicked:pane.inspect("GRE")}
            Btn {objectName:"greOspf";visible:!!pane.entry.routed;outline:true;compact:true;text:"К OSPF";Layout.fillWidth:true
                help:"Соседи и настройки маршрутизации для этой линии.";onClicked:{panel.app.desiredPort="Tunnel"+pane.chosen;panel.app.protocolPage="ospf"}}
        }
        Btn {
            objectName:"startIke";visible:pane.entry.protocol==="ipsec"&&!!pane.entry.enabled
            text:pane.entry.ready?"Согласовать заново":"Согласовать IKEv2";width:parent.width;outline:true
            enabled:!!pane.entry.path&&(pane.entry.phase!=="IKE_SA_INIT"&&pane.entry.phase!=="IKE_AUTH"&&pane.entry.phase!=="Проверка связи")
            help:"Начать обмен ключами через виртуальную сеть. Обновятся параметры обоих направлений ESP."
            onClicked:{
                if(sim.configure(panel.uid,{op:"protocol",kind:"tunnel",id:pane.chosen,action:"negotiate"})){
                    if(!sim.running&&!panel.app.simulation)sim.play(true,1)
                    panel.app.message("Запущено согласование IKEv2")
                }
            }
        }
        Btn {objectName:"tunnelDetail";compact:true;text:pane.entry.protocol==="gre"?"Параметры и счётчики":"Параметры сеанса";symbol:pane.detail?"caret-down":"caret-right";onClicked:pane.detail=!pane.detail}
        Column {
            width:parent.width;visible:pane.detail;spacing:6
            Para {small:true;visible:pane.entry.protocol==="gre"||pane.entry.protocol==="ipsec"
                text:"Внешний DSCP   "+(pane.entry.outerDscp==="inherit"?"как у исходного пакета":pane.entry.outerDscp||"")+
                    (pane.entry.protocol==="gre"?"    ·    Ключ GRE   "+(pane.entry.pair||0):"")}
            Para {small:true;visible:!!pane.entry.routed
                text:"Обрывов по таймеру   "+(pane.entry.outages||0)+"    ·    Проверок соседа   "+(pane.entry.reflected||0)+
                     "\nIPv6   ↑ "+(pane.entry.tx6||0)+"   ↓ "+(pane.entry.rx6||0)+"    ·    Разбиений IPv4   "+(pane.entry.outerSplits||0)}
            Para {text:"Внешний путь   "+(pane.entry.outerMtu||1500)+" Б\nMTU туннеля   "+(pane.entry.pathMtu||0)+" Б   /   заголовки "+(pane.entry.overhead||0)+(pane.entry.protocol==="ipsec"?"–"+(pane.entry.overhead+3):"")+" Б\nTCP MSS ограничен в "+(pane.entry.clamped||0)+" пакетах"}
            Para {
                visible:!!(pane.entry.fragments||pane.entry.mtuUpdates||pane.entry.dfDrops)
                small:true
                text:"Фрагментов до упаковки   "+(pane.entry.fragments||0)+"\nОтброшено из-за DF   "+(pane.entry.dfDrops||0)+"\nИзменений MTU пути   "+(pane.entry.mtuUpdates||0)
            }
            Column {
                spacing:6;width:parent.width;visible:pane.entry.protocol==="ipsec"
                Para {text:"IKEv2 с общим учебным ключом. Данные защищены ESP в режиме AES-256-GCM.";small:true}
                RowLayout {
                    width:parent.width;visible:!!pane.entry.ready
                    Txt {text:"SPI";strong:true;Layout.fillWidth:true}
                    Txt {text:"Входящий";small:true;muted:true;Layout.preferredWidth:80}
                    Txt {text:"Исходящий";small:true;muted:true;Layout.preferredWidth:80}
                }
                RowLayout {
                    width:parent.width;visible:!!pane.entry.ready
                    Txt {text:"Номер";small:true;Layout.fillWidth:true}
                    Txt {objectName:"spiIn";text:pane.entry.spiIn||"";mono:true;small:true;Layout.preferredWidth:80}
                    Txt {objectName:"spiOut";text:pane.entry.spiOut||"";mono:true;small:true;Layout.preferredWidth:80}
                }
                RowLayout {
                    width:parent.width;visible:!!pane.entry.ready
                    Txt {text:"SEQ";small:true;Layout.fillWidth:true}
                    Txt {text:pane.entry.inSeq||0;mono:true;small:true;Layout.preferredWidth:80}
                    Txt {text:pane.entry.outSeq||0;mono:true;small:true;Layout.preferredWidth:80}
                }
                Para {small:true;text:"В очереди "+(pane.entry.queued||0)+"    ·    Повторов "+(pane.entry.retries||0)+"    ·    Тайм-аутов "+(pane.entry.timeoutCount||0)}
            }
            Para {
                visible:pane.entry.protocol!=="gre"
                text:"UDP "+(pane.entry.natTraversal?4500:pane.entry.listen)+" → "+pane.entry.actualPort+"   ·   Пара "+pane.entry.pair
            }
            Para {small:true;text:"Передано "+(pane.entry.txBytes||0)+" Б    ·    Принято "+(pane.entry.rxBytes||0)+" Б"}
            Para {
                objectName:"vpnNatStatus";visible:!!pane.entry.publicIp||!!pane.entry.natTraversal
                text:(pane.entry.publicIp?"До NAT   "+pane.entry.source+"\nПосле NAT   "+pane.entry.publicIp+"\n":"")+
                    (pane.entry.natTraversal?"NAT-T   ·   UDP 4500\nПоддержание записи NAT    ↑ "+pane.entry.natSent+"   ↓ "+pane.entry.natReceived:"")
                small:true
            }
            Btn {
                objectName:"natInspect";text:"Пакет поддержания NAT";compact:true;outline:true;width:parent.width
                visible:!!pane.entry.natTraversal&&(pane.entry.natReceived>0||pane.entry.natSent>0)
                help:"Открыть однобайтовый пакет, который обновляет время записи NAT у провайдера."
                onClicked:pane.inspect("NAT-T")
            }
            Para {
                small:true;visible:pane.entry.ecnOuter>0||pane.entry.ecnRelayed>0||pane.entry.ecnRejected>0
                text:"ECN в туннеле  ·  отправлено "+(pane.entry.ecnOuter||0)+"  ·  перенесено меток CE "+(pane.entry.ecnRelayed||0)+
                     (pane.entry.ecnRejected?"  ·  отброшено "+pane.entry.ecnRejected:"")
            }
            Para {small:true;visible:pane.entry.renewals>0||pane.entry.replayDrops>0
                text:"Обновлений SA "+pane.entry.renewals+"   ·   Повторных пакетов отброшено "+pane.entry.replayDrops}
            Para {visible:!!pane.entry.tag;mono:true;small:true;text:"Начало открытых ключей\n"+pane.entry.tag+"  ↔  "+pane.entry.otherTag}
        }
        RowLayout {
            width:parent.width
            Btn {text:"Изменить";outline:true;symbol:"pencil-simple";Layout.fillWidth:true;objectName:"editTunnel";onClicked:pane.begin(pane.entry)}
            Btn {symbol:"trash";danger:true;help:"Удалить туннель только с этого устройства";onClicked:if(panel.apply("tunnel",{id:pane.chosen,remove:true}))pane.init()}
        }
    }
    Column {
        width:parent.width;visible:pane.editing;spacing:9
        Txt {text:pane.creating?"Связь двух площадок":"Изменить Tunnel"+pane.chosen;strong:true}
        Para {visible:pane.creating;text:"Выберите второй маршрутизатор или укажите адреса вручную."}
        SectionTabs {
            names:pane.setup.available?["GRE","WireGuard","AWG 2","IPsec"]:["GRE"]
            hints:["Открытый туннель без шифрования","Защищённый туннель между двумя площадками","Учебная модель дополнительных заголовков AmneziaWG 2.0","Согласование IKEv2 и пакеты ESP между двумя сетями"]
            activeIndex:pane.format
            onPicked:i=>{
                if(i!==0&&routeMode.checked){routeMode.checked=false;lan.value="";remote.value="";pane.advice=""}
                pane.format=i;limit.value=String(i===0?1472:i===1?1420:i===3?(mapped.value.trim()?1438:1446):Math.min(1380,1440-Number(pad.value)))
                if(i!==3&&listen.value==="500"&&port.value==="500"){listen.value="51820";port.value="51820"}
            }
        }
        Para {small:true;text:pane.format===0?"GRE не шифрует пакеты. Содержимое можно изучить на любом участке пути.":pane.format===1?
                "Учебные ключи WireGuard создаются в памяти и не записываются в проект.":
                pane.format===3?"IKEv2 согласует защиту через UDP 500. Дальше ESP скрывает исходный пакет. Номер пары выбирает общий учебный ключ.":
                "Модель AmneziaWG 2.0. Обмен WireGuard с учебным заголовком для исследования MTU. Формат не совместим с реальной сетью."}
        Check {
            id:routeMode;objectName:"greRouted";width:parent.width;visible:pane.format===0
            text:"Создать интерфейс для маршрутизации"
            help:"Для OSPF, BGP, EIGRP, RIP и IPv6 через GRE. Без этой опции туннель связывает две заданные подсети."
            onClicked:{lan.value="";remote.value="";pane.advice=""}
        }
        Para {visible:pane.numbered;small:true
            text:"Укажите два адреса одной свободной сети. После создания выберите Tunnel"+(pane.chosen||pane.setup.free)+" в настройках маршрутизации."}
        Choice {
            id:remoteChoice;width:parent.width;visible:!pane.exam&&pane.creating
            objectName:"tunnelDestination"
            model:["Ввести адреса вручную"].concat(pane.routers.map(d=>"Второй конец   ·   "+d.name))
            help:"Выберите маршрутизатор удалённого офиса. У него должна быть собственная локальная сеть."
            onActivated:{mirror.checked=false;pane.advice=""}
        }
        Btn {
            width:parent.width;outline:true;symbol:"arrows-merge";text:"Подобрать адреса"
            visible:pane.creating&&!!pane.peer.id;objectName:"suggestSite"
            help:pane.numbered?"Найти пару внешних адресов и свободную сеть /30 для интерфейсов. Маршруты к офисам настраиваются отдельно.":"Найти внешние порты и по одной внутренней сети с рабочим шлюзом для каждой площадки. Перед сохранением проверьте результат."
            onClicked:pane.suggest()
        }
        Para {visible:!pane.exam&&!!pane.advice;small:true;text:pane.advice}
        RowLayout {
            width:parent.width
            ConfigField {id:src;Layout.fillWidth:true;Layout.preferredWidth:140;label:"Свой внешний IP";placeholder:"192.0.2.11";hint:"Свой порт со стороны провайдера."}
            ConfigField {id:dst;Layout.fillWidth:true;Layout.preferredWidth:140;label:"Внешний IP соседа";placeholder:"198.51.100.11";hint:"Адрес второго конца туннеля. До него нужен обычный маршрут."}
        }
        GridLayout {
            width:parent.width;columns:width<322?1:2;rowSpacing:9
            ConfigField {id:lan;Layout.fillWidth:true;Layout.preferredWidth:140;label:pane.numbered?"Свой адрес GRE":"Своя сеть";placeholder:pane.numbered?"10.77.0.1/30":"10.38.1.0/24";hint:pane.numbered?"Этот адрес получит ваш интерфейс Tunnel.":"Адрес внутренней сети и префикс через косую черту."}
            ConfigField {id:remote;Layout.fillWidth:true;Layout.preferredWidth:140;label:pane.numbered?"Адрес соседа GRE":"Удалённая сеть";placeholder:pane.numbered?"10.77.0.2/30":"10.38.2.0/24";hint:pane.numbered?"Адрес второго конца из той же сети. Через него пойдут маршруты к соседу.":"В эту сеть пойдут пакеты через туннель. От неё разрешено принимать ответы."}
        }
        Btn {compact:true;text:"Параметры";objectName:"tunnelAdvanced";symbol:pane.advanced?"caret-down":"caret-right";onClicked:pane.advanced=!pane.advanced}
        Column {
            width:parent.width;spacing:9;visible:pane.advanced
            RowLayout {
                width:parent.width
                ConfigField {id:pair;Layout.fillWidth:true;Layout.preferredWidth:140;label:"Номер пары";hint:"На концах должен совпадать. У GRE это ключ заголовка, для IPsec и WireGuard он выбирает учебные ключи."}
                ConfigField {id:limit;Layout.fillWidth:true;Layout.preferredWidth:140;label:"MTU, байт";hint:"Максимальная длина внутреннего пакета. Для внешней линии используется MTU 1500 байт."}
            }
            RowLayout {
                width:parent.width;visible:pane.format===1||pane.format===2
                ConfigField {id:listen;Layout.fillWidth:true;Layout.preferredWidth:140;label:"Свой UDP-порт";hint:"Порт, на который приходит трафик от второй площадки."}
                ConfigField {id:port;Layout.fillWidth:true;Layout.preferredWidth:140;label:"UDP-порт соседа";hint:"Порт приёма на удалённом маршрутизаторе."}
            }
            ConfigField {
                id:mapped;visible:pane.format!==0;label:"Свой адрес после NAT";placeholder:"Оставьте пустым без NAT"
                hint:"Какой адрес вашего шлюза видит удалённый офис после трансляции. Правило NAT настраивают отдельно на роутере провайдера."
            }
            Para {
                visible:pane.format!==0&&!!mapped.value.trim();small:true
                text:pane.format===3?"Начните обмен здесь. При обнаружении NAT шлюзы перейдут на UDP 4500. Раз в 20 секунд простоя шлюз напомнит о себе провайдеру.":
                    "Начните обмен с этой стороны. Для поддержания записи NAT попробуйте Keepalive 20 секунд."
            }
            RowLayout {
                width:parent.width;visible:pane.format!==0||pane.numbered
                ConfigField {id:keep;objectName:"greKeep";Layout.fillWidth:true;Layout.preferredWidth:140
                    label:pane.numbered?"Проверка, с":pane.format===3?"Интервал DPD, с":"Keepalive, с"
                    hint:pane.numbered?"Посылать проверку через GRE раз в заданное число секунд. Ноль отключает таймер.":pane.format===3?"Ноль отключает периодические проверки IKEv2. Для начала попробуйте 15 секунд.":"Интервал поддержания соединения. Ноль отключает периодические пакеты."}
                ConfigField {id:miss;objectName:"greTries";visible:pane.numbered;enabled:Number(keep.value)>0;Layout.fillWidth:true;Layout.preferredWidth:140
                    label:"Пропусков подряд";hint:"При таком числе пропущенных ответов линия отключится. Первый ответ вернёт её в работу."}
            }
            ConfigField {id:ds;objectName:"greDscp";visible:pane.format===0||pane.format===3;label:"Внешний DSCP";placeholder:"Как в исходном пакете"
                hint:"Оставьте пустым для копирования. Задайте 0 для обычной очереди, EF для голосовой или другой класс от 0 до 63. Исходная метка сохранится внутри."}
            ConfigField {id:pad;visible:pane.format===2;label:"Учебный заголовок, байт";hint:"От 8 до 192 байт. При увеличении значения уменьшите MTU."}
            Para {text:"Внешние заголовки занимают "+(pane.format===3?pane.extra+"–"+(pane.extra+3):pane.extra)+" Б. Для внутреннего пакета осталось "+(1500-pane.extra)+" Б.";small:true;color:Number(limit.value)>1500-pane.extra?Theme.red:Theme.sub}
            Check {id:clamp;text:"Ограничивать TCP MSS";width:parent.width;objectName:"clampTunnel";help:"Подобрать размер сегмента по MTU при установке соединения. Полезно, если короткий ping проходит, но HTTP не работает."}
            Check {id:enable;text:"Включить туннель";width:parent.width;visible:!pane.creating}
        }
        Check {id:mirror;width:parent.width;visible:pane.creating&&!!pane.peer.id;objectName:"mirrorSite";text:"Создать второй конец на "+(pane.peer.name||"соседе");help:"Сети, адреса и порты поменяются местами. Уже созданные туннели сохранятся. Отменить обе настройки можно одним Ctrl+Z."}
        Para {visible:mirror.checked&&mirror.visible;small:true;text:(pane.peer.name||"")+" получит "+(remote.value||"свою сеть")+" → "+(lan.value||"вашу сеть")+". Профиль и номер пары останутся одинаковыми."}
        RowLayout {
            width:parent.width
            Btn {symbol:"check";primary:true;objectName:"saveTunnel";Layout.fillWidth:true
                text:mirror.checked&&mirror.visible?"Создать оба конца":pane.creating?"Создать туннель":"Сохранить";onClicked:pane.save()}
            Btn {visible:pane.saved.length>0;text:"Отмена";onClicked:pane.init()}
        }
    }
}

