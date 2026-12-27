import QtQuick

// A viewport companion. No network ID, clock, random stream or input grabs
// are shared with the simulator. The only clickable element is the dismiss X.
Item {
    id:cat
    objectName:"netCat"
    required property var graph
    readonly property var app:graph.app
    width:96;height:76
    readonly property bool allowed:app.showCat&&graph.width>365&&graph.height>230&&!graph.sparse&&
        !graph.radioMode&&!app.simulation&&!app.reserveSample.phase&&app.tool==="select"&&!app.modal
    readonly property bool moving:visible&&app.active&&Theme.motion&&!near.hovered&&!dismiss.hovered
    property int frame:0
    property int direction:1
    property bool walking:false
    property real leftEdge:0
    property real rightEdge:0
    property real destination:0
    property bool placed:false
    property int rest:0
    visible:allowed&&placed
    Accessible.role:Accessible.Graphic
    Accessible.name:"NetCat"
    Accessible.description:"Питомец на схеме. Его можно скрыть в настройках."
    // Find an open segment below the topology. Keep clear of the two lower
    // toolbars, device labels and the cable endpoints. On a crowded network
    // yield the space entirely. Never do this work on an animation frame.
    function relocate(){
        if(!allowed)return
        const base=graph.height-graph.padBottom-height-3
        let best=null
        const nodes=graph.paintedNodes
        const wires=graph.paintedWires
        function inspect(y){
            if(y<graph.topInset+10)return
            let blocked=[]
            function forbid(a,b){blocked.push({a:a-width,b:b})}
            for(let d of nodes){
                const px=graph.panX+d.x*graph.zoom,py=graph.panY+d.y*graph.zoom
                const size=Math.max(42,graph.zoom*56)
                if(py+size*1.65>y-8&&py-size<y+height+6)forbid(px-size,px+size)
            }
            for(const note of annotations){
                const x=graph.panX+note.x*graph.zoom,top=graph.panY+note.y*graph.zoom
                const w=note.w||230,h=note.h||Math.min(300,42+18*Math.floor(String(note.text).length/24))
                if(top<y+height+15&&top+h*graph.zoom>y-8)forbid(x-10,x+w*graph.zoom+19)
            }
            for(const wall of graph.barriers){
                const top=graph.panY+Math.min(wall.y,wall.y2)*graph.zoom
                const bottom=graph.panY+Math.max(wall.y,wall.y2)*graph.zoom
                if(top<y+height+15&&bottom>y-8)forbid(graph.panX+Math.min(wall.x,wall.x2)*graph.zoom-12,
                                                       graph.panX+Math.max(wall.x,wall.x2)*graph.zoom+20)
            }
            for(let wire of wires){
                if(wire.kind==="wifi")continue
                const a=graph.nodes[wire.a],b=graph.nodes[wire.b]
                if(!a||!b)continue
                const y1=graph.panY+a.y*graph.zoom,y2=graph.panY+b.y*graph.zoom
                if(Math.max(y1,y2)<y-5||Math.min(y1,y2)>y+height+5)continue
                const x1=graph.panX+a.x*graph.zoom,x2=graph.panX+b.x*graph.zoom
                function along(c){return x1+(x2-x1)*Math.max(0,Math.min(1,(c-y1)/(y2-y1)))}
                const xA=y1===y2?x1:along(y-5),xB=y1===y2?x2:along(y+height+5)
                forbid(Math.min(xA,xB)-9,Math.max(xA,xB)+9)
            }
            if(!nodes.length)forbid(graph.width/2-196,graph.width/2+196)
            blocked.sort((a,b)=>a.a-b.a)
            const limit=graph.width-width-25
            let left=12
            function open(right){
                if(Math.floor(right)<Math.ceil(left))return
                const score=right-left-(base-y)*0.4
                if(!best||score>best.score)best={left:left,right:right,y:y,score:score}
            }
            for(let interval of blocked){
                open(Math.min(limit,interval.a));left=Math.max(left,interval.b)
                if(left>limit)break
            }
            open(limit)
        }
        inspect(base)
        if(!best||best.right-best.left<width)inspect(base-height-12)
        if(!best){placed=false;return}
        leftEdge=Math.ceil(best.left);rightEdge=Math.floor(best.right)
        if(!placed||x<leftEdge||x>rightEdge||y!==best.y){
            x=Math.round(leftEdge+(rightEdge-leftEdge)*0.28)
            y=best.y;walking=false;direction=1;frame=0;rest=0
        }else if(destination<leftEdge||destination>rightEdge)walking=false
        placed=true
    }
    function layoutLater(){
        if(!allowed)return
        if(!layoutDelay.running)layoutDelay.start()
    }
    onAllowedChanged:if(allowed)layoutLater();else placed=false
    Component.onCompleted:layoutLater()
    Connections {
        target:cat.graph
        function onWidthChanged(){cat.layoutLater()}
        function onHeightChanged(){cat.layoutLater()}
        function onPointsChanged(){cat.layoutLater()}
        function onWiresChanged(){cat.layoutLater()}
        function onBarriersChanged(){cat.layoutLater()}
        function onTopInsetChanged(){cat.layoutLater()}
        function onPanXChanged(){cat.layoutLater()}
        function onPanYChanged(){cat.layoutLater()}
        function onZoomChanged(){cat.layoutLater()}
    }
    readonly property var annotations:allowed?sim.notes:[]
    onAnnotationsChanged:layoutLater()
    Timer {id:layoutDelay;interval:105;onTriggered:cat.relocate()}
    function stroll(){
        if(rightEdge-leftEdge<54)return
        if(direction>0&&rightEdge-x<54)direction=-1
        else if(direction<0&&x-leftEdge<54)direction=1
        const distance=Math.min(210,Math.max(72,(rightEdge-leftEdge)*0.43))
        destination=Math.round(Math.max(leftEdge,Math.min(rightEdge,x+direction*distance)))
        walking=Math.abs(x-destination)>4;frame=0
    }
    function tick(){
        frame=(frame+1)%8
        if(walking){
            const dx=Math.min(4,Math.abs(destination-x))
            x+=Math.sign(destination-x)*dx
            if(x===destination){walking=false;frame=0;rest=0}
        }else if(!frame&&++rest>=2){
            rest=0;stroll()
        }
    }
    Timer {
        repeat:true;running:cat.moving
        interval:cat.walking?86:cat.frame===3?115:cat.frame===4?225:cat.frame===5?150:740
        onTriggered:cat.tick()
    }
    Rectangle {
        anchors.bottom:parent.bottom;anchors.horizontalCenter:parent.horizontalCenter
        width:cat.walking?73:63;height:7;radius:4
        color:Theme.dark?"#66050b17":"#240c2b42"
    }
    Item {
        anchors.fill:parent;clip:true
        transform:Scale {origin.x:cat.width/2;xScale:cat.direction}
        Image {
            source:"qrc:/art/netcat.png";smooth:false
            width:cat.width*8;height:cat.height*2
            x:-(Theme.motion?cat.frame:0)*cat.width
            y:cat.walking&&Theme.motion?-cat.height:0
        }
    }
    HoverHandler {id:near;margin:15}
    Btn {
        id:dismiss;objectName:"hideNetCat";compact:true;symbol:"x";outline:true
        anchors.right:parent.right;anchors.rightMargin:-14;anchors.top:parent.top;anchors.topMargin:-12
        visible:near.hovered||hovered||visualFocus
        help:"Скрыть NetCat. Вернуть его можно в настройках."
        Accessible.name:"Скрыть NetCat"
        background:Rectangle {color:dismiss.hovered?Theme.tint:Theme.paper;radius:6;border.color:Theme.edge}
        onClicked:{cat.app.setCat(false);cat.app.message("NetCat скрыт. Чтобы вернуть его, откройте настройки.")}
    }
}
