pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes

// Screen-space preview, mounted only between choosing the two ends.
// Keep the bend and the spool out of the model's length and propagation time.
Item {
    id:reel
    required property var graph
    readonly property int source:graph.app.sourceId
    readonly property bool onSource:graph.cableTarget===source
    readonly property bool docked:graph.cableTarget>0&&!onSource&&!!graph.nodes[graph.cableTarget]
    readonly property bool occupied:docked&&!!graph.cableTargetPort&&!!graph.linkIds[graph.cableTarget+"-"+graph.cableTargetPort]
    readonly property point planA:graph.pos(source)
    readonly property point planB:onSource?planA:docked?graph.pos(graph.cableTarget):
        Qt.point(graph.worldX(graph.pointer.x),graph.worldY(graph.pointer.y))
    readonly property real metres:Theme.planMetres(planA,planB)
    readonly property real sx:graph.panX+planA.x*graph.zoom
    readonly property real sy:graph.panY+planA.y*graph.zoom
    readonly property real ex:graph.panX+planB.x*graph.zoom
    readonly property real ey:graph.panY+planB.y*graph.zoom
    readonly property real unit:graph.zoom*graph.deviceScale
    readonly property color jacket:Theme.dark?"#081725":"#164558"
    readonly property color insulation:metres>100?"#ffbb59":Theme.dark?Theme.trace:"#27c9bb"

    // Park the drum at the shoulder of the source. Never move it with the
    // mouse or pin an off-screen device to the edge of the viewport.
    readonly property bool inView:sx>=0&&sx<=width&&sy>=0&&sy<=height
    readonly property real shoulder: {
        const node=graph.nodes[source],n=node?.jacks?.length||0
        if(node?.type==="switch")return Math.max(50,19+6*Math.ceil(n/2))
        if(Theme.routing(node?.type))return Math.max(42,8+7*n)
        return Math.max(38,8+6.5*n)
    }
    readonly property real hubX:inView?Math.max(26,Math.min(width-26,sx+(sx<width/2?1:-1)*(shoulder*unit+26))):sx
    readonly property real hubY:inView?Math.max(graph.topInset+26,Math.min(height-graph.padBottom-25,sy-32*unit-10)):sy

    // Tangent on the unwinding side of the spool. Keep the plug aligned
    // with the other tangent even when drawing upwards or back to the left.
    readonly property real dx:ex-hubX
    readonly property real dy:ey-hubY
    readonly property real span:Math.hypot(dx,dy)
    readonly property real radius:12
    readonly property real cosine:inView?radius/Math.max(radius,span):0
    readonly property real sine:Math.sqrt(1-cosine*cosine)
    readonly property real takeX:hubX+cosine*(dx*cosine+dy*sine)
    readonly property real takeY:hubY+cosine*(dy*cosine-dx*sine)
    readonly property real sag:Math.min(22,Math.abs(ex-takeX)*.065,Math.max(0,(height-Math.max(takeY,ey)-6)/2))
    readonly property real bendX:(takeX+ex)/2
    readonly property real bendY:(takeY+ey)/2+2*sag
    objectName:"cablePayOut"
    Accessible.ignored:true

    component Strand:ShapePath {
        fillColor:"transparent"
        capStyle:ShapePath.RoundCap
        startX:reel.takeX;startY:reel.takeY
        PathQuad {controlX:reel.bendX;controlY:reel.bendY;x:reel.ex;y:reel.ey}
    }
    Rectangle {
        visible:reel.inView
        x:reel.sx;y:reel.sy-2
        width:Math.hypot(reel.hubX-reel.sx,reel.hubY-reel.sy);height:4
        transformOrigin:Item.Left;rotation:Math.atan2(reel.hubY-reel.sy,reel.hubX-reel.sx)*180/Math.PI
        color:reel.insulation;border.color:reel.jacket;antialiasing:true
    }
    Shape {
        anchors.fill:parent
        visible:reel.span>reel.radius&&!reel.onSource
        preferredRendererType:Shape.CurveRenderer
        Strand {strokeColor:reel.jacket;strokeWidth:5}
        Strand {strokeColor:reel.occupied?Theme.red:reel.insulation;strokeWidth:2.8}
    }

    Item {
        x:reel.hubX-17;y:reel.hubY-17;width:34;height:34
        visible:reel.inView
        Rectangle {
            x:4;y:2;width:34;height:34;radius:17;color:reel.jacket;border.color:"#7196a6"
            Rectangle {anchors.centerIn:parent;width:30;height:30;radius:15;color:reel.insulation}
        }
        Rectangle {
            objectName:"cableDrum"
            anchors.fill:parent;radius:17;color:reel.jacket;border.color:"#7596a6"
            // Signed by the change in paid-out length. Reversing the mouse
            // rewinds the same turns; panning and zooming do not add turns.
            rotation:Theme.motion&&reel.inView?reel.metres*Theme.unitsPerMetre*180/(Math.PI*reel.radius):0
            Repeater {
                model:3
                Rectangle {
                    required property int index
                    anchors.centerIn:parent;width:28-6*index;height:width;radius:width/2
                    color:reel.jacket;border.width:2;border.color:reel.insulation
                }
            }
            Repeater {
                model:3
                Rectangle {
                    id:spoke
                    required property int index
                    x:15;y:2;width:4;height:15;radius:1;transformOrigin:Item.Bottom
                    rotation:index*120;color:"#83a8b7";border.color:reel.jacket
                    Rectangle {visible:spoke.index===0;x:.5;y:1;width:3;height:4;radius:1;color:"#ffce77"}
                }
            }
            Rectangle {
                anchors.centerIn:parent;width:11;height:11;radius:5.5;color:"#abc9d1";border.color:reel.jacket
                Rectangle {anchors.centerIn:parent;width:5;height:5;radius:2.5;color:reel.jacket}
            }
        }
    }

    Item {
        objectName:"cablePlug"
        x:reel.ex-width;y:reel.ey-height/2;width:24;height:14
        visible:!reel.docked&&!reel.onSource&&reel.span>reel.radius+width
        transformOrigin:Item.Right
        rotation:Math.atan2(reel.ey-reel.bendY,reel.ex-reel.bendX)*180/Math.PI
        Rectangle {y:3;width:12;height:8;radius:2;color:reel.insulation;border.color:reel.jacket}
        Repeater {
            model:3
            Rectangle {required property int index;x:2+3*index;y:3;width:1;height:8;color:reel.jacket}
        }
        Rectangle {x:9;y:0;width:10;height:3;radius:1;rotation:12;color:"#badfe5";border.color:reel.jacket}
        Rectangle {
            x:10;y:1.5;width:14;height:11;radius:1.5;color:"#d1e9ed";border.color:reel.jacket
            Rectangle {x:6;y:1;width:6;height:9;color:"#6c5540"}
            Repeater {
                model:3
                Rectangle {required property int index;x:7;y:2+2.7*index;width:5;height:1.6;color:"#ffda84"}
            }
        }
    }
}
