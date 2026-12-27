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
        width:partition.length;height:22
        Rectangle{
            anchors.verticalCenter:parent.verticalCenter;width:parent.width
            height:partition.masonry?11:partition.glass?6:8
            radius:1;color:partition.fill;border.width:partition.selected?2:1.2;border.color:partition.edge
            Rectangle{anchors.centerIn:parent;width:Math.max(0,parent.width-3);height:1.4;color:partition.edge;visible:partition.glass||partition.spec.material==="metal"}
            Canvas{
                visible:partition.masonry&&graph.zoom>.34
                anchors.fill:parent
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
            onPressed:function(e){
                graph.forceActiveFocus();down=mapToItem(graph,e.x,e.y);moving=false
                if(!partition.selected||e.modifiers&(Qt.ControlModifier|Qt.ShiftModifier))graph.app.clickNode(partition.spec.id,e.modifiers)
            }
            onPositionChanged:function(e){
                if(!pressed)return
                let pos=mapToItem(graph,e.x,e.y)
                if(!moving&&Math.hypot(pos.x-down.x,pos.y-down.y)<4)return
                moving=true
                graph.drag(graph.app.selection,pos.x-down.x,pos.y-down.y)
            }
            onReleased:if(moving)graph.finishDrag()
            onCanceled:graph.offsets=({})
        }
    }
    Repeater {
        model:partition.selected&&partition.editable?2:0
        delegate:Rectangle {
            id:handle
            required property int index
            x:(index?partition.dx:0)-width/2;y:(index?partition.dy:0)-height/2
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
        x:partition.dx/2-width/2+(Math.abs(partition.dx)<30?width/2+14:0);y:partition.dy/2-height-12
        width:caption.width+16;height:26;scale:graph.legibility
        radius:4;color:"#ed172531"
        Txt {id:caption;text:partition.spec.title+"  ·  "+(partition.length/10).toFixed(1)+" м";anchors.centerIn:parent;color:"white";small:true;strong:true}
    }
}

