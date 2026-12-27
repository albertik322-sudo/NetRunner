import QtQuick
Canvas {
    id:layer
    required property var graph
    property var theme:Theme.dark
    property int sizePx:Math.min(11,Math.max(3,graph.zoom*32))
    onVisibleChanged:if(visible)requestPaint()
    onThemeChanged:if(visible)requestPaint()
    Connections {
        target:layer.graph
        function onPanXChanged(){if(layer.visible)layer.requestPaint()}
        function onPanYChanged(){if(layer.visible)layer.requestPaint()}
        function onZoomChanged(){if(layer.visible)layer.requestPaint()}
        function onWiresChanged(){if(layer.visible)layer.requestPaint()}
        function onPointsChanged(){if(layer.visible)layer.requestPaint()}
        function onActiveChanged(){if(layer.visible)layer.requestPaint()}
        function onOffsetsChanged(){if(layer.visible)layer.requestPaint()}
    }
    Connections {target:layer.graph.app; function onSelectionChanged(){if(layer.visible)layer.requestPaint()}}
    function nearest(x,y){
        let near=null,dist=100
        for(let d of graph.points){
            let dx=graph.panX+d.x*graph.zoom-x,dy=graph.panY+d.y*graph.zoom-y
            if(dx*dx+dy*dy<dist){near=d;dist=dx*dx+dy*dy}
        }
        return near
    }
    onPaint:{
        if(!visible)return
        let ctx=getContext("2d");ctx.reset()
        let nodes=graph.points,links=graph.wires,z=graph.zoom,left=graph.panX,top=graph.panY
        let size=sizePx,loc={},chosen={},offsets=graph.offsets
        for(let id of graph.app.selection)chosen[id]=true
        for(let n of nodes){let a=offsets[n.id]||n;loc[n.id]=[left+z*a.x,top+z*a.y]}
        let background=Theme.dark?"#667887":"#a1b3c2"
        for(let pass=0;pass<3;pass++){
            ctx.beginPath();ctx.strokeStyle=pass===0?background:pass===1?Theme.red:Theme.green;ctx.lineWidth=pass===2?3:1
            for(let c of links){
                if((c.id===graph.active.wire?2:c.left==="down"?1:0)!==pass)continue
                let a=loc[c.a],b=loc[c.b]
                if(!a||!b)continue
                ctx.moveTo(a[0],a[1]);ctx.lineTo(b[0],b[1])
            }
            ctx.stroke()
        }
        let colors={}
        for(let n of nodes){
            let a=loc[n.id],x=a[0],y=a[1]
            if(x< -size||y< -size||x>width+size||y>height+size)continue
            if(!colors[n.type])colors[n.type]=String(Theme.device(n.type))
            ctx.fillStyle=chosen[n.id]?Theme.accent:n.power?colors[n.type]:Theme.red
            let w=(Theme.routing(n.type)||n.type==="switch"?1.55:1)*size
            ctx.fillRect(x-w/2,y-w/2,w,w)
        }
    }
    Rectangle {
        anchors.top:parent.top;anchors.topMargin:14;anchors.horizontalCenter:parent.horizontalCenter
        width:hint.width+24;height:32;radius:5;color:Theme.paper;border.color:Theme.edge
        Txt {id:hint;text:"Обзор сети  ·  Нажмите на узел, чтобы приблизить";small:true;anchors.centerIn:parent}
    }
}
