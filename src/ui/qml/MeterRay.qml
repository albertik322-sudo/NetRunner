import QtQuick
Item {
    id:ray
    required property var graph
    readonly property var sample:graph.reading
    readonly property rect badgeRect:visible?Qt.rect(badge.leftOnPlan,badge.topOnPlan,badge.width,badge.height):Qt.rect(0,0,0,0)
    readonly property point a:graph.pos(sample.id||0)
    readonly property point b:graph.samplePoint
    readonly property real dx:b.x-a.x
    readonly property real dy:b.y-a.y
    readonly property color ink:!sample.available?Theme.red:sample.snr<20?Theme.amber:Theme.green
    readonly property var echoes:!graph.airPage?(sample.echoes||[]).concat(sample.edges||[]):[]
    readonly property int chosen:graph.echoIndex<echoes.length?graph.echoIndex:0
    readonly property color amber:Theme.dark?"#ffbb58":"#b44b12"
    readonly property color blue:Theme.dark?"#6ed8ff":"#00628b"
    readonly property real progress:Theme.motion?(graph.phase*18)%1:.38
    readonly property real traveled:progress*Math.max(1,dx*dx+dy*dy>0?Math.max(Math.hypot(dx,dy),10*(echoes[chosen]?.metres||0))*1.12:1)
    x:a.x;y:a.y
    component Leg:Item {
        required property real dx
        required property real dy
        required property color tint
        required property bool primary
        required property real distance
        readonly property real len:Math.hypot(dx,dy)
        width:len;height:0;transformOrigin:Item.Left;rotation:Math.atan2(dy,dx)*180/Math.PI
        Rectangle {y:-height/2;width:parent.width;height:(parent.primary?2:1.25)*graph.legibility;color:parent.tint;opacity:parent.primary?.91:.38}
        Rectangle {
            visible:parent.primary&&parent.distance>=0&&parent.distance<=parent.len
            width:Math.min(14*graph.legibility,parent.len);height:5*graph.legibility;radius:height/2
            x:Math.min(parent.len-width,Math.max(0,parent.distance-width/2));y:-height/2;color:parent.tint
        }
    }
    Repeater {
        model:ray.echoes.slice(0,10)
        delegate:Item {
            id:route
            required property int index
            required property var modelData
            readonly property bool highlighted:ray.chosen===index
            readonly property color tone:modelData.edge?ray.blue:ray.amber
            visible:(modelData.edge||graph.showEchoes)&&(highlighted||graph.pathsPage&&index<3)
            readonly property real cx:modelData.x-ray.a.x
            readonly property real cy:modelData.y-ray.a.y
            Leg {dx:route.cx;dy:route.cy;primary:route.highlighted;tint:route.tone;distance:ray.traveled}
            Leg {x:route.cx;y:route.cy;dx:ray.dx-route.cx;dy:ray.dy-route.cy;primary:route.highlighted;tint:route.tone;distance:ray.traveled-10*route.modelData.first}
            Rectangle {
                x:route.cx-width/2;y:route.cy-height/2
                width:(route.highlighted?19:14)*graph.legibility;height:width;radius:width/2
                border.width:1.5*graph.legibility;border.color:route.tone;color:Theme.paper
                Txt {anchors.centerIn:parent;font.pixelSize:Math.max(8,Math.round(11*graph.legibility));strong:true;color:route.tone;text:route.index+1}
                MouseArea {
                    anchors.fill:parent;enabled:graph.locked;cursorShape:Qt.PointingHandCursor
                    onClicked:{graph.pathsPage=true;graph.echoIndex=route.index;uiAudio.play("select")}
                }
            }
        }
    }
    Item{
        visible:!!ray.sample.id
        y:-1;width:Math.hypot(ray.dx,ray.dy);height:2;rotation:Math.atan2(ray.dy,ray.dx)*180/Math.PI
        transformOrigin:Item.Left
        Item {
            id:zone
            objectName:"firstZone"
            visible:graph.pathsPage&&graph.showZone&&!!ray.sample.measured&&width>10
            width:parent.width;height:(ray.sample.fresnel||0)*20;y:1-height/2
            // The ellipse follows the plan scale. A bounded texture keeps
            // allocations constant on a very long link or a close zoom.
            Canvas {
                id:lens
                width:640;height:60
                transform:Scale{xScale:zone.width/lens.width;yScale:zone.height/lens.height}
                property color ink:ray.blue
                onInkChanged:requestPaint()
                onVisibleChanged:if(visible)requestPaint()
                onPaint:{
                    const c=getContext("2d");c.reset()
                    c.beginPath();c.ellipse(0,1,width,height-2)
                    c.fillStyle=ink;c.globalAlpha=.16;c.fill()
                    c.globalAlpha=.8;c.strokeStyle=ink;c.lineWidth=2;c.stroke()
                }
            }
        }
        Rectangle {anchors.fill:parent;color:ray.ink;opacity:ray.sample.edges?.length&&ray.sample.loss>=80?.24:.85}
        Rectangle {visible:ray.traveled<parent.width&&(!ray.sample.edges?.length||ray.sample.loss<80);x:ray.traveled-width/2;y:1-height/2;width:12*graph.legibility;height:5*graph.legibility;radius:height/2;color:ray.ink}
    }
    Repeater {
        model:ray.sample.hits||[]
        delegate:Rectangle {
            required property var modelData
            width:13*graph.legibility;height:width;radius:width/2
            x:ray.dx*modelData.fraction-width/2;y:ray.dy*modelData.fraction-height/2
            color:Theme.amber;border.color:Theme.paper;border.width:2
        }
    }
    Rectangle {
        width:17*graph.legibility;height:width;radius:width/2
        x:ray.dx-width/2;y:ray.dy-height/2
        color:Theme.paper;border.width:2;border.color:ray.ink
        Rectangle {width:6;height:6;radius:3;color:ray.ink;anchors.centerIn:parent}
        Rectangle {
            id:badge
            property real sx:graph.panX+ray.b.x*graph.zoom
            property real sy:graph.panY+ray.b.y*graph.zoom
            scale:1/graph.zoom;transformOrigin:Item.TopLeft
            width:callout.implicitWidth+18;height:32;radius:5;color:"#ec122938"
            readonly property real gap:!graph.receiverId?17:Math.max(33,38*graph.zoom)+(graph.controlId===graph.receiverId?30:0)+8
            readonly property real horizontal:graph.pathsPage&&graph.receiverId?(ray.dx>=0?-width*.22:-width*.78):-width/2
            readonly property real leftOnPlan:Math.min(graph.width-width-10,Math.max(10,sx+horizontal))
            readonly property real topOnPlan:sy-gap-height>graph.topInset?sy-gap-height:
                Math.min(sy+(graph.receiverId?86*graph.zoom:gap),graph.height-graph.padBottom-height)
            x:parent.width/2+(leftOnPlan-sx)/graph.zoom
            y:parent.height/2+(topOnPlan-sy)/graph.zoom
            Txt {id:callout;objectName:"meterBadge";text:!ray.sample.id?"Вне покрытия":Theme.distanceLabel(ray.sample.metres)+"  ·  "+ray.sample.signal+" дБм  ·  "+(graph.airPage?"SINR "+(ray.sample.sinr??0).toFixed(1).replace(".",",")+" дБ":ray.sample.mbps+" Мбит/с");font.pixelSize:graph.width<750?12:13;color:"white";strong:true;anchors.centerIn:parent}
        }
    }
}

