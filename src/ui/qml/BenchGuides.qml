pragma ComponentBehavior: Bound
import QtQuick

// Resolve both the preview and the drop in world coordinates. The magnet
// has a small screen-space reach, independent of the current grid interval.
Item {
    id:guides
    required property var graph
    required property bool inside
    required property int modifiers
    anchors.fill:parent
    readonly property var app:graph.app
    property var dragResult:null
    readonly property point cursor:app.moving?graph.mapFromItem(app.surface,app.dragPoint.x,app.dragPoint.y):graph.pointer
    readonly property string kind:app.moving?app.dragKind:graph.placing?app.tool:""
    readonly property bool preview:!!kind&&!app.modal&&!graph.relief&&!graph.sparse&&
        (app.moving?graph.contains(cursor):inside&&app.freeKeys)
    readonly property var result:preview?place(graph.worldX(cursor.x),graph.worldY(cursor.y),
                                               app.moving?app.dragModifiers:modifiers):
        dragResult&&graph.offsets[dragResult.id]?dragResult:null
    readonly property real cx:result?graph.panX+result.x*graph.zoom:0
    readonly property real cy:result?graph.panY+result.y*graph.zoom:0
    readonly property real unit:graph.zoom*graph.deviceScale

    // Only immediate neighbours on the same row/column count. A third
    // device can either bisect an interval or extend an existing sequence.
    function rhythm(values,raw,reach){
        if(values.length<2)return null
        values.sort((a,b)=>a-b)
        let i=0
        while(i<values.length&&values[i]<raw)i++
        const a=values[i-2],b=values[i-1],c=values[i],d=values[i+1]
        const target=i===0?2*c-d:i===values.length?2*b-a:(b+c)/2
        if(Math.abs(target-raw)>reach)return null
        const first=i===0?target:i===values.length?a:b
        const last=i===0?d:i===values.length?target:c
        return (last-first)*graph.zoom>=136?{first:first,last:last,target:target}:null
    }
    function place(x,y,keys,id=0){
        const home=graph.nodes[id]
        const ox=home?.x||0,oy=home?.y||0
        const precise=!!(keys&Qt.AltModifier)
        const spot={id:id,x:ox+(precise?Math.round(x-ox):graph.align(x-ox)),
                          y:oy+(precise?Math.round(y-oy):graph.align(y-oy))}
        if(precise||!graph.snap||graph.planMode||graph.overview||graph.sparse||
           graph.displayRadio||sim.lesson.wavePractice||app.testing)return spot
        const reach=Math.min(9,5.5/graph.zoom)
        let dx=reach,dy=reach,near=[]
        for(const n of graph.paintedNodes){
            if(n.id===id)continue
            const sx=graph.panX+n.x*graph.zoom,sy=graph.panY+n.y*graph.zoom
            if(sx<0||sx>width||sy<0||sy>height)continue
            const u=Math.abs(n.x-x),v=Math.abs(n.y-y)
            if(u<44&&v<44)continue
            if(u<=dx){dx=u;spot.x=n.x}
            if(v<=dy){dy=v;spot.y=n.y}
            near.push(n)
        }
        const row=[],col=[]
        for(const n of near){
            if(Math.abs(n.y-spot.y)<.001)row.push(n.x)
            if(Math.abs(n.x-spot.x)<.001)col.push(n.y)
        }
        if(row.length){
            spot.across=rhythm(row,x,reach)
            if(!col.length&&spot.across)spot.x=spot.across.target
            if(spot.across&&spot.across.target!==spot.x)spot.across=null
            spot.row=[Math.min(spot.x,...row),Math.max(spot.x,...row)]
        }
        if(col.length){
            spot.down=rhythm(col,y,reach)
            if(!row.length&&spot.down)spot.y=spot.down.target
            if(spot.down&&spot.down.target!==spot.y)spot.down=null
            spot.col=[Math.min(spot.y,...col),Math.max(spot.y,...col)]
        }
        return spot
    }
    component Axis:Item {
        id:axis
        required property bool vertical
        required property var span
        required property var balanced
        readonly property real base:vertical?guides.graph.panY:guides.graph.panX
        readonly property real start:base+(span?span[0]:0)*guides.graph.zoom
        readonly property real extension:(vertical?36:50)*guides.unit+8
        visible:!!span
        x:Math.round(vertical?guides.cx:start)
        y:Math.round(vertical?start:guides.cy)
        transformOrigin:Item.TopLeft
        rotation:vertical?90:0
        width:span?(span[1]-span[0])*guides.graph.zoom:0
        Rectangle {
            x:-axis.extension;width:axis.width+axis.extension*2;height:1
            color:Theme.accent;opacity:.63
            Repeater {
                model:2
                Rectangle {
                    required property int index
                    x:index?parent.width-2:-2;y:-2;width:5;height:5;rotation:45
                    color:Theme.desk;border.width:1;border.color:Theme.accent
                }
            }
        }
        Item {
            id:measure
            objectName:axis.vertical?"equalColumn":"equalRow"
            visible:!!axis.balanced
            x:axis.balanced?axis.base+axis.balanced.first*guides.graph.zoom-axis.start:0
            y:Math.round((axis.vertical?57:-40)*guides.unit+(axis.vertical?5:-5))
            width:axis.balanced?(axis.balanced.last-axis.balanced.first)*guides.graph.zoom:0
            // A pair of matching notches identifies equal gaps without
            // introducing another distance label over the cable readings.
            Rectangle {width:measure.width;height:1;color:Theme.accent;opacity:.72}
            Repeater {
                model:3
                Rectangle {
                    required property int index
                    x:Math.round(index*measure.width/2);y:-4
                    width:1;height:9;color:Theme.accent
                }
            }
            Repeater {
                model:2
                Rectangle {
                    required property int index
                    x:Math.round((index+.5)*measure.width/2)-5;y:-4
                    width:11;height:9;color:Theme.desk
                    Rectangle {x:3;y:1;width:1;height:7;rotation:22;color:Theme.accent}
                    Rectangle {x:7;y:1;width:1;height:7;rotation:22;color:Theme.accent}
                }
            }
        }
    }
    Axis {objectName:"alignRow";vertical:false;span:guides.result?.row;balanced:guides.result?.across}
    Axis {objectName:"alignColumn";vertical:true;span:guides.result?.col;balanced:guides.result?.down}
    Item {
        objectName:"deviceGhost"
        visible:guides.preview
        x:guides.cx;y:guides.cy;scale:guides.unit
        opacity:.76
        Loader {
            active:guides.preview
            anchors.centerIn:parent
            sourceComponent:Equipment {
                graph:guides.graph
                item:({type:guides.kind,power:true,wireless:guides.kind==="laptop"})
                selected:true;over:false;warning:false;passing:false;hoveredPort:""
            }
        }
    }
}
