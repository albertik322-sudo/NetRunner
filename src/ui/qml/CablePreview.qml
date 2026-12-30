pragma ComponentBehavior: Bound
import QtQuick

// A small screen-space ruler. Reading it does not depend on camera zoom.
// Reuse the delegates while dragging, even on a switch with many neighbours.
Item {
    id:lens
    required property var graph
    required property ReelCable reel
    anchors.fill:parent
    readonly property var app:graph.app
    readonly property bool moving:Object.keys(graph.offsets).length>0
    readonly property bool drawing:graph.cabling&&app.sourceId>0
    // Clip the actual lane, including the offset of parallel links. The
    // displayed distance still uses the two original device positions.
    function segment(wire,left,right){
        const a=graph.wirePoint(wire.id,wire.a),b=graph.wirePoint(wire.id,wire.b)
        const x=graph.panX+a.x*graph.zoom,y=graph.panY+a.y*graph.zoom
        const dx=(b.x-a.x)*graph.zoom,dy=(b.y-a.y)*graph.zoom
        let start=0,end=1
        function trim(origin,delta,low,high){
            if(!delta)return origin>=low&&origin<=high
            const u=(low-origin)/delta,v=(high-origin)/delta
            start=Math.max(start,Math.min(u,v))
            end=Math.min(end,Math.max(u,v))
            return start<=end
        }
        if(!trim(x,dx,left,right)||!trim(y,dy,0,height))return null
        return {x:x+dx*(start+end)/2,y:y+dy*(start+end)/2,
                top:y+Math.min(dy*start,dy*end),bottom:y+Math.max(dy*start,dy*end),
                outsideA:start>0,outsideB:end<1}
    }
    // Reserve only the active lead, its drum and endpoints on every mouse
    // move. Avoid scanning every device and caption while stretching a cable.
    function previewBands(left,right){
        const blocked=[]
        function avoid(x,y,r){
            if(left<x+r&&right>x-r)blocked.push({top:y-r,bottom:y+r})
        }
        avoid(reel.hubX,reel.hubY,29)
        avoid(reel.sx,reel.sy,46*reel.unit)
        avoid(reel.ex,reel.ey,reel.docked?Math.max(28,48*reel.unit):28)
        // The quadratic's x is linear. Bound its y over just this column,
        // with the maximum sag as padding on the lower side.
        const x=reel.takeX,dx=reel.ex-x
        if(Math.min(x,reel.ex)<right+9&&Math.max(x,reel.ex)>left-9){
            const y=reel.takeY,dy=reel.ey-y
            const at=px=>y+dy*Math.max(0,Math.min(1,(px-x)/dx))
            const a=dx?at(left-9):y,b=dx?at(right+9):reel.ey
            blocked.push({top:Math.min(a,b)-10,bottom:Math.max(a,b)+reel.sag+10})
        }
        return blocked
    }
    function rulerPosition(row,w,h){
        const upper=graph.topInset,lower=height-graph.padBottom-h
        const clampX=x=>Math.round(Math.max(6,Math.min(width-w-6,x)))
        const clampY=y=>Math.round(Math.max(upper,Math.min(lower,y)))
        const x=row.x||0,y=row.y||0
        let best=Qt.point(clampX(x-w/2),clampY(y-h-10))
        const preview=row.preview&&reel
        if(!row.wire&&!preview)return best

        // Keep the entire path of a packet clear. No binding to the frame
        // position or the mouse is needed when a packet crosses the ruler.
        const active=preview?null:graph.byWire[graph.active.wire]
        const scale=graph.zoom*graph.deviceScale
        const margin=preview?16:Math.max(active?.id===row.id?48:16,14+2*Math.abs(graph.wireSpacing[row.id]||0)*scale)
        // A second pair of side positions can clear a device or a crossing
        // caption (152 plan units wide) when there is no vertical gap.
        const flank=preview?Math.max(32,54*scale):Math.max(margin+2,82*scale)
        let cost=Infinity
        for(const candidate of [x-w/2,x+margin+2,x-w-margin-2,x+flank,x-w-flank]){
            const left=clampX(candidate),right=left+w
            if(Math.abs(left+w/2-x)>=cost)continue
            const blocked=preview?previewBands(left,right):graph.titleBands(left,right,true)
            const reserve=(wire,pad,traffic)=>{
                const part=segment(wire,left-pad,right+pad)
                if(part)blocked.push({top:part.top-(traffic?Math.max(48,pad):pad),bottom:part.bottom+pad})
            }
            if(row.wire)reserve(row.wire,margin,active?.id===row.id)
            if(active&&active.id!==row.id)reserve(active,42,true)
            blocked.sort((a,b)=>a.top-b.top)
            let above=clampY(y-h/2),below=above
            for(let i=blocked.length-1;i>=0;i--){
                const band=blocked[i]
                if(above<band.bottom&&above+h>band.top)above=Math.floor(band.top-h)
            }
            for(const band of blocked)
                if(below<band.bottom&&below+h>band.top)below=Math.ceil(band.bottom)
            for(const top of [above,below]){
                if(top<upper||top>lower)continue
                const distance=Math.hypot(left+w/2-x,top+h/2-y)
                if(distance<cost){best=Qt.point(left,top);cost=distance}
            }
        }
        return best
    }
    function distanceTime(metres,ns){return Theme.distanceLabel(metres)+"   ·   "+Theme.nsLabel(ns)}
    readonly property var readings:{
        if(!visible||graph.sparse)return []
        if(drawing){
            if(!reel||!reel.metres)return []
            const metres=reel.metres
            return [{id:0,preview:true,x:reel.bendX,y:reel.bendY-reel.sag,
                     text:distanceTime(metres,Math.round(metres*5)),over:metres>100}]
        }
        const zoom=graph.zoom,panX=graph.panX,panY=graph.panY,inspect=!moving
        let rows=[]
        function add(wire,source,peer){
            const part=inspect?segment(wire,0,width):null
            if(inspect&&!part)return
            const x=part?part.x:panX+(source.x+peer.x)*.5*zoom
            let y=part?part.y:panY+(source.y+peer.y)*.5*zoom
            if(moving&&(x<0||x>width||y<0||y>height))return
            if(moving&&Math.abs(source.x-peer.x)*zoom<235&&Math.abs(source.y-peer.y)*zoom<240)
                y=Math.min(source.y,peer.y)*zoom+panY-44
            if(rows.some(r=>Math.abs(r.x-x)<195&&Math.abs(r.y-y)<54))return
            const metres=wire.fixed?wire.length:Theme.planMetres(source,peer)
            if(!isFinite(metres))return
            const ns=Math.round(metres*5)+(wire.transitNs||0)
            let delta=ns-wire.propagationNs
            let label=distanceTime(metres,ns)
            const vertical=Math.abs(source.x-peer.x)<Math.abs(source.y-peer.y)
            const forward=vertical?source.y<=peer.y:source.x<=peer.x
            let carrier=""
            if(wire.reverseNs!==undefined){
                const back=wire.reverseNs+(delta||0)
                const round=v=>v<1e6?Theme.nsLabel(v):Theme.nsLabel(Math.round(v/1000)*1000)
                if(inspect)carrier=Theme.distanceLabel(metres)+"   ·   "+(wire.physical.transit.fiberKm?wire.physical.transit.fiberKm+" км оптики":"Канал провайдера")
                label=(vertical?"↓  ":"→  ")+round(forward?ns:back)+(vertical?"     ↑  ":"     ←  ")+round(forward?back:ns)
                if(moving)label=Theme.distanceLabel(metres)+"   ·   "+label
            }else if(wire.fixed)label+="   ·   вручную"
            if(moving&&delta)label+="   ("+(delta>0?"+":"−")+Theme.nsLabel(Math.abs(delta))+")"
            const row={x:x,y:y,text:label,over:metres>100,carrier:carrier,id:wire.id||0}
            if(inspect){
                const a={name:graph.nodes[wire.a].name,port:wire.pa,outside:part.outsideA}
                const b={name:graph.nodes[wire.b].name,port:wire.pb,outside:part.outsideB}
                row.wire=wire
                row.first=forward?a:b
                row.second=forward?b:a
                row.vertical=vertical
                row.fault=wire.cut?"Обрыв":wire.left==="disabled"||wire.right==="disabled"?"Порт отключён":
                          wire.left==="down"||wire.right==="down"?"Нет связи":""
            }
            rows.push(row)
        }
        if(moving){
            // Read the same coordinates as graph.pos without allocating two
            // points for every neighbour of a moving switch.
            const offsets=graph.offsets,nodes=graph.nodes
            for(let w of graph.paintedWires){
                if(w.kind==="wifi"||!!offsets[w.a]===!!offsets[w.b])continue
                const source=offsets[w.a]||nodes[w.a],peer=offsets[w.b]||nodes[w.b]
                if(source&&peer)add(w,source,peer)
                if(rows.length===3)break
            }
        }else if(app.tool==="select"){
            let id=graph.hoveredCable||(app.pane==="wire"?app.selected:0)
            let w=graph.byWire[id]
            if(w&&w.kind!=="wifi"&&graph.nodes[w.a]&&graph.nodes[w.b])add(w,graph.pos(w.a),graph.pos(w.b))
        }
        return rows
    }
    // Keep the entire interface name. Only the device name can elide, in the
    // middle so that the distinguishing digits at the end stay visible.
    component Endpoint:Item {
        id:endpoint
        required property string key
        required property var contact
        required property string direction
        required property bool stacked
        readonly property string description:contact?contact.name+", порт "+contact.port+(contact.outside?", за краем схемы":""):""
        readonly property real natural:nameLabel.implicitWidth+portLabel.implicitWidth+6
        implicitWidth:natural+marker.width
        implicitHeight:Math.max(nameLabel.implicitHeight,portLabel.implicitHeight)
        Txt {
            id:marker;anchors.verticalCenter:parent.verticalCenter
            width:text?17:0;small:true;strong:true;Accessible.ignored:true
            text:endpoint.stacked||endpoint.contact?.outside?endpoint.direction:""
            color:endpoint.contact?.outside?Theme.accent:Theme.sub
        }
        Txt {
            id:nameLabel;objectName:"wireHost"+endpoint.key
            anchors.verticalCenter:parent.verticalCenter;x:marker.width
            width:Math.max(0,portLabel.x-x-6);small:true;strong:true;elide:Text.ElideMiddle
            text:endpoint.contact?.name||"";Accessible.ignored:true
        }
        Txt {
            id:portLabel;objectName:"wireJack"+endpoint.key
            anchors.verticalCenter:parent.verticalCenter;anchors.right:parent.right
            small:true;mono:true;muted:true;text:endpoint.contact?.port||"";Accessible.ignored:true
        }
    }
    Repeater {
        model:lens.readings.length
        delegate:Rectangle {
            id:card
            required property int index
            readonly property var row:lens.readings[index]||({})
            readonly property real limit:Math.max(1,Math.min(lens.width-32,Math.max(124,Math.floor(lens.width/2)-110),275))
            readonly property point place:lens.rulerPosition(row,width,height)
            objectName:"wireMeasure"+(row.id||0)
            x:place.x;y:place.y
            width:labels.width+20;height:labels.height+10;radius:5
            color:Theme.paper;border.color:row.fault?Theme.red:row.over?Theme.amber:Theme.accent
            Accessible.role:Accessible.StaticText
            Accessible.name:[first.description,second.description,row.fault,row.carrier,row.text].filter(Boolean).join(". ")
            Column {
                id:labels;anchors.centerIn:parent;spacing:2
                Item {
                    id:ends;anchors.horizontalCenter:parent.horizontalCenter;visible:!!card.row.wire
                    readonly property bool stacked:!!card.row.vertical||first.natural+second.natural+26>card.limit||
                                                   !!card.row.first?.outside||!!card.row.second?.outside
                    width:stacked?Math.min(card.limit,Math.max(first.implicitWidth,second.implicitWidth)):first.natural+second.natural+26
                    height:stacked?first.height+second.height+2:Math.max(first.height,second.height)
                    Endpoint {
                        id:first;contact:card.row.first;key:card.row.id+"-0"
                        direction:card.row.vertical?"↑":"←";stacked:ends.stacked
                        width:stacked?ends.width:natural
                    }
                    Txt {
                        x:first.width;width:26;horizontalAlignment:Text.AlignHCenter;small:true
                        visible:!ends.stacked;color:card.row.fault?Theme.red:Theme.sub
                        text:card.row.fault?"×":"↔";Accessible.ignored:true
                    }
                    Endpoint {
                        id:second;contact:card.row.second;key:card.row.id+"-1"
                        direction:card.row.vertical?"↓":"→";stacked:ends.stacked
                        x:stacked?0:first.width+26;y:stacked?first.height+2:0
                        width:stacked?ends.width:natural
                    }
                }
                Txt {
                    objectName:"wireFault"+card.row.id;anchors.horizontalCenter:parent.horizontalCenter
                    visible:!!text;small:true;strong:true;color:Theme.red;text:card.row.fault||"";Accessible.ignored:true
                }
                Txt {anchors.horizontalCenter:parent.horizontalCenter;visible:!!text;small:true;muted:true;mono:true;text:card.row.carrier||"";Accessible.ignored:true}
                Txt {anchors.horizontalCenter:parent.horizontalCenter;small:true;strong:true;color:card.row.over?Theme.amber:Theme.accent;text:card.row.text||"";Accessible.ignored:true}
            }
        }
    }
}
