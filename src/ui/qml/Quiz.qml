import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
Column {
    id:q
    required property var app
    readonly property var tutor:app.study
    readonly property var task:tutor.guide||({})
    readonly property bool correct:tutor.answer===task.right
    readonly property bool shown:tutor.quiz||!!app.award.complete
    spacing:9
    Btn {text:"Вопрос для себя";symbol:"question";compact:true;active:q.shown;visible:!app.award.complete;onClicked:q.tutor.quiz=!q.tutor.quiz}
    Column {
        visible:q.shown;width:parent.width;spacing:7
        RowLayout {
            visible:!!app.award.complete
            width:parent.width
            Glyph {symbol:"question";ink:Theme.green}
            Txt {text:"Вопрос для себя";strong:true;muted:true;Layout.fillWidth:true}
        }
        Para {text:q.task.question||"";strong:true;muted:false;font.pixelSize:14}
        Repeater {
            model:q.shown?q.task.answers||[]:[]
            delegate:AnswerRow {
                width:q.width;chosen:q.tutor.answer===index;correct:q.correct
                onPicked:number=>{uiAudio.play("select");q.tutor.answer=number}
            }
        }
        Para {
            text:q.tutor.answer<0?"Проверьте своё понимание. Ответ не влияет на звёзды.":(q.correct?"Верно. ":"Подумайте ещё раз. ")+(q.task.why||"")
            color:q.tutor.answer<0?Theme.sub:q.correct?Theme.green:Theme.amber
        }
    }
}
