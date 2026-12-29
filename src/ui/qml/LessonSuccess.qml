import QtQuick
import QtQuick.Layouts

Column {
    id:finish;objectName:"lessonSuccess"
    required property var app
    readonly property bool courseEnd:!!sim.practiceId&&total>0&&finished===total
    readonly property int points:app.award.stars||0
    readonly property string nextTitle:app.nextLesson?sim.library[app.nextLesson].name:""
    readonly property int finished:app.track.filter(t=>t.id&&app.progress[t.id]?.complete).length
    readonly property int total:app.track.filter(t=>t.id).length
    spacing:14

    Item {
        width:parent.width;height:156
        Stars {
            id:stars;objectName:"successStars"
            anchors.horizontalCenter:parent.horizontalCenter
            y:12;size:52;value:finish.points
            animate:true;celebrate:true
        }
        Image {
            objectName:"successCat"
            anchors.horizontalCenter:parent.horizontalCenter;anchors.bottom:parent.bottom
            width:84;height:84;fillMode:Image.PreserveAspectFit;mipmap:true
            source:finish.courseEnd?"qrc:/art/netcat/actions/trophy.png":"qrc:/art/netcat/success.png"
            Accessible.ignored:true
            // Settle during the first half of the existing star sweep.
            readonly property real reveal:Theme.motion&&finish.points>0?Math.min(1,2*stars.drawn/finish.points):1
            scale:1-.14*(1-reveal)*(1-reveal)
            opacity:.6+.4*reveal
        }
    }
    Column {
        width:parent.width;spacing:6
        Txt {
            width:parent.width;horizontalAlignment:Text.AlignHCenter
            font.pixelSize:25;font.weight:Font.Bold
            text:finish.courseEnd?"Курс пройден!":finish.points===3?"Отличная работа!":"Работа выполнена"
        }
        Txt {
            width:parent.width;horizontalAlignment:Text.AlignHCenter
            text:sim.title+"   ·   "+app.score+" из 100"
            maximumLineCount:2;wrapMode:Text.Wrap;elide:Text.ElideRight
            font.pixelSize:15;strong:true;color:Theme.green
        }
        Txt {
            width:parent.width;horizontalAlignment:Text.AlignHCenter;wrapMode:Text.Wrap;muted:true
            text:!sim.practiceId?"Оценка сохранена. Схему можно сохранить в отдельный файл.":finish.courseEnd?
                "Выполнены все работы. Их можно открыть в практикуме.":
                "Выполнено "+finish.finished+" из "+finish.total+". Решение сохранено."
        }
        Txt {
            visible:finish.points<3
            width:parent.width;horizontalAlignment:Text.AlignHCenter;wrapMode:Text.Wrap;muted:true
            text:"В этой попытке вы использовали платные подсказки."
        }
    }
    Item {width:parent.width;height:4}
    Rule {}
    Txt {
        visible:!!app.nextLesson
        width:parent.width;horizontalAlignment:Text.AlignHCenter;elide:Text.ElideRight
        text:"Дальше — "+finish.nextTitle;strong:true
    }
    Row {
        anchors.horizontalCenter:parent.horizontalCenter
        spacing:12
        Btn {
            id:forward
            objectName:"successNext"
            text:app.nextLesson?"Следующая работа":finish.courseEnd?"Итоги курса":"Открыть практикум"
            symbol:app.nextLesson?"arrow-right":"graduation-cap"
            sound:"page";primary:true
            width:Math.max(203,implicitWidth+20);height:46
            help:finish.nextTitle;focus:true
            onClicked:app.advanceLab()
            Keys.onReturnPressed:click()
            Keys.onEnterPressed:click()
        }
        Btn {
            objectName:"successStay"
            text:"Дайте кое-что проверить";compact:true;outline:true;height:36
            anchors.verticalCenter:parent.verticalCenter
            help:"Остаться на этой схеме. Лучшее решение и звёзды сохранятся."
            onClicked:app.closeModal()
            Keys.onReturnPressed:click()
            Keys.onEnterPressed:click()
        }
    }
    Item {width:parent.width;height:1}
    Component.onCompleted:forward.forceActiveFocus()
}
