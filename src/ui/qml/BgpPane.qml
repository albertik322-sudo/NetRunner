pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    objectName:"bgpPane"
    required property var panel
    property var setup:panel.dataMap.bgp||({})
    property var state:setup
    property string expanded:""
    readonly property var names:["Без фильтра"].concat((setup.filters||[]).map(f=>f.name))
    readonly property var names6:["Без фильтра"].concat((setup.filters6||[]).map(f=>f.name))
    property bool show6:false
    readonly property bool native6:address.value.indexOf(":")!==-1
    readonly property bool exchange6:native6||ip6Family.checked
    readonly property string ttlName:native6?"Hop Limit":"TTL"
    property int offset:0
    readonly property var paths:(show6?state.paths6:state.paths)||[]
    readonly property var networks:(show6?state.networks6:state.networks)||[]
    readonly property int pages:page===1?Math.max(1,Math.ceil(networks.length/16)):state.pages||1
    readonly property int total:page===1?networks.length:(show6?state.total6:state.total)||0
    function poll(){
        if(!visible||!panel.uid)return
        let live=sim.routingInfo(panel.uid,"bgp/"+(show6?6:4)+"/"+(page===2?offset:0),true)
        if(live?.peers){
            state=live
            if(page===1||page===2)offset=Math.min(offset,pages-1)
        }
    }
    function family(value){
        if(show6===value)return
        show6=value;offset=0
        prefix.value=show6?"64":"24";network.value="";lists.load(null);poll()
    }
    onPageChanged:{offset=0;Qt.callLater(pane.poll)}
    Timer {interval:330;running:pane.visible&&!!pane.setup.asn;repeat:true;onTriggered:pane.poll()}
    onSetupChanged:{state=setup;Qt.callLater(pane.poll)}
    readonly property var tip:panel.app.study.pointer
    readonly property bool idAdvice:!!tip.diagnosis&&tip.id===panel.uid&&tip.section==="protocols"&&tip.part==="process"
    property bool setting:!setup.asn
    property bool advanced:false
    property bool editPeer:false
    property bool policy:false
    property bool transport:false
    readonly property bool external:!!remote.value&&remote.value!==setup.asn
    property bool confirmOff:false
    property int page:0
    spacing:10

    function init(){
        show6=!!setup.nativeOnly||!!setup.noV4;offset=0;prefix.value=show6?"64":"24";network.value=""
        setting=!setup.asn;advanced=false;confirmOff=false;expanded="";peerFields({});lists.load(null)
        let part=panel.app.study.part
        if(part==="process"){setting=true;advanced=!setup.noV4}
        if(part==="paths6"||part==="networks6"){family(true);part=part.slice(0,-1)}
        page=part==="filters"?3:part==="networks"?1:part==="paths"?2:0
        loadProcess()
        if(part==="sessions")expanded=(setup.peers||[])[0]?.address||""
        if(part==="peer"){
            let addr=panel.app.study.pointer.extra
            let peer=(setup.peers||[]).find(p=>p.address===addr)
            if(peer)peerFields(peer)
        }
    }
    function loadProcess(){
        asn.value=setup.asn||""
        rid.value=setup.id||""
        cluster.value=setup.cluster||""
        keep.value=String(setup.keep??30)
        hold.value=String(setup.hold??90)
        enforce.checked=!!setup.requirePolicy
    }
    function peerFields(p){
        editPeer=!!p.address;policy=!!(p.pref||p.med||p.self||p.interval||p.fromPort||p.client||p.vpnv4||p.inList||p.outList||p.tag||p.maximum&&p.maximum!==4096)
        address.value=p.address||""
        reflector.checked=!!p.client
        vpnFamily.checked=!!p.vpnv4
        ip6Family.checked=!!p.ipv6||(!p.address&&show6)
        nextSelf6.checked=!!p.self6
        incoming6.currentIndex=Math.max(0,names6.indexOf(p.inList6||""))
        outgoing6.currentIndex=Math.max(0,names6.indexOf(p.outList6||""))
        transport=!!(p.fromPort||p.multihop||p.gtsm||p.passive||p.skipConnected||p.classic)
        classic.checked=!!p.classic
        passive.checked=!!p.passive
        skipConnected.checked=!!p.skipConnected
        ttlMode.currentIndex=p.gtsm?2:p.multihop?1:0
        hops.value=String(p.gtsm||p.multihop||2)
        limit.value=p.maximum&&p.maximum!==4096?String(p.maximum):""
        tag.value=p.tag||""
        incoming.currentIndex=Math.max(0,names.indexOf(p.inList||""))
        outgoing.currentIndex=Math.max(0,names.indexOf(p.outList||""))
        remote.value=p.asn||""
        pref.value=p.pref?String(p.pref):""
        med.value=p.med?String(p.med):""
        nextSelf.checked=!!p.self
        interval.value=p.interval?String(p.interval):""
        fromPort.currentIndex=Math.max(0,(setup.sources||[]).indexOf(p.fromPort)+1)
    }
    function status(p){
        if(p.state==="Established"&&p.ipv6&&!p.family6)return "IPv6 не согласован"
        if(p.state==="Established"&&p.vpnv4)return p.vpnActive?"VPNv4 · принято "+p.vpnReceived:"Проверьте VPNv4 у соседа"
        if(p.state==="Established")return p.client?"Клиент отражателя":"Сеанс установлен"
        if(p.reason)return p.reason
        if(p.state==="Active")return "Ожидаем подключения от соседа. На нём укажите наш адрес "+(p.source||"порта")+" и AS "+setup.asn+"."
        if(p.state==="Connect")return "Подключаемся к TCP-порту 179. Проверьте адрес на другом конце линии."
        if(p.state==="OpenSent"||p.state==="OpenConfirm")return "Сверяем номер AS и таймеры."
        return "Запустите симуляцию и проверьте, работает ли линия."
    }
    function apply(v){return panel.apply("bgp",v)}
    Connections {
        target:panel
        function onUidChanged(){Qt.callLater(pane.init)}
    }
    Component.onCompleted:init()
    Column {
        visible:pane.setting
        width:parent.width;spacing:10
        Txt {strong:true;text:"Своя автономная система"}
        Para {text:"BGP передаёт маршруты между сетями. Сначала укажите номер своей AS. У соседа этот же номер будет указан как удалённый."}
        ConfigField {id:asn;label:"Моя AS";hint:"Для учебной площадки удобно взять номер от 64512 до 65534.";placeholder:"65001"}
        ConfigField {
            id:rid;visible:!!pane.setup.noV4||pane.advanced;label:"Router ID"
            placeholder:pane.setup.chosen||"192.0.2.1"
            hint:pane.setup.noV4?"Уникальный номер маршрутизатора внутри AS.":"Если поле пустое, BGP выберет номер из адресов IPv4. Приоритет у Loopback."
        }
        Para {visible:!!pane.setup.noV4&&!pane.idAdvice;small:true;text:"На портах нет IPv4. Задайте каждому узлу свой номер, например 192.0.2.1 и 192.0.2.2. Эти адреса на портах не нужны."}
        Btn {compact:true;objectName:"bgpAdvanced";text:"Дополнительные параметры";symbol:pane.advanced?"caret-down":"caret-right";onClicked:pane.advanced=!pane.advanced}
        Column {
            width:parent.width;visible:pane.advanced;spacing:8
            Check {
                id:enforce;objectName:"bgpRequirePolicy";text:"Требовать фильтры eBGP";width:parent.width
                help:"В режиме RFC 8212 без входного списка пути от внешнего соседа не используются. Без выходного списка он не получает ваши пути. Сеанс остаётся доступен."
            }
            ConfigField {id:cluster;label:"Cluster ID";placeholder:pane.setup.chosen||"Как Router ID";hint:"Только для отражателей. Общий идентификатор позволяет узнать маршрут, который уже побывал в вашем кластере."}
            RowLayout {
                width:parent.width
                ConfigField {id:keep;label:"Keepalive, с";hint:"Интервал сообщений, которые поддерживают сеанс.";Layout.fillWidth:true}
            ConfigField {id:hold;label:"Hold Time, с";hint:"Если сосед замолчит, через это время его маршруты исчезнут. Два нуля отключают оба таймера. Тогда BGP может долго не замечать потерю связи.";Layout.fillWidth:true}
            }
        }
        Para {visible:!!pane.setup.asn;small:true;text:"Изменение параметров перезапустит сеансы. Соседи и список сетей сохранятся."}
        RowLayout {
            width:parent.width
            Btn {primary:true;objectName:"startBgp";text:pane.setup.asn?"Сохранить":"Включить BGP";symbol:"check";Layout.fillWidth:true
                onClicked:{
                    const resolved=pane.idAdvice&&!!rid.value.trim()
                    if(!pane.apply({mode:"process",asn:asn.value,id:rid.value,cluster:cluster.value,keep:keep.value,hold:hold.value,requirePolicy:enforce.checked}))return
                    if(resolved)pane.panel.app.study.pointer={}
                    pane.setting=false;pane.page=0
                }
            }
            Btn {visible:!!pane.setup.asn;text:"Отмена";onClicked:pane.setting=false}
        }
        Btn {visible:!!pane.setup.asn&&!pane.confirmOff;danger:true;text:"Отключить BGP";symbol:"trash";onClicked:pane.confirmOff=true}
        Column {
            visible:pane.confirmOff;width:parent.width;spacing:5
            Para {text:"Отключение удалит настройки BGP и маршруты всех соседей этого устройства."}
            RowLayout {
                width:parent.width
                Btn {text:"Удалить настройки";compact:true;danger:true;onClicked:if(pane.apply({mode:"process",remove:true}))pane.init()}
                Btn {text:"Оставить";compact:true;onClicked:pane.confirmOff=false}
            }
        }
    }
    Column {
        width:parent.width;visible:!pane.setting;spacing:11
        RowLayout {
            width:parent.width
            Txt {text:"AS "+(pane.setup.asn||"");strong:true}
            Txt {text:pane.setup.chosen||"";muted:true;small:true;Layout.fillWidth:true;elide:Text.ElideRight}
            Btn {symbol:"gear";objectName:"editBgpProcess";compact:true;help:"Изменить свою AS, идентификатор или таймеры BGP";onClicked:{pane.loadProcess();pane.setting=true;pane.confirmOff=false}}
        }
        Btn {
            visible:!pane.setup.chosen;compact:true;objectName:"setBgpRouterId";width:parent.width
            text:"Указать Router ID";symbol:"pencil-simple";outline:true
            help:"Для соединения с соседом BGP нужен номер этого маршрутизатора."
            onClicked:{pane.loadProcess();pane.setting=true;pane.confirmOff=false}
        }
        SectionTabs {
            names:["Соседи","Сети","Пути","Фильтры"]
            hints:["Настроить сеанс с другим маршрутизатором","Объявить свои сети соседям","Сравнить полученные маршруты и увидеть выбранный путь","Создать список разрешённых и запрещённых префиксов"]
            activeIndex:pane.page
            onPicked:i=>pane.page=i
        }
        SectionTabs {
            prefix:"bgpFamily";visible:pane.page>0
            names:["IPv4","IPv6"];activeIndex:pane.show6?1:0
            hints:["Обычные маршруты IPv4","IPv6 unicast по TCP через IPv4 или IPv6"]
            onPicked:i=>pane.family(i===1)
        }
        RowLayout {
            visible:(pane.page===1||pane.page===2)&&pane.pages>1;width:parent.width
            Btn {compact:true;symbol:"caret-left";enabled:pane.offset>0;onClicked:{pane.offset--;pane.poll()} help:"Предыдущая страница"}
            Txt {small:true;Layout.fillWidth:true;horizontalAlignment:Text.AlignHCenter;text:(pane.offset+1)+" / "+pane.pages+"   ·   Всего "+pane.total}
            Btn {compact:true;symbol:"caret-right";enabled:pane.offset+1<pane.pages;onClicked:{pane.offset++;pane.poll()} help:"Следующая страница"}
        }
        Column {
            width:parent.width;visible:pane.page===0;spacing:9
            Repeater {
                model:pane.state.peers?.length||0
                delegate:Column {
                    id:peerRow
                    required property int index
                    readonly property var modelData:pane.state.peers?.[index]||({})
                    readonly property bool opened:pane.expanded===modelData.address||!!modelData.limitReached||!!modelData.capabilityBlocked
                    readonly property bool separateAddress:!!modelData.native6||width<330
                    width:parent.width;spacing:4
                    Txt {visible:peerRow.separateAddress;text:modelData.address||"";width:parent.width;strong:true;wrapMode:Text.WrapAnywhere}
                    RowLayout {
                        width:parent.width
                        Rectangle {implicitWidth:8;implicitHeight:8;radius:4;color:peerRow.modelData.state==="Established"?Theme.green:Theme.amber}
                        Txt {text:peerRow.separateAddress?"AS "+modelData.asn:modelData.address;strong:!peerRow.separateAddress;small:peerRow.separateAddress;Layout.fillWidth:true;elide:Text.ElideRight}
                        Txt {visible:!peerRow.separateAddress;text:"AS "+modelData.asn;small:true}
                        Btn {symbol:peerRow.opened?"caret-down":"caret-right";compact:true;objectName:"bgpDetails-"+peerRow.modelData.address;help:"Таймеры, число сообщений и обновление маршрутов";onClicked:pane.expanded=pane.expanded===peerRow.modelData.address?"":peerRow.modelData.address}
                        Btn {symbol:"pencil-simple";objectName:"editBgp-"+modelData.address;help:"Изменить номер AS или политику соседа";compact:true;onClicked:{pane.expanded="";pane.peerFields(modelData);Qt.callLater(()=>pane.panel.app.revealGoal(editTitle))}}
                        Btn {symbol:"trash";help:"Удалить соседа и полученные от него пути";compact:true;danger:true;onClicked:if(pane.apply({mode:"neighbor",remove:true,address:modelData.address}))pane.peerFields({})}
                    }
                    Para {small:true;text:(modelData.internal?"iBGP":"eBGP")+"  ·  "+modelData.state+"  ·  "+pane.status(modelData);color:modelData.state==="Established"&&(!modelData.ipv6||modelData.family6)?Theme.green:Theme.amber}
                    Para {
                        visible:modelData.state==="Established";small:true;objectName:"bgpCounts-"+modelData.address
                        text:{
                            const lines=[]
                            if(!modelData.native6)lines.push((modelData.ipv6?"IPv4   ↓ ":"Получено ")+modelData.received+(modelData.ipv6?"   ↑ ":"   ·   Передано ")+modelData.sent+(modelData.filtered?"   ·   Фильтр "+modelData.filtered:""))
                            if(modelData.family6)lines.push("IPv6   ↓ "+modelData.received6+"   ↑ "+modelData.sent6+(modelData.filtered6?"   ·   Фильтр "+modelData.filtered6:""))
                            return lines.join("\n")
                        }
                    }
                    Para {visible:parent.opened&&modelData.state==="Established";small:true;text:"UPDATE "+(modelData.updates||0)+(modelData.interval?"   ·   MRAI "+modelData.interval+" с   ·   Отложено "+modelData.deferred:"")}
                    BgpPeerDetails {visible:parent.opened;controller:pane;peer:modelData}
                    Rectangle {width:parent.width;height:1;color:Theme.line}
                }
            }
            Para {visible:!pane.state.peers?.length;text:"Соседу тоже нужен ваш адрес. Проверьте, что оба порта включены и могут связаться друг с другом."}
            Txt {id:editTitle;strong:true;text:pane.editPeer?"Изменить соседа":"Новый сосед"}
            GridLayout {
                width:parent.width;columns:width<345?1:2
                ConfigField {id:address;label:"IP соседа";readOnly:pane.editPeer
                    hint:"IPv4 или IPv6 соседнего маршрутизатора на другом конце линии. Для IPv6 выберите адрес вне fe80::/10."
                    placeholder:pane.setup.noV4?"2001:db8:11::2":"192.0.2.2 или IPv6";Layout.fillWidth:true;Layout.preferredWidth:196}
                ConfigField {id:remote;label:"AS соседа";hint:"Посмотрите номер AS на соседнем маршрутизаторе.";placeholder:"64550";Layout.fillWidth:true;Layout.preferredWidth:108}
            }
            Btn {compact:true;objectName:"bgpTransport";text:"Подключение к соседу";symbol:pane.transport?"caret-down":"caret-right";onClicked:pane.transport=!pane.transport}
            Column {
                width:parent.width;spacing:7;visible:pane.transport
                Para {small:true;strong:true;text:"Исходящий адрес"}
                Choice {id:fromPort;objectName:"bgpFromPort";width:parent.width;model:["По маршруту"].concat(pane.setup.sources||[]);help:"Выберите порт, с адреса которого начнётся сеанс. Соседу нужен обратный маршрут к этому адресу."}
                Check {id:passive;objectName:"bgpPassive";text:"Ждать входящего соединения";width:parent.width;help:"В пассивном режиме маршрутизатор только слушает TCP-порт 179. Начать сеанс должен сосед."}
                Choice {
                    id:ttlMode;objectName:"bgpTtlMode";visible:pane.external;width:parent.width
                    model:["Напрямую · "+pane.ttlName+" 1","Через сеть · Multihop","Проверять "+pane.ttlName+" · GTSM"]
                    help:"Для прямого соединения достаточно одного перехода. Multihop позволяет дойти через другие маршрутизаторы. GTSM проверяет остаток при приёме."
                }
                ConfigField {
                    id:hops;objectName:"bgpHops";visible:pane.external&&ttlMode.currentIndex>0
                    label:ttlMode.currentIndex===1?pane.ttlName+" при отправке":"Максимум переходов"
                    hint:"От 1 до 255. Для прямого соседа укажите 1, через один промежуточный маршрутизатор 2. Проверьте путь до адреса соседа в обе стороны."
                }
                Para {visible:pane.external&&ttlMode.currentIndex===2;small:true;text:"У обоих соседей включите GTSM. При отправке "+pane.ttlName+" равен 255."+(Number(hops.value)>=1&&Number(hops.value)<=255?" Минимум на входе "+(256-Number(hops.value))+".":"")}
                Check {
                    visible:pane.external;id:skipConnected;objectName:"bgpSkipConnected";width:parent.width
                    text:"Разрешить адрес вне подсети"
                    help:"Для адреса на другом порту прямого соседа нужен маршрут к этому адресу. При нескольких переходах проверка уже снята."
                }
                Check {
                    id:classic;objectName:"bgpClassic";text:"BGP без расширений";width:parent.width
                    visible:checked||(!pane.exchange6&&(pane.external||!vpnFamily.checked)&&Number(pane.setup.asn)<65535&&Number(remote.value)<65535)
                    help:"Режим совместимости со старым оборудованием. При смене режима сеанс перезапустится. В UPDATE ищите номер 23456 и исходный путь AS4_PATH."
                }
            }
            Para {
                small:true;visible:classic.checked
                text:"Доступен только IPv4 с двухбайтовыми номерами AS. Для IPv6, VPNv4 или Route Refresh снимите «BGP без расширений» в разделе «Подключение к соседу»."
            }
            Check {
                id:ip6Family;visible:!pane.native6;objectName:"bgpEnable6";text:"Передавать маршруты IPv6";width:parent.width
                enabled:!classic.checked
                help:"MP-BGP. Включите у обоих соседей. Сеанс установится по IPv4. На портах нужны также IPv6-адреса, чтобы передавать данные."
            }
            Column {
                visible:pane.exchange6;width:parent.width;spacing:7
                Para {small:true;objectName:"bgpFamilyNote"
                    text:pane.native6?"TCP и маршруты пойдут по IPv6. У соседа укажите адрес нашего порта. На вкладке «Сети» объявите свою сеть IPv6.":
                        "У соседа включите тот же режим. На вкладке «Сети» выберите IPv6 и укажите свою сеть."}
                Check {id:nextSelf6;objectName:"bgpSelf6";text:"Свой IPv6 в NEXT_HOP";width:parent.width
                    help:"Получая внешний маршрут, ваш внутренний сосед увидит ваш адрес. При отражении iBGP следующий переход сохраняется."}
                RowLayout {
                    width:parent.width
                    Column {
                        Layout.fillWidth:true;Layout.preferredWidth:135;spacing:4
                        Txt {text:"Входящий IPv6";muted:true;small:true;strong:true}
                        Choice {id:incoming6;objectName:"bgpIn6";model:pane.names6;width:parent.width;help:"Выберите список разрешённых сетей IPv6 от соседа."}
                    }
                    Column {
                        Layout.fillWidth:true;Layout.preferredWidth:135;spacing:4
                        Txt {text:"Исходящий IPv6";muted:true;small:true;strong:true}
                        Choice {id:outgoing6;objectName:"bgpOut6";model:pane.names6;width:parent.width;help:"Выберите сети IPv6, доступные этому соседу."}
                    }
                }
                Btn {visible:pane.names6.length===1;text:"Создать фильтр IPv6";symbol:"plus";compact:true;onClicked:{pane.family(true);pane.page=3}}
            }
            Btn {compact:true;objectName:"bgpPolicy";text:"Политика выбора пути";symbol:pane.policy?"caret-down":"caret-right";onClicked:pane.policy=!pane.policy}
            Column {
                width:parent.width;visible:pane.policy;spacing:8
                ConfigField {id:pref;label:"LOCAL_PREF";placeholder:"Из объявления или 100";hint:"Приоритет при приёме маршрутов. Больший номер побеждает, даже если путь длиннее."}
                ConfigField {id:med;label:"MED";placeholder:"0";hint:"Подсказка внешнему соседу о точке входа. Меньшее значение предпочтительнее при равных условиях."}
                ConfigField {id:interval;objectName:"bgpInterval";label:"Интервал обновлений, с";placeholder:"Сразу";hint:"Сколько ждать между сообщениями об одной сети. При нескольких изменениях сосед получит последнее. Попробуйте 30 с для eBGP или 5 с для iBGP."}
                Check {id:nextSelf;visible:!pane.native6;text:"Свой IPv4 в NEXT_HOP";width:parent.width;help:"На общей линии eBGP можно направить соседа через свой адрес. При отражении iBGP сохраняется исходный NEXT_HOP."}
                Check {
                    id:vpnFamily;objectName:"bgpVpn";visible:!pane.native6&&remote.value===pane.setup.asn;width:parent.width
                    enabled:!classic.checked
                    text:"Обмен VPNv4"
                    help:"Включите с обеих сторон iBGP. Выберите Loopback в качестве источника и задайте RD и RT для таблиц клиентов в разделе MPLS."
                }
                Check {id:reflector;objectName:"bgpRR";visible:remote.value===pane.setup.asn;text:"Клиент отражателя";width:parent.width;help:"Этот маршрутизатор будет передавать маршруты клиента остальным соседям iBGP. Нужен внутренний путь к исходному NEXT_HOP."}
                ConfigField {id:tag;label:"COMMUNITY на входе";placeholder:"Например, 65001:10";hint:"no-export оставляет путь в своей AS. no-advertise запрещает передавать его любым соседям. Пустое поле сохраняет пришедшие метки."}
                ConfigField {id:limit;label:"Лимит сетей";placeholder:"4096";hint:"Если сосед пришлёт больше сетей, сеанс остановится. Учитываются сети до применения фильтра."}
                RowLayout {
                    width:parent.width;visible:!pane.native6
                    Column {
                        Layout.fillWidth:true;Layout.preferredWidth:135;spacing:4
                        Txt {text:ip6Family.checked?"Входящий IPv4":"Входной список";muted:true;small:true;strong:true}
                        Choice {id:incoming;objectName:"bgpIn";model:pane.names;width:parent.width;help:"Управляет приёмом объявлений. Вкладка «Фильтры» позволяет создать список."}
                    }
                    Column {
                        Layout.fillWidth:true;Layout.preferredWidth:135;spacing:4
                        Txt {text:ip6Family.checked?"Исходящий IPv4":"Выходной список";muted:true;small:true;strong:true}
                        Choice {id:outgoing;objectName:"bgpOut";model:pane.names;width:parent.width;help:"Управляет отправкой объявлений этому соседу."}
                    }
                }
                Btn {visible:!pane.native6&&pane.names.length===1;text:"Создать фильтр";symbol:"plus";compact:true;onClicked:{pane.family(false);pane.page=3}}
            }
            RowLayout {
                width:parent.width
                Btn {text:pane.editPeer?"Обновить соседа":"Добавить соседа";symbol:pane.editPeer?"check":"plus";primary:true;Layout.fillWidth:true;objectName:"applyBgpPeer"
                    onClicked:{
                        const usesV6=pane.native6
                        if(pane.apply({mode:"neighbor",address:address.value,asn:remote.value,pref:pref.value,med:med.value,interval:interval.value,fromPort:fromPort.currentIndex>0?fromPort.currentText:"",
                        classic:classic.checked,
                        multihop:pane.external&&ttlMode.currentIndex===1?(Number(hops.value)>0?hops.value:-1):0,
                        gtsm:pane.external&&ttlMode.currentIndex===2?(Number(hops.value)>0?hops.value:-1):0,
                        ipv6:pane.exchange6,self6:nextSelf6.checked,inList6:incoming6.currentIndex>0?incoming6.currentText:"",outList6:outgoing6.currentIndex>0?outgoing6.currentText:"",
                        skipConnected:pane.external&&skipConnected.checked,passive:passive.checked,self:!pane.native6&&nextSelf.checked,vpnv4:!pane.native6&&remote.value===pane.setup.asn&&vpnFamily.checked,client:remote.value===pane.setup.asn&&reflector.checked,tag:tag.value,maximum:limit.value,inList:!pane.native6&&incoming.currentIndex>0?incoming.currentText:"",outList:!pane.native6&&outgoing.currentIndex>0?outgoing.currentText:""})){
                            if(usesV6)pane.family(true)
                            pane.peerFields({})
                        }
                    }
                }
                Btn {visible:pane.editPeer;text:"Отмена";onClicked:pane.peerFields({})}
            }
        }
        Column {
            width:parent.width;visible:pane.page===1;spacing:9
            Para {text:"Для объявления BGP нужен маршрут с тем же адресом сети и длиной префикса."}
            Repeater {
                model:pane.page===1?Math.max(0,Math.min(pane.networks.length-pane.offset*16,16)):0
                delegate:RowLayout {
                    required property int index
                    readonly property var modelData:pane.networks[index+pane.offset*16]||({})
                    width:parent.width
                    Txt {text:modelData.label;strong:true;Layout.minimumWidth:70;Layout.fillWidth:true;wrapMode:Text.WrapAnywhere}
                    Txt {text:modelData.active?"Доступна":"Нет маршрута";small:true;color:modelData.active?Theme.green:Theme.amber}
                    Btn {symbol:"trash";danger:true;compact:true;help:"Отозвать объявление сети у всех соседей";onClicked:pane.apply({mode:"network",ipv6:pane.show6,ip:modelData.ip,prefix:modelData.prefix,remove:true})}
                }
            }
            GridLayout {
                id:networkAddress;width:parent.width;columns:pane.show6&&width<396?1:2;rowSpacing:9
                ConfigField {
                    id:network;label:"Адрес сети";Layout.fillWidth:true
                    hint:pane.show6?"Например, для 2001:db8:20::1/64 адрес сети будет 2001:db8:20::.":"Первый адрес диапазона. Например, для 10.37.1.1/24 это 10.37.1.0."
                    placeholder:pane.show6?"2001:db8:20::":"10.37.1.0"
                }
                ConfigField {id:prefix;label:"Префикс";hint:pane.show6?"Длина сети IPv6 от 0 до 128.":"Число общих старших битов от 0 до 32.";value:"24";Layout.preferredWidth:86;Layout.fillWidth:networkAddress.columns===1}
            }
            Para {visible:pane.show6&&!pane.state.peers?.some(p=>p.ipv6);small:true;color:Theme.amber;text:"На вкладке «Соседи» включите передачу маршрутов IPv6."}
            Btn {symbol:"plus";primary:true;text:"Объявить сеть";objectName:"applyBgpNetwork";width:parent.width
                onClicked:if(pane.apply({mode:"network",ipv6:pane.show6,ip:network.value,prefix:prefix.value}))network.value=""
            }
        }
        Column {
            width:parent.width;visible:pane.page===2;spacing:10
            Para {text:pane.paths.length?"Сначала сравните LOCAL_PREF, затем длину AS_PATH.":"Пути пока не получены. Проверьте состояние соседей и список сетей на другой стороне."}
            Repeater {
                model:pane.page===2?pane.paths.length:0
                delegate:Column {
                    required property int index
                    readonly property var modelData:pane.paths[index]||({})
                    width:parent.width;spacing:5
                    RowLayout {
                        width:parent.width
                        Txt {text:modelData.network;strong:true;Layout.minimumWidth:85;Layout.fillWidth:true;wrapMode:Text.WrapAnywhere}
                        Txt {text:modelData.filtered?"Фильтр":modelData.selected?"Выбран":modelData.resolved?"Резерв":"Нет пути";small:true;color:modelData.filtered?Theme.amber:modelData.selected?Theme.green:modelData.resolved?Theme.sub:Theme.red}
                    }
                    Para {text:"Сосед "+modelData.from+"\nNEXT_HOP "+modelData.next+(modelData.linkLocal?"\nLink-local "+modelData.linkLocal:"")+"\nAS_PATH "+(modelData.asPath||"пуст")+"\nLOCAL_PREF "+modelData.pref+"   /   MED "+modelData.med;small:true}
                    Para {visible:!!modelData.tags;text:"COMMUNITY  "+modelData.tags;small:true}
                    Para {visible:!!modelData.originator;text:"ORIGINATOR_ID  "+modelData.originator+"\nCLUSTER_LIST  "+modelData.clusters;small:true}
                    Para {objectName:"pathReason"+index;small:true;visible:pane.show6||modelData.resolved||modelData.filtered;color:modelData.filtered||!modelData.resolved?Theme.amber:modelData.selected?Theme.green:Theme.sub;text:modelData.explanation||""}
                    Para {visible:!pane.show6&&!modelData.resolved&&!modelData.filtered;text:"Этот NEXT_HOP недоступен. Проверьте маршрут к нему или настройте next-hop-self на соседнем маршрутизаторе.";small:true;color:Theme.amber}
                    Rectangle {width:parent.width;height:1;color:Theme.line}
                }
            }
        }
        BgpFilters {id:lists;visible:pane.page===3;controller:pane}
    }
}

