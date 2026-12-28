import QtQuick
Canvas {
    id:layer
    required property var graph
    property var theme:Theme.dark
    property int sizePx:Math.min(11,Math.max(3,graph.zoom*32))
    // Build world coordinates only when a cable, node or theme changes.
    // Panning a campus redraws the cached geometry without rebuilding a
    // 2,000-entry position table and walking the cables three times.
    readonly property var scene:{
        if(!visible)return null
        const coords={},groups={},selected={},normal=[],down=[],byId={}
        const offsets=graph.offsets
        for(let id of graph.app.selection)selected[id]=true
        for(let n of graph.points){
            let p=offsets[n.id]||n
            coords[n.id]=p
            let ink=String(selected[n.id]?Theme.accent:n.power?Theme.device(n.type):Theme.red)
            let key=ink+(Theme.routing(n.type)||n.type==="switch"?"a":"b")
            if(!groups[key])groups[key]={ink:ink,wide:key.endsWith("a"),xy:[]}
            groups[key].xy.push(p.x,p.y)
        }
        for(let c of graph.wires){
            let a=coords[c.a],b=coords[c.b]
            if(!a||!b)continue
            let edge=[a.x,a.y,b.x,b.y]
            byId[c.id]=edge
            let lines=c.left==="down"?down:normal
            lines.push(a.x,a.y,b.x,b.y)
        }
        return {normal:normal,down:down,edges:byId,items:Object.values(groups)}
    }
    onSceneChanged:if(visible)requestPaint()
    onVisibleChanged:if(visible)requestPaint()
    onThemeChanged:if(visible)requestPaint()
    Connections {
        target:layer.graph
        function onPanXChanged(){if(layer.visible)layer.requestPaint()}
        function onPanYChanged(){if(layer.visible)layer.requestPaint()}
        function onZoomChanged(){if(layer.visible)layer.requestPaint()}
        function onActiveChanged(){if(layer.visible)layer.requestPaint()}
    }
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
        let view=scene
        if(!view)return
        const z=graph.zoom,left=graph.panX,top=graph.panY,sz=sizePx
        function stroke(xy,ink,weight){
            if(!xy||!xy.length)return
            ctx.beginPath();ctx.strokeStyle=ink;ctx.lineWidth=weight
            for(let i=0;i<xy.length;i+=4){
                ctx.moveTo(left+z*xy[i],top+z*xy[i+1])
                ctx.lineTo(left+z*xy[i+2],top+z*xy[i+3])
            }
            ctx.stroke()
        }
        stroke(view.normal,Theme.dark?"#667887":"#a1b3c2",1)
        stroke(view.down,Theme.red,1)
        stroke(view.edges[graph.active.wire],Theme.green,3)
        const right=width+sz,bottom=height+sz
        for(let g of view.items){
            const xy=g.xy,w=g.wide?1.55*sz:sz
            ctx.fillStyle=g.ink
            for(let i=0;i<xy.length;i+=2){
                const x=left+z*xy[i],y=top+z*xy[i+1]
                if(x>=-sz&&y>=-sz&&x<=right&&y<=bottom)ctx.fillRect(x-w/2,y-w/2,w,w)
            }
        }
    }
    Rectangle {
        anchors.top:parent.top;anchors.topMargin:14;anchors.horizontalCenter:parent.horizontalCenter
        width:hint.width+24;height:32;radius:5;color:Theme.paper;border.color:Theme.edge
        Txt {id:hint;text:"Обзор сети  ·  Нажмите на узел, чтобы приблизить";small:true;anchors.centerIn:parent}
    }
}
