import QtQuick

Item {
    id:overlay
    required property var graph
    readonly property var steps:graph.app.plan.steps||[]
    readonly property var sw:steps.find(x=>x.type==="switch")
    function point(id){
        if(sw&&id===sw.id)return Qt.point(sw.x,sw.y)
        return graph.pos(id)
    }
    Repeater {
        model:overlay.steps.filter(s=>s.type==="link")
        delegate:Item {
            id:line
            required property var modelData
            property point a:overlay.point(modelData.a)
            property point b:overlay.point(modelData.b)
            x:a.x;y:a.y-3;height:6;width:Math.hypot(b.x-a.x,b.y-a.y)
            transformOrigin:Item.Left;rotation:Math.atan2(b.y-a.y,b.x-a.x)*180/Math.PI
            Canvas {
                anchors.fill:parent
                property color ink:Theme.device("ap")
                onWidthChanged:requestPaint()
                onInkChanged:requestPaint()
                onPaint:{
                    let ctx=getContext("2d");ctx.reset();ctx.lineWidth=3.5;ctx.strokeStyle=ink
                    ctx.beginPath()
                    for(let x=0;x<width;x+=16){ctx.moveTo(x,3);ctx.lineTo(Math.min(width,x+10),3)}
                    ctx.stroke()
                }
            }
        }
    }
    Rectangle {
        visible:!!overlay.sw;x:(overlay.sw?.x||0)-54;y:(overlay.sw?.y||0)-32
        width:108;height:64;radius:5;color:Theme.paper;border.width:2;border.color:Theme.device("ap")
        Glyph {symbol:"arrows-left-right";ink:Theme.device("ap");size:28;anchors.horizontalCenter:parent.horizontalCenter;y:6}
        Txt {anchors.horizontalCenter:parent.horizontalCenter;y:35;text:"+ SW"+(overlay.sw?.id||0);strong:true;mono:true;color:Theme.device("ap")}
    }
    Repeater {
        model:overlay.steps.filter(s=>s.type==="address"&&!graph.nodes[s.id]?.ip)
        delegate:Rectangle {
            id:tag
            required property var modelData
            property point p:graph.pos(modelData.id)
            width:hint.implicitWidth+14;height:25;radius:4
            x:p.x-width/2;y:p.y+55*graph.legibility
            color:Theme.paper;border.color:Theme.device("ap")
            Txt {id:hint;text:tag.modelData.dhcp?"+ DHCP":"+ "+tag.modelData.ip;mono:true;small:true;strong:true;color:Theme.device("ap");anchors.centerIn:parent}
        }
    }
}
