import QtQuick
import QtQuick.Controls

Row {
    id:rating
    property real value:0
    property int size:18
    property bool animate:false
    property bool celebrate:false
    property string description:"Три звезды за полное решение. Бесплатные подсказки на оценку не влияют. Одна платная оставляет две звезды, несколько — одну."
    property int maximum:3
    readonly property real bounded:Math.max(0,Math.min(maximum,value))
    property real drawn:0
    property bool ready:false
    spacing:celebrate?9:3
    Accessible.role:Accessible.StaticText
    Accessible.name:maximum===5?"Звёзд за экзамен "+bounded+" из 5":"Заполнение звёзд "+Math.round(bounded*100/maximum)+" процентов"
    Accessible.description:description

    function update(){
        if(!ready)return
        sweep.stop()
        if(!Theme.motion||!animate||bounded<=drawn){drawn=bounded;return}
        sweep.from=drawn;sweep.to=bounded
        sweep.duration=celebrate?685:Math.min(480,165+115*(bounded-drawn))
        sweep.start()
    }
    NumberAnimation {id:sweep;target:rating;property:"drawn";easing.type:Easing.InOutCubic}
    onBoundedChanged:update()
    Component.onCompleted:{ready=true;update()}
    Connections {target:Theme;function onMotionChanged(){if(!Theme.motion)rating.update()}}
    Repeater {
        model:rating.maximum
        delegate:AwardStar {
            id:star
            required property int index
            part:Math.max(0,Math.min(1,rating.drawn-index))
            size:rating.size
            y:rating.celebrate?-6+Math.min(6,5*Math.abs(index-(rating.maximum-1)/2)):0
            onPartChanged:if(part===1&&rating.ready&&rating.animate&&Theme.motion&&sweep.running)pulse.restart()
            SequentialAnimation {
                id:pulse
                NumberAnimation {target:star;property:"scale";from:1;to:rating.celebrate?1.19:1.13;duration:110;easing.type:Easing.OutCubic}
                NumberAnimation {target:star;property:"scale";to:1;duration:185;easing.type:Easing.OutCubic}
            }
        }
    }
    HoverHandler {id:help;blocking:false}
    ToolTip.visible:help.hovered&&!celebrate
    ToolTip.delay:350
    ToolTip.text:description
}
