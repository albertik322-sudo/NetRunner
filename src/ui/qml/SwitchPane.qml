import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    required property var panel
    property int page:Math.max(0,["vlan","stp","lacp","vtp"].indexOf(panel.app.study.part))
    readonly property var cfg:panel.dataMap.switching||({})
    readonly property var live:{let heartbeat=panel.app.heartbeat;return sim.info(panel.uid)}
    readonly property var state:live.switching||({})
    readonly property var ports:live.ports||[]
    readonly property var members:panel.dataMap.ports||[]
    property var selected:[]
    readonly property bool client:cfg.mode==="client"
    readonly property var roles:["transparent","server","client"]
    readonly property var modes:["active","passive","desirable","auto","on"]
    spacing:10
    function apply(part,values){
        if(!sim.configure(panel.uid,Object.assign({op:"switching",part:part},values)))return false
        panel.app.message("Настройки коммутатора сохранены")
        return true
    }
    function loadGroup(){
        let group=members.filter(p=>p.group===Number(groupId.value)&&p.group)
        selected=group.map(p=>p.name)
        grouping.currentIndex=group.length?Math.max(0,modes.indexOf(group[0].channelMode)):0
        minLines.value=String(group[0]?.minLinks||1)
        maxLines.value=String(group[0]?.maxBundle||8)
        fast.checked=!!group[0]?.lacpFast
    }
    function choosePort(name){
        if(selected.includes(name))selected=selected.filter(n=>n!==name)
        else selected=selected.concat([name])
    }
    Component.onCompleted:loadGroup()
    SectionTabs {
        prefix:"switchPage"
        names:["VLAN","STP","Каналы","VTP"]
        hints:["Создать и назвать виртуальную сеть","Выбрать корень и режим дерева","Объединить линии с помощью LACP, PAgP или статически","Согласовать базу VLAN в домене"]
        activeIndex:pane.page
        onPicked:i=>{pane.page=i;panel.app.revealInspector()}
    }
    Column {
        visible:pane.page===0;width:parent.width;spacing:9
        Para {text:pane.client?"База VLAN приходит с сервера VTP. Порты можно назначить локально.":"VLAN разделяют устройства на группы. Создайте сеть и назначьте ей порты в разделе «Порты»."}
        RowLayout{
            width:parent.width;spacing:10;visible:!pane.client
            ConfigField {id:tag;label:"VLAN";placeholder:"10";Layout.preferredWidth:78}
            ConfigField {id:name;label:"Имя";placeholder:"Бухгалтерия";Layout.fillWidth:true}
        }
        Btn {
            width:parent.width;primary:true;visible:!pane.client
            text:(pane.state.vlans||[]).some(v=>v.vlan===Number(tag.value))?"Сохранить имя":"Создать VLAN"
            objectName:"saveVlan";symbol:"check"
            onClicked:if(pane.apply("vlan",{vlan:tag.value,name:name.value})){tag.value="";name.value=""}
        }
        Rule {}
        Txt {text:"Виртуальные сети   "+(pane.state.vlans||[]).length;strong:true}
        Repeater {
            model:pane.page===0?pane.state.vlans||[]:[]
            delegate:Column {
                required property var modelData
                width:parent.width;spacing:4
                RowLayout{
                    width:parent.width
                    Txt {text:modelData.vlan;mono:true;Layout.preferredWidth:43;color:Theme.green}
                    Txt {text:modelData.name;strong:true;Layout.fillWidth:true;elide:Text.ElideRight}
                    Btn {compact:true;symbol:"pencil-simple";visible:!pane.client;help:"Изменить имя VLAN "+modelData.vlan;onClicked:{tag.value=String(modelData.vlan);name.value=modelData.name;panel.app.revealInspector()}}
                    Btn {compact:true;symbol:"trash";danger:true;visible:!pane.client&&modelData.vlan!==1;help:"Удалить свободную VLAN "+modelData.vlan;onClicked:pane.apply("vlan",{vlan:modelData.vlan,remove:true})}
                }
                Para {text:modelData.ports||"Без портов Access";small:true}
                Rule {}
            }
        }
    }
    Column {
        id:stpPanel
        visible:pane.page===1;width:parent.width;spacing:8
        readonly property int selectedVlan:separate.checked&&treeVlan.currentIndex>0?
            (pane.cfg.vlans?.[treeVlan.currentIndex-1]?.vlan||0):0
        readonly property var info:{
            let tick=panel.app.heartbeat
            return pane.page===1?sim.treeInfo(panel.uid,selectedVlan):({})
        }
        // A new device snapshot can carry identical settings. Keep the pending
        // edits until the corresponding stored value actually changes.
        readonly property int basePriority:pane.cfg.priority||0
        readonly property bool savedPerVlan:!!pane.cfg.perVlan
        readonly property bool savedRapid:!!pane.cfg.rapid
        readonly property bool waiting:separate.checked!==!!pane.state.perVlan
        function loadPriority(){
            const current=sim.treeInfo(panel.uid,selectedVlan)
            priority.currentIndex=selectedVlan&&!current.custom?0:Math.floor((current.priority||0)/4096)+(selectedVlan?1:0)
        }
        Check {
            id:separate;objectName:"perVlanTree";width:parent.width
            text:"Дерево для каждой VLAN";checked:stpPanel.savedPerVlan
            help:"PVST+ позволяет разным VLAN выбирать собственный корень и резерв. Включите этот режим на коммутаторах кольца."
            onClicked:{treeVlan.currentIndex=0;Qt.callLater(stpPanel.loadPriority)}
        }
        Choice {
            id:treeVlan;visible:separate.checked;objectName:"treeVlan";width:parent.width
            model:["Общий приоритет"].concat((pane.cfg.vlans||[]).map(v=>"VLAN "+v.vlan+" · "+v.name))
            help:"Общий приоритет используют все VLAN без отдельной настройки. Выберите VLAN, чтобы увидеть её путь."
            onActivated:Qt.callLater(stpPanel.loadPriority)
        }
        Check {
            id:rapid;objectName:"rapidTree";width:parent.width
            text:separate.checked?"Быстрый режим Rapid PVST+":"Быстрый режим RSTP"
            checked:stpPanel.savedRapid
            help:"Соседи согласуют безопасное включение резерва. При обычном STP действуют таймеры ожидания и обучения."
        }
        Para {text:"Приоритет моста · меньшее число побеждает";small:true}
        Choice {
            id:priority;objectName:"stpPriority";width:parent.width
            property var levels:Array.from({length:16},(_,i)=>String(i*4096))
            model:stpPanel.selectedVlan?["Общий · "+stpPanel.basePriority].concat(levels):levels
            currentIndex:Math.floor(stpPanel.basePriority/4096)
            help:"При равных значениях сравниваются MAC-адреса. В PVST+ к числу добавляется номер VLAN."
        }
        Btn {
            width:parent.width;symbol:"check";text:"Применить";primary:true;objectName:"applyTree"
            onClicked:{
                const inherit=!!stpPanel.selectedVlan&&priority.currentIndex===0
                pane.apply("stp",{priority:inherit?pane.cfg.priority:priority.currentText,
                    rapid:rapid.checked,perVlan:separate.checked,vlan:stpPanel.selectedVlan,inherit:inherit})
            }
        }
        Rule {}
        Para {
            visible:stpPanel.waiting
            text:"Примените режим и дайте коммутаторам обменяться BPDU."
        }
        Column {
            width:parent.width;spacing:7;visible:!stpPanel.waiting
            Txt {
                objectName:"treeRole";width:parent.width;elide:Text.ElideRight
                text:(stpPanel.info.vlan?"VLAN "+stpPanel.info.vlan+" · ":"")+
                    (stpPanel.info.isRoot?"Корень здесь":"К корню через "+(stpPanel.info.path||"…"))
                strong:true;color:Theme.green
            }
            Txt {text:stpPanel.info.root||"";mono:true;small:true}
            Para {text:"Стоимость пути до корня    "+(stpPanel.info.cost||0);small:true;visible:!stpPanel.info.isRoot}
            Repeater {
                model:stpPanel.info.ports||[]
                delegate:RowLayout{
                    required property var modelData
                    width:parent.width
                    Txt {text:modelData.name;mono:true;Layout.preferredWidth:60}
                    Txt {text:modelData.role;small:true;muted:true;elide:Text.ElideRight;Layout.fillWidth:true}
                    Txt {text:modelData.cost;mono:true;small:true;muted:true;visible:!modelData.fault}
                    Txt {text:Theme.port(modelData.state);color:Theme.status(modelData.state);small:true}
                }
            }
            Para {
                visible:(stpPanel.info.ports||[]).some(p=>p.fault);small:true
                text:"У соседей не совпадают режимы или native VLAN. Сравните настройки обоих концов кабеля."
            }
        }
    }
    Column {
        visible:pane.page===2;width:parent.width;spacing:9
        Para {text:"Объедините параллельные линии к одному коммутатору. Выберите от двух до восьми портов одной скорости с одинаковыми VLAN."}
        RowLayout {
            width:parent.width
            ConfigField {id:groupId;label:"Группа";value:"1";Layout.preferredWidth:69;hint:"Номер группы от 1 до 64";onValueChanged:if(pane.visible)Qt.callLater(pane.loadGroup)}
            Column {
                Layout.fillWidth:true;spacing:5
                Para {text:"Режим";strong:true;small:true}
                Choice {id:grouping;objectName:"groupMode";width:parent.width;model:["LACP · active","LACP · passive","PAgP · desirable","PAgP · auto","Статически · on"]}
            }
        }
        Para {text:grouping.currentIndex<2?"В LACP хотя бы одна сторона начинает обмен в режиме active.":grouping.currentIndex===4?"Вручную выберите on на обеих сторонах. Проверьте кабели, чтобы не создать петлю.":"У PAgP хотя бы одна сторона должна работать в режиме desirable."}
        Column {
            width:parent.width;spacing:5;visible:grouping.currentIndex<2
            readonly property var liveGroup:pane.ports.filter(p=>p.group&&p.group===Number(groupId.value))
            readonly property int capacity:liveGroup.find(p=>p.active)?.bundleMbps||0
            Para {
                visible:parent.liveGroup.length>0;small:true;strong:true
                color:parent.capacity?Theme.green:Theme.amber
                text:parent.capacity?"Po"+groupId.value+"   ·   "+parent.capacity+" Мбит/с суммарно":
                    parent.liveGroup.some(p=>p.groupState==="MinLinks")?"Каналу не хватает активных линий.":"Канал ждёт согласования."
            }
            Btn {
                compact:true;outline:true;width:parent.width
                text:extra.open?"Скрыть параметры LACP":"Таймер и резервные линии"
                onClicked:extra.open=!extra.open
            }
            Column {
                id:extra;property bool open:false;visible:open;width:parent.width;spacing:5
                Check {id:fast;text:"Быстрый таймер";help:"Попросить соседа передавать LACPDU каждую секунду. Потеря связи по таймеру через 3 с. В обычном режиме интервалы 30 и 90 с."}
                RowLayout {
                    width:parent.width
                    ConfigField {id:minLines;Layout.fillWidth:true;label:"Минимум";value:"1";hint:"Сколько линий должно работать. При меньшем числе весь канал выключается."}
                    ConfigField {id:maxLines;Layout.fillWidth:true;label:"Максимум";value:"8";hint:"Остальные линии останутся в резерве. Выбор зависит от приоритета системы и портов."}
                }
                Para {small:true;text:"Для двух кабелей задайте 1 и 1, чтобы второй ждал обрыва первого. Один поток всегда проходит по одному кабелю."}
            }
        }
        Check {id:allPorts;text:"Показать свободные порты";help:"Можно подготовить группу до подключения кабелей."}
        Repeater {
            model:pane.page===2?pane.members.filter(p=>allPorts.checked||p.used||p.group):[]
            delegate:RowLayout {
                required property var modelData
                readonly property var current:pane.ports.find(p=>p.name===modelData.name)||({})
                width:parent.width
                Check {
                    text:modelData.name;objectName:"member"+modelData.name
                    checked:pane.selected.includes(modelData.name);Layout.preferredWidth:83
                    enabled:!modelData.group||modelData.group===Number(groupId.value)
                    onClicked:pane.choosePort(modelData.name)
                }
                Txt {text:modelData.peer||"Свободен";small:true;muted:true;elide:Text.ElideRight;Layout.fillWidth:true}
                Txt {text:current.group?(current.active?"В группе ":current.standby?"Резерв ":"Ждёт ")+current.group:modelData.speed+" Мбит/с";small:true;color:current.group?current.active?Theme.green:Theme.amber:Theme.sub}
            }
        }
        Btn {width:parent.width;objectName:"applyGroup";primary:true;text:"Сохранить группу";symbol:"check";onClicked:if(pane.apply("lacp",{ports:pane.selected,group:groupId.value,mode:pane.modes[grouping.currentIndex],minLinks:minLines.value,maxBundle:maxLines.value,fast:fast.checked}))pane.loadGroup()}
        Btn {width:parent.width;compact:true;danger:true;text:"Разъединить группу";visible:pane.members.some(p=>p.group&&p.group===Number(groupId.value));onClicked:if(pane.apply("lacp",{group:groupId.value,mode:"active",remove:true}))pane.loadGroup()}
    }
    Column {
        visible:pane.page===3;width:parent.width;spacing:9
        Para {text:"В одном домене VTP коммутаторы получают общий список VLAN через транки. Назначение портов остаётся местным."}
        ConfigField {id:domain;label:"Домен VTP";value:pane.cfg.domain||"";placeholder:"CAMPUS"}
        Para {text:"Роль коммутатора";strong:true;small:true}
        Choice {id:role;width:parent.width;model:["Прозрачный","Сервер","Клиент"];currentIndex:Math.max(0,pane.roles.indexOf(pane.cfg.mode))}
        Para {text:["Собственный список VLAN. Чужие объявления могут пройти дальше.","Рассылает изменения списка. Сверьте имя домена с соседями.","Получает список от сервера. Изменять VLAN здесь нельзя."][role.currentIndex]||""}
        Btn {width:parent.width;primary:true;symbol:"check";text:"Применить";objectName:"saveVtp";onClicked:pane.apply("vtp",{mode:pane.roles[role.currentIndex],domain:domain.value})}
        Rule {}
        Txt {text:"Версия базы    "+(pane.state.revision||0);strong:true}
        Para {text:"Транки   "+(pane.ports.filter(p=>p.trunk&&p.used).map(p=>p.name).join(", ")||"нет активных линий")}
        Btn {text:"Список VLAN";compact:true;symbol:"arrow-right";onClicked:pane.page=0}
    }
}
