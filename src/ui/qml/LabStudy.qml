pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import "LabIndex.js" as Mini

Column {
    id:study
    objectName:"topicExperiment"
    required property string entry
    required property string life
    // Loader supplies one of the figures registered in LabIndex.js.
    readonly property var currentFigure:demo.item
    readonly property bool solved:!!currentFigure?.solved
    readonly property string objective:currentFigure?.objective||""
    property bool announced:false
    spacing:12

    function restart(){
        announced=false
        demo.source=""
        demo.setSource(Qt.resolvedUrl("Lab"+Mini.labs[entry]+".qml"),{entry:entry})
    }
    Component.onCompleted:restart()
    onSolvedChanged:if(solved&&!announced){announced=true;uiAudio.play("checkpoint")}
    RowLayout {
        width:parent.width;spacing:16
        Txt {text:study.objective;Layout.fillWidth:true;strong:true;font.pixelSize:16;wrapMode:Text.Wrap;lineHeight:1.13}
        Btn {
            objectName:"restartExperiment";symbol:"arrow-counter-clockwise";compact:true;text:"Сначала"
            help:"Вернуть исходное состояние опыта";onClicked:study.restart()
        }
    }
    Rectangle {
        width:parent.width;height:demo.height+26;radius:7
        color:Theme.desk;border.color:study.solved?Theme.green:Theme.edge
        Behavior on border.color {enabled:Theme.motion;ColorAnimation {duration:185}}
        Loader {id:demo;x:14;y:13;width:parent.width-28}
    }
    RowLayout {
        width:parent.width;spacing:8
        Glyph {symbol:study.solved?"check-circle":"cursor-click";ink:study.solved?Theme.green:Theme.sub;size:18}
        Txt {
            objectName:"experimentResult";Layout.fillWidth:true;small:true;strong:study.solved;wrapMode:Text.Wrap
            color:study.solved?Theme.green:Theme.sub
            text:study.solved?"Получилось! Можно изменить условия и сравнить результат.":"Меняйте параметры прямо на рисунке. Ваша схема останется прежней."
        }
    }
    Rule {}
    Column {
        width:parent.width;spacing:4
        Txt {text:"Пример из жизни";strong:true;color:Theme.green}
        Para {text:study.life;muted:false;lineHeight:1.2}
    }
}
