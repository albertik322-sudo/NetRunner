import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    required property var panel
    property var interfaces:(panel.dataMap.ports||[]).filter(p=>!p.loopback&&!p.gre)
    property var names:interfaces.map(p=>p.name)
    property var port:interfaces[which.currentIndex]||({})
    property var tracking:interfaces.filter(p=>!p.sub&&p.name!==port.name).map(p=>p.name)
    property var saved:(panel.dataMap.standby||[]).filter(g=>g.port===port.name)
    property var current:saved[select.currentIndex]||({})
    property var live:(panel.live.standby||[]).find(g=>g.port===port.name&&g.group===current.group)||({})
    property bool editing:current.group!==undefined
    property bool expanded:false
    spacing:10
    readonly property bool v2:format.currentIndex===1
    property var watchers:[]
    property bool useMilliseconds:false
    function readTracks(){
        let result=[]
        for(let i=0;i<lines.count;++i)result.push(lines.itemAt(i).watch())
        return result
    }
    function appendTrack(){
        let t=readTracks()
        let p=tracking.find(name=>!t.some(row=>row.port===name))
        if(p)watchers=t.concat([{port:p,decrement:10}])
    }
    function removeTrack(index){
        let t=readTracks()
        t.splice(index,1)
        watchers=t
    }
    function duration(ms){
        return ms%1000?ms+" мс":(ms/1000)+" с"
    }
    function changeFormat(){
        if(v2===useMilliseconds)return
        useMilliseconds=v2
        // Show each unit explicitly. Keep the time interval where possible.
        let a=Number(hello.value),b=Number(hold.value)
        hello.value=String(v2?a*1000:Math.max(1,Math.ceil(a/1000)))
        hold.value=String(v2?b*1000:Math.max(Number(hello.value)+1,Math.ceil(b/1000)))
    }
    function defaults(){
        let g=current
        format.currentIndex=(port.hsrpVersion||1)-1
        useMilliseconds=v2
        group.value=String(g.group??1)
        vip.value=g.vip||""
        priority.value=String(g.priority??100)
        preempt.checked=!!g.preempt
        delay.value=String(g.delay||0)
        fixedTimers.checked=!!g.explicitTimers
        hello.value=String((g.helloMs??3000)/(v2?1:1000))
        hold.value=String((g.holdMs??10000)/(v2?1:1000))
        watchers=g.tracks||[]
    }
    function report(){
        let g=live
        if(g.mismatch)return "У соседа "+g.mismatch+" другая версия HSRP. Выберите одну версию на обоих портах."
        if(g.conflict)return "Сосед объявил другой адрес шлюза "+g.conflict+". Проверьте номер группы и виртуальный IP."
        if(g.role==="Active")return "Этот маршрутизатор обслуживает шлюз. "+(g.backup?"Резервный узел "+g.backup+".":"Резерв пока не выбран.")
        if(g.role==="Standby")return "Следим за "+g.active+". Каждый Hello начинает отсчёт заново."
        if(g.role==="Initial")return "Для старта нужны питание, активный порт и адрес из подсети шлюза."
        return "Идут выборы HSRP. При стандартных таймерах это может занять до 40 с виртуального времени."
    }
    Txt {text:"Резервирование шлюза";strong:true}
    Para {visible:!pane.editing;text:"На обоих узлах выберите одну версию, группу и общий IP. Введите его на ПК как шлюз."}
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
        Para {text:pane.report();color:(pane.live.conflict||pane.live.mismatch)?Theme.red:Theme.ink}
        Para {visible:!!pane.live.delayLeft;text:"До возврата роли "+(pane.live.delayLeft||0)+" с";small:true;color:Theme.amber}
        Para {text:"MAC   "+(pane.live.vmac||"");mono:true;small:true}
        Para {small:true;text:"Hello "+pane.duration(pane.live.periodMs||3000)+"    ·    Hold "+pane.duration(pane.live.lifetimeMs||10000)}
        Column {
            width:parent.width;spacing:5
            visible:pane.live.role==="Standby"&&!!pane.live.active
            id:expires
            readonly property real share:Math.min(1,(pane.live.leftMs||0)/Math.max(1,pane.live.lifetimeMs||1))
            Rectangle {width:parent.width;height:4;color:Theme.edge;radius:2
                Rectangle {height:parent.height;width:parent.width*expires.share;radius:2;color:expires.share<0.35?Theme.amber:Theme.green}}
            Para {objectName:"hsrpCountdown";text:"До истечения Hold   "+pane.duration(pane.live.leftMs||0);small:true;mono:true}
        }
    }
    RowLayout{
        width:parent.width
        Txt {text:"Версия на порту";small:true;Layout.fillWidth:true}
        Choice {id:format;objectName:"hsrpVersion";model:["HSRPv1","HSRPv2"];Layout.preferredWidth:119
            help:"Версия общая для всех групп порта. На парном шлюзе выберите ту же версию."
            onActivated:pane.changeFormat()}
    }
    Para {visible:!!pane.saved.length&&format.currentIndex+1!==pane.port.hsrpVersion;color:Theme.amber;small:true
        text:"На "+pane.port.name+" заново пройдут выборы во всех группах. Смените версию и на соседнем шлюзе."}
    RowLayout{
        width:parent.width
        ConfigField {id:group;label:"Группа";hint:pane.v2?"От 0 до 4095. На втором узле укажите тот же номер.":"От 0 до 255. Для большего номера выберите HSRPv2.";readOnly:pane.editing;Layout.preferredWidth:80}
        ConfigField {id:vip;label:"Виртуальный IP";hint:"Свободный адрес из подсети выбранного порта";placeholder:"192.168.1.1";Layout.fillWidth:true}
    }
    ConfigField {id:priority;label:"Приоритет";hint:"Число от 0 до 255. Чем выше, тем больше шанс стать активным. По умолчанию 100."}
    Check {id:preempt;width:parent.width;text:"Вернуть роль при преимуществе"}
    Para {visible:preempt.checked;text:"С параметром preempt шлюз с большим приоритетом сможет занять место действующего."}
    Btn {compact:true;objectName:"hsrpDetails";text:"Таймеры и контроль линии";symbol:pane.expanded?"caret-down":"caret-right";onClicked:pane.expanded=!pane.expanded}
    Column {
        width:parent.width;visible:pane.expanded;spacing:8
        ConfigField {id:delay;visible:preempt.checked;label:"Задержка возврата, с";hint:"Сколько ждать после восстановления приоритета. Это даёт маршрутам время обновиться. От 0 до 3600 секунд."}
        Check {id:fixedTimers;width:parent.width;text:"Задать таймеры вручную";help:"Автоматически используются интервалы действующего шлюза, до его появления — 3 и 10 секунд."}
        Para {visible:!fixedTimers.checked;small:true;text:pane.live.learned?"Интервалы получены от активного шлюза.":"До первого объявления используются 3 и 10 с."}
        RowLayout {
            visible:fixedTimers.checked;width:parent.width
            ConfigField {id:hello;label:pane.v2?"Hello, мс":"Hello, с";hint:"Как часто отправлять служебный пакет";Layout.fillWidth:true}
            ConfigField {id:hold;label:pane.v2?"Hold, мс":"Hold, с";hint:"Через сколько времени без Hello считать соседа недоступным";Layout.fillWidth:true}
        }
        Btn {compact:true;text:"Быстрые таймеры";symbol:"clock";visible:pane.v2;outline:true;objectName:"hsrpQuick"
            help:"Отправлять Hello каждые 250 мс и ждать 900 мс. Примените на обоих шлюзах."
            onClicked:{fixedTimers.checked=true;hello.value="250";hold.value="900"}}
        Para {visible:pane.v2&&fixedTimers.checked;small:true
            text:"Для коротких интервалов задайте Hello от 15 до 999 мс, Hold от 50 до 3000 мс. Оставьте время хотя бы на три Hello. При перегрузке возможны ложные переключения."}
        Rectangle {height:1;width:parent.width;color:Theme.edge}
        RowLayout{
            width:parent.width
            Txt {text:"Контроль линий";strong:true;Layout.fillWidth:true}
            Btn {
                text:"Добавить";symbol:"plus";compact:true;outline:true;objectName:"addHsrpLine"
                enabled:pane.tracking.length>lines.count
                help:"Уменьшить приоритет, если выбранный порт теряет связь. Снижения по нескольким портам складываются."
                onClicked:pane.appendTrack()
            }
        }
        Para {visible:lines.count===0;small:true;text:"Шлюз может передать роль, если потеряет линию в другую сеть. На резервном узле включите возврат роли."}
        Repeater {
            id:lines
            model:pane.watchers
            delegate:Column {
                id:watcher
                required property int index
                required property var modelData
                property var status:(pane.live.tracks||[]).find(t=>t.port===selectedLine.currentText)
                width:pane.width;spacing:4
                function watch(){return {port:selectedLine.currentText,decrement:reduction.text}}
                RowLayout {
                    width:parent.width
                    Choice {id:selectedLine;model:pane.tracking;currentIndex:pane.tracking.indexOf(watcher.modelData.port)
                        objectName:"hsrpLine"+watcher.index;Layout.fillWidth:true;Layout.minimumWidth:90}
                    Txt {text:"−";strong:true}
                    Field {id:reduction;text:String(watcher.modelData.decrement);Layout.preferredWidth:60;objectName:"hsrpCost"+watcher.index
                        help:"На сколько снизить приоритет при обрыве, от 1 до 255."}
                    Btn {symbol:"trash";danger:true;compact:true;help:"Перестать следить за линией";onClicked:pane.removeTrack(watcher.index)}
                }
                Para {visible:!!watcher.status;small:true;color:watcher.status?.up?Theme.green:Theme.amber
                    text:watcher.status?.up?"Линия работает":"Линия отключена. Приоритет снижен на "+(watcher.status?.decrement||0)+"."}
            }
        }
    }
    RowLayout{
        width:parent.width
        Btn {text:pane.editing?"Применить":"Создать группу";symbol:"check";primary:true;Layout.fillWidth:true;objectName:"applyStandby"
            onClicked:{
                let g=Number(group.value)
                if(panel.apply("hsrp",{port:pane.port.name,group:group.value,vip:vip.value,priority:priority.value,preempt:preempt.checked,
                      version:format.currentIndex+1,helloMs:Number(hello.value)*(pane.v2?1:1000),holdMs:Number(hold.value)*(pane.v2?1:1000),
                      delay:delay.value,explicitTimers:fixedTimers.checked,tracks:pane.readTracks()})){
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
