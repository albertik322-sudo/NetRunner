import QtQuick
import QtQuick.Layouts

Column {
    id:form
    required property var cable
    required property int duplex
    property bool opened:false
    readonly property bool valid:fiber.acceptableInput&&outbound.acceptableInput&&inbound.acceptableInput
    readonly property bool configured:!!(+fiber.text||+outbound.text||+inbound.text)
    readonly property string a:cable.a.name||"А"
    readonly property string b:cable.b.name||"Б"
    width:parent.width
    spacing:8
    function expand(){opened=true;bring.restart()}
    function restore(data){
        opened=false
        fiber.text=String(data?.fiberKm||0)
        outbound.text=String(data?.delayAB||0)
        inbound.text=String(data?.delayBA||0)
    }
    function collect(){
        if(!valid||(duplex&&configured)){
            expand()
            if(!fiber.acceptableInput)fiber.forceActiveFocus()
            else if(!outbound.acceptableInput)outbound.forceActiveFocus()
            else if(!inbound.acceptableInput)inbound.forceActiveFocus()
            return null
        }
        return {fiberKm:+fiber.text,delayAB:+outbound.text,delayBA:+inbound.text}
    }
    Btn {
        objectName:"lineTransit"
        compact:true
        symbol:form.opened?"caret-down":"caret-right"
        text:"Канал провайдера"+(form.configured?"  ·  включён":"")
        help:"Добавьте между концами линии оптическую трассу или измеренную задержку. Длина медного участка по-прежнему зависит от положения устройств."
        onClicked:{if(form.opened)form.opened=false;else form.expand()}
    }
    Timer {id:bring;interval:60;onTriggered:if(form.opened)form.cable.app.revealGoal(form)}
    Column {
        visible:form.opened;width:parent.width;spacing:7
        Para {
            text:"Укажите длину пути по оптоволокну. Если известна только задержка, оставьте 0 км и введите миллисекунды для каждого направления."
            small:true
        }
        RowLayout {
            width:parent.width
            Txt {text:"Оптическая трасса";Layout.fillWidth:true;small:true}
            Field {
                id:fiber;objectName:"transitKm";Layout.preferredWidth:80;maximumLength:5;text:"0"
                validator:RegularExpressionValidator {regularExpression:/^(?:[0-9]{1,4}|[1-3][0-9]{4}|40000)$/}
                help:"Длина трассы от 0 до 40 000 км, включая изгибы. Свет в волокне проходит примерно 204 км за 1 мс."
            }
            Txt {text:"км";muted:true;small:true}
        }
        Txt {text:"Добавочная задержка";small:true;strong:true}
        RowLayout {
            width:parent.width
            Txt {text:form.a+" → "+form.b;Layout.fillWidth:true;small:true;elide:Text.ElideMiddle}
            Field {
                id:outbound;objectName:"transitAB";Layout.preferredWidth:80;maximumLength:4;text:"0"
                validator:RegularExpressionValidator {regularExpression:/^(?:[0-9]{1,3}|1000)$/}
                help:"Сколько миллисекунд добавить в направлении "+form.a+" → "+form.b+". От 0 до 1000."
            }
            Txt {text:"мс";muted:true;small:true}
        }
        RowLayout {
            width:parent.width
            Txt {text:form.b+" → "+form.a;Layout.fillWidth:true;small:true;elide:Text.ElideMiddle}
            Field {
                id:inbound;objectName:"transitBA";Layout.preferredWidth:80;maximumLength:4;text:"0"
                validator:RegularExpressionValidator {regularExpression:/^(?:[0-9]{1,3}|1000)$/}
                help:"Сколько миллисекунд добавить в обратном направлении. От 0 до 1000."
            }
            Txt {text:"мс";muted:true;small:true}
        }
        Para {
            objectName:"transitEstimate"
            strong:true;small:true
            color:!form.valid||form.duplex?Theme.amber:Theme.accent
            text:!form.valid?"Укажите от 0 до 40 000 км и от 0 до 1000 мс целыми числами.":form.duplex?
                "Канал провайдера требует полного дуплекса. Выберите его выше или уберите задержку.":
                "Прибавка к ping   "+Theme.nsLabel(2*Math.round(Number(fiber.text)*1000000/204)+(Number(outbound.text)+Number(inbound.text))*1000000)
        }
        Btn {
            visible:form.configured||!form.valid
            objectName:"clearTransit";text:"Убрать канал провайдера";outline:true;compact:true
            help:"Обнулить только оптическую трассу и добавочные задержки, сохранив параметры обоих портов."
            onClicked:{fiber.text="0";outbound.text="0";inbound.text="0"}
        }
    }
}
