import QtQuick
import QtQuick.Layouts
import "Experiments.js" as Samples
Column {
    id:walkthrough
    required property var app
    property var sample:app.sample||({})
    spacing:13
    Para {text:walkthrough.sample.intro||"";muted:false;font.pixelSize:14}
    RowLayout {
        width:parent.width;visible:!!walkthrough.app.practiceStep
        Txt {text:"К теме «"+walkthrough.app.practiceTopic+"»";elide:Text.ElideRight;strong:true;Layout.fillWidth:true;color:Theme.green}
        Btn {text:"К теории";objectName:"backToTopic";compact:true;symbol:"book-open";onClicked:walkthrough.app.openDictionary(walkthrough.app.practiceTopic)}
    }
    Repeater {
        model:walkthrough.sample.steps||[]
        delegate:Column {
            id:part
            required property var modelData
            required property int index
            readonly property bool target:walkthrough.app.practiceStep===index+1
            readonly property var step:{
                const current=sim.devices
                return Samples.liveStep(modelData,id=>sim.info(id))
            }
            width:parent.width;spacing:9
            Rule {}
            RowLayout {
                width:parent.width;spacing:7
                Txt {text:part.index+1;strong:true;color:Theme.sub;Layout.preferredWidth:15}
                Btn {
                    objectName:"sampleStep"+part.index;compact:true;outline:true;alignLeft:true
                    text:part.step[0];active:part.target;symbol:"arrow-up-right";Layout.fillWidth:true;help:part.step[1]
                    onClicked:walkthrough.app.trySample(part.step)
                }
            }
            Para {x:22;width:parent.width-22;text:part.step[1];muted:!part.target}
        }
    }
    Rule {}
    RowLayout{
        width:parent.width
        Btn {symbol:"graph";text:"Другие схемы";compact:true;onClicked:app.openModal("gallery")}
        Item {Layout.fillWidth:true}
        Btn {symbol:"arrow-counter-clockwise";help:"Заново открыть исходный пример. Перед сбросом изменённую схему можно сохранить.";compact:true;text:"Сначала";onClicked:app.loadPreset(walkthrough.sample.key)}
    }
    Para {text:"Для возврата к этому списку нажмите Esc или закройте панель устройства.";small:true}
}

