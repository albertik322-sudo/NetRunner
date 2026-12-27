import QtQuick
import QtQuick.Controls
import "NetCatPath.js" as Trail

// Screen-space companion with its own clock. Moving it never edits a lesson,
// reserves a port, advances simulated time or consumes the engine's RNG.
Item {
    id:cat
    objectName:"netCat"
    required property var graph
    readonly property var app:graph.app
    readonly property bool allowed:app.showCat&&graph.width>365&&graph.height>230&&!graph.sparse&&
        !graph.radioMode&&!app.simulation&&!app.reserveSample.phase&&app.tool==="select"&&!app.modal
    readonly property bool held:pose==="held"
    readonly property bool walking:pose==="walk"
    readonly property bool inAir:held||pose==="fall"
    readonly property bool landing:pose==="land"||pose==="fall"||pose==="wash"
    readonly property bool interested:near.hovered||dismiss.hovered
    readonly property bool moving:visible&&app.active&&Theme.motion&&
        (inAir||landing||pose==="play"||(!interested&&!grab.pressed))
    readonly property var poses:["sit","walk","held","fall","land","wash","stretch","sleep","play","listen"]
    readonly property var annotations:allowed?sim.notes:[]
    readonly property real unit:graph.width<540||graph.height<430?1.625:2
    width:64*unit;height:56*unit
    property bool placed:false
    property string pose:"sit"
    property int frame:0
    property int direction:1
    property int trip:0
    property int rest:0
    property real elapsed:0
    property real swing:0
    property real velocity:0
    property real cx:0
    property real cy:0
    property var terrain:null
    property string layoutKey:""
    property var route:[]
    property int waypoint:0
    property point dropFrom:Qt.point(0,0)
    property point dropTo:Qt.point(0,0)
    property real fallMs:0
    property point savedSpot:Qt.point(0,0)
    x:Math.round(cx-width/2);y:Math.round(cy-height/2)
    visible:allowed&&placed
    z:inAir?4:0
    Accessible.role:Accessible.Graphic
    Accessible.name:"NetCat"
    Accessible.description:"Нажмите, чтобы поиграть. Перенесите кота левой кнопкой мыши или скройте его крестиком."
    function start(next){
        pose=next;frame=0;elapsed=0
        if(next!=="held"){swing=0;velocity=0}
        if(next!=="walk"){route=[];waypoint=0}
    }
    function place(p){
        if(!p){placed=false;return}
        cx=p.x;cy=p.y;placed=true
    }
    function relocate(){
        if(!allowed||grab.pressed)return
        let boxes=[],segments=[],visits=[]
        const scale=graph.zoom,left=graph.panX,top=graph.panY
        const ids=graph.nodes
        for(let d of graph.paintedNodes){
            let x=left+d.x*scale,y=top+d.y*scale
            let hw=scale*Math.max(d.type==="switch"?62:45,64*graph.legibility)
            let h=scale*90*graph.legibility
            boxes.push({x1:x-hw,y1:y-43*scale,x2:x+hw,y2:y+h})
            if(x>0&&x<graph.width&&y>0&&y<graph.height)
                visits.push({x:x+(x<graph.width/2?1:-1)*(hw+width*.62),y:y+height*.2})
        }
        for(let n of annotations){
            let x=left+n.x*scale,y=top+n.y*scale
            // Outlined network zones are walkable. Leave their captions clear.
            let h=n.w?32:Math.min(300,42+18*Math.floor(String(n.text).length/24))
            boxes.push({x1:x-4,y1:y-4,x2:x+scale*(n.w||230)+6,y2:y+scale*h+4})
        }
        for(let wall of graph.barriers){
            boxes.push({x1:left+Math.min(wall.x,wall.x2)*scale-6,y1:top+Math.min(wall.y,wall.y2)*scale-6,
                        x2:left+Math.max(wall.x,wall.x2)*scale+6,y2:top+Math.max(wall.y,wall.y2)*scale+6})
        }
        if(!graph.paintedNodes.length&&!annotations.length&&!graph.barriers.length)
            boxes.push({x1:graph.width/2-195,x2:graph.width/2+195,y1:graph.height/2-105,y2:graph.height/2+105})
        for(let wire of graph.paintedWires){
            let a=ids[wire.a],b=ids[wire.b]
            if(!a||!b||wire.kind==="wifi")continue
            let s={x1:left+a.x*scale,y1:top+a.y*scale,x2:left+b.x*scale,y2:top+b.y*scale}
            segments.push(s)
            if(Math.hypot(s.x2-s.x1,s.y2-s.y1)>width*1.6){
                visits.unshift({x:(s.x1+s.x2)/2,y:(s.y1+s.y2)/2-height*.8})
            }
        }
        let key=JSON.stringify([graph.width,graph.height,graph.topInset,graph.padBottom,width,boxes,segments])
        if(layoutKey===key&&placed)return
        layoutKey=key
        terrain=Trail.map(graph.width,graph.height,graph.topInset,graph.padBottom,width,height,boxes,segments,visits)
        if(!terrain){placed=false;return}
        let goal=placed?{x:cx,y:cy}:{x:graph.width*.22,y:terrain.bottom-8}
        if(!placed||!Trail.free(terrain,cx,cy)||inAir){
            place(Trail.rest(terrain,goal));start("sit")
        }else if(walking)start("sit")
    }
    function layoutLater(){
        if(allowed&&!layoutDelay.running)layoutDelay.start()
    }
    onAllowedChanged:{
        if(allowed)layoutLater()
        else{layoutDelay.stop();placed=false;start("sit")}
    }
    Component.onCompleted:layoutLater()
    onAnnotationsChanged:layoutLater()
    Connections {
        target:cat.graph
        function onWidthChanged(){cat.layoutLater()}
        function onHeightChanged(){cat.layoutLater()}
        function onPointsChanged(){cat.layoutLater()}
        function onWiresChanged(){cat.layoutLater()}
        function onBarriersChanged(){cat.layoutLater()}
        function onTopInsetChanged(){cat.layoutLater()}
        function onPadBottomChanged(){cat.layoutLater()}
        function onPanXChanged(){cat.layoutLater()}
        function onPanYChanged(){cat.layoutLater()}
        function onZoomChanged(){cat.layoutLater()}
    }
    Connections {
        target:Theme
        function onMotionChanged(){
            if(!Theme.motion&&!cat.held){cat.start("sit");cat.relocate()}
        }
    }
    Timer {id:layoutDelay;interval:105;onTriggered:cat.relocate()}
    function stroll(){
        if(!terrain||!placed||!Theme.motion)return
        let here={x:cx,y:cy}
        let goal=Trail.destination(terrain,here,trip++)
        route=Trail.route(terrain,here,goal)
        if(!route.length){start("listen");return}
        waypoint=0;start("walk")
    }
    readonly property var idleMarks:[0,640,1040,1550,1610,1720,1780,2470,2600,2730,3170,3740,4420]
    readonly property int period:pose==="land"?38:pose==="wash"?100:pose==="stretch"?136:pose==="play"?95:pose==="listen"?156:410
    function proceed(ms){
        if(!Theme.motion)return
        elapsed+=ms
        if(held){
            let dt=Math.min(.042,ms/1000)
            velocity+=(-110*swing-12*velocity)*dt
            swing=Math.max(-17,Math.min(17,swing+velocity*dt))
            frame=Math.floor(elapsed/125)%12
        }else if(pose==="fall"){
            let t=Math.min(1,elapsed/fallMs),smooth=t*t*(3-2*t)
            cx=dropFrom.x+(dropTo.x-dropFrom.x)*smooth
            cy=dropFrom.y+(dropTo.y-dropFrom.y)*(dropTo.y>dropFrom.y?t*t:smooth)
            frame=Math.min(11,Math.floor(t*12))
            if(t===1){place(dropTo);start("land")}
        }else if(walking){
            let to=route[waypoint]
            if(!to){start("sit");return}
            let dx=to.x-cx,dy=to.y-cy,remaining=Math.hypot(dx,dy)
            if(Math.abs(dx)>.65)direction=Math.sign(dx)
            frame=Math.floor(elapsed/69)%12
            // Feet plant for 7 frames per stride. Match travel to paw motion.
            let distance=ms*.044
            if(distance>=remaining){
                place(to)
                if(++waypoint===route.length){rest++;start(rest%3===0?"stretch":"listen")}
            }else{cx+=dx*distance/remaining;cy+=dy*distance/remaining}
        }else if(pose==="sit"){
            while(frame<11&&elapsed>=idleMarks[frame+1])frame++
            if(elapsed>=idleMarks[12]){
                if(rest%4===3){rest++;start("sleep")}
                else stroll()
            }
        }else{
            let n=Math.floor(elapsed/period)
            frame=n%12
            let loops=pose==="wash"?2:pose==="sleep"?3:1
            if(n>=12*loops){
                if(pose==="land")start("wash")
                else if(pose==="sleep")start("stretch")
                else start("sit")
            }
        }
    }
    // Do not request display frames for a resting pet. In idle poses wake up
    // only when the next drawing is due, not on every refresh of the canvas.
    readonly property bool continuous:walking||inAir
    FrameAnimation {
        running:cat.moving&&cat.continuous
        onTriggered:cat.proceed(Math.min(64,frameTime*1000))
    }
    Timer {
        repeat:true;running:cat.moving&&!cat.continuous
        interval:cat.pose==="sit"?cat.idleMarks[cat.frame+1]-cat.idleMarks[cat.frame]:cat.period
        onTriggered:cat.proceed(interval)
    }
    function carry(point){
        if(!terrain)return
        if(!held)start("held")
        const x=Math.max(terrain.left,Math.min(terrain.right,point.x))
        const room=Theme.motion?Math.min(18,terrain.bottom-terrain.top):0
        const y=Math.max(terrain.top,Math.min(terrain.bottom-room,point.y+height*.43))
        if(Theme.motion)velocity=Math.max(-155,Math.min(155,velocity+2.7*(x-cx)))
        cx=x;cy=y
    }
    function releaseHere(){
        if(!terrain){start("sit");layoutLater();return}
        let spot=Theme.motion?Trail.landing(terrain,{x:cx,y:cy},height):Trail.rest(terrain,{x:cx,y:cy})
        if(!spot){placed=false;start("sit");layoutLater();return}
        if(!Theme.motion){place(spot);start("sit");return}
        dropFrom=Qt.point(cx,cy);dropTo=Qt.point(spot.x,spot.y)
        fallMs=Math.max(170,Math.min(395,Math.sqrt(Math.hypot(cx-spot.x,cy-spot.y)/.00078)))
        start("fall")
    }
    function cancel(){
        if(held){place(savedSpot);start("sit")}
        layoutLater()
    }
    Rectangle {
        anchors.horizontalCenter:parent.horizontalCenter
        y:cat.height-height+(cat.pose==="fall"?Math.max(0,cat.dropTo.y-cat.cy):0)
        width:cat.width*(cat.walking ? .65:cat.pose==="sleep" ? .73:.51);height:cat.unit*3;radius:height/2
        visible:!cat.held
        opacity:cat.pose==="fall" ? .42+.58*cat.frame/11:1
        color:Theme.dark?"#74050b17":"#230c2b42"
    }
    Item {
        anchors.fill:parent
        transformOrigin:Item.Top
        rotation:Theme.motion?cat.swing:0
        Item {
            anchors.fill:parent;clip:true
            transform:Scale {origin.x:cat.width/2;xScale:cat.direction}
            Image {
                source:"qrc:/art/netcat.png";smooth:false
                width:cat.width*12;height:cat.height*cat.poses.length
                x:-(Theme.motion?cat.frame:0)*cat.width
                y:-(Theme.motion?Math.max(0,cat.poses.indexOf(cat.pose)):0)*cat.height
            }
        }
    }
    // Do not steal a canvas pan in the transparent corners. The hit test
    // follows the larger silhouettes without an image readback on every move.
    function onFur(x,y){
        const px=(direction>0?x:width-x)/unit,py=y/unit
        if(held||grab.pressed&&inAir)return true
        function oval(x,y,rx,ry){return ((px-x)/rx)**2+((py-y)/ry)**2<=1}
        if(pose==="sleep")return oval(31,40,26,14)||oval(39,35,18,14)
        let head=walking?41:34,down=pose==="stretch"?14:walking?5:0
        return oval(head,20+down,18,15)||oval(32,40,16,14)||
               (py>4+down&&py<17+down&&Math.abs(px-head)<16&&Math.abs(px-head)>7)||
               (walking&&oval(19,38,10,14))||oval(8,walking?24:36,6,13)||
               (pose==="play"&&oval(47,37,8,11))
    }
    HoverHandler {id:near;margin:15}
    MouseArea {
        id:grab;objectName:"grabNetCat"
        anchors.fill:parent
        hoverEnabled:true;preventStealing:true;acceptedButtons:Qt.LeftButton
        readonly property bool inside:cat.onFur(mouseX,mouseY)
        cursorShape:cat.held?Qt.ClosedHandCursor:inside?Qt.OpenHandCursor:Qt.ArrowCursor
        property point down
        onPressed:function(e){
            if(!cat.onFur(e.x,e.y)){e.accepted=false;return}
            down=mapToItem(cat.graph,e.x,e.y)
            cat.savedSpot=Qt.point(cat.cx,cat.cy)
        }
        onPositionChanged:function(e){
            if(!pressed)return
            let local=mapToItem(cat.graph,e.x,e.y)
            if(cat.held||Math.hypot(local.x-down.x,local.y-down.y)>4)cat.carry(local)
        }
        onReleased:function(e){
            let local=mapToItem(cat.graph,e.x,e.y)
            if(cat.held||Math.hypot(local.x-down.x,local.y-down.y)>4){
                cat.carry(local);cat.releaseHere()
            }else if(Theme.motion){cat.start("play")}
        }
        onCanceled:cat.cancel()
        ToolTip.visible:containsMouse&&inside&&!pressed&&!cat.landing&&!dismiss.hovered
        ToolTip.delay:1250
        ToolTip.text:"Нажмите, чтобы поиграть, или перетащите NetCat"
    }
    Btn {
        id:dismiss;objectName:"hideNetCat";compact:true;symbol:"x";outline:true
        anchors.right:parent.right;anchors.rightMargin:1;anchors.top:parent.top;anchors.topMargin:-5
        visible:!grab.pressed&&!cat.inAir&&cat.pose!=="land"&&(near.hovered||hovered||visualFocus)
        help:"Скрыть NetCat. Вернуть его можно в настройках."
        Accessible.name:"Скрыть NetCat"
        background:Rectangle {color:dismiss.hovered?Theme.tint:Theme.paper;radius:6;border.color:Theme.edge}
        onClicked:{cat.app.setCat(false);cat.app.message("NetCat скрыт. Чтобы вернуть его, откройте настройки.")}
    }
}
