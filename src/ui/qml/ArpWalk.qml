import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id:walk
    required property var app
    objectName:"arpWalk"
    spacing:height<550?8:13
    focus:true
    property int step:0
    property bool remote:false
    readonly property var experiment:sim.arpWalk(remote)
    readonly property var frames:experiment.frames||[]
    readonly property var frame:frames[step]||({})
    readonly property bool ask:frame.kind==="ask"
    readonly property bool reply:frame.kind==="reply"
    readonly property bool ping:frame.kind==="ping"
    readonly property bool end:step===frames.length-1
    readonly property string neighbor:remote?"Шлюз":"ПК2"
    readonly property string first:experiment.neighbor||""
    readonly property string mac:experiment.mac||""
    readonly property color ink:ask||reply?Theme.amber:Theme.green
    readonly property string packet:ask?"ARP · вопрос":reply?"ARP · ответ":ping?"ICMP · запрос":"ICMP · ответ"
    function go(next) {
        step=Math.min(Math.max(0,next),frames.length-1)
        if(Theme.motion)flight.restart()
    }
    function mode(value){remote=value;go(0)}
    Keys.onLeftPressed:go(step-1)
    Keys.onRightPressed:go(step+1)
    Component.onCompleted:{forceActiveFocus();go(0)}
    RowLayout{
        Layout.fillWidth:true
        Btn {text:"В одной сети";active:!walk.remote;objectName:"walkLocal";onClicked:walk.mode(false)}
        Btn {text:"Через роутер";active:walk.remote;objectName:"walkRemote";onClicked:walk.mode(true)}
        Item {Layout.fillWidth:true}
        Txt {text:"ping  "+walk.experiment.destination;mono:true;strong:true}
    }
    Para {
        Layout.fillWidth:true;muted:false;font.pixelSize:15
        text:walk.remote?"Сервер в другой сети. Представьте посылку в другой город. На ней адрес получателя, но сначала её нужно вручить местному курьеру. В нашей сети это шлюз.":"Вы знаете имя Лены, но не знаете номер её ящика для записок. Спросите весь класс. Имя здесь похоже на IP, а номер ящика — на MAC."
    }
    Rectangle {
        Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:117;Layout.maximumHeight:168
        radius:7;color:Theme.desk
        RowLayout{
            anchors.fill:parent;anchors.margins:12;spacing:4
            Column {
                Layout.preferredWidth:142;spacing:4
                Glyph {symbol:"desktop";ink:Theme.device("pc");size:36;anchors.horizontalCenter:parent.horizontalCenter}
                Txt {text:"ПК1";strong:true;anchors.horizontalCenter:parent.horizontalCenter}
                Txt {text:"10.0.0.10";mono:true;anchors.horizontalCenter:parent.horizontalCenter}
            }
            Item {
                id:wire
                Layout.fillWidth:true;Layout.fillHeight:true
                property real phase:0.5
                NumberAnimation {id:flight;target:wire;property:"phase";from:0;to:1;duration:1100;running:false;easing.type:Easing.InOutSine}
                Rectangle {height:2;width:parent.width;anchors.verticalCenter:parent.verticalCenter;color:walk.ink;opacity:.5}
                Glyph {symbol:walk.frame.forward?"arrow-right":"arrow-left";ink:walk.ink;size:20;x:walk.frame.forward?parent.width-width:0;anchors.verticalCenter:parent.verticalCenter}
                Rectangle {
                    width:34;height:23;radius:4;color:walk.ink;anchors.verticalCenter:parent.verticalCenter
                    x:Math.round(20+(parent.width-width-40)*(!Theme.motion?0.5:walk.frame.forward?wire.phase:1-wire.phase))
                    Glyph {symbol:"envelope-simple";ink:Theme.dark?Theme.desk:"white";size:19;anchors.centerIn:parent}
                }
                Txt {anchors.horizontalCenter:parent.horizontalCenter;anchors.bottom:parent.verticalCenter;anchors.bottomMargin:20;text:walk.packet;strong:true;color:walk.ink}
                Txt {anchors.horizontalCenter:parent.horizontalCenter;anchors.top:parent.verticalCenter;anchors.topMargin:19;text:walk.ask?"Всем в этой сети":walk.frame.forward?"Получит "+(walk.remote?"шлюз":"ПК2"):"Получит ПК1";muted:true}
            }
            Column {
                Layout.preferredWidth:142;spacing:4
                Glyph {symbol:walk.remote?"arrows-out-cardinal":"desktop";ink:Theme.device(walk.remote?"router":"pc");size:36;anchors.horizontalCenter:parent.horizontalCenter}
                Txt {text:walk.neighbor;strong:true;anchors.horizontalCenter:parent.horizontalCenter}
                Txt {text:walk.first;mono:true;anchors.horizontalCenter:parent.horizontalCenter}
            }
            Rectangle {visible:walk.remote;width:60;height:1;color:Theme.sub}
            Column {
                visible:walk.remote;Layout.preferredWidth:138;spacing:4
                Glyph {symbol:"hard-drives";ink:Theme.device("server");size:36;anchors.horizontalCenter:parent.horizontalCenter}
                Txt {text:"Сервер";strong:true;anchors.horizontalCenter:parent.horizontalCenter}
                Txt {text:walk.experiment.destination;mono:true;anchors.horizontalCenter:parent.horizontalCenter}
            }
        }
    }
    RowLayout {
        Layout.fillWidth:true;spacing:8
        Repeater {
            model:walk.frames
            delegate:Btn {
                required property var modelData
                required property int index
                Layout.fillWidth:true;Layout.preferredWidth:100
                text:(index+1)+"   "+(modelData.kind==="ask"?"Кто?":modelData.kind==="reply"?"Это я":modelData.kind==="ping"?(modelData.attempt===2?"Ещё ping":"ping"):"Ответ")
                active:index===walk.step
                onClicked:walk.go(index)
                objectName:"walkFrame"+index
            }
        }
    }
    Txt {
        text:walk.ask?"«У кого адрес "+walk.first+"?»":walk.reply?"«Это я. Вот адрес моей сетевой карты»":walk.ping?(walk.step===4?"Повторный ping сразу уходит по адресу":"Теперь ПК1 знает, кому передать пакет"):(walk.end?"Второй обмен занял всего два кадра":"Ответ пришёл. Проверим связь ещё раз?")
        strong:true;font.pixelSize:19;Layout.fillWidth:true;wrapMode:Text.Wrap
    }
    Para {
        Layout.fillWidth:true;Layout.minimumHeight:54;muted:false;font.pixelSize:14
        text:walk.ask?"Так работает ARP. ПК1 знает нужный IP, но для передачи по кабелю ему нужен MAC. Вопрос отправляется на особый адрес ff:ff:ff:ff:ff:ff. Его услышат все в этой локальной сети.":walk.reply?walk.neighbor+" узнаёт свой IP и отвечает лично ПК1. Компьютер запоминает пару IP и MAC в таблице на время. Эта таблица называется кэшем ARP.":walk.step===4?"В кэше осталась запись, поэтому ещё один вопрос всем соседям не понадобился. Если запись устареет, ПК1 снова воспользуется ARP.":walk.ping?walk.remote?"Сравните адреса ниже. Получатель IP-пакета — сервер. Кадр на первом кабеле получит шлюз. Он снимет оболочку и передаст пакет дальше в новом кадре.":"Проверка связи идёт с помощью ICMP. ПК1 вкладывает IP-пакет в кадр и пишет на нём MAC, который только что узнал. ПК2 получит этот кадр.":walk.end?"В этом опыте сначала прошли два кадра ARP и два ICMP. Во второй раз понадобились только два ICMP. На своём ПК посмотрите список знакомых соседей командой arp -a.":"На ПК1 пришёл ответ ICMP. Значит, пакет дошёл до цели и вернулся. Теперь повторим ту же проверку и посмотрим, придётся ли снова спрашивать MAC."
    }
    Rule {Layout.fillWidth:true}
    RowLayout {
        Layout.fillWidth:true
        Column {
            Layout.fillWidth:true;spacing:3
            Txt {text:walk.ask?"Искомый IP в ARP":walk.reply?"Кому ответил сосед":"Кому адресован IP-пакет";small:true;muted:true}
            Txt {text:walk.frame.target||"";mono:true}
        }
        Column {
            Layout.fillWidth:true;spacing:3
            Txt {text:"Кому адресован кадр";small:true;muted:true}
            Txt {text:walk.frame.destMac||"";mono:true;color:walk.ink}
        }
        Column {
            Layout.fillWidth:true;spacing:3
            Txt {text:"Кэш ARP на ПК1 после доставки";small:true;muted:true}
            Txt {text:walk.ask?"Пока пусто":walk.first+" → "+walk.mac;mono:true}
        }
    }
    Rule {Layout.fillWidth:true}
    RowLayout {
        Layout.fillWidth:true
        Txt {text:"Кабель ПК1   ·   "+(walk.frame.attempt===1?"Первый":"Второй")+" ping";muted:true;Layout.fillWidth:true}
        Btn {symbol:"arrow-counter-clockwise";text:"Сначала";onClicked:walk.go(0)}
        Btn {symbol:"arrow-left";help:"Предыдущий кадр  ·  ←";enabled:walk.step>0;onClicked:walk.go(walk.step-1)}
        Btn {
            symbol:walk.end?"check":"arrow-right";primary:true
            text:walk.end?"Готово":walk.step===3?"Повторить ping":"Дальше"
            objectName:"walkNext"
            onClicked:if(walk.end)walk.app.closeModal();else walk.go(walk.step+1)
        }
    }
}
