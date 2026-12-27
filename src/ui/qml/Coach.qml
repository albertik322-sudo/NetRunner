import QtQuick
import QtQuick.Layouts
Column {
    id:coach
    required property var app
    readonly property var tutor:app.study
    readonly property var step:tutor.step
    readonly property bool last:tutor.index===tutor.count-1
    readonly property bool letters:sim.practiceId===26
    readonly property bool manual:tutor.arpManual
    spacing:9
    Btn {
        visible:coach.letters;width:parent.width;primary:true;objectName:"storyStart"
        text:"Открыть опыт";symbol:"play-circle"
        help:"Пример с запиской и два настоящих ping. Команды вводить не нужно."
        onClicked:app.openModal("letter")
    }
    Btn {
        visible:coach.letters;compact:true;objectName:"storyManual";symbol:coach.manual?"caret-down":"caret-right"
        text:"Пройти вручную";onClicked:{coach.tutor.arpManual=!coach.manual;coach.tutor.open=true}
    }
    RowLayout{
        visible:!coach.letters||coach.manual
        width:parent.width
        Btn {compact:true;text:coach.tutor.open?"По шагам":"Показать шаги";symbol:coach.tutor.open?"caret-down":"caret-right";onClicked:coach.tutor.open=!coach.tutor.open}
        Item {Layout.fillWidth:true}
        Txt {text:(coach.tutor.index+1)+" из "+coach.tutor.count;mono:true;small:true;muted:true}
        Btn {compact:true;symbol:"caret-left";enabled:coach.tutor.index>0;help:"Предыдущий шаг";onClicked:coach.tutor.visit(coach.tutor.index-1)}
        Btn {compact:true;symbol:"caret-right";enabled:!coach.last;help:"Следующий шаг";onClicked:coach.tutor.visit(coach.tutor.index+1)}
    }
    Column{
        width:parent.width;spacing:9
        visible:coach.tutor.open&&(!coach.letters||coach.manual)
        RowLayout {
            width:parent.width;spacing:5
            Para {strong:true;muted:false;text:coach.step.title||"";font.pixelSize:15;Layout.fillWidth:true}
            Btn {
                objectName:"whyStep";compact:true;symbol:"lightbulb";text:"Пример"
                help:coach.step.example||coach.step.tip||""
                visible:!!help;active:coach.tutor.reason;outline:!active
                Accessible.name:"Показать пример для этого шага"
                onClicked:coach.tutor.reason=!coach.tutor.reason
            }
        }
        Para {text:coach.step.body||"";muted:false}
        Para {
            id:verdict;objectName:"stepStatus";visible:!!text
            text:coach.tutor.feedback?.text||"";strong:true;font.pixelSize:13
            color:coach.tutor.feedback?.ok?Theme.green:coach.tutor.feedback?.waiting?Theme.sub:Theme.amber
        }
        Btn {
            objectName:"lessonDhcpFix";visible:!!coach.tutor.feedback?.button
            compact:true;outline:true;symbol:"arrow-up-right";text:coach.tutor.feedback?.button||""
            onClicked:coach.tutor.fixDhcp()
        }
        RowLayout{
            width:parent.width;spacing:6
            Btn {
                text:app.sourceId===coach.step.id&&coach.step.action==="cable"&&app.tool==="cable"?"Отменить кабель":coach.step.button||""
                symbol:coach.step.action==="cable"?"plugs-connected":"arrow-up-right";outline:true
                primary:!!coach.step.tip&&!coach.tutor.feedback?.ok
                compact:app.compact||coach.width<345;Layout.fillWidth:true;objectName:"coachAction"
                onClicked:coach.tutor.act()
            }
            Btn {
                visible:!coach.last;compact:app.compact;objectName:"coachNext"
                primary:!!coach.tutor.feedback?.ok
                text:"Дальше";sound:"page";symbol:"arrow-right";onClicked:coach.tutor.visit(coach.tutor.index+1)
            }
        }
        Para {
            visible:coach.tutor.reason;objectName:"stepTip";muted:false;selectByMouse:true
            text:[coach.step.example,coach.step.tip].filter(Boolean).join("\n\n")
        }
        Para {small:true;visible:sim.practiceId===1&&coach.tutor.index===0;text:"Наведите на подчёркнутое слово, например «порт», чтобы узнать его значение."}
        Btn {
            visible:sim.practiceId===26||sim.practiceId===1||sim.practiceId===27
            objectName:"walkLink";symbol:"play-circle";text:coach.letters?"Подробно по кадрам":"Как работает ARP";compact:true;active:coach.letters
            help:"Два опыта по шагам. Ваша схема и журнал останутся без изменений."
            onClicked:app.openModal(sim.practiceId===1?"letter":"arp")
        }
    }
}
