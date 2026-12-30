pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import "Experiments.js" as Samples
Column {
    id:walkthrough
    required property var app
    property var sample:app.sample||({})
    function device(id){
        // Only a live destination needs refreshing when a device is edited.
        const revision=app.revision
        return sim.info(id)
    }
    function launchStep(step,index){
        const target=app
        // The selected step may differ from the original F1 destination.
        // Transfer only its position. The terminal reads the built-in guide.
        const listed=step[2]==="cli"&&step[1].includes("\n")&&!step.unavailable
        const send=listed&&!target.exam&&!Theme.examMode&&!sim.lesson.goal&&!target.study.active&&!target.study.pointer?.id
        const request=send?{key:sample.key,index:index,id:step[3]}:null
        if(request)target.study.pointer={terminalStep:request}
        target.trySample(step)
        // The inspector loads synchronously. An aborted selection (for example
        // a deleted device) must not leave a hint for a later manual opening.
        if(request&&target.study.pointer?.terminalStep===request)target.study.pointer={}
    }
    Connections {
        target:walkthrough.app
        function onPracticeStepChanged(){
            if(walkthrough.app.practiceStep)walkthrough.app.revealInspector()
        }
    }
    spacing:13
    Para {text:walkthrough.sample.intro||"";muted:false;font.pixelSize:14}
    RowLayout {
        width:parent.width;visible:!!walkthrough.app.practiceStep
        Txt {text:"К теме «"+walkthrough.app.practiceTopic+"»";elide:Text.ElideRight;strong:true;Layout.fillWidth:true;color:Theme.green}
        Btn {text:"К теории";objectName:"backToTopic";compact:true;symbol:"book-open";onClicked:walkthrough.app.openDictionary(walkthrough.app.practiceTopic)}
    }
    Repeater {
        model:Samples.guideOrder((walkthrough.sample.steps||[]).length,walkthrough.app.practiceStep)
        delegate:Column {
            id:part
            required property int modelData
            readonly property bool target:walkthrough.app.practiceStep===modelData+1
            readonly property var step:{
                const raw=walkthrough.sample.steps?.[modelData]
                return raw?Samples.liveStep(raw,id=>walkthrough.device(id)):["",""]
            }
            width:parent.width;spacing:9
            Rule {}
            RowLayout {
                width:parent.width;spacing:7
                Txt {text:part.modelData+1;strong:true;color:Theme.sub;Layout.preferredWidth:20}
                Btn {
                    objectName:"sampleStep"+part.modelData;compact:true;outline:true;alignLeft:true
                    text:part.step[0];active:part.target;symbol:"arrow-up-right";Layout.fillWidth:true;help:part.step[1]
                    onClicked:walkthrough.launchStep(part.step,part.modelData)
                }
            }
            Para {x:22;width:parent.width-22;text:part.step[1];muted:!part.target}
        }
    }
    Rule {}
    RowLayout{
        width:parent.width
        Btn {symbol:"graph";text:"Другие схемы";compact:true;onClicked:walkthrough.app.openModal("gallery")}
        Item {Layout.fillWidth:true}
        Btn {symbol:"arrow-counter-clockwise";help:"Заново открыть исходный пример. Перед сбросом изменённую схему можно сохранить.";compact:true;text:"Сначала";onClicked:walkthrough.app.loadPreset(walkthrough.sample.key)}
    }
    Para {text:"Для возврата к этому списку нажмите Esc или закройте панель устройства.";small:true}
}

