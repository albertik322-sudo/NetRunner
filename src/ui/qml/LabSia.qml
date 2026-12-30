pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Column {
    id:lab
    objectName:"labSia"
    required property string entry
    readonly property string objective:"Проверьте, занят ли R2 поиском. Получите от него «Ещё ищу», а затем готовый маршрут."
    readonly property bool solved:ready&&reports>0
    spacing:9

    // One prefix, one outstanding neighbour. HELLOs and reliable delivery
    // ACKs continue normally. Only the routing response can be delayed.
    // EigrpProcess.inc uses the default 180 s active timer in this example.
    property int probes:0
    property int reports:0
    property bool ready:false
    property bool expired:false
    readonly property bool pending:!ready&&!expired&&probes>reports
    readonly property int elapsed:90*(probes+(expired?1:0))
    readonly property bool incoming:ready||(!expired&&!pending&&reports>0)
    readonly property color ink:ready?Theme.green:expired?Theme.red:pending?Theme.amber:Theme.accent

    function advance(event){
        if(ready||expired)return
        switch(event){
        case "probe":
            if(pending)return
            if(probes===3)expired=true
            else ++probes
            break
        case "active":
            if(!pending)return
            ++reports
            break
        case "silent":
            if(!pending)return
            expired=true
            break
        case "reply": ready=true;break
        default: return
        }
        flight.stop()
        if(!expired&&visible&&Theme.motion)flight.start()
    }
    function reset(){
        flight.stop()
        ready=false
        expired=false
        probes=0
        reports=0
    }
    onEntryChanged:reset()
    onVisibleChanged:if(!visible)flight.stop()
    Connections {
        target:Theme
        function onMotionChanged(){if(!Theme.motion)flight.stop()}
    }
    property real fraction:0
    NumberAnimation {id:flight;target:lab;property:"fraction";from:0;to:1;duration:680;easing.type:Easing.InOutSine}

    RowLayout {
        width:parent.width
        Txt {text:"Путь к 10.1.0.0/24";strong:true;Layout.fillWidth:true}
        Txt {text:"Проверок "+lab.probes+" из 3";font.pixelSize:13;muted:true}
        Txt {
            objectName:"siaClock";text:Theme.duration(lab.elapsed)
            Layout.preferredWidth:114;horizontalAlignment:Text.AlignRight
            mono:true;font.pixelSize:13
        }
    }
    Item {
        id:map
        width:parent.width;height:98
        readonly property int inset:74
        TopicLink {
            from:Qt.point(map.inset,42);to:Qt.point(map.width-map.inset,42)
            backward:lab.incoming;enabledPath:!lab.expired
            ink:lab.ink;present:flight.running;fraction:lab.fraction;pad:30
        }
        Txt {
            objectName:"siaStatus";x:(map.width-width)/2;y:2;strong:true;color:lab.ink
            text:lab.expired?"SIA · соседство сброшено"
                :lab.ready?"REPLY · путь найден"
                :lab.pending?"SIA-QUERY · «Ещё ищешь?»"
                :lab.reports?"SIA-REPLY · ACTIVE · «Ещё ищу»":"QUERY · «Есть другой путь?»"
        }
        Glyph {visible:lab.expired;symbol:"x";ink:Theme.red;size:20;x:(map.width-width)/2;y:32}
        DeviceMark {kind:"router";size:56;x:map.inset-28;y:14}
        DeviceMark {kind:"router";size:56;x:map.width-map.inset-28;y:14}
        Txt {text:"R1";x:map.inset-width/2;y:74;strong:true}
        Txt {text:"R2";x:map.width-map.inset-width/2;y:74;strong:true}
        Txt {
            x:(map.width-width)/2;y:71;font.pixelSize:13;muted:true
            text:lab.ready?"R1 выбрал путь через R2":lab.expired?"У R1 нет пути в эту сеть":"R1 ждёт результат от R2"
        }
    }
    RowLayout {
        width:parent.width;spacing:5
        Btn {
            objectName:"siaProbe";text:lab.probes===3?"Ждать 90 с":"Проверить · +90 с"
            compact:true;outline:true;Layout.fillWidth:true
            enabled:!lab.expired&&!lab.ready&&!lab.pending
            help:lab.probes===3?"Дождаться конца последнего срока без итогового ответа":"Перейти к моменту отправки SIA-QUERY"
            onClicked:lab.advance("probe")
        }
        Btn {
            objectName:"siaActive";text:"Ещё ищу";compact:true;outline:true;Layout.fillWidth:true
            enabled:lab.pending;help:"R2 отвечает на проверку, поиск продолжается"
            onClicked:lab.advance("active")
        }
        Btn {
            objectName:"siaReply";text:"Путь найден";compact:true;outline:true;Layout.fillWidth:true
            enabled:!lab.expired&&!lab.ready;help:"R2 присылает итоговый REPLY с маршрутом"
            onClicked:lab.advance("reply")
        }
        Btn {
            objectName:"siaSilent";text:"90 с без ответа";compact:true;outline:true;Layout.fillWidth:true
            enabled:lab.pending;help:"R2 подтверждает получение пакетов, но не отвечает на вопрос о маршруте"
            onClicked:lab.advance("silent")
        }
    }
    Txt {
        width:parent.width;wrapMode:Text.Wrap;lineHeight:1.2;font.pixelSize:13
        text:{
            if(lab.ready)return lab.reports
                ?"Сначала R2 сообщил, что занят. Теперь пришёл итоговый REPLY. В этом примере сосед нашёл путь, и R1 может передавать данные через него."
                :"R2 сразу дал окончательный ответ. Так тоже можно. Нажмите «Сначала» и посмотрите, как R1 проверяет соседа, когда поиск затягивается."
            if(lab.expired)return lab.reports===3
                ?"После третьего «Ещё ищу» прошло ещё 90 секунд без результата. В этой модели R1 прекращает ждать и сбрасывает соседство с R2."
                :"R2 подтверждал получение пакетов, но за 90 секунд после проверки не ответил о маршруте. В этой модели R1 сбрасывает соседство. Нажмите «Сначала» для сравнения."
            if(lab.pending)return "Прошло 90 секунд без результата. R1 уточняет, продолжает ли R2 поиск. Выберите ответ соседа или пропустите ещё 90 секунд без ответа."
            if(lab.reports)return lab.reports===3
                ?"Это третье подтверждение поиска. Если за следующие 90 секунд не придёт результат, R1 сбросит соседство."
                :"Отметка ACTIVE означает, что R2 ещё ищет путь. R1 подождёт ещё 90 секунд. Передавать данные в эту сеть пока рано."
            return "R1 потерял маршрут и запросил другой путь у единственного соседа R2. Половина обычного срока ожидания в три минуты пройдёт через 90 секунд."
        }
    }
}
