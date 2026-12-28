import QtQuick

// A small screen-space ruler. Reading it does not depend on camera zoom.
// Reuse the delegates while dragging, even on a switch with many neighbours.
Item {
    id:lens
    required property var graph
    anchors.fill:parent
    readonly property var app:graph.app
    readonly property bool moving:Object.keys(graph.offsets).length>0
    readonly property bool drawing:graph.cabling&&app.sourceId>0
    function rulerY(row,left,w,h){
        const upper=graph.topInset,lower=height-graph.padBottom-h
        let anchor=Math.max(upper,Math.min(lower,(row.y||0)-h-10))
        if(moving||drawing||!row.id)return Math.round(anchor)
        const blocked=graph.titleBands(left,left+w)
        let y=anchor
        // Search above first, so that a short wire and its two ports stay visible.
        blocked.sort((a,b)=>b.top-a.top)
        for(let band of blocked)
            if(y<band.bottom&&y+h>band.top)y=band.top-h
        if(y>=upper)return Math.floor(y)
        y=Math.max(upper,row.below||anchor)
        for(let i=blocked.length-1;i>=0;i--){
            const band=blocked[i]
            if(y<band.bottom&&y+h>band.top)y=band.bottom
        }
        return y<=lower?Math.ceil(y):Math.round(anchor)
    }
    readonly property var readings:{
        if(!visible||graph.sparse)return []
        const zoom=graph.zoom
        let rows=[]
        function add(wire,source,peer){
            let metres=wire.fixed?wire.length:Theme.planMetres(source,peer)
            if(!isFinite(metres))return
            const ns=Math.round(metres*5)+(wire.transitNs||0)
            let x=graph.panX+(source.x+peer.x)*.5*zoom
            let y=graph.panY+(source.y+peer.y)*.5*zoom
            if(x<0||x>width||y<0||y>height)return
            let shortHop=Math.abs(source.x-peer.x)*zoom<235
            if(shortHop&&Math.abs(source.y-peer.y)*zoom<240)y=Math.min(source.y,peer.y)*zoom+graph.panY-44
            if(rows.some(r=>Math.abs(r.x-x)<195&&Math.abs(r.y-y)<54))return
            let delta=ns-wire.propagationNs
            let label=Theme.distanceLabel(metres)+"   ·   "+Theme.nsLabel(ns)
            let ends=!moving&&!drawing?wire.pa+"  ↔  "+wire.pb:""
            if(wire.reverseNs!==undefined){
                const back=wire.reverseNs+(delta||0)
                const round=v=>v<1e6?Theme.nsLabel(v):Theme.nsLabel(Math.round(v/1000)*1000)
                const vertical=Math.abs(source.x-peer.x)<Math.abs(source.y-peer.y)
                const forward=vertical?source.y<=peer.y:source.x<=peer.x
                if(!moving)ends=Theme.distanceLabel(metres)+"   ·   "+(wire.physical.transit.fiberKm?wire.physical.transit.fiberKm+" км оптики":"Канал провайдера")
                label=(vertical?"↓  ":"→  ")+round(forward?ns:back)+(vertical?"     ↑  ":"     ←  ")+round(forward?back:ns)
                if(moving)label=Theme.distanceLabel(metres)+"   ·   "+label
            }else if(wire.fixed)label+="   ·   вручную"
            if(moving&&delta)label+="   ("+(delta>0?"+":"−")+Theme.nsLabel(Math.abs(delta))+")"
            const below=Math.max(source.y,peer.y)*zoom+graph.panY+92
            rows.push({x:x,y:y,below:below,text:label,over:metres>100,ports:ends,id:wire.id||0})
        }
        if(drawing)add({},graph.pos(app.sourceId),Qt.point(graph.worldX(graph.pointer.x),graph.worldY(graph.pointer.y)))
        else if(moving){
            for(let w of graph.paintedWires){
                if(w.kind==="wifi"||!!graph.offsets[w.a]===!!graph.offsets[w.b])continue
                add(w,graph.pos(w.a),graph.pos(w.b))
                if(rows.length===3)break
            }
        }else if(app.tool==="select"){
            let id=graph.hoveredCable||(app.pane==="wire"?app.selected:0)
            let w=graph.byWire[id]
            if(w&&w.kind!=="wifi")add(w,graph.pos(w.a),graph.pos(w.b))
        }
        return rows
    }
    Repeater {
        model:lens.readings.length
        delegate:Rectangle {
            required property int index
            readonly property var row:lens.readings[index]||({})
            objectName:"wireMeasure"+(row.id||0)
            x:Math.round(Math.max(6,Math.min(lens.width-width-6,(row.x||0)-width/2)))
            y:lens.rulerY(row,x,width,height)
            width:labels.width+20;height:labels.height+10;radius:5
            color:Theme.paper;border.color:row.over?Theme.amber:Theme.accent
            Column {
                id:labels;anchors.centerIn:parent;spacing:2
                Txt {anchors.horizontalCenter:parent.horizontalCenter;visible:!!text;small:true;muted:true;mono:true;text:row.ports||""}
                Txt {anchors.horizontalCenter:parent.horizontalCenter;small:true;strong:true;color:row.over?Theme.amber:Theme.accent;text:row.text||""}
            }
        }
    }
}
