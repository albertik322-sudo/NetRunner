pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Column {
    id:sheet
    objectName:"examPanel"
    required property var app
    readonly property var brief:sim.lesson
    readonly property var rules:brief.rules||[]
    readonly property bool marked:rules.length===5&&app.results.length===rules.length
    readonly property int earned:marked?app.results.filter(ok=>ok).length:0
    readonly property bool passed:earned===5
    spacing:12

    RowLayout {
        width:parent.width
        Txt {text:sim.title;font.pixelSize:17;strong:true;Layout.fillWidth:true;wrapMode:Text.Wrap}
        Txt {text:"≈ "+(sheet.brief.minutes||0)+" мин";muted:true;small:true}
    }
    Txt {width:parent.width;text:sheet.brief.goal||"";wrapMode:Text.Wrap;lineHeight:1.12}
    RowLayout {
        width:parent.width;spacing:10
        Stars {
            objectName:"examStars";maximum:5;value:sheet.earned;size:20;animate:true
            description:"За каждое выполненное условие начисляется одна звезда. Можно сдавать повторно."
        }
        Txt {
            objectName:"examMark"
            text:sheet.passed?"Экзамен сдан":sheet.marked?sheet.earned+" из 5 · "+(sheet.earned*20)+"%":"Без подсказок"
            small:true;strong:true;Layout.fillWidth:true;horizontalAlignment:Text.AlignRight;wrapMode:Text.Wrap
            color:sheet.passed?Theme.green:Theme.sub
        }
    }
    Btn {
        objectName:"submitExam";width:parent.width;height:39;primary:true;sound:""
        text:sheet.passed?"К практикуму":sheet.marked?"Сдать повторно":"Сдать экзамен"
        symbol:sheet.passed?"graduation-cap":"check-circle"
        onClicked:sheet.passed?sheet.app.openModal("library"):sheet.app.checkLab()
    }
    Txt {
        small:true;muted:true;width:parent.width;wrapMode:Text.Wrap
        text:sheet.marked?(sheet.passed?"Все пять условий выполнены.":"Можно исправить схему и сдать ещё раз. Лучший результат сохранится.")
                         :"Каждое условие даёт одну звезду. Оценка появится после сдачи. Время не ограничено."
    }
    Rule {}
    Repeater {
        model:sheet.rules
        delegate:RowLayout {
            id:row
            required property var modelData
            required property int index
            objectName:"examRow"+index
            readonly property bool met:sheet.marked&&!!sheet.app.results[index]
            width:sheet.width;spacing:11
            Item {
                Layout.preferredHeight:20;Layout.preferredWidth:20;Layout.alignment:Qt.AlignTop
                Txt {anchors.centerIn:parent;visible:!sheet.marked;color:Theme.sub;mono:true;small:true;text:"0"+(row.index+1)}
                Glyph {
                    anchors.centerIn:parent;visible:sheet.marked;size:19
                    symbol:row.met?"check-circle":"x";ink:row.met?Theme.green:Theme.red
                }
            }
            Column {
                Layout.fillWidth:true;spacing:3
                Txt {
                    width:parent.width;wrapMode:Text.Wrap;strong:true;text:row.modelData.title
                    Accessible.name:text+(sheet.marked?(row.met?", выполнено":", не выполнено"):"")
                }
                Txt {width:parent.width;wrapMode:Text.Wrap;muted:true;text:row.modelData.label;lineHeight:1.09}
            }
        }
    }
    Rule {}
    Btn {
        objectName:"leaveExam";width:parent.width;symbol:"arrow-left";text:"Выйти из экзамена"
        help:"Вернуться к свободной схеме. Черновик останется в практикуме."
        onClicked:sheet.app.loadExample(-1)
    }
    Btn {
        objectName:"restartExam";width:parent.width;text:"Начать заново";symbol:"arrow-counter-clockwise"
        onClicked:sheet.app.loadExample(-2)
    }
}
