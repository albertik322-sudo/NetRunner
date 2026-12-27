import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    required property var panel
    property var interfaces:panel.dataMap.ports||[]
    property var names:interfaces.map(p=>p.name)
    property var port:interfaces[which.currentIndex]||({})
    property var tracking:interfaces.filter(p=>!p.sub&&p.name!==port.name).map(p=>p.name)
    property var saved:(panel.dataMap.standby||[]).filter(g=>g.port===port.name)
    property var current:saved[select.currentIndex]||({})
    property var live:(panel.live.standby||[]).find(g=>g.port===port.name&&g.group===current.group)||({})
    property bool editing:current.group!==undefined
    property bool expanded:false
    spacing:10
    function defaults(){
        let g=current
        group.value=String(g.group??1)
        vip.value=g.vip||""
        priority.value=String(g.priority??100)
        preempt.checked=!!g.preempt
        hello.value=String(g.hello??3)
        hold.value=String(g.hold??10)
        track.currentIndex=tracking.indexOf(g.track)+1
        penalty.value=String(g.decrement??10)
    }
    function report(){
        let g=live
        if(g.conflict)return "Сосед объявил другой адрес шлюза "+g.conflict+". Проверьте номер группы и виртуальный IP."
        if(g.role==="Active")return "Этот маршрутизатор обслуживает шлюз. "+(g.backup?"Резервный узел "+g.backup+".":"Резерв пока не выбран.")
        if(g.role==="Standby")return "Резерв готов. Если "+g.active+" перестанет присылать Hello, этот узел примет его роль."
        if(g.role==="Initial")return "Для старта нужны питание, активный порт и адрес из подсети шлюза."
        return "Идут выборы HSRP. При стандартных таймерах это может занять до 40 с виртуального времени."
    }
    Txt {text:"Резервирование шлюза";strong:true}
    Para {text:"Укажите на двух маршрутизаторах одинаковую группу HSRP и виртуальный IP. На компьютерах задайте этот IP как основной шлюз."}
    Choice {
        id:which
        width:parent.width
        model:pane.interfaces.map(p=>p.name+"    "+(p.ip?p.ip+"/"+p.prefix:"нет адреса"))
        currentIndex:{
            let explicit=pane.interfaces.findIndex(p=>p.name===panel.app.desiredPort&&p.ip)
            return explicit>=0?explicit:Math.max(0,pane.interfaces.findIndex(p=>p.ip&&p.link),pane.interfaces.findIndex(p=>p.ip))
        }
        help:"Выберите порт с адресом в той подсети, для которой нужен резервный шлюз." 
        onActivated:{select.currentIndex=0;pane.defaults()}
    }
    Choice {
        id:select
        visible:pane.saved.length>0
        width:parent.width
        model:pane.saved.map(g=>"Группа "+g.group+"    "+g.vip).concat(["Новая группа"])
        onActivated:pane.defaults()
    }
    Column {
        visible:pane.editing;width:parent.width;spacing:6
        RowLayout {
            width:parent.width
            Txt {text:pane.live.role||"";strong:true;color:pane.live.role==="Active"?Theme.green:Theme.accent}
            Item {Layout.fillWidth:true}
            Txt {text:"Приоритет  "+(pane.live.effective??"");small:true}
        }
        Para {text:pane.report();color:pane.live.conflict?Theme.red:Theme.ink}
        Para {text:"MAC   "+(pane.live.vmac||"");mono:true;small:true}
    }
    RowLayout{
        width:parent.width
        ConfigField {id:group;label:"Группа";hint:"Число от 0 до 255. Для изменения номера создайте новую группу.";readOnly:pane.editing;Layout.preferredWidth:80}
        ConfigField {id:vip;label:"Виртуальный IP";hint:"Свободный адрес из подсети выбранного порта";placeholder:"192.168.1.1";Layout.fillWidth:true}
    }
    ConfigField {id:priority;label:"Приоритет";hint:"Число от 0 до 255. Чем выше, тем больше шанс стать активным. По умолчанию 100."}
    Check {id:preempt;width:parent.width;text:"Вернуть роль при преимуществе"}
    Para {visible:preempt.checked;text:"С параметром preempt шлюз с большим приоритетом сможет занять место действующего."}
    Btn {compact:true;text:"Таймеры и контроль линии";symbol:pane.expanded?"caret-down":"caret-right";onClicked:pane.expanded=!pane.expanded}
    Column {
        width:parent.width;visible:pane.expanded;spacing:8
        RowLayout {
            width:parent.width
            ConfigField {id:hello;label:"Hello, с";hint:"Как часто отправлять служебный пакет";Layout.fillWidth:true}
            ConfigField {id:hold;label:"Hold, с";hint:"Через сколько секунд без Hello считать соседа недоступным";Layout.fillWidth:true}
        }
        Choice {id:track;width:parent.width;model:["Не следить за линией"].concat(pane.tracking.map(name=>"Следить за "+name))}
        ConfigField {id:penalty;visible:track.currentIndex>0;label:"Снижение приоритета";hint:"На сколько уменьшать приоритет, пока линия не работает"}
    }
    RowLayout{
        width:parent.width
        Btn {text:pane.editing?"Применить":"Создать группу";symbol:"check";primary:true;Layout.fillWidth:true;objectName:"applyStandby"
            onClicked:{
                let g=Number(group.value)
                if(panel.apply("hsrp",{port:pane.port.name,group:group.value,vip:vip.value,priority:priority.value,preempt:preempt.checked,
                      hello:hello.value,hold:hold.value,track:pane.tracking[track.currentIndex-1]||"",decrement:penalty.value})){
                    select.currentIndex=Math.max(0,pane.saved.findIndex(v=>v.group===g));pane.defaults()
                }
            }
        }
        Btn {symbol:"trash";danger:true;visible:pane.editing;help:"Удалить группу с этого порта";onClicked:{
            if(panel.apply("hsrp",{port:pane.port.name,group:pane.current.group,remove:true})){select.currentIndex=0;pane.defaults()}
        }}
    }
    Component.onCompleted:defaults()
}
