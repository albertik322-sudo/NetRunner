import QtQuick
import QtQuick.Layouts
Column {
    id:root
    required property var panel
    readonly property var app:panel.app
    readonly property int uid:panel.uid
    property int page:0
    property var editing:({})
    property var live:({})
    readonly property var domains:["Общая таблица"].concat(live.domains||[])
    readonly property var modes:["Только IPv4","MPLS вручную","MPLS и LDP"]
    readonly property var ports:live.ports||[]
    readonly property var entries:(page===1?live.routes:live.bindings)||[]
    readonly property int tab:page>=8?4:page<4?page:page-4
    property int limit:20
    spacing:10

    function reload(){
        let v=sim.providerInfo(uid)
        if(JSON.stringify(v)!==JSON.stringify(live))live=v
    }
    function initial(){
        let part=app.study.pointer?.id===uid?app.study.part:""
        let step=app.study.pointer||{}
        let extra=step.id===uid?step.extra||"":""
        reload()
        if(part==="port"){
            let port=ports.find(p=>p.name===step.port)
            if(!port){open(0);return}
            open(4,Object.assign({},port,{proposal:extra?Number(extra):0}))
        }else if(part==="binding"&&extra){
            let found=(live.bindings||[]).find(p=>p.input===Number(extra))
            if(found?.dynamic)open(2)
            else open(6,found||{missing:Number(extra)})
        }else if(part==="route"&&extra){
            let found=(live.routes||[]).find(p=>p.vrf+"|"+p.network+"/"+p.prefix===extra&&!p.dynamic)
            open(found?5:1,found)
        }else open(Math.max(0,["vrf","routes","labels","ldp","port","route","binding","id","vpnv4"].indexOf(part)))
    }
    function open(index,entry){
        editing=entry||{}
        limit=20
        reload()
        page=index
        Qt.callLater(app.revealInspector)
    }
    function save(action,data,back){
        let remove=!!data.remove
        if(!sim.configure(uid,Object.assign({op:"mpls",action:action},data)))return false
        app.message(remove?"Запись удалена":action==="domain"?"VRF создана":"Настройки сохранены")
        if(back!==undefined)open(back)
        else reload()
        return true
    }
    function display(vrf){return vrf?"VRF "+vrf:"Общая таблица"}
    function value(index){return index>0?(live.domains||[])[index-1]||"":""}
    function title(v){
        if(page===1)return v.network+"/"+v.prefix+"   ·   "+(v.vrf||"Общая")
        return (v.input||0)+"   →   "+(v.action==="deliver"?display(v.vrf):v.action==="swap"?"Swap "+v.output:"Pop")
    }
    function show(v){
        let path=v.hop?(v.port?v.port+"   →   ":"")+v.hop:""
        if(page===1&&v.labels)path="Push "+v.labels+"    "+path
        if(!v.usable)path+="   ·   проверьте выход"
        return path
    }
    Component.onCompleted:initial()
    onUidChanged:Qt.callLater(initial)
    Timer {interval:380;repeat:true;running:root.visible&&(root.page<4||root.page===8);onTriggered:root.reload()}
    SectionTabs {
        prefix:"mplsTab";names:["Порты","Пути","Метки","LDP","VPNv4"]
        activeIndex:root.tab
        onPicked:index=>root.open(index===4?8:index)
        hints:["Назначить порты таблицам VRF или магистрали","Задать правило по адресу назначения","Сменить или снять входящую метку","Проверить соседей, с которыми идёт обмен метками","Передавать сети клиентов через MP-BGP и управлять импортом по RT"]
    }
    Loader {
        width:parent.width
        sourceComponent:[interfaces,table,table,neighbors,portForm,routeForm,bindingForm,idForm,vpnTab,vpnConfig][root.page]
    }
    Component {id:vpnTab;VpnRoutesPane {provider:root}}
    Component {id:vpnConfig;VpnPolicyPane {provider:root}}
    Component {
        id:interfaces
        Column {
            spacing:10
            Para {text:"В одной VRF порты видят общие маршруты. В разных VRF могут повторяться даже одинаковые адреса.";small:true}
            Repeater {
                model:root.ports.length
                delegate:RowLayout {
                    id:line
                    required property int index
                    readonly property var port:root.ports[index]||{}
                    width:parent.width;spacing:6
                    Column {
                        Layout.fillWidth:true;spacing:3
                        Txt {text:line.port.name||"";strong:true;color:line.port.online?Theme.green:Theme.sub}
                        Txt {width:parent.width;small:true;muted:true;elide:Text.ElideRight;text:line.port.ip?line.port.ip+"/"+line.port.prefix:"Без адреса"}
                    }
                    Btn {
                        objectName:"mplsPort"+line.index;compact:true;outline:true
                        text:line.port.vrf?"VRF "+(line.port.vrf.length>10?line.port.vrf.slice(0,9)+"…":line.port.vrf):root.modes[line.port.mode||0]
                        Layout.preferredWidth:Math.min(implicitWidth,Math.round(line.width*0.52))
                        help:(line.port.vrf?"VRF "+line.port.vrf+". ":"")+"Выбрать таблицу и способ пересылки для "+line.port.name
                        onClicked:root.open(4,line.port)
                    }
                }
            }
            Rule {}
            Txt {text:"Таблицы VRF";strong:true}
            RowLayout {
                width:parent.width;spacing:6
                Field {
                    id:name;objectName:"vrfName";Layout.fillWidth:true;Layout.minimumWidth:68
                    maximumLength:24;placeholderText:"Например, Luna";help:"До 24 знаков. Латинские буквы, цифры, дефис или подчёркивание."
                    onAccepted:if(create.enabled)create.clicked()
                }
                Btn {id:create;objectName:"vrfAdd";text:"Создать";primary:true;enabled:!!name.text.trim();onClicked:if(root.save("domain",{vrf:name.text}))name.clear()}
            }
            Repeater {
                model:root.live.domains||[]
                delegate:RowLayout {
                    id:domain
                    required property string modelData
                    spacing:6;width:parent.width
                    Txt {text:domain.modelData;Layout.fillWidth:true;strong:true;elide:Text.ElideRight}
                    Txt {small:true;muted:true;text:"Портов "+root.ports.filter(p=>p.vrf===domain.modelData).length}
                    Btn {compact:true;text:"RT";outline:true;help:"Выбрать маршруты VPNv4 для "+domain.modelData;onClicked:root.open(9,{name:domain.modelData})}
                    Btn {compact:true;symbol:"trash";danger:true;help:"Удалить пустую VRF "+domain.modelData;onClicked:root.save("domain",{vrf:domain.modelData,remove:true})}
                }
            }
        }
    }
    Component {
        id:portForm
        Column {
            spacing:10
            Txt {text:(root.editing.name||"Порт")+"    "+(root.editing.ip||"");strong:true}
            Txt {text:"Таблица IPv4";small:true;muted:true}
            Choice {
                id:tablePort;objectName:"mplsDomain";width:parent.width;model:root.domains
                currentIndex:Math.max(0,root.domains.indexOf(root.editing.vrf))
                onActivated:if(currentIndex)portMode.currentIndex=0
            }
            Choice {
                id:portMode;objectName:"mplsMode";width:parent.width;model:root.modes;visible:tablePort.currentIndex===0&&!root.editing.loopback
                currentIndex:root.editing.mode||0
                help:"Включите MPLS на обоих концах магистральной линии. LDP автоматически подберёт метки для известных сетей."
            }
            Btn {
                objectName:"mplsSuggest";width:parent.width;outline:true
                visible:!!root.editing.proposal&&portMode.currentIndex!==root.editing.proposal&&!tablePort.currentIndex
                text:root.editing.proposal===2?"Подставить MPLS и LDP":"Подставить MPLS вручную"
                help:"Заполняет форму. Нажмите «Применить», чтобы сохранить изменение."
                onClicked:portMode.currentIndex=root.editing.proposal
            }
            Para {
                small:true
                text:root.editing.loopback?"У Loopback нет линии для передачи меток. Его адрес можно объявить в OSPF.":tablePort.currentIndex>0?"На стороне клиента работает IPv4. Задайте обмен в VPNv4 или укажите путь вручную.":
                    portMode.currentIndex===2?"Для автоматического обмена включите LDP и на соседнем узле. У каждого узла должен быть свой адрес и маршрут до нужной сети.":
                    portMode.currentIndex===1?"Порт передаёт пакеты с метками. Заполните действия вручную в разделе «Метки».":"Обычный порт. Настройте адрес в разделе «Порты» устройства."
            }
            RowLayout {
                width:parent.width
                Btn {text:"Назад";onClicked:root.open(0)}
                Btn {
                    objectName:"mplsSavePort";Layout.fillWidth:true;primary:true;text:"Применить"
                    onClicked:root.save("port",{port:root.editing.name,vrf:root.value(tablePort.currentIndex),mode:portMode.currentIndex},0)
                }
            }
        }
    }
    Component {
        id:table
        Column {
            spacing:10
            Btn {
                objectName:"mplsAdd";symbol:"plus";primary:true;width:parent.width
                text:root.page===1?"Добавить путь":"Добавить действие"
                onClicked:root.open(root.page===1?5:6)
            }
            Para {
                small:true
                text:root.page===1?"Для адреса назначения выбирается самый точный маршрут. Push добавляет указанный стек меток.":
                    "В LFIB верхняя метка указывает действие. Swap меняет её, Pop снимает, а выход выбирает таблицу клиента."
            }
            Btn {
                text:"Посмотреть пакет MPLS";objectName:"mplsInspect";outline:true;compact:true;width:parent.width
                visible:root.entries.some(entry=>entry.hits>0)
                onClicked:root.app.study.inspect(root.uid,"MPLS")
            }
            Para {visible:!root.entries.length;text:root.page===1?"Здесь появятся маршруты VRF и пути с метками.":"Таблица пока пуста. Включите LDP или добавьте правило вручную."}
            Repeater {
                model:Math.min(root.limit,root.entries.length)
                delegate:Column {
                    id:row
                    required property int index
                    property var entry:root.entries[index]||{}
                    width:parent.width;spacing:5
                    Rule {}
                    RowLayout {
                        width:parent.width
                        Txt {Layout.fillWidth:true;strong:true;elide:Text.ElideRight;text:root.title(row.entry)}
                        Txt {visible:!!row.entry.dynamic;text:row.entry.vpn?"VPNv4":"LDP";muted:true;small:true}
                        Btn {
                            objectName:"mplsEdit"+row.index;visible:!row.entry.dynamic;compact:true;symbol:"pencil-simple"
                            help:"Изменить правило";onClicked:root.open(root.page===1?5:6,row.entry)
                        }
                    }
                    Para {visible:!!text;small:true;text:root.show(row.entry);color:row.entry.usable?Theme.sub:Theme.red}
                    Txt {small:true;muted:true;text:"Пакетов    "+(row.entry.hits||0)}
                }
            }
            Btn {visible:root.entries.length>root.limit;width:parent.width;outline:true;text:"Показать ещё";onClicked:root.limit+=20}
        }
    }
    Component {
        id:routeForm
        Column {
            spacing:9
            readonly property bool existing:!!root.editing.network
            Txt {strong:true;text:parent.existing?"Изменить путь":"Куда направить пакет"}
            Choice {
                id:routeDomain;objectName:"routeVrf";width:parent.width;model:root.domains
                enabled:!parent.existing;currentIndex:Math.max(0,root.domains.indexOf(root.editing.vrf))
                help:"Таблица, к которой относится исходная сеть."
            }
            RowLayout {
                width:parent.width
                Field {
                    id:net;objectName:"labelNet";placeholderText:"Сеть";text:root.editing.network||""
                    help:"Начало подсети, например 10.20.4.0";enabled:!parent.parent.existing;Layout.fillWidth:true;Layout.minimumWidth:90
                }
                Txt {muted:true;text:"/"}
                Field {
                    id:bits;objectName:"labelPrefix";text:root.editing.prefix===undefined?"24":root.editing.prefix
                    maximumLength:2;help:"Длина префикса, от 0 до 32";enabled:!parent.parent.existing;Layout.preferredWidth:52
                }
            }
            Field {
                id:via;objectName:"labelHop";width:parent.width;text:root.editing.hop||""
                placeholderText:"IPv4 соседа";help:"Адрес следующего узла, к которому есть прямое подключение."
            }
            Field {
                id:stack;objectName:"labelStack";width:parent.width;placeholderText:"Метки, например 101,204"
                text:root.editing.labels||"";help:"Верхняя метка первой. Введите до восьми значений через запятую."
            }
            Para {
                small:true
                text:routeDomain.currentIndex?"Оставьте поле меток пустым, если сосед находится в этой же VRF. Для передачи через магистраль укажите стек меток.":
                    "Push добавляет метки на входе в магистраль. Следующий узел должен знать, что делать с верхней меткой."
            }
            RowLayout {
                width:parent.width
                Btn {text:"Назад";onClicked:root.open(1)}
                Btn {
                    objectName:"savePush";Layout.fillWidth:true;text:"Сохранить";primary:true
                    onClicked:root.save("route",{vrf:root.value(routeDomain.currentIndex),network:net.text,prefix:bits.text,hop:via.text,labels:stack.text},1)
                }
                Btn {visible:parent.parent.existing;symbol:"trash";danger:true;help:"Удалить путь";onClicked:root.save("route",Object.assign({},root.editing,{remove:true}),1)}
            }
        }
    }
    Component {
        id:bindingForm
        Column {
            spacing:10
            Txt {strong:true;text:"Действие с верхней меткой"}
            Field {
                id:input;objectName:"labelInput";width:parent.width;text:root.editing.input||root.editing.missing||""
                enabled:!root.editing.input;placeholderText:"Входящая метка";help:"Число от 16 до 1 048 575. Сосед укажет его в начале стека."
            }
            Choice {
                id:op;objectName:"labelAction";width:parent.width
                model:["Swap · заменить","Pop · снять и переслать","Выход · перейти к IPv4"]
                currentIndex:Math.max(0,["swap","pop","deliver"].indexOf(root.editing.action))
            }
            Field {
                id:output;objectName:"labelOutput";visible:op.currentIndex===0;width:parent.width
                text:root.editing.action==="swap"?root.editing.output:"";placeholderText:"Новая метка"
                help:"Какую метку ждёт следующий узел. Обычно это число от 16 до 1 048 575."
            }
            Field {
                id:hop;objectName:"labelNext";visible:op.currentIndex!==2;width:parent.width
                text:root.editing.hop||"";placeholderText:"IPv4 соседа";help:"Адрес следующего узла на магистральном порту."
            }
            Choice {
                id:exitDomain;objectName:"labelExit";visible:op.currentIndex===2;width:parent.width
                model:root.domains;currentIndex:Math.max(0,root.domains.indexOf(root.editing.vrf));help:"Таблица для внутреннего IPv4."
            }
            Para {text:[
                "Верхняя метка изменится, остальные сохранятся. Адрес внутри пакета останется прежним.",
                "Сосед получит пакет без верхней метки. Если под ней есть ещё метки, на выходном порту нужен MPLS.",
                "После последней метки пакет направляется по адресу в выбранной таблице. Проверьте, какому клиенту она принадлежит."
            ][op.currentIndex]||"";small:true}
            RowLayout {
                width:parent.width
                Btn {text:"Назад";onClicked:root.open(2)}
                Btn {
                    objectName:"saveLabel";Layout.fillWidth:true;text:"Сохранить";primary:true
                    onClicked:root.save("binding",{operation:["swap","pop","deliver"][op.currentIndex],input:input.text,output:output.text,
                        hop:hop.text,vrf:op.currentIndex===2?root.value(exitDomain.currentIndex):""},2)
                }
                Btn {
                    objectName:"labelRemove";visible:!!root.editing.input;symbol:"trash";danger:true;help:"Удалить это действие"
                    onClicked:root.save("binding",{remove:true,input:root.editing.input},2)
                }
            }
        }
    }
    Component {
        id:neighbors
        Column {
            id:sessions
            property string filter:""
            readonly property var matching:(root.live.mappings||[]).filter(m=>!filter||m.ip===filter||m.network.includes(filter))
            spacing:10
            RowLayout {
                width:parent.width
                Column {
                    Layout.fillWidth:true;spacing:4
                    Txt {text:"Соседей LDP    "+(root.live.established||0);strong:true}
                    Txt {text:"ID    "+(root.live.identifier||root.live.configured||"автоматически");small:true;muted:true}
                }
                Btn {objectName:"labelId";compact:true;symbol:"pencil-simple";help:"Изменить идентификатор LDP";onClicked:root.open(7)}
            }
            Para {
                visible:!(root.live.peers||[]).length
                text:root.live.enabled?"Соседей пока нет. Проверьте кабель, адреса общей подсети, режимы портов с двух сторон и запустите время.":
                    "Выберите магистральный порт и включите MPLS и LDP на обоих концах линии."
            }
            Btn {
                width:parent.width;compact:true;outline:true;visible:!!(root.live.peers||[]).length
                text:"Посмотреть пакет LDP";onClicked:root.app.study.inspect(root.uid,"LDP")
            }
            Btn {visible:!(root.live.peers||[]).length;outline:true;width:parent.width;text:"Выбрать порт";onClicked:root.open(0)}
            Repeater {
                model:(root.live.peers||[]).length
                delegate:Column {
                    id:neighbor
                    required property int index
                    property var peer:(root.live.peers||[])[index]||{}
                    width:parent.width;spacing:4
                    Rule {}
                    RowLayout {
                        width:parent.width
                        Txt {text:(neighbor.peer.ip||"")+"  ·  "+(neighbor.peer.port||"");elide:Text.ElideRight;Layout.fillWidth:true;strong:true}
                        Txt {text:neighbor.peer.state||"";color:neighbor.peer.ready?Theme.green:Theme.sub;small:true}
                    }
                    Para {small:true;text:"Получено "+neighbor.peer.received+"   ·   Передано "+neighbor.peer.sent+"   ·   Release "+neighbor.peer.pending+
                        "\nHello    "+neighbor.peer.expires+" из "+neighbor.peer.hello+" с    Сеанс    "+neighbor.peer.session+" с"}
                }
            }
            Column {
                visible:!!(root.live.mappings||[]).length
                spacing:8;width:parent.width
                Para {text:"Метки для каждой сети (FEC). Значение 3 просит снять метку за шаг до выхода (PHP).";small:true}
                Field {
                    width:parent.width;visible:(root.live.mappings||[]).length>5
                    placeholderText:"Найти сеть или соседа";onTextChanged:sessions.filter=text.trim()
                }
                Repeater {
                    model:Math.min(root.limit,sessions.matching.length)
                    delegate:Column {
                        id:mapping
                        required property int index
                        property var item:sessions.matching[index]||{}
                        width:parent.width;spacing:3
                        RowLayout {
                            width:parent.width
                            Txt {text:mapping.item.network||"";elide:Text.ElideRight;Layout.fillWidth:true;color:mapping.item.selected?Theme.green:Theme.ink;strong:true;small:true}
                            Txt {small:true;mono:true;text:mapping.item.label===3?"3   PHP":String(mapping.item.label||0)}
                        }
                        Txt {small:true;muted:true;text:"От "+mapping.item.ip+(mapping.item.selected?"   ·   выбран":"")}
                    }
                }
                Para {visible:!sessions.matching.length;text:"Подходящих записей нет."}
                Btn {width:parent.width;visible:sessions.matching.length>root.limit;text:"Показать ещё";outline:true;onClicked:root.limit+=20}
            }
        }
    }
    Component {
        id:idForm
        Column {
            spacing:10
            Txt {strong:true;text:"Идентификатор LDP"}
            Field {id:rid;objectName:"ldpId";width:parent.width;text:root.live.configured||"";placeholderText:"Автоматически"}
            ConfigField {id:period;label:"Период Hello, с";value:String(root.live.period||5);hint:"Как часто искать соседей через UDP 646. После знакомства маршрутизатор может уменьшить период."}
            ConfigField {id:hold;label:"Ожидание Hello, с";value:String(root.live.hold||15);hint:"Если Hello не приходят, соседство пропадёт даже при работающем TCP."}
            ConfigField {id:keep;label:"Ожидание данных TCP, с";value:String(root.live.keep||30);hint:"Любое сообщение LDP продлевает сеанс. Стороны выбирают меньший срок."}
            Para {text:"Укажите уникальный IPv4. Если поле пустое, устройство выберет наибольший адрес из общей таблицы. При смене ID соседи договорятся о метках заново.";small:true}
            RowLayout {
                width:parent.width
                Btn {text:"Назад";onClicked:root.open(3)}
                Btn {objectName:"saveLdp";text:"Применить";primary:true;Layout.fillWidth:true;onClicked:root.save("identifier",{ip:rid.text,period:period.value,hold:hold.value,keep:keep.value},3)}
            }
        }
    }
}

