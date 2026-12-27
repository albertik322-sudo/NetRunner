import QtQuick
import QtQuick.Layouts

Column {
    id:panel
    required property var app
    readonly property var options:sim.plans.options||[]
    readonly property var plan:app.plan
    readonly property bool valid:!!plan.name
    readonly property var steps:plan.steps||[]
    readonly property var warnings:sim.plans.warnings||[]
    spacing:12
    RowLayout{
        width:parent.width;spacing:4
        Btn {compact:true;text:"Вся схема";active:!app.restrictPlan;onClicked:app.requestPlan(false)}
        Btn {compact:true;text:"Выделение · "+app.planScope.length;visible:app.planScope.length>0;active:app.restrictPlan;onClicked:app.requestPlan(true)}
        Item {Layout.fillWidth:true}
        Btn {compact:true;symbol:"arrows-clockwise";help:"Проверить ещё раз";enabled:!sim.planning;onClicked:app.requestPlan(app.restrictPlan)}
    }
    Para {
        text:sim.planning?"Собираю пробную сеть и проверяю изменения…":panel.options.length>1?"Выберите вариант. На схеме показан предварительный результат.":panel.valid?"Предпросмотр на копии сети. Изменения пока не применены.":"Подходящего плана пока нет."
    }
    Choice {
        width:parent.width;visible:panel.options.length>1;objectName:"planChoice"
        model:panel.options.map((o,i)=>(i+1)+". "+o.name)
        currentIndex:app.planIndex
        onActivated:app.planIndex=currentIndex
    }
    Column {
        visible:panel.valid;spacing:10;width:parent.width
        Para {visible:panel.options.length===1;text:panel.plan.name||"";strong:true;muted:false;font.pixelSize:16}
        Para {text:panel.plan.why||""}
        Column{
            width:parent.width;spacing:7
            Repeater{
                model:panel.plan.proof||[]
                delegate:RowLayout{
                    required property string modelData
                    width:parent.width;spacing:6
                    Glyph {symbol:"check-circle";ink:Theme.green;size:17}
                    Para {Layout.fillWidth:true;text:modelData;muted:false;font.pixelSize:13}
                }
            }
        }
        Btn {
            width:parent.width;primary:true;objectName:"applyPlan";symbol:"check"
            text:panel.plan.links?"Достроить автоматически":"Применить автоматически"
            onClicked:{
                let needsFit=!!panel.plan.links
                if(sim.applyPlan(app.planIndex)){
                    app.clearPick()
                    if(needsFit)Qt.callLater(app.board.fit)
                }
            }
        }
        Para {text:"Весь план можно отменить одним Ctrl+Z.";small:true}
        Rule {}
        Txt {text:"Что изменится   "+panel.steps.length;strong:true}
        Repeater{
            model:panel.steps
            delegate:Column{
                required property var modelData
                required property int index
                width:parent.width;spacing:5
                Para {text:(index+1)+".  "+modelData.text;strong:true;muted:false}
                Para {text:modelData.detail}
                Rule {}
            }
        }
    }
    Repeater {
        model:panel.warnings
        delegate:Para {required property string modelData;text:modelData;color:Theme.amber}
    }
    Para {visible:!panel.valid&&!sim.planning;text:"Щёлкните по устройствам с Ctrl или обведите их рамкой, удерживая Shift и левую кнопку мыши. Затем откройте «Автодонастройку» ещё раз."}
    Btn {text:"Диагностика";width:parent.width;symbol:"stethoscope";visible:!sim.planning&&!panel.valid;outline:true;onClicked:app.diagnose()}
    Btn {width:parent.width;text:sim.planning?"Прервать расчёт":"Закрыть без изменений";symbol:"x";onClicked:app.clearPick()}
}
