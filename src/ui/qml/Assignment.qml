import QtQuick
import QtQuick.Layouts
import "Guidance.js" as Guidance
import "StudySteps.js" as Steps
Column {
    id:lesson
    required property var app
    readonly property bool teaching:app.study.active
    readonly property var rules:(sim.lesson.rules||[]).map((r,i)=>app.study.criterion(r,i))
    readonly property var used:sim.lesson.used||[]
    readonly property int price:sim.lesson.hintPrice||0
    readonly property int done:app.results.filter(x=>x).length
    readonly property var meter:app.learning
    readonly property bool exploring:meter.reviewed&&!complete&&!!best.complete
    readonly property real stars:exploring?best.stars:meter.fill
    readonly property bool complete:!!app.award.complete
    readonly property var best:sim.bestResult
    readonly property int percent:app.results.length?Math.round(done*100/Math.max(1,rules.length)):meter.percent
    property int expanded:-1
    readonly property int tip:app.study.tip
    readonly property int firstFailure:app.results.length===rules.length?app.results.findIndex(ok=>!ok):-1
    readonly property var repair:{
        let revision=app.revision
        if(complete||firstFailure<0||firstFailure>=rules.length||(!app.study.starting&&rules[firstFailure].type!=="wave"))return null
        return app.study.recovery(rules[firstFailure])
    }
    property bool reading:false
    spacing:12
    // Keep both the action and the identifying end of a long device name.
    component LessonLink:Btn {
        id:jumpAction
        required property string caption
        property string detail:""
        compact:true
        text:label.elidedText
        Accessible.name:caption
        help:text===caption?detail:caption+(detail?"\n"+detail:"")
        TextMetrics {
            id:label
            text:jumpAction.caption
            font.family:Theme.family;font.pixelSize:12
            font.weight:jumpAction.active?Font.DemiBold:Font.Medium
            elide:Text.ElideMiddle
            elideWidth:Math.max(0,(jumpAction.parent?.width||0)-jumpAction.glyphSize-7-20)
        }
    }
    function explain(s){
        if(!s)return ""
        if(app.study.starting){
            if(s.type==="inspect"&&sim.practiceId===28)return Guidance.hintFor(s,sim.practiceId,n=>sim.info(n))
            if(s.type==="ip"||s.type==="inSubnet")return "Проверьте, что адрес свободен, а префикс и сеть совпадают с настройками соседа."
            if(s.type==="vlan")return "Сравните группы на портах обоих ПК. Нужна одна общая VLAN, отличная от стандартной."
            if(s.type==="link"||s.type==="dhcp")return Guidance.hintFor(s,sim.practiceId,n=>sim.info(n))
        }
        if(s.type==="lanBuild")return "Проверьте, что оба ПК подключены к одному коммутатору, у них разные адреса и одинаковая подсеть."
        if(s.type==="inspect"&&sim.practiceId===26)return s.value==="ARP"?"Нажмите «Открыть опыт» и дойдите до вопроса о том, чей это адрес.":"Продолжайте опыт до вопроса «Ты на связи?»."
        if(s.type==="inspect")return "Откройте в журнале кадр "+s.value+" на линии нужного компьютера. Просмотр сохраняется вместе с решением."
        let n=sim.info(s.id)
        if(!n.type)return "Устройство удалено. Попробуйте отменить последнее изменение."
        if(!n.power)return "Питание выключено. Откройте корпус и включите устройство."
        if(s.type==="wave")return s.label
        let port=(n.ports||[]).find(p=>p.name===s.port)
        if(port&&!port.up)return s.port+" выключен. Включите порт и примените настройки."
        if(port&&!port.used&&!port.sub&&!port.loopback&&!port.gre)return s.port+" свободен. Проверьте подключение кабеля."
        if(s.type==="vlan"&&port)return "Сейчас на "+s.port+" "+(port.trunk?"Trunk":"VLAN "+port.vlan)+". Сравните с условием."
        if(s.type==="inSubnet")return "Проверьте сеть и префикс. Адрес должен быть свободным. Можно выбрать любой подходящий."
        if(s.type==="vlanGateway")return "Сверьте тег с VLAN порта компьютера, а адрес подынтерфейса с его шлюзом."
        if(s.type==="signal"||s.type==="wifi"||s.type==="secureWifi")return n.radio?.state==="Подключено"?"Текущий уровень "+n.radio.signal+" дБм. Посмотрите, сколько теряется на каждой преграде.":n.radio?.state||"Проверьте параметры радиомодуля."
        if(s.type==="ping"&&!n.ip)return "У отправителя нет адреса. Откройте IPv4 и проверьте настройки."
        if(s.type==="ping"){
            let dest=sim.info(Number(s.value))
            if(!dest.power||!dest.ip)return "Проверьте питание и IPv4 на принимающем устройстве."
            return "Отправьте ping на "+dest.ip+" и откройте последний кадр в журнале. Его решение покажет, где прервался путь."
        }
        if(s.type==="aclDrop")return "Проверка ждёт отказа ACL. Выключенное устройство или оборванная линия не засчитываются."
        if(s.type==="http"||s.type==="dns")return "Проверьте адрес DNS, запись имени и доступность нужной службы на сервере."
        if(s.type==="root"||s.type==="blocked"||s.type==="loopGuard")return "После сходимости сравните корень и состояния портов командой show spanning-tree."
        if(s.type==="lacp")return "В show etherchannel summary два участника одной группы должны иметь отметку P."
        if(s.type==="ospf"||s.type==="rip")return "Проверьте в show ip route, по какому протоколу получен маршрут к узлу назначения."
        return ""
    }
    RowLayout{
        width:parent.width
        Txt {text:sim.lesson.level?app.levels[sim.lesson.level]:"Задание преподавателя";muted:true;strong:true;small:true;Layout.fillWidth:true;wrapMode:Text.Wrap}
        ColumnLayout {
            spacing:2
            Txt {visible:lesson.exploring;text:"Лучший результат";muted:true;small:true}
            Stars {objectName:"earnedStars";Layout.alignment:Qt.AlignRight;value:lesson.stars;size:23;animate:true;description:lesson.exploring?"Лучшее решение сохранено в практикуме.":lesson.meter.tip}
        }
    }
    Para {strong:true;font.pixelSize:17;muted:false;text:sim.title}
    Btn {
        visible:lesson.exploring;objectName:"continueAfterTest";width:parent.width;primary:true
        text:app.nextLesson?"Следующая работа":"Открыть практикум";symbol:"arrow-right"
        help:app.nextLesson?sim.library[app.nextLesson].name:"";onClicked:app.advanceLab()
    }
    Para {text:lesson.teaching&&app.study.open?app.study.guide.intro:sim.lesson.goal||"";visible:!lesson.complete&&lesson.firstFailure<0}
    Column {
        visible:!!app.study.survey
        width:parent.width;spacing:4
        Repeater {
            model:app.study.survey?.meters?.length||0
            delegate:Para {
                required property int index
                readonly property var meter:lesson.app.study.survey?.meters?.[index]
                objectName:"lessonSignal"+index
                width:parent.width;small:true;strong:true
                color:meter?.intact?Theme.accent:Theme.amber
                text:Steps.waveLine(sim.practiceId,meter)
            }
        }
        Btn {
            objectName:"lessonEcho";visible:sim.practiceId===46
            compact:true;outline:true;symbol:"pulse";text:"Разбор эха"
            help:"Время прихода путей и замер на разной высоте. Работает и без 3D."
            onClicked:app.study.follow({id:3,action:"waveEcho"},{},-1,false)
        }
    }
    Loader {
        active:app.study.echoOpen&&sim.practiceId===46
        sourceComponent:WaveEcho {network:sim;onClosed:lesson.app.study.echoOpen=false}
        onLoaded:(item as WaveEcho).open()
    }
    Column {
        visible:!lesson.complete&&lesson.firstFailure>=0
        width:parent.width;spacing:7
        Row {
            width:parent.width;spacing:9
            Image {
                id:missingLink;objectName:"missingLinkCat"
                visible:lesson.rules[lesson.firstFailure]?.type==="link"
                source:visible?"qrc:/art/netcat/error.png":""
                width:38;height:38;fillMode:Image.PreserveAspectFit;mipmap:true;Accessible.ignored:true
            }
            Para {
                anchors.verticalCenter:parent.verticalCenter
                width:parent.width-(missingLink.visible?missingLink.width+parent.spacing:0)
                strong:true;color:Theme.amber
                text:"Осталось выполнить   "+(lesson.rules.length-lesson.done)+" из "+lesson.rules.length
            }
        }
        Para {
            text:!parent.visible?"":lesson.repair?.text||lesson.explain(lesson.rules[lesson.firstFailure])||lesson.rules[lesson.firstFailure]?.label||""
            muted:false
        }
        Flow {
          width:parent.width;spacing:5
          Btn {
            objectName:"fixLesson";symbol:"arrow-right";compact:true;primary:true
            text:lesson.repair?.button||"К первому замечанию"
            onClicked:{
                const plan=lesson.repair
                if(plan){app.results=[];app.study.repair(plan)}
                else lesson.showGoal(lesson.firstFailure)
            }
          }
          Btn {objectName:"returnSteps";visible:!!lesson.repair;compact:true;text:"К шагам";onClicked:{app.results=[];app.study.open=true}}
        }
        Rule {}
    }
    Coach {app:lesson.app;visible:lesson.teaching&&!lesson.complete&&!lesson.repair;width:parent.width}
    Rule {visible:lesson.teaching&&!lesson.complete&&!lesson.repair}
    Btn {text:"Как это работает";visible:!!sim.lesson.theory&&(!lesson.teaching||!app.study.open);symbol:lesson.reading?"caret-down":"book-open";compact:true;active:lesson.reading;onClicked:lesson.reading=!lesson.reading}
    Para {text:sim.lesson.theory||"";visible:lesson.reading}
    RowLayout {
        width:parent.width
        Txt {text:app.results.length?"Выполнено условий  "+lesson.done+" из "+lesson.rules.length:
            (lesson.meter.guided?"Пройдено шагов  ":"Выполнено условий  ")+lesson.meter.done+" из "+lesson.meter.count;Layout.fillWidth:true;small:true;muted:true}
        Txt {text:lesson.percent||app.results.length?lesson.percent+"%":"Старт";strong:true;color:lesson.percent===100?Theme.green:Theme.accent}
    }
    Rectangle {width:parent.width;height:5;radius:2;color:Theme.edge;Rectangle {height:5;radius:2;width:parent.width*lesson.percent/100;color:Theme.green;Behavior on width {enabled:Theme.motion;NumberAnimation {duration:255;easing.type:Easing.OutCubic}}}}
    Btn {visible:!lesson.complete;sound:"";text:"Проверить решение";symbol:"check-circle";primary:!app.study.starting||!!sim.lesson.inspected?.length||app.study.index+1===app.study.count;outline:!primary;width:parent.width;onClicked:app.checkLab()}
    Para {
        visible:!lesson.complete&&(!lesson.teaching||lesson.price>0);small:true
        text:lesson.price?(app.results.length?"Оценка  "+app.score+" из 100. ":"")+(lesson.teaching?"Примеры в шагах бесплатны. ":"")+"Подсказка с отметкой −"+lesson.price+" снижает оценку при открытии. Повторный просмотр бесплатный.":"Все подсказки бесплатны. За выполнение всех условий вы получите три звезды."
    }
    Column {
        visible:lesson.complete;width:parent.width;spacing:9
        Para {color:Theme.green;strong:true;text:"Задание выполнено  ·  "+app.score+" из 100"}
        Para {small:true;text:lesson.best.score>app.score?"Лучший результат сохранён. У вас "+lesson.best.score+" из 100.":sim.practiceId?(app.nextLesson?"Решение сохранено в разделе «Выполненные».":"Все работы курса пройдены."):"Оценка сохранена на этом компьютере. Сохраните файл с решением отдельно."}
        Btn {visible:sim.practiceId===26;width:parent.width;symbol:"play-circle";text:"Повторить опыт";objectName:"storyAgain";onClicked:app.openModal("letter")}
        Btn {width:parent.width;primary:true;objectName:"nextLesson";text:app.nextLesson?"Следующая работа":"Открыть практикум";symbol:"arrow-right";help:app.nextLesson?sim.library[app.nextLesson].name:"";onClicked:app.advanceLab()}
    }
    Quiz {visible:lesson.teaching;app:lesson.app;width:parent.width}
    Para {visible:lesson.teaching&&!lesson.complete&&!lesson.price;small:true;text:"Подсказки бесплатны. Выполните все условия любым рабочим способом и получите три звезды."}
    function showGoal(i){let goal=goals.itemAt(i);if(goal)goal.reveal(true)}
    Repeater {
        // Keep delegates alive across status refreshes and the press/release
        // pair. Reading the latest rule by index preserves updated link data.
        id:goals;model:lesson.rules.length
        delegate:Column {
            id:goal
            required property int index
            readonly property var modelData:lesson.rules[index]||({})
            readonly property var actions:Guidance.links(modelData,sim.practiceId,n=>sim.info(n),sim.devices)
            // Restore a followed hint once, in the same event-loop turn as
            // layout. A delayed scroll can move a button under a new press.
            function reveal(explicit=false){
                if(!visible||app.pane!=="lab"||(!explicit&&app.study.rememberGoal!==index))return
                app.study.rememberGoal=-1
                if(showHint){hintLinks.forceLayout();hintBody.forceLayout()}
                goal.forceLayout()
                lesson.forceLayout()
                app.revealGoal(goal)
            }
            Component.onCompleted:if(app.study.rememberGoal===index)Qt.callLater(reveal)
            readonly property bool revealed:lesson.used.includes(index)
            readonly property bool showHint:lesson.tip===index
            readonly property bool failed:app.results.length>0&&!app.results[index]
            width:parent.width;spacing:6
            RowLayout {
                width:parent.width
                Rectangle {
                    Layout.preferredWidth:26;Layout.preferredHeight:26;radius:4;color:app.results[goal.index]?Theme.success:Theme.desk
                    Txt {anchors.centerIn:parent;strong:true;text:goal.index+1;color:app.results[goal.index]?Theme.green:Theme.sub}
                    Layout.alignment:Qt.AlignTop
                }
                Para {text:Guidance.titleFor(goal.modelData,sim.practiceId,n=>sim.info(n));muted:false;strong:true;Layout.fillWidth:true}
                Glyph {symbol:app.results.length?(app.results[goal.index]?"check-circle":"warning"):"";ink:app.results[goal.index]?Theme.green:Theme.amber}
            }
            Para {visible:goal.failed&&!!text;color:Theme.amber;text:goal.failed?lesson.explain(goal.modelData):""}
            Flow {
                width:parent.width;spacing:2
                LessonLink {
                    objectName:"rule"+goal.index
                    visible:!goal.showHint&&!!goal.actions.length
                    caption:goal.actions[0]?.title||"Открыть"
                    symbol:"arrow-up-right"
                    onClicked:app.study.follow(goal.actions[0],goal.modelData,goal.index,false)
                }
                Btn {
                    objectName:"hint"+goal.index
                    help:lesson.price&&!goal.revealed&&!lesson.complete?"Открытие подсказки снизит оценку на "+lesson.price+" б. и одну звезду.":Guidance.hintFor(goal.modelData,sim.practiceId,n=>sim.info(n))||""
                    text:(goal.showHint?"Свернуть":"Подсказка")+(lesson.price&&!goal.revealed&&!lesson.complete?"  −"+lesson.price:"");symbol:"lightbulb";compact:true;visible:!!goal.modelData.hint;active:goal.showHint
                    onClicked:{
                        let i=goal.index
                        if(lesson.tip===i){app.study.tip=-1;app.study.rememberGoal=-1;return}
                        if(lesson.complete||goal.revealed||sim.revealHint(i)){
                            app.study.tip=i;app.study.rememberGoal=i;Qt.callLater(goal.reveal)
                        }
                    }
                }
            }
            Rectangle {
                visible:goal.showHint;width:parent.width;height:hintBody.height+20;color:Theme.desk;radius:5
                Column {
                    id:hintBody;x:10;y:9;width:parent.width-20;spacing:9
                    Para {
                        id:hintText;readOnly:true;selectByMouse:true;wrapMode:TextEdit.Wrap
                        text:goal.showHint?Guidance.hintFor(goal.modelData,sim.practiceId,n=>sim.info(n))||"":"";textFormat:TextEdit.PlainText
                        font.family:text.includes("\n")?Theme.mono:Theme.family;font.pixelSize:13
                        color:Theme.ink;selectionColor:Theme.action;selectedTextColor:"white"
                    }
                    Flow {
                        id:hintLinks;width:parent.width;spacing:3
                        Repeater {
                            model:goal.showHint?goal.actions.length:0
                            delegate:LessonLink {
                                required property int index
                                readonly property var modelData:goal.actions[index]||({})
                                objectName:"hintLink"+goal.index+"-"+index
                                caption:modelData.title||"Открыть"
                                active:index===0;alignLeft:true
                                symbol:modelData.command?"terminal-window":modelData.action==="probe"?"pulse":"arrow-up-right"
                                detail:modelData.command?"Подставить в терминал  ·  "+modelData.command:modelData.note||""
                                onClicked:app.study.follow(modelData,goal.modelData,goal.index,true)
                            }
                        }
                    }
                }
            }
            Rule {}
        }
    }
    Para {visible:sim.practiceId>0&&!sim.path&&sim.dirty&&!lesson.complete;text:"Черновик сохранится на этом компьютере.";small:true}
    Btn {width:parent.width;outline:true;text:"Другие работы";symbol:"graduation-cap";onClicked:app.openModal("library")}
    Btn {width:parent.width;text:lesson.best.complete?"Новая попытка":"Начать заново";symbol:"arrow-counter-clockwise";onClicked:app.loadExample(-2)}
    Btn {visible:!lesson.teaching;width:parent.width;text:"Сохранить задание для ученика";symbol:"export";compact:true;onClicked:app.saveAs("task");help:"Сохранить исходную схему и условия без решения и открытых подсказок"}
}

