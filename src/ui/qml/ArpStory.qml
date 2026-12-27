import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id:story
    required property var app
    objectName:"arpStory"
    readonly property bool live:sim.practiceId===26
    property int page:0
    property bool missed:false
    property bool details:false
    property string problem:""
    property var trace:({})
    property var repeatTrace:({})
    readonly property bool example:page<3
    readonly property bool last:page===7
    readonly property bool small:height<540
    readonly property var frame:((trace.frames||[])[page-3])||({})
    readonly property string first:trace.sender||"ПК1"
    readonly property string second:trace.peer||"ПК2"
    readonly property string ip:trace.ip||""
    readonly property string mac:trace.mac||""
    readonly property bool waiting:page===1
    readonly property bool forward:frame.forward===true
    readonly property color ink:page===3||page===4?Theme.amber:Theme.green
    readonly property bool answeredAgain:(repeatTrace.frames||[]).length===2
    readonly property var captions:[
        "Как передать Лене записку?",
        "Лена ответила. Куда положить записку?",
        "Вы узнали, куда доставить записку",
        "«У кого адрес "+ip+"?»",
        "«Это я! Вот адрес моей сетевой карты»",
        "«Ты на связи?»",
        "«Да, я здесь!»",
        answeredAgain?"Второй раз искать адрес не пришлось":"Компьютер снова уточнил адрес"
    ]
    readonly property var copy:[
        "У каждого в классе есть ящик для записок. Вы знаете имя Лены, но не знаете номер её ящика. Спросите весь класс, какой ящик у Лены.",
        "Вопрос услышали все. Лена откликнулась и сказала, что у неё второй ящик. Теперь можно передать записку лично ей.",
        "На компьютере вы указываете IP получателя. В нашем примере это как имя Лены. Для доставки по кабелю нужен MAC — адрес сетевой карты. Он играет роль номера ящика.",
        first+" знает IP соседа. Чтобы отправить ему сообщение по кабелю, нужен ещё один адрес — MAC. Поэтому "+first+" спрашивает всех рядом. Такой вопрос называется запросом ARP.",
        second+" узнал свой IP и ответил лично "+first+". Это ответ ARP. "+first+" на время запоминает, какой MAC соответствует этому IP. Цифры заучивать не нужно.",
        "Адрес найден. Теперь "+first+" отправляет проверку связи прямо на "+second+". Команда ping использует для этого сообщение ICMP.",
        second+" ответил. Связь есть в обе стороны. Если сразу отправить ещё один ping, понадобится ли снова спрашивать адрес? Проверьте.",
        answeredAgain?"Сначала ARP помог узнать адрес, затем ping проверил связь. Во второй раз "+first+" ещё помнил ответ. Такая временная память называется кэшем ARP.":"Запись уже устарела. Поэтому перед проверкой связи компьютер ещё раз спросил адрес. Попробуйте повторить опыт без долгой паузы."
    ]
    readonly property var notes:[
        "Записка для Лены",
        missed?"Лена назвала второй ящик. Нажмите «Ящик 2».":"Нажмите на ящик, который назвала Лена.",
        "Лена → ящик 2. Вторую записку можно сразу положить туда же.",
        "ARP помогает узнать адрес для доставки.",
        first+" запомнил пару адресов",
        "ICMP помогает проверить связь.",
        "Ответ вернулся к отправителю.",
        "Числа показывают, сколько сообщений прошло по кабелю."
    ]
    readonly property var actions:["Спросить всех","","Запустить ping","Показать ответ","Дальше","Посмотреть ответ","Повторить ping",live?"Проверить решение":"Готово"]
    function choose(number){
        if(!waiting)return
        missed=number!==2
        if(!missed){uiAudio.play("select");go(2)}
        else uiAudio.play("tap")
    }
    function go(value){
        details=false;missed=false;problem=""
        page=Math.min(7,Math.max(0,value))
        if(live&&frame.serial){app.learning.earned(0);sim.inspectPacket(frame.serial)}
        if(page===1)Qt.callLater(()=>{let box=boxes.itemAt(0);if(box)box.forceActiveFocus()})
        else next.forceActiveFocus()
        if(Theme.motion){
            if(page===2)dropIn.restart()
            else if(!example&&!last)send.restart()
        }
    }
    function exchange(again){
        let t
        if(live){
            app.stream=false
            t=sim.arpPractice(again)
        }else{
            let sample=sim.arpWalk(false)
            t={ip:sample.destination,source:"10.0.0.10",mac:sample.mac,
                frames:(sample.frames||[]).filter(f=>f.attempt===(again?2:1))}
        }
        let kinds=(t.frames||[]).map(f=>f.kind).join(" ")
        if(kinds!=="ask reply ping pong"&&!(again&&kinds==="ping pong")){
            problem=t.error||"Проверка ещё не завершена. Повторите её или вернитесь к схеме."
            return false
        }
        if(again)repeatTrace=t
        else trace=t
        return true
    }
    function advance(){
        if(details){details=false;next.forceActiveFocus();return}
        if(waiting)return
        if(page===2&&!exchange(false))return
        if(page===6&&!exchange(true))return
        if(last){
            let owner=app,grade=live
            owner.closeModal()
            if(grade)owner.checkLab()
            return
        }
        go(page+1)
    }
    function startAt(step){
        if(step>=3&&!exchange(false))return
        if(step===7&&!exchange(true))return
        go(step)
    }
    function openDetails(){
        if(!frame.serial||!sim.hop(frame.serial).serial)return
        app.packet=frame.serial
        details=true
    }
    Component.onCompleted:next.forceActiveFocus()
    Keys.onLeftPressed:event=>{if(!details&&page)go(page-1);else event.accepted=false}
    Keys.onRightPressed:event=>{if(!details&&!waiting&&!last)advance();else event.accepted=false}

    ColumnLayout {
        anchors.fill:parent
        spacing:story.small?9:14
        visible:!story.details
        RowLayout{
            Layout.fillWidth:true
            Txt {
                strong:true;color:story.example?Theme.sub:story.ink
                text:story.example?"Пример из жизни":story.last?"Сравнение двух проверок":(story.live?"Ваша схема":"Пример сети")+"   ·   "+(story.page<5?"Поиск адреса":"Проверка связи")
            }
            Item {Layout.fillWidth:true}
            Stars {visible:story.live;value:app.learning.fill;animate:true;size:20;description:app.learning.tip}
            Txt {text:(story.page+1)+" из 8";muted:true;mono:true}
        }
        Txt {text:story.captions[story.page];strong:true;Layout.fillWidth:true;font.pixelSize:story.small?21:24;wrapMode:Text.Wrap}
        Para {Layout.fillWidth:true;Layout.minimumHeight:story.small?62:68;muted:false;font.pixelSize:16;text:story.copy[story.page]}
        Rectangle {
            Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:154
            radius:7;color:Theme.desk
            RowLayout {
                anchors.fill:parent;anchors.leftMargin:24;anchors.rightMargin:24;spacing:16
                visible:story.example
                Column {
                    Layout.preferredWidth:161;spacing:9
                    Glyph {
                        size:42;anchors.horizontalCenter:parent.horizontalCenter
                        ink:story.page===2?Theme.green:Theme.device("router")
                        symbol:story.waiting?"megaphone-simple":story.page===2?"check-circle":"envelope-simple"
                    }
                    Txt {width:parent.width;horizontalAlignment:Text.AlignHCenter;strong:true;font.pixelSize:16;text:story.waiting?"«Лена, где твой\nящик?»":story.page===2?"Доставлено":"Для Лены"}
                }
                Glyph {symbol:"arrow-right";ink:Theme.sub;size:25}
                Repeater {
                    id:boxes
                    model:3
                    delegate:AbstractButton {
                        id:box
                        required property int index
                        readonly property bool correct:story.page>0&&index===1
                        objectName:"letterBox"+(index+1)
                        Layout.fillWidth:true;Layout.preferredWidth:140
                        Layout.preferredHeight:Math.min(168,parent.height-28)
                        enabled:story.waiting
                        hoverEnabled:true
                        Accessible.name:"Ящик "+(index+1)
                        Accessible.description:story.waiting?"Нажмите, чтобы оставить записку в этом ящике.":""
                        background:Rectangle{
                            radius:6;color:box.correct?Theme.success:box.hovered?Theme.hover:Theme.paper
                            border.width:box.visualFocus?2:1
                            border.color:box.visualFocus?Theme.accent:box.correct?Theme.green:Theme.edge
                        }
                        contentItem:Column {
                            topPadding:Math.max(3,(height-102)/2);spacing:5
                            Txt {
                                width:parent.width;horizontalAlignment:Text.AlignHCenter
                                text:box.correct?(story.page===2?"Лена":"«Это мой!»"):" "
                                color:Theme.green;strong:true
                            }
                            Glyph {size:42;ink:box.correct?Theme.green:Theme.device("pc");symbol:"mailbox";anchors.horizontalCenter:parent.horizontalCenter}
                            Txt {text:"Ящик "+(box.index+1);width:parent.width;horizontalAlignment:Text.AlignHCenter;strong:true;font.pixelSize:16}
                        }
                        onClicked:story.choose(index+1)
                        Keys.onEnterPressed:click()
                        Keys.onReturnPressed:click()
                        HoverHandler {enabled:story.waiting;cursorShape:Qt.PointingHandCursor}
                    }
                }
            }
            Glyph {
                id:letter;visible:story.page===2;size:25;symbol:"envelope-simple";ink:Theme.green
                property real phase:1
                x:32+phase*(parent.width*.616-32);y:parent.height/2-12-52*Math.sin(phase*Math.PI)
                opacity:1-Math.max(0,(phase-.74)/.26)
                NumberAnimation {id:dropIn;target:letter;property:"phase";from:0;to:1;duration:570;easing.type:Easing.InOutSine}
            }
            RowLayout {
                anchors.fill:parent;anchors.margins:18;spacing:5
                visible:!story.example&&!story.last
                Repeater {
                    model:3
                    delegate:Item {
                        required property int index
                        Layout.fillWidth:true;Layout.fillHeight:true;Layout.preferredWidth:index===1?260:200
                        Column {
                            width:parent.width;anchors.verticalCenter:parent.verticalCenter;spacing:5;visible:parent.index!==1
                            Glyph {symbol:"desktop";ink:Theme.device("pc");size:37;anchors.horizontalCenter:parent.horizontalCenter}
                            Txt {text:parent.parent.index===0?story.first:story.second;strong:true;horizontalAlignment:Text.AlignHCenter;width:parent.width;elide:Text.ElideRight}
                            Txt {text:parent.parent.index===0?story.trace.source||"":story.ip;mono:true;anchors.horizontalCenter:parent.horizontalCenter;font.pixelSize:16}
                        }
                    }
                }
            }
            Item {
                id:wire
                anchors.centerIn:parent;width:parent.width*.406;height:120
                visible:!story.example&&!story.last
                property real phase:.5
                NumberAnimation {id:send;target:wire;property:"phase";from:0;to:1;duration:850;easing.type:Easing.InOutSine}
                Rectangle {width:parent.width-12;height:2;color:story.ink;opacity:.5;anchors.centerIn:parent}
                Glyph {symbol:story.forward?"arrow-right":"arrow-left";size:21;ink:story.ink;x:story.forward?parent.width-width:0;anchors.verticalCenter:parent.verticalCenter}
                Rectangle {
                    width:35;height:25;radius:4;color:story.ink;anchors.verticalCenter:parent.verticalCenter
                    x:Math.round(20+(parent.width-width-40)*(!Theme.motion ? 0.5 :story.forward?wire.phase:1-wire.phase))
                    Glyph {symbol:"envelope-simple";ink:Theme.dark?Theme.desk:"white";size:19;anchors.centerIn:parent}
                }
                Txt {anchors.horizontalCenter:parent.horizontalCenter;y:10;text:["Запрос ARP","Ответ ARP","Запрос ICMP","Ответ ICMP"][story.page-3]||"";strong:true;font.pixelSize:16;color:story.ink}
                Txt {anchors.horizontalCenter:parent.horizontalCenter;y:84;text:story.page===3?"Всем соседям":story.page===5?"Только "+story.second:"Только "+story.first;muted:true;elide:Text.ElideRight;width:parent.width;horizontalAlignment:Text.AlignHCenter}
            }
            ColumnLayout {
                anchors.fill:parent;anchors.leftMargin:20;anchors.rightMargin:20;spacing:7
                visible:story.last
                Repeater {
                    model:[story.trace.frames||[],story.repeatTrace.frames||[]]
                    delegate:RowLayout {
                        id:round
                        required property int index
                        required property var modelData
                        Layout.fillWidth:true;Layout.fillHeight:true;spacing:6
                        Txt {text:round.index?"Второй ping":"Первый ping";strong:true;Layout.preferredWidth:116}
                        Txt {
                            visible:round.index===1&&story.answeredAgain
                            Layout.preferredWidth:141*2+6
                            text:"Адрес уже известен";muted:true
                            horizontalAlignment:Text.AlignHCenter
                        }
                        Repeater {
                            model:round.modelData
                            delegate:Rectangle {
                                required property var modelData
                                readonly property bool address:modelData.kind==="ask"||modelData.kind==="reply"
                                Layout.preferredWidth:141
                                Layout.preferredHeight:44;radius:4;color:address?Theme.paper:Theme.success
                                Txt {anchors.centerIn:parent;text:({"ask":"ARP · вопрос","reply":"ARP · ответ","ping":"ICMP · вопрос","pong":"ICMP · ответ"})[parent.modelData.kind]||"";strong:true;color:parent.address?Theme.amber:Theme.green}
                            }
                        }
                        Item {Layout.fillWidth:true}
                        Txt {text:String(round.modelData.length);strong:true;font.pixelSize:21;Layout.preferredWidth:30}
                    }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth:true;Layout.minimumHeight:64;spacing:5
            Para {text:story.problem||story.notes[story.page];color:story.problem||story.missed?Theme.amber:Theme.ink;strong:true;Layout.fillWidth:true;font.pixelSize:15}
            Txt {
                visible:!story.problem&&story.page===4
                text:story.ip+"   →   "+story.mac;mono:true;color:Theme.green;font.pixelSize:16
            }
            Para {
                visible:!story.problem&&story.page===2
                text:story.live?"Для первого ping ПК1 забудет только адрес ПК2. Схема и журнал сохранятся.":"Это отдельный опыт. Схема и журнал останутся без изменений."
                Layout.fillWidth:true
            }
        }
        Rule {Layout.fillWidth:true}
        RowLayout {
            Layout.fillWidth:true;spacing:8
            Btn {symbol:"arrow-left";text:"Назад";objectName:"storyBack";enabled:story.page>0;onClicked:story.go(story.page-1)}
            Btn {visible:story.live&&!!story.frame.serial;text:"Кадр № "+(story.frame.serial||"");symbol:"stack";objectName:"storyDetail";help:"Подробный разбор записи из журнала. К опыту можно вернуться.";onClicked:story.openDetails()}
            Item {Layout.fillWidth:true}
            Btn {
                visible:story.last||!!story.problem;symbol:"arrow-counter-clockwise"
                text:story.problem?"К схеме":"Сначала";onClicked:story.problem?story.app.closeModal():story.go(0)
            }
            Btn {
                id:next;objectName:"storyNext";visible:!story.waiting
                text:story.problem?"Повторить":story.actions[story.page]
                symbol:story.page===0?"megaphone-simple":story.last?"check":"arrow-right";primary:true
                onClicked:story.advance()
                Keys.onReturnPressed:click()
                Keys.onEnterPressed:click()
            }
        }
    }
    ColumnLayout {
        anchors.fill:parent;spacing:8;visible:story.details
        Btn {symbol:"arrow-left";text:"Вернуться к опыту";outline:true;objectName:"storyReturn";onClicked:story.advance()}
        Loader {active:story.details;Layout.fillWidth:true;Layout.fillHeight:true;sourceComponent:Component{PacketView{app:story.app}}}
    }
}
