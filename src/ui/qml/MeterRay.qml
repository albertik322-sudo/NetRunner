pragma ComponentBehavior: Bound
import QtQuick
Item {
    id:ray
    required property var graph
    readonly property real stroke:graph.legibility*graph.markerScale
    readonly property real deviceZoom:graph.zoom*graph.deviceScale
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
    readonly property real distance:Math.max(.001,10*(sample.metres||0))
    readonly property real traveled:graph.pulseActive?graph.pulseMetres*Theme.unitsPerMetre:
        progress*Math.max(1,Math.max(distance,10*(echoes[chosen]?.metres||0))*1.12)
    readonly property real projected:traveled*Math.hypot(dx,dy)/distance
    x:a.x;y:a.y
    component Leg:Item {
        required property real dx
        required property real dy
        required property color tint
        required property bool primary
        required property real distance
        readonly property real len:Math.hypot(dx,dy)
        width:len;height:0;transformOrigin:Item.Left;rotation:Math.atan2(dy,dx)*180/Math.PI
        Rectangle {y:-height/2;width:parent.width;height:(parent.primary?2:1.25)*ray.stroke;color:parent.tint;opacity:ray.graph.pulseActive?.19:parent.primary?.91:.38}
        Rectangle {
            visible:ray.graph.pulseActive&&parent.distance>0
            width:Math.max(0,Math.min(parent.distance,parent.len));height:(parent.primary?2:1.25)*ray.stroke
            y:-height/2;color:parent.tint;opacity:parent.primary?.91:.58
        }
        Rectangle {
            visible:parent.primary&&parent.distance>=0&&parent.distance<=parent.len
            width:Math.min(14*ray.stroke,parent.len);height:5*ray.stroke;radius:height/2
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
            visible:(modelData.edge||ray.graph.showEchoes)&&(highlighted||ray.graph.pathsPage&&index<3)
            readonly property real cx:modelData.x-ray.a.x
            readonly property real cy:modelData.y-ray.a.y
            readonly property bool twice:modelData.secondId!==undefined
            readonly property real ex:twice?modelData.x2-ray.a.x:cx
            readonly property real ey:twice?modelData.y2-ray.a.y:cy
            readonly property real afterFirst:ray.traveled-10*modelData.first
            readonly property real scaleOnPlan:Math.sqrt(Math.max(0,1-Math.pow((ray.sample.rise||0)/Math.max(.001,modelData.metres),2)))
            Leg {dx:route.cx;dy:route.cy;primary:route.highlighted;tint:route.tone;distance:ray.traveled*route.scaleOnPlan}
            Leg {
                visible:route.twice
                x:route.cx;y:route.cy;dx:route.ex-route.cx;dy:route.ey-route.cy
                primary:route.highlighted;tint:route.tone;distance:route.afterFirst*route.scaleOnPlan
            }
            Leg {
                x:route.ex;y:route.ey;dx:ray.dx-route.ex;dy:ray.dy-route.ey
                primary:route.highlighted;tint:route.tone;distance:(route.afterFirst-10*(route.modelData.middle||0))*route.scaleOnPlan
            }
            Rectangle {
                objectName:"secondBounce"
                visible:route.twice&&route.highlighted
                x:route.ex-width/2;y:route.ey-height/2
                scale:ray.graph.markerScale
                width:10*ray.graph.legibility;height:width;radius:width/2
                border.width:2*ray.graph.legibility;border.color:route.tone;color:Theme.paper
            }
            Rectangle {
                x:route.cx-width/2;y:route.cy-height/2
                scale:ray.graph.markerScale
                width:(route.highlighted?19:14)*ray.graph.legibility;height:width;radius:width/2
                border.width:1.5*ray.graph.legibility;border.color:route.tone;color:Theme.paper
                Txt {anchors.centerIn:parent;font.pixelSize:Math.max(8,Math.round(11*ray.graph.legibility));strong:true;color:route.tone;text:route.index+1}
                MouseArea {
                    anchors.fill:parent;enabled:ray.graph.locked;cursorShape:Qt.PointingHandCursor
                    onClicked:{
                        ray.graph.pathsPage=true;ray.graph.echoIndex=route.index
                        if(ray.graph.pulseActive)ray.graph.seekPulse(route.index)
                        uiAudio.play("select")
                    }
                }
            }
        }
    }
    Item{
        visible:!!ray.sample.id
        y:-height/2;width:Math.hypot(ray.dx,ray.dy);height:2*ray.graph.markerScale;rotation:Math.atan2(ray.dy,ray.dx)*180/Math.PI
        transformOrigin:Item.Left
        Item {
            id:zone
            objectName:"firstZone"
            visible:ray.graph.pathsPage&&!ray.graph.pulseActive&&ray.graph.showZone&&!!ray.sample.measured&&width>10
            width:parent.width;height:(ray.sample.fresnel||0)*20;y:(parent.height-height)/2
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
        Rectangle {anchors.fill:parent;color:ray.ink;opacity:ray.graph.pulseActive?.18:ray.sample.edges?.length&&ray.sample.loss>=80?.24:.85}
        Rectangle {
            visible:ray.graph.pulseActive
            width:Math.min(ray.projected,parent.width);height:parent.height
            color:ray.ink;opacity:ray.sample.loss>=80?.15:.85
        }
        Rectangle {visible:ray.projected<parent.width&&(!ray.sample.edges?.length||ray.sample.loss<80);x:ray.projected-width/2;y:(parent.height-height)/2;width:12*ray.stroke;height:5*ray.stroke;radius:height/2;color:ray.ink}
    }
    Repeater {
        model:ray.sample.hits||[]
        delegate:Rectangle {
            required property var modelData
            width:13*ray.graph.legibility;height:width
            scale:ray.graph.markerScale
            x:ray.dx*modelData.fraction-width/2;y:ray.dy*modelData.fraction-height/2
            color:modelData.slab?ray.blue:Theme.amber;border.color:Theme.paper;border.width:2
            rotation:modelData.slab?45:0
            radius:modelData.slab?2:width/2
        }
    }
    Item {
        width:17*ray.graph.legibility;height:width
        x:ray.dx-width/2;y:ray.dy-height/2
        Rectangle {
            anchors.fill:parent;radius:width/2;scale:ray.graph.markerScale
            color:Theme.paper;border.width:2;border.color:ray.ink
            Rectangle {width:6;height:6;radius:3;color:ray.ink;anchors.centerIn:parent}
        }
        Rectangle {
            id:badge
            property real sx:ray.graph.panX+ray.b.x*ray.graph.zoom
            property real sy:ray.graph.panY+ray.b.y*ray.graph.zoom
            scale:1/ray.graph.zoom;transformOrigin:Item.TopLeft
            width:callout.implicitWidth+18;height:32;radius:5;color:"#ec122938"
            readonly property real gap:!ray.graph.receiverId?17:Math.max(33,38*ray.deviceZoom)+(ray.graph.controlId===ray.graph.receiverId?30:0)+8
            readonly property real horizontal:ray.graph.pathsPage&&ray.graph.receiverId?(ray.dx>=0?-width*.22:-width*.78):-width/2
            readonly property real leftOnPlan:Math.min(ray.graph.width-width-10,Math.max(10,sx+horizontal))
            readonly property real topOnPlan:sy-gap-height>ray.graph.topInset?sy-gap-height:
                Math.min(sy+(ray.graph.receiverId?86*ray.deviceZoom:gap),ray.graph.height-ray.graph.padBottom-height)
            x:parent.width/2+(leftOnPlan-sx)/ray.graph.zoom
            y:parent.height/2+(topOnPlan-sy)/ray.graph.zoom
            Txt {
                id:callout;objectName:"meterBadge"
                text:!ray.sample.id?"Вне покрытия":ray.graph.pulseActive?
                     Theme.distanceLabel(ray.sample.metres)+"  ·  "+(ray.graph.pulseMetres/.299792458).toFixed(2).replace(".",",")+" нс":
                     Theme.distanceLabel(ray.sample.metres)+"  ·  "+ray.sample.signal+" дБм  ·  "+
                     (ray.graph.airPage?"SINR "+(ray.sample.sinr??0).toFixed(1).replace(".",",")+" дБ":ray.sample.mbps+" Мбит/с")
                font.pixelSize:ray.graph.width<750?12:13;color:"white";strong:true;anchors.centerIn:parent
            }
        }
    }
}
