pragma ComponentBehavior: Bound
import QtQuick

// Longitudinal section with independent horizontal and radial scales.
// The upper half shows the radial distance irrespective of azimuth.
Rectangle {
    id:profile
    objectName:"clearancePlot"
    required property var sample
    readonly property real distance:sample.distance||0
    readonly property real major:sample.fresnelMajor||0
    readonly property real maxRadius:sample.fresnelRadius||0
    property real fraction:.5
    readonly property real at:distance*fraction
    readonly property real localRadius:maxRadius*Math.sqrt(Math.max(0,1-Math.pow((at-distance*.5)/Math.max(.000001,major),2)))
    readonly property real half:Math.max(1,width/2-14)
    readonly property real middle:47
    readonly property real gain:23
    readonly property real span:major>0?half*distance/major:0
    function xAt(m){return width/2+half*(m-distance*.5)/Math.max(.000001,major)}
    function fmt(x,d){return x.toFixed(d).replace(".",",")}
    function move(f){fraction=Math.min(1,Math.max(0,f))}
    implicitHeight:100;radius:5;color:Theme.desk
    activeFocusOnTab:true
    Accessible.role:Accessible.Slider
    Accessible.name:"Радиус первой зоны на расстоянии "+fmt(at,1)+" м от антенны равен "+fmt(localRadius*100,1)+" см"
    Accessible.onIncreaseAction:move(fraction+.05)
    Accessible.onDecreaseAction:move(fraction-.05)
    Keys.onShortcutOverride:event=>{
        if(event.key===Qt.Key_Left||event.key===Qt.Key_Right)event.accepted=true
    }
    Keys.onLeftPressed:move(fraction-.05)
    Keys.onRightPressed:move(fraction+.05)
    border.width:activeFocus?1:0;border.color:Theme.accent
    Txt {
        x:9;y:3;small:true;strong:true
        text:"От антенны  "+profile.fmt(profile.at,1)+" м"
    }
    Txt {
        anchors.right:parent.right;anchors.rightMargin:9;y:3
        small:true;strong:true;color:Theme.accent
        text:"Радиус  "+profile.fmt(profile.localRadius*100,1)+" см"
    }
    Canvas {
        id:ring
        anchors.fill:parent
        readonly property color ink:Theme.green
        onInkChanged:requestPaint()
        onWidthChanged:requestPaint()
        onPaint:{
            const c=getContext("2d")
            c.reset()
            c.beginPath()
            c.ellipse(14,profile.middle-profile.gain,2*profile.half,2*profile.gain)
            c.fillStyle=Qt.rgba(ink.r,ink.g,ink.b,.14)
            c.fill()
            c.strokeStyle=ink;c.lineWidth=1.2;c.stroke()
        }
    }
    Rectangle {width:profile.span;x:(profile.width-width)/2;y:profile.middle;height:1;color:Theme.accent}
    Repeater {
        model:2
        delegate:Rectangle {
            required property int index
            x:profile.xAt(index*profile.distance)-4;y:profile.middle-4
            height:8;width:8;radius:4;border.color:Theme.accent;border.width:2;color:Theme.paper
        }
    }
    Repeater {
        model:profile.sample.obstructions||[]
        delegate:Rectangle {
            required property var modelData
            x:profile.xAt(modelData.along)-3.5
            y:profile.middle-3.5-profile.gain*modelData.offset/Math.max(.000001,profile.maxRadius)
            width:7;height:7;radius:3.5;color:Theme.amber
        }
    }
    Rectangle {
        x:profile.xAt(profile.at)-1
        height:profile.gain*profile.localRadius/Math.max(.000001,profile.maxRadius)
        width:2;y:profile.middle;color:Theme.accent
        Rectangle {y:parent.height-1;x:-3;width:8;height:2;color:Theme.accent}
    }
    Txt {
        anchors.horizontalCenter:parent.horizontalCenter;y:78
        muted:true;small:true;text:"Условный разрез  ·  наведите для замера"
    }
    MouseArea {
        anchors.fill:parent;cursorShape:Qt.CrossCursor;hoverEnabled:true
        function follow(px){if(profile.span>0)profile.move(.5+(px-width/2)/profile.span)}
        onPressed:e=>{profile.forceActiveFocus();follow(e.x)}
        onPositionChanged:e=>follow(e.x)
        onExited:if(!profile.activeFocus)profile.fraction=.5
    }
}
