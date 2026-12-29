pragma ComponentBehavior: Bound
import QtQuick
Item {
    id:partition
    required property var graph
    required property var spec
    property bool draft:false
    property bool selected:!draft&&graph.app.selection.includes(spec.id)
    readonly property bool editable:!draft&&graph.app.tool==="select"
    property real dx:spec.x2-spec.x
    property real dy:spec.y2-spec.y
    property real length:Math.hypot(dx,dy)
    property real heading:Math.atan2(dy,dx)*180/Math.PI
    property color edge:selected||draft?Theme.accent:Theme.dark?"#adc0c8":"#41576a"
    property bool glass:spec.material==="glass"
    property bool masonry:spec.material==="concrete"||spec.material==="brick"
    property color fill:glass?"#a5e3f1":spec.material==="wood"?"#cda478":spec.material==="brick"?"#c58d73":spec.material==="metal"?"#5b6d7f":masonry?"#93a2ac":"#dce4e8"
    x:spec.x;y:spec.y
    opacity:draft?.83:1
    Item{
        rotation:partition.heading;transformOrigin:Item.Left;y:-11
        scale:partition.graph.markerScale
        width:partition.length/scale;height:22
        Rectangle{
            anchors.verticalCenter:parent.verticalCenter;width:parent.width
            height:partition.masonry?11:partition.glass?6:8
            radius:1;color:partition.fill;border.width:partition.selected?2:1.2;border.color:partition.edge
            Rectangle{anchors.centerIn:parent;width:Math.max(0,parent.width-3);height:1.4;color:partition.edge;visible:partition.glass||partition.spec.material==="metal"}
            Canvas{
                visible:partition.masonry&&partition.graph.zoom>.34
                readonly property var strip:partition.graph.planMode&&parent.width>4096?
                    partition.graph.patternWindow(partition,partition.dx,partition.dy,parent.width):null
                x:strip?.start??0;width:strip?.span??parent.width;height:parent.height
                onWidthChanged:if(visible)requestPaint()
                onPaint:{
                    let ctx=getContext("2d");ctx.reset()
                    ctx.strokeStyle="#75425260";ctx.lineWidth=1;ctx.beginPath()
                    for(let i=2;i<width-6;i+=9){ctx.moveTo(i,height-1);ctx.lineTo(i+6,1)}
                    ctx.stroke()
                }
            }
        }
        MouseArea {
            id:body
            objectName:"wall"+(partition.spec.id||0)
            anchors.fill:parent;enabled:partition.editable;hoverEnabled:true;cursorShape:Qt.SizeAllCursor
            property point down
            property bool moving:false
            property bool deferPick:false
            onPressed:function(e){
                partition.graph.forceActiveFocus();down=mapToItem(partition.graph,e.x,e.y);moving=false
                const multi=e.modifiers&(Qt.ControlModifier|Qt.ShiftModifier)
                deferPick=partition.graph.deferPick&&!partition.selected&&!multi
                if(!deferPick&&(!partition.selected||multi))partition.graph.app.clickNode(partition.spec.id,e.modifiers)
            }
            onPositionChanged:function(e){
                if(!pressed)return
                let pos=mapToItem(partition.graph,e.x,e.y)
                if(!moving&&Math.hypot(pos.x-down.x,pos.y-down.y)<4)return
                moving=true
                partition.graph.drag(deferPick?[partition.spec.id]:partition.graph.app.selection,pos.x-down.x,pos.y-down.y)
            }
            onReleased:{
                const pick=deferPick?partition.spec.id:0
                if(moving)partition.graph.finishDrag()
                if(pick)partition.graph.app.select(pick)
            }
            onCanceled:partition.graph.offsets=({})
        }
    }
    Repeater {
        model:partition.selected&&partition.editable?2:0
        delegate:Rectangle {
            id:handle
            required property int index
            x:(index?partition.dx:0)-width/2;y:(index?partition.dy:0)-height/2
            scale:partition.graph.markerScale
            width:14*graph.legibility;height:width
            color:Theme.paper;border.width:2;border.color:Theme.accent;radius:2
            MouseArea {
                anchors.fill:parent;anchors.margins:-3;cursorShape:Qt.CrossCursor
                property var source
                onPressed:source=partition.spec
                onPositionChanged:function(e){
                    if(!pressed||!source)return
                    let pos=mapToItem(graph,e.x,e.y),end=handle.index
                    let p=Object.assign({},source)
                    p[end?"x2":"x"]=graph.align(graph.worldX(pos.x));p[end?"y2":"y"]=graph.align(graph.worldY(pos.y))
                    graph.editedWall=p
                }
                onReleased:{
                    let wall=graph.editedWall
                    graph.editedWall=null
                    if(wall)sim.wall(wall)
                }
                onCanceled:graph.editedWall=null
            }
        }
    }
    Rectangle {
        visible:draft||body.containsMouse||selected
        readonly property real unit:partition.graph.markerScale
        // Keep the length clear of the Wi-Fi toolbar and turn a label
        // inwards at the right edge, even when the inspector is open.
        x:{
            const g=partition.graph,base=(partition.dx-width)/2
            const vertical=Math.abs(partition.dx)<30*unit
            if(!g.planMode)return base+(vertical?width/2+14:0)
            const center=g.panX+(partition.x+partition.dx/2)*g.zoom,half=width*scale*g.zoom/2
            const side=center+2*half+22>g.width?-1:1
            const target=center+(vertical?side*(half+14):0)
            return base+(Math.max(half+8,Math.min(g.width-half-8,target))-center)/g.zoom
        }
        y:{
            const g=partition.graph,base=(partition.dy-height)/2
            if(!g.planMode)return base-height/2-12
            const center=g.panY+(partition.y+partition.dy/2)*g.zoom,half=height*scale*g.zoom/2
            return base+(center-2*half-12<g.topInset?half+12:-half-12)/g.zoom
        }
        width:caption.width+16;height:26;scale:partition.graph.legibility*unit
        radius:4;color:"#ed172531"
        Txt {id:caption;text:partition.spec.title+"  ·  "+(partition.length/10).toFixed(1)+" м";anchors.centerIn:parent;color:"white";small:true;strong:true}
    }
}

