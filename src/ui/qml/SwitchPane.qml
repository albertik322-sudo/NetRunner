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
        visible:pane.page===1;width:parent.width;spacing:9
        Txt {text:pane.state.isRoot?"Корень на этом коммутаторе":"К корню через "+(pane.state.path||"…");strong:true;color:Theme.green}
        Txt {text:pane.state.root||"";mono:true}
        Para {text:"Корнем становится коммутатор с меньшим приоритетом. Если значения равны, сравниваются MAC-адреса."}
        Para {text:"Приоритет моста";strong:true;small:true}
        Choice {id:priority;objectName:"stpPriority";model:Array.from({length:16},(_,i)=>String(i*4096));width:parent.width;currentIndex:Math.floor((pane.cfg.priority||0)/4096)}
        Check {id:rapid;objectName:"rapidTree";text:"Быстрый режим RSTP";checked:!!pane.cfg.rapid}
        Btn {width:parent.width;symbol:"check";text:"Применить";primary:true;objectName:"applyTree";onClicked:pane.apply("stp",{priority:priority.currentText,rapid:rapid.checked})}
        Rule {}
        Txt {text:"Состояние портов";strong:true}
        Repeater {
            model:pane.page===1?pane.ports.filter(p=>p.used):[]
            delegate:RowLayout{
                required property var modelData
                width:parent.width
                Txt {text:modelData.name;mono:true;Layout.preferredWidth:60}
                Txt {text:pane.state.path===modelData.name?"К корню":modelData.state==="blocking"?"Резерв":modelData.peer||"";small:true;muted:true;elide:Text.ElideRight;Layout.fillWidth:true}
                Txt {text:Theme.port(modelData.state);color:Theme.status(modelData.state);small:true}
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
                Txt {text:current.group?(current.active?"В группе ":"Ждёт ")+current.group:modelData.speed+" Мбит/с";small:true;color:current.group?current.active?Theme.green:Theme.amber:Theme.sub}
            }
        }
        Btn {width:parent.width;objectName:"applyGroup";primary:true;text:"Сохранить группу";symbol:"check";onClicked:if(pane.apply("lacp",{ports:pane.selected,group:groupId.value,mode:pane.modes[grouping.currentIndex]}))pane.loadGroup()}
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
