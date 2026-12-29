import QtQuick
import QtQuick.Controls
import "NetCatPath.js" as Trail

// The sprite keeps its pixel size. Its centre travels with the network.
// The companion owns its clock and never advances the simulator or its RNG.
Item {
    id:cat
    objectName:"netCat"
    required property var graph
    readonly property var app:graph.app
    readonly property bool allowed:app.showCat&&graph.width>365&&graph.height>230&&!graph.sparse&&
        !graph.radioMode&&!app.simulation&&!app.reserveSample.phase&&(app.tool==="select"||app.tool==="hand")&&!app.modal
    readonly property bool held:pose==="held"
    readonly property bool walking:pose==="walk"
    readonly property bool inAir:held||pose==="fall"
    readonly property bool landing:pose==="land"||pose==="fall"||pose==="wash"
    readonly property bool interested:!returning&&(near.hovered||dismiss.hovered)
    readonly property bool moving:visible&&app.active&&Theme.motion&&!graph.viewDragging&&!shifted&&!waiting&&
        (inAir||landing||pose==="play"||(!interested&&!grab.pressed))
    readonly property var poses:["sit","walk","held","fall","land","wash","stretch","sleep","play","listen"]
    readonly property var annotations:allowed?sim.notes:[]
    // Both sheets run on the same clock. Classic turns by mirroring; neon
    // has a separate left stride so that its implant stays on the right.
    readonly property bool classic:app.classicCat
    readonly property bool flipped:classic&&direction<0
    readonly property int spriteRow:!Theme.motion?0:!classic&&walking&&direction<0?poses.length:Math.max(0,poses.indexOf(pose))
    readonly property bool compact:graph.width<540||graph.height<430
    width:compact?104:128;height:compact?91:112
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
    property real viewX:0
    property real viewY:0
    property real viewZoom:1
    property bool shifted:false
    property bool waiting:false
    property bool returning:false
    property bool playOnArrival:false
    readonly property bool inView:cx>-width/2&&cy>-height/2&&cx<graph.width+width/2&&cy<graph.height+height/2
    property var terrain:null
    property string layoutKey:""
    property var route:[]
    property int waypoint:0
    property point dropFrom:Qt.point(0,0)
    property point dropTo:Qt.point(0,0)
    property real fallMs:0
    property point savedSpot:Qt.point(0,0)
    x:Math.round(cx-width/2);y:Math.round(cy-height/2)
    visible:allowed&&placed&&(inView||returning)
    enabled:app.tool==="select"
    z:inAir?4:0
    Accessible.role:Accessible.Graphic
    Accessible.name:"NetCat"
    Accessible.description:"Нажмите, чтобы поиграть. Перенесите кота левой кнопкой мыши или скройте его крестиком."
    function start(next){
        pose=next;frame=0;elapsed=0
        if(next!=="held"){swing=0;velocity=0}
        if(next!=="walk"){route=[];waypoint=0;returning=false;playOnArrival=false}
    }
    function place(p){
        if(!p){placed=false;return}
        cx=p.x;cy=p.y;placed=true
    }
    function resetPosition(){
        returnDelay.stop();layoutDelay.stop()
        waiting=false;shifted=false;placed=false;start("sit")
        layoutLater()
    }
    // Reproject once per camera change. Do not rebuild obstacles on every
    // mouse move or clamp the centre to the window while the user is dragging.
    function cameraChanged(){
        const k=graph.zoom/viewZoom
        if(placed&&!grab.pressed&&!held){
            cx=graph.panX+(cx-viewX)*k
            cy=graph.panY+(cy-viewY)*k
            if(!shifted){
                shifted=true;waiting=false;returnDelay.stop()
                if(walking||pose==="fall")start("sit")
            }
        }
        viewX=graph.panX;viewY=graph.panY;viewZoom=graph.zoom
        if(allowed&&!graph.viewDragging)layoutDelay.restart()
    }
    function updateTerrain(){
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
        if(layoutKey===key&&terrain)return false
        layoutKey=key
        terrain=Trail.map(graph.width,graph.height,graph.topInset,graph.padBottom,width,height,boxes,segments,visits)
        return true
    }
    function returnToView(){
        const walk=Trail.approach(terrain,{x:cx,y:cy})
        // A wall may block every entrance. Try again on the next layout change.
        if(!walk){start("sit");waiting=true;return}
        waiting=false
        if(!Theme.motion){place(walk.path[walk.path.length-1]);start("sit");return}
        route=walk.path;waypoint=0;returning=true
        const dx=route[0].x-walk.from.x
        direction=dx?Math.sign(dx):walk.from.x<graph.width/2?1:-1
        place(walk.from);start("walk")
    }
    function relocate(due=false){
        if(!allowed||grab.pressed||graph.viewDragging)return
        const change=updateTerrain(),moved=shifted
        shifted=false
        if(!terrain){placed=false;return}
        if(placed&&(moved||waiting)&&(cx<terrain.left||cx>terrain.right||cy<terrain.top||cy>terrain.bottom)){
            if(moved){waiting=true;returnDelay.restart()}
            else if(due||!returnDelay.running)returnToView()
            return
        }
        if(waiting){returnDelay.stop();waiting=false}
        if(!change&&!moved&&placed)return
        if(returning){
            // A topology edit while entering can block the unfinished path.
            let here={x:cx,y:cy}
            for(let i=waypoint;i<route.length;i++){
                if(!Trail.free(terrain,route[i].x,route[i].y)||!Trail.clear(terrain,here,route[i])){
                    returnToView();return
                }
                here=route[i]
            }
            return
        }
        let goal=placed?{x:cx,y:cy}:{x:graph.width*.22,y:terrain.bottom-8}
        if(!placed||!Trail.free(terrain,cx,cy)||inAir){
            place(Trail.rest(terrain,goal));start("sit")
        }else if(walking)start("sit")
    }
    function layoutLater(){
        if(allowed&&!graph.viewDragging&&!layoutDelay.running)layoutDelay.start()
    }
    onAllowedChanged:{
        if(allowed)layoutLater()
        else{
            layoutDelay.stop();returnDelay.stop()
            // Pause in preferences. On return relocate() checks the map again
            // and keeps the current step if the canvas hasn't changed.
            if(app.modal!=="settings")resetPosition()
            else if(waiting)shifted=true
        }
    }
    Component.onCompleted:cameraChanged()
    onAnnotationsChanged:layoutLater()
    Connections {
        target:cat.graph
        function onWidthChanged(){cat.layoutLater()}
        function onHeightChanged(){cat.layoutLater()}
        function onPaintedNodesChanged(){cat.layoutLater()}
        function onPaintedWiresChanged(){cat.layoutLater()}
        function onBarriersChanged(){cat.layoutLater()}
        function onTopInsetChanged(){cat.layoutLater()}
        function onPadBottomChanged(){cat.layoutLater()}
        function onPanXChanged(){cat.cameraChanged()}
        function onPanYChanged(){cat.cameraChanged()}
        function onZoomChanged(){cat.cameraChanged()}
        function onViewDraggingChanged(){
            if(cat.graph.viewDragging)layoutDelay.stop()
            else cat.layoutLater()
        }
    }
    Connections {
        target:Theme
        function onMotionChanged(){
            if(!Theme.motion&&!cat.held){
                if(cat.returning)cat.place(cat.route[cat.route.length-1])
                cat.start("sit");cat.relocate()
            }
        }
    }
    Timer {id:layoutDelay;interval:105;onTriggered:cat.relocate()}
    // Unlike the pose clock this must also run when the sprite is off screen.
    Timer {id:returnDelay;interval:3400;onTriggered:cat.relocate(true)}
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
        if(!Theme.motion||waiting||shifted||graph.viewDragging)return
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
            frame=Math.floor(elapsed/(returning?35:69))%12
            // Feet plant for 7 frames per stride. Match travel to paw motion.
            let distance=ms*(returning ? .087 : .044)
            if(distance>=remaining){
                place(to)
                if(++waypoint===route.length){
                    rest++
                    start(playOnArrival?"play":rest%3===0?"stretch":"listen")
                }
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
        if(!held){waiting=false;shifted=false;start("held")}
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
        if(held){
            place(savedSpot);start("sit")
            if(allowed&&!Trail.free(terrain,cx,cy))returnToView()
        }
        layoutLater()
    }
    Rectangle {
        anchors.horizontalCenter:parent.horizontalCenter
        y:cat.height-height+(cat.pose==="fall"?Math.max(0,cat.dropTo.y-cat.cy):0)
        width:cat.width*(cat.walking ? .65:cat.pose==="sleep" ? .73:.51);height:cat.compact?5:6;radius:height/2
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
            Image {
                id:sheet
                source:!cat.app.showCat?"":cat.classic?"image://netcat/classic":"image://netcat/atlas"
                smooth:!cat.classic&&(cat.compact||cat.app.uiScale<1)
                width:cat.width*12;height:cat.height*(cat.poses.length+(cat.classic?0:1))
                mirror:cat.flipped
                readonly property int column:Theme.motion?cat.frame:0
                x:-(mirror?11-column:column)*cat.width
                y:-cat.spriteRow*cat.height
            }
            // Reflect the live arrow itself. The queue, frozen hops and the
            // lingering wire highlight have no position for NetCat to follow.
            Item {
                id:lens
                readonly property bool open:cat.pose==="sit"&&(cat.frame<3||cat.frame>5)
                readonly property var flight:cat.visible&&open&&Theme.motion&&!cat.interested&&!grab.pressed&&
                    cat.app.isPlaying&&cat.graph.flights.length?cat.graph.flights[0]:null
                // Follow the cyan pupil on the 64 × 56 original and the right
                // implant on the 128 × 112 neon frames, including breathing.
                transformOrigin:Item.TopLeft;scale:cat.width/128
                readonly property int classicX:55+(cat.frame>=1&&cat.frame<=3?2:cat.frame>=7&&cat.frame<=9?-2:0)
                x:scale*(cat.classic?(cat.flipped?128-classicX:classicX):72+(cat.frame===2?1:cat.frame===8?-1:0))
                y:scale*(cat.classic?(cat.frame>=1&&cat.frame<=5?39:41):37+(cat.frame===2?-1:cat.frame>=8&&cat.frame<=10?1:0))
                readonly property real dx:flight?flight.x-cat.x-x:0
                readonly property real dy:flight?flight.y-cat.y-y:0
                readonly property real distance:Math.hypot(dx,dy)
                readonly property color reflection:flight?Qt.lighter(flight.ink,Theme.dark?1:1.7):Theme.trace
                visible:!!flight&&flight.visible&&!flight.sticky&&distance<cat.width*1.35&&
                    flight.x>=0&&flight.x<cat.graph.width&&flight.y>=0&&flight.y<cat.graph.height
                opacity:visible?Math.min(1,(1.35-distance/cat.width)*1.8)*(Theme.dark ? .86:1):0
                Rectangle {visible:!cat.classic;x:10;y:0;width:3;height:2;color:lens.reflection}
                Item {
                    objectName:"packetGlint"
                    x:Math.round(3*lens.dx/Math.max(24,lens.distance))
                    y:Math.round(2*lens.dy/Math.max(24,lens.distance))
                    Rectangle {x:-3;width:7;height:1;color:cat.classic?Theme.trace:"#ffb1ea"}
                    Rectangle {y:-3;width:1;height:7;color:cat.classic?Theme.trace:"#ffb1ea"}
                    Rectangle {x:-1;y:-1;width:3;height:3;color:lens.reflection}
                    Rectangle {width:1;height:1;color:"white"}
                }
            }
        }
    }
    // Transparent corners and gaps between paws belong to the canvas.
    function onFur(x,y){
        if(held)return true
        return visible&&x>=0&&x<width&&y>=0&&y<height&&sheet.status===Image.Ready&&
               netCatArt.hit((x-sheet.x)/sheet.width,(y-sheet.y)/sheet.height,classic,sheet.mirror)
    }
    HoverHandler {id:near;margin:15}
    MouseArea {
        id:grab;objectName:"grabNetCat"
        anchors.fill:parent
        hoverEnabled:true;preventStealing:true;acceptedButtons:Qt.LeftButton
        readonly property bool inside:containsMouse&&cat.onFur(mouseX,mouseY)
        cursorShape:cat.held?Qt.ClosedHandCursor:inside?Qt.OpenHandCursor:Qt.ArrowCursor
        property point down
        onPressed:function(e){
            if(!cat.onFur(e.x,e.y)){e.accepted=false;return}
            returnDelay.stop()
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
            }else if(Theme.motion){
                if(cat.waiting)cat.returnToView()
                if(cat.returning)cat.playOnArrival=true
                else if(!cat.waiting)cat.start("play")
            }
            cat.layoutLater()
        }
        onCanceled:cat.cancel()
        ToolTip.visible:containsMouse&&inside&&!pressed&&!cat.landing&&!cat.returning&&!dismiss.hovered
        ToolTip.delay:1250
        ToolTip.text:"Нажмите, чтобы поиграть, или перетащите NetCat"
    }
    Btn {
        id:dismiss;objectName:"hideNetCat";compact:true;symbol:"x";outline:true
        width:26;height:26
        // Keep clear of the ears and the raised tail in either direction.
        readonly property bool leftSide:cat.classic?(cat.pose==="stretch")===cat.flipped:cat.pose==="stretch"
        x:leftSide?(cat.classic?-8:-3):cat.width-width+8
        y:-14
        visible:cat.enabled&&!grab.pressed&&!cat.inAir&&!cat.returning&&cat.pose!=="land"&&(near.hovered||hovered||visualFocus)
        help:"Скрыть NetCat. Вернуть его можно в настройках."
        Accessible.name:"Скрыть NetCat"
        background:Rectangle {
            color:dismiss.hovered?Theme.tint:Theme.paper;radius:6
            border.color:dismiss.visualFocus?Theme.accent:Theme.edge
            border.width:dismiss.visualFocus?2:1
        }
        onClicked:{cat.app.setCat(false);cat.app.message("NetCat скрыт. Чтобы вернуть его, откройте настройки.")}
    }
}
