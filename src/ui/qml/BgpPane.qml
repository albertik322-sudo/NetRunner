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
    Timer {interval:330;running:pane.visible&&!!pane.setup.asn;repeat:true;onTriggered:pane.state=sim.info(pane.panel.uid).bgp||pane.setup}
    onSetupChanged:state=setup
    property bool setting:!setup.asn
    property bool advanced:false
    property bool editPeer:false
    property bool policy:false
    property bool confirmOff:false
    property int page:0
    spacing:10

    function init(){
        setting=!setup.asn;advanced=false;confirmOff=false;expanded="";peerFields({});lists.load(null)
        let part=panel.app.study.part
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
        keep.value=String(setup.keep||30)
        hold.value=String(setup.hold||90)
    }
    function peerFields(p){
        editPeer=!!p.address;policy=!!(p.pref||p.med||p.self||p.client||p.inList||p.outList||p.tag||p.maximum&&p.maximum!==4096)
        reflector.checked=!!p.client
        limit.value=p.maximum&&p.maximum!==4096?String(p.maximum):""
        tag.value=p.tag||""
        incoming.currentIndex=Math.max(0,names.indexOf(p.inList||""))
        outgoing.currentIndex=Math.max(0,names.indexOf(p.outList||""))
        address.value=p.address||""
        remote.value=p.asn||""
        pref.value=p.pref?String(p.pref):""
        med.value=p.med?String(p.med):""
        nextSelf.checked=!!p.self
    }
    function status(p){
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
        Btn {compact:true;text:"Router ID, кластер и таймеры";symbol:pane.advanced?"caret-down":"caret-right";onClicked:pane.advanced=!pane.advanced}
        Column {
            width:parent.width;visible:pane.advanced;spacing:8
            ConfigField {id:rid;label:"Router ID";placeholder:pane.setup.chosen||"Автоматически";hint:"Уникальный идентификатор. По умолчанию выбирается наибольший IP порта."}
            ConfigField {id:cluster;label:"Cluster ID";placeholder:pane.setup.chosen||"Как Router ID";hint:"Только для отражателей. Общий идентификатор позволяет узнать маршрут, который уже побывал в вашем кластере."}
            RowLayout {
                width:parent.width
                ConfigField {id:keep;label:"Keepalive, с";hint:"Интервал сообщений, которые поддерживают сеанс.";Layout.fillWidth:true}
                ConfigField {id:hold;label:"Hold Time, с";hint:"Как долго ждать соседа до удаления его маршрутов.";Layout.fillWidth:true}
            }
        }
        Para {visible:!!pane.setup.asn;small:true;text:"Изменение параметров перезапустит сеансы. Соседи и список сетей сохранятся."}
        RowLayout {
            width:parent.width
            Btn {primary:true;objectName:"startBgp";text:pane.setup.asn?"Сохранить":"Включить BGP";symbol:"check";Layout.fillWidth:true
                onClicked:if(pane.apply({mode:"process",asn:asn.value,id:rid.value,cluster:cluster.value,keep:keep.value,hold:hold.value})){pane.setting=false;pane.page=0}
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
            Btn {symbol:"gear";compact:true;help:"Изменить свою AS, идентификатор или таймеры BGP";onClicked:{pane.loadProcess();pane.setting=true;pane.confirmOff=false}}
        }
        SectionTabs {
            names:["Соседи","Сети","Пути","Фильтры"]
            hints:["Настроить сеанс с другим маршрутизатором","Объявить свои сети соседям","Сравнить полученные маршруты и увидеть выбранный путь","Создать список разрешённых и запрещённых префиксов"]
            activeIndex:pane.page
            onPicked:i=>pane.page=i
        }
        Column {
            width:parent.width;visible:pane.page===0;spacing:9
            Repeater {
                model:pane.state.peers?.length||0
                delegate:Column {
                    required property int index
                    readonly property var modelData:pane.state.peers?.[index]||({})
                    readonly property bool opened:pane.expanded===modelData.address||!!modelData.limitReached
                    width:parent.width;spacing:4
                    RowLayout {
                        width:parent.width
                        Rectangle {width:8;height:8;radius:4;color:modelData.state==="Established"?Theme.green:Theme.amber}
                        Txt {text:modelData.address;strong:true;Layout.fillWidth:true;elide:Text.ElideRight}
                        Txt {text:"AS "+modelData.asn;small:true}
                        Btn {symbol:parent.parent.opened?"caret-down":"caret-right";compact:true;objectName:"bgpDetails-"+modelData.address;help:"Таймеры, число сообщений и обновление маршрутов";onClicked:pane.expanded=pane.expanded===modelData.address?"":modelData.address}
                        Btn {symbol:"pencil-simple";objectName:"editBgp-"+modelData.address;help:"Изменить номер AS или политику соседа";compact:true;onClicked:{pane.expanded="";pane.peerFields(modelData);Qt.callLater(()=>pane.panel.app.revealGoal(editTitle))}}
                        Btn {symbol:"trash";help:"Удалить соседа и полученные от него пути";compact:true;danger:true;onClicked:if(pane.apply({mode:"neighbor",remove:true,address:modelData.address}))pane.peerFields({})}
                    }
                    Para {small:true;text:(modelData.internal?"iBGP":"eBGP")+"  ·  "+modelData.state+"  ·  "+pane.status(modelData);color:modelData.state==="Established"?Theme.green:Theme.amber}
                    Para {visible:modelData.state==="Established";small:true;text:"Получено "+modelData.received+"   ·   Передано "+modelData.sent+(modelData.filtered?"   ·   Фильтр "+modelData.filtered:"")}
                    BgpPeerDetails {visible:parent.opened;controller:pane;peer:modelData}
                    Rectangle {width:parent.width;height:1;color:Theme.line}
                }
            }
            Para {visible:!pane.state.peers?.length;text:"Соседу тоже нужен ваш адрес. Проверьте, что оба порта включены и могут связаться друг с другом."}
            Txt {id:editTitle;strong:true;text:pane.editPeer?"Изменить соседа":"Новый сосед"}
            RowLayout {
                width:parent.width
                ConfigField {id:address;label:"IPv4 соседа";readOnly:pane.editPeer;hint:"Адрес соседнего маршрутизатора на другом конце линии.";placeholder:"192.0.2.2";Layout.fillWidth:true;Layout.preferredWidth:156}
                ConfigField {id:remote;label:"AS соседа";hint:"Посмотрите номер AS на соседнем маршрутизаторе.";placeholder:"64550";Layout.fillWidth:true;Layout.preferredWidth:108}
            }
            Btn {compact:true;objectName:"bgpPolicy";text:"Политика выбора пути";symbol:pane.policy?"caret-down":"caret-right";onClicked:pane.policy=!pane.policy}
            Column {
                width:parent.width;visible:pane.policy;spacing:8
                ConfigField {id:pref;label:"LOCAL_PREF";placeholder:"Из объявления или 100";hint:"Приоритет при приёме маршрутов. Больший номер побеждает, даже если путь длиннее."}
                ConfigField {id:med;label:"MED";placeholder:"0";hint:"Подсказка внешнему соседу о точке входа. Меньшее значение предпочтительнее при равных условиях."}
                Check {id:nextSelf;visible:remote.value===pane.setup.asn;text:"Заменять NEXT_HOP на свой IP";width:parent.width;help:"Для iBGP. При отражении путей между внутренними соседями сохраняется адрес исходного узла."}
                Check {id:reflector;objectName:"bgpRR";visible:remote.value===pane.setup.asn;text:"Клиент отражателя";width:parent.width;help:"Этот маршрутизатор будет передавать маршруты клиента остальным соседям iBGP. Нужен внутренний путь к исходному NEXT_HOP."}
                ConfigField {id:tag;label:"COMMUNITY на входе";placeholder:"Например, 65001:10";hint:"no-export оставляет путь в своей AS. no-advertise запрещает передавать его любым соседям. Пустое поле сохраняет пришедшие метки."}
                ConfigField {id:limit;label:"Лимит сетей";placeholder:"4096";hint:"Если сосед пришлёт больше сетей, сеанс остановится. Учитываются сети до применения фильтра."}
                RowLayout {
                    width:parent.width
                    Column {
                        Layout.fillWidth:true;Layout.preferredWidth:135;spacing:4
                        Txt {text:"Входной список";muted:true;small:true;strong:true}
                        Choice {id:incoming;objectName:"bgpIn";model:pane.names;width:parent.width;help:"Управляет приёмом объявлений. Вкладка «Фильтры» позволяет создать список."}
                    }
                    Column {
                        Layout.fillWidth:true;Layout.preferredWidth:135;spacing:4
                        Txt {text:"Выходной список";muted:true;small:true;strong:true}
                        Choice {id:outgoing;objectName:"bgpOut";model:pane.names;width:parent.width;help:"Управляет отправкой объявлений этому соседу."}
                    }
                }
                Btn {visible:pane.names.length===1;text:"Создать фильтр";symbol:"plus";compact:true;onClicked:pane.page=3}
            }
            RowLayout {
                width:parent.width
                Btn {text:pane.editPeer?"Обновить соседа":"Добавить соседа";symbol:pane.editPeer?"check":"plus";primary:true;Layout.fillWidth:true;objectName:"applyBgpPeer"
                    onClicked:if(pane.apply({mode:"neighbor",address:address.value,asn:remote.value,pref:pref.value,med:med.value,self:nextSelf.visible&&nextSelf.checked,client:reflector.visible&&reflector.checked,tag:tag.value,maximum:limit.value,inList:incoming.currentIndex>0?incoming.currentText:"",outList:outgoing.currentIndex>0?outgoing.currentText:""}))pane.peerFields({})
                }
                Btn {visible:pane.editPeer;text:"Отмена";onClicked:pane.peerFields({})}
            }
        }
        Column {
            width:parent.width;visible:pane.page===1;spacing:9
            Para {text:"Объявляйте сети своей площадки. BGP отправит объявление, когда найдёт маршрут с точным совпадением адреса и префикса."}
            Repeater {
                model:pane.state.networks||[]
                delegate:RowLayout {
                    required property var modelData
                    width:parent.width
                    Txt {text:modelData.label;strong:true;Layout.fillWidth:true}
                    Txt {text:modelData.active?"Доступна":"Нет маршрута";small:true;color:modelData.active?Theme.green:Theme.amber}
                    Btn {symbol:"trash";danger:true;compact:true;help:"Отозвать объявление сети у всех соседей";onClicked:pane.apply({mode:"network",ip:modelData.ip,prefix:modelData.prefix,remove:true})}
                }
            }
            RowLayout {
                width:parent.width
                ConfigField {id:network;label:"Адрес сети";hint:"Первый адрес диапазона. Например, для 10.37.1.1/24 это 10.37.1.0.";placeholder:"10.37.1.0";Layout.fillWidth:true}
                ConfigField {id:prefix;label:"Префикс";hint:"Число общих старших битов от 0 до 32.";value:"24";Layout.preferredWidth:86}
            }
            Btn {symbol:"plus";primary:true;text:"Объявить сеть";objectName:"applyBgpNetwork";width:parent.width
                onClicked:if(pane.apply({mode:"network",ip:network.value,prefix:prefix.value}))network.value=""
            }
        }
        Column {
            width:parent.width;visible:pane.page===2;spacing:10
            Para {text:pane.state.paths?.length?"Показаны варианты, полученные от соседей. Сначала сравнивается LOCAL_PREF, затем длина AS_PATH.":"Пути пока не получены. Проверьте состояние соседей и список сетей на другой стороне."}
            Repeater {
                model:pane.page===2?pane.state.paths?.length||0:0
                delegate:Column {
                    required property int index
                    readonly property var modelData:pane.state.paths?.[index]||({})
                    width:parent.width;spacing:5
                    RowLayout {
                        width:parent.width
                        Txt {text:modelData.network;strong:true;Layout.fillWidth:true}
                        Txt {text:modelData.filtered?"Фильтр":modelData.selected?"Выбран":modelData.resolved?"Резерв":"Нет пути";small:true;color:modelData.filtered?Theme.amber:modelData.selected?Theme.green:modelData.resolved?Theme.sub:Theme.red}
                    }
                    Para {text:"Сосед "+modelData.from+"\nNEXT_HOP "+modelData.next+"\nAS_PATH "+(modelData.asPath||"пуст")+"\nLOCAL_PREF "+modelData.pref+"   /   MED "+modelData.med;small:true}
                    Para {visible:!!modelData.tags;text:"COMMUNITY  "+modelData.tags;small:true}
                    Para {visible:!!modelData.originator;text:"ORIGINATOR_ID  "+modelData.originator+"\nCLUSTER_LIST  "+modelData.clusters;small:true}
                    Para {objectName:"pathReason"+index;small:true;visible:modelData.resolved||modelData.filtered;color:modelData.filtered?Theme.amber:modelData.selected?Theme.green:Theme.sub;text:modelData.explanation||""}
                    Para {visible:!modelData.resolved&&!modelData.filtered;text:"Этот NEXT_HOP недоступен. Проверьте маршрут к нему или настройте next-hop-self на соседнем маршрутизаторе.";small:true;color:Theme.amber}
                    Rectangle {width:parent.width;height:1;color:Theme.line}
                }
            }
            Para {visible:pane.state.paths?.length>=256;text:"В панели показаны первые 256 вариантов. В терминале доступна команда show ip bgp."}
        }
        BgpFilters {id:lists;visible:pane.page===3;controller:pane}
    }
}

