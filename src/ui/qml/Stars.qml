import QtQuick
import QtQuick.Controls

Row {
    id:rating
    property real value:0
    property int size:18
    property bool animate:false
    property bool celebrate:false
    property string description:"Три звезды за полное решение. Бесплатные подсказки на оценку не влияют. Одна платная оставляет две звезды, несколько — одну."
    readonly property color gold:Theme.dark?"#ffca73":"#cb770b"
    readonly property real bounded:Math.max(0,Math.min(3,value))
    property real drawn:0
    property bool ready:false
    spacing:celebrate?9:3
    Accessible.role:Accessible.StaticText
    Accessible.name:"Заполнение звёзд "+Math.round(bounded*100/3)+" процентов"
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
        model:3
        delegate:Item {
            id:star
            required property int index
            readonly property real part:Math.max(0,Math.min(1,rating.drawn-index))
            width:rating.size;height:rating.size
            y:rating.celebrate&&index===1?-6:0
            Glyph {symbol:"star";size:rating.size;ink:star.part>0?rating.gold:Theme.sub}
            Item {
                width:rating.size*star.part;height:rating.size
                clip:true
                Glyph {symbol:"star-fill";size:rating.size;ink:rating.gold}
            }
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
