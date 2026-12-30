pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
Rectangle {
    id: board
    objectName:"board"
    Keys.onEscapePressed:function(event){
        if(!app.freeKeys){event.accepted=false;return}
        if(abortDeviceDrag()){event.accepted=true;return}
        if(relief){relief=false;event.accepted=true;return}
        app.cancelTool();app.clearPick()
        event.accepted=true
    }
    required property var app
    color:Theme.desk
    clip:true
    property real zoom:1
    property real panX:0
    property real panY:0
    readonly property bool viewDragging:area.panning
    // Zoom changes distances on screen. Symbols and hit areas stay usable
    // even when a few metres of floor fill the entire viewport.
    property var planView:null
    readonly property bool planMode:planView!==null
    // Let a drag finish in the original viewport before showing the inspector.
    readonly property bool deferPick:planMode||(app.freeCanvas&&app.collapsed)
    readonly property real maxZoom:planMode?32:3.2
    readonly property real markerScale:planMode?Math.min(1,1/zoom):1
    readonly property real deviceScale:planMode?Math.min(1,.64/zoom):1
    readonly property real labelScale:planMode?1.32:legibility
    property bool snap:true
    property bool leftPan:true
    property bool grid:true
    // Keep the grid and the ruler on the same interval, even between zoom presets.
    readonly property real cellUnits:{
        if(planMode&&zoom>=7)return zoom>=14?1:2
        let step=Theme.unitsPerMetre/2
        while(step*Math.max(.012,zoom)<14)step*=2
        return step
    }
    readonly property real cellPixels:cellUnits*zoom
    readonly property string cellLabel:Theme.distanceLabel(cellUnits/Theme.unitsPerMetre)
    readonly property real snapUnits:snap?Math.min(20,cellUnits):1
    property bool showDistances:false
    readonly property int rangeOrigin:!displayRadio||!radios.length?0:
        meterTool&&reading.id?reading.id:radios.some(d=>d.id===app.selected)?app.selected:
        !showCoverage&&sources.length===1?sources[0].id:radios[0].id
    property bool fitted:true
    property bool showPorts:false
    property bool showCoverage:false
    readonly property var originalRadios:points.filter(d=>d.type==="ap"&&d.power&&d.wireless)
    property var preview:({})
    property real receiverPower:15
    readonly property var radios:originalRadios.map(d=>preview[d.id]?Object.assign({},d,preview[d.id]):d)
    readonly property bool measuredRoom:!radios.length||radios.some(d=>d.measured)
    readonly property var partitions:measuredRoom?sim.specimens:sim.materials
    property bool airPage:false
    property int receiverId:0
    // The map follows the client unless the user explicitly moves the probe.
    property int meterStorey:0
    property int drawingStorey:1
    readonly property var storeyNames:Array.from({length:16},(_,i)=>(i+1)+" этаж")
    readonly property bool multipleStoreys:points.some(d=>d.storey>1)||barriers.some(w=>w.storey>1)
    readonly property int radioStorey:{
        if(meterTool&&meterStorey)return meterStorey
        if(wallTool)return drawingStorey
        if(app.pane==="wall")return editedWall?.storey||app.info?.storey||1
        const owner=meterTool?(receiverId||meterId):(app.selected||0)
        if(owner&&(preview[owner]?.storey||nodes[owner]?.storey))
            return preview[owner]?.storey||nodes[owner]?.storey||1
        return radios.length===1?radios[0].storey||1:1
    }
    onRadioStoreyChanged:if(meterTool)Qt.callLater(readSignal)
    property int controller:0
    readonly property bool tuning:meterTool&&Object.keys(preview).length>0
    readonly property int controlId:airPage&&controller&&(radios.some(d=>d.id===controller)||receiverId===controller)?controller:airPage?reading.id||0:0
    property real carrierClock
    function tune(id,changes){
        let snapshot=Object.assign({},preview)
        if(changes)snapshot[id]=changes
        else delete snapshot[id]
        preview=snapshot
    }
    function clearTuning(){
        if(Object.keys(preview).length)preview=({})
    }
    function radioMap(){
        let map=Object.assign({},offsets)
        for(let id in preview)map[id]=Object.assign({},map[id]||{},preview[id])
        return map
    }
    onPreviewChanged:if(meterTool)readSignal()
    onReceiverPowerChanged:if(meterTool)readSignal()
    function pinReceiver(id){
        const point=pos(id)
        locked=true
        meterStorey=0
        receiverId=Theme.station(nodes[id]?.type)?id:0
        receiverPower=receiverId?preview[id]?.dbm??sim.info(id).radio?.powerDbm??15:15
        samplePoint=point
        readSignal()
    }
    function openAir(){
        if(!radios.length)return
        if(!meterTool){
            let chosen=app.info.type==="ap"?app.selected:app.info.radio?.ap||radios[0].id
            let station=points.find(d=>d.id===app.selected&&Theme.station(d.type))||
                        points.find(d=>d.ap===chosen)||points.find(d=>d.type==="laptop")
            startMeter()
            meterId=chosen
            if(station)pinReceiver(station.id)
        }
        if(!meterId)meterId=reading.id||radios[0].id
        locked=true;heatMap=false;pathsPage=false
        readSignal()
        if(!controller){
            const peers=(reading.neighbors||[]).filter(n=>n.interferes)
            controller=peers.sort((a,b)=>b.contribution-a.contribution)[0]?.id||meterId
        }
        airPage=true
    }
    function page(index){
        if(index===2){openAir();return}
        airPage=false;pathsPage=index===1
        if(pathsPage){showEchoes=true;heatMap=false}
    }
    NumberAnimation on carrierClock {
        from:0;to:3;duration:Math.round(6000000/Math.max(.15,Math.min(3,sim.speed)))
        loops:Animation.Infinite;running:board.displayRadio&&board.sources.length>0&&Theme.motion;paused:running&&!sim.running
    }
    property bool suppressCoverage:false
    property bool heatMap:false
    property bool locked:false
    property int materialIndex:3
    property int meterId:0
    property point samplePoint:Qt.point(0,0)
    property var reading:({})
    property var initialRadio:({})
    property point anchorPoint:Qt.point(0,0)
    function compareSignal(){
        if(!reading.id)return
        initialRadio=reading;anchorPoint=samplePoint
        let ap=reading.id
        app.cancelTool()
        showCoverage=true
        app.select(ap,"radio")
    }
    property bool showEchoes:true
    property int echoIndex:0
    property bool pathsPage:false
    // Diagnostic time for a single impulse, independent of the event engine.
    property bool pulseActive:false
    property real pulseMetres:0
    signal seekPulse(int rayIndex)
    onPathsPageChanged:if(!pathsPage)pulseActive=false
    onHeatMapChanged:if(heatMap)pulseActive=false
    property bool relief:false
    property bool naturalScale:false
    function demonstrateRoom(id,mode){
        if(id&&!radios.some(ap=>ap.id===id)){
            app.message("Выбранная точка недоступна. Проверьте питание и Wi-Fi.",true)
            return
        }
        showCoverage=true;suppressCoverage=false;heatMap=false;airPage=false;pulseActive=false
        if(!canProject){
            app.message(GraphicsInfo.api===GraphicsInfo.Software?
                "Для объёмного вида нужно аппаратное ускорение. Сигнал можно изучить на плане через «Замер».":
                "Включите точку доступа и откройте «Волны».",true)
            return
        }
        if(!planMode)togglePlan()
        relief=true
        const panel=surfaceView.item as WaveSurface
        if(panel)panel.demonstrate(id,mode)
    }
    // Coordinates of the optional true-scale patch. The room itself uses
    // all enabled radios, including those outside the current 2D viewport.
    property int patchSource:0
    property int patchStorey:0
    property point patchPoint
    property real patchHeight:1.5
    property bool patchBounces:false
    readonly property bool canProject:GraphicsInfo.api!==GraphicsInfo.Software&&
        !wallTool&&!pulseActive&&!heatMap&&!airPage&&displayRadio&&radios.length>0
    readonly property bool surfaceReady:!relief||!!(surfaceView.item as WaveSurface)?.ready
    readonly property int focusClient:{
        if(!relief)return 0
        if(meterTool)return receiverId
        if(Theme.station(app.info.type))return app.selected
        return points.find(p=>p.ap===sources[0]?.id&&Theme.station(p.type)&&(p.storey||1)===radioStorey)?.id||0
    }
    readonly property point focusPoint:{
        if(naturalScale&&patchSource)return patchPoint
        if(meterTool)return samplePoint
        if(focusClient)return pos(focusClient)
        const ap=pos(sources[0]?.id||0)
        return Qt.point(ap.x+30,ap.y)
    }
    onCanProjectChanged:if(!canProject&&relief)Qt.callLater(()=>{if(!canProject)relief=false})
    onReliefChanged:if(!relief){
        naturalScale=false;patchSource=0;patchStorey=0;patchHeight=1.5;patchBounces=false
    }
    onDisplayRadioChanged:if(!displayRadio)pulseActive=false
    Connections {
        target:board.app
        function onToolChanged(){board.relief=false;board.returnPoint=null}
        function onMovingChanged(){if(board.app.moving)board.relief=false}
    }
    property bool showZone:true
    function pinShadow(wallId,ap){
        const w=barriers.find(p=>p.id===wallId)
        if(!w||!radios.some(d=>d.id===ap)){
            app.message("Верните экран и точку доступа кнопкой «Сначала».")
            return false
        }
        startMeter()
        meterId=ap
        const src=pos(ap)
        // Aim just inside the nearer end. The probe can then be moved
        // towards the centre of the shadow without changing either wall.
        const nearA=Math.hypot(src.x-w.x,src.y-w.y)<Math.hypot(src.x-w.x2,src.y-w.y2)
        const offset=Math.min(.35,9/Math.max(1,Math.hypot(w.x2-w.x,w.y2-w.y)))
        const t=nearA?offset:1-offset
        const x=w.x+(w.x2-w.x)*t,y=w.y+(w.y2-w.y)*t
        let ratio=65/Math.max(1,Math.hypot(x-src.x,y-src.y))
        samplePoint=Qt.point(x+ratio*(x-src.x),y+ratio*(y-src.y))
        locked=true
        readSignal()
        page(1)
        echoIndex=reading.echoes?.length||0
        if(zoom*samplePoint.y+panY<topInset+45)panY=topInset+45-zoom*samplePoint.y
        return true
    }
    property real phase
    readonly property bool wallTool:app.tool==="wall"
    readonly property bool meterTool:app.tool==="meter"
    readonly property bool radioMode:wallTool||meterTool||(!suppressCoverage&&(planMode||showCoverage||app.pane==="wall"||app.info.type==="ap"||(Theme.station(app.info.type)&&app.section==="radio")))
    // The topology overview replaces only the 2D device delegates. Keep the
    // radio tools and the independently sampled 3D room for explicit Wi-Fi work.
    readonly property bool displayRadio:radioMode&&!hint&&
        (!sparse||relief||showCoverage||planMode||meterTool||wallTool)
    readonly property bool toolsVisible:displayRadio&&(radios.length||wallTool||meterTool)||(planMode&&!hint)
    onSuppressCoverageChanged:if(suppressCoverage&&planMode)togglePlan()
    readonly property bool radioReady:{
        if(!displayRadio)return true
        if(relief)return surfaceReady
        if(fields.count!==sources.length)return false
        for(let i=0;i<fields.count;++i){
            const field=fields.itemAt(i)
            if(!field?.ready||!field.coversView)return false
        }
        return true
    }
    readonly property var sources:{
        if(!displayRadio)return []
        if(relief&&naturalScale&&patchSource){
            const ap=radios.find(d=>d.id===patchSource)
            if(ap)return [ap]
        }
        if(meterTool&&reading.id)return radios.filter(d=>d.id===reading.id)
        if(relief){
            const chosen=radios.find(d=>d.id===app.selected)||radios.find(d=>d.id===app.info.radio?.ap)
            return chosen?[chosen]:radios.slice(0,1)
        }
        if(!showCoverage&&app.info.type==="ap")return radios.filter(d=>d.id===app.selected)
        if(!showCoverage&&Theme.station(app.info.type)&&app.info.radio?.ap)return radios.filter(d=>d.id===app.info.radio.ap)
        let active=radios.filter(d=>(d.x+d.radius)*zoom+panX>0&&(d.y+d.radius)*zoom+panY>0&&(d.x-d.radius)*zoom+panX<width&&(d.y-d.radius)*zoom+panY<height)
        return active.slice(0,8)
    }
    NumberAnimation on phase {
        from:0;to:1;duration:Math.round(35650/Math.max(.15,Math.min(3,sim.speed)))
        loops:Animation.Infinite;running:board.displayRadio&&board.sources.length>0&&Theme.motion;paused:running&&!sim.running
    }
    property var editedWall:null
    readonly property var barriers:sim.walls.map(w=>{
        if(editedWall?.id===w.id)return editedWall
        let p=offsets[w.id]
        return p?Object.assign({},w,{x:p.x,y:p.y,x2:w.x2+p.x-w.x,y2:w.y2+p.y-w.y}):w
    })
    readonly property var draftWall:{
        if(!wallTool||!area.pressed||area.panning)return null
        let data=partitions[materialIndex]||partitions[3]
        return Object.assign({},data,{storey:drawingStorey,x:align(worldX(area.down.x)),y:align(worldY(area.down.y)),x2:align(worldX(area.last.x)),y2:align(worldY(area.last.y))})
    }
    function startWall(i){
        drawingStorey=radioStorey
        suppressCoverage=false;showCoverage=true;materialIndex=Math.min(partitions.length-1,Math.max(0,i))
        app.changeTool("wall")
    }
    function startMeter(){
        let src=app.info.type==="ap"?app.selected:Theme.station(app.info.type)?app.info.radio?.ap||0:0
        let origin=Theme.station(app.info.type)?pos(app.selected):Qt.point(worldX(width/2),worldY(height/2))
        let client=Theme.station(app.info.type)?app.selected:0
        clearTuning();locked=false;suppressCoverage=false;showCoverage=true
        app.changeTool("meter");app.pane="meter";app.collapsed=false
        receiverId=client;receiverPower=client?sim.info(client).radio?.powerDbm??15:15
        meterId=src;samplePoint=origin;readSignal()
    }
    function readSignal(){
        if(!meterTool)return
        // A single, known transmitter remains measurable outside coverage too.
        const target=meterId||(radios.length===1?radios[0].id:0)
        if(Object.keys(preview).length){
            reading=sim.previewRadio(samplePoint.x,samplePoint.y,target,radioMap(),barriers,receiverPower,receiverId,radioStorey)||({})
        }else reading=sim.measureFor(samplePoint.x,samplePoint.y,target,receiverPower,receiverId,radioStorey)[0]||({})
    }
    function sampleHere(at,fixed){
        const p=Qt.point(worldX(at.x),worldY(at.y))
        if(fixed){
            const client=points.find(d=>Theme.station(d.type)&&Math.hypot(d.x-p.x,d.y-p.y)<35*deviceScale)
            if(client){pinReceiver(client.id);return}
        }
        if(receiverId){meterStorey=radioStorey;receiverId=0;receiverPower=15}
        locked=fixed;samplePoint=p;readSignal()
    }
    Timer {id:sampleTimer;interval:48;onTriggered:if(board.meterTool&&!board.locked&&!board.relief)board.sampleHere(board.pointer,false)}
    onPointerChanged:if(meterTool&&!locked&&!relief&&!sampleTimer.running&&pointer.y>62&&pointer.y<height-50)sampleTimer.start()
    onMeterToolChanged:if(!meterTool){reading={};locked=false;meterId=0;echoIndex=0;pathsPage=false;airPage=false;controller=0;receiverId=0;receiverPower=15;meterStorey=0;clearTuning()}
    Connections {
        id:boardEvents
        target:sim
        readonly property var network:target
        function onChanged(){
            if(board.initialRadio.id&&!network.info(board.initialRadio.id).type)board.initialRadio=({})
            if(board.meterTool)Qt.callLater(board.readSignal)
        }
        function onReset(){
            board.returnPoint=null
            board.abortDeviceDrag()
            companion.resetPosition()
            board.hoveredCable=0;board.hoverTarget=null;tooltip.hide("");guides.dragResult=null
            if(board.planMode)board.togglePlan()
            board.relief=false;board.showDistances=false;board.clearTuning()
            board.airPage=false;board.initialRadio=({})
            board.showCoverage=[13,14,15].includes(network.practiceId)||!!network.lesson.wavePractice
            board.suppressCoverage=false;board.heatMap=false;board.editedWall=null;board.offsets=({})
        }
    }
    Connections {
        target:board.app
        function onSelectedChanged(){
            board.returnPoint=null
            if(board.app.selected)board.suppressCoverage=false
        }
    }

    property var offsets:({})
    property var deviceDrag:null
    // Handle a modifier change even when the pointer stays perfectly still.
    Keys.onPressed:function(event){
        if(event.key===Qt.Key_Alt&&deviceDrag){deviceDrag.preview(deviceDrag.last,Qt.AltModifier);event.accepted=true}
        if(!canInspect||!app.canEdit)return
        const space=event.key===Qt.Key_Space&&event.modifiers===Qt.NoModifier
        if(space||event.key===Qt.Key_Menu||(event.key===Qt.Key_F10&&event.modifiers===Qt.ShiftModifier)){
            event.accepted=true
            if(!event.isAutoRepeat)inspect(space)
        }
    }
    Keys.onReleased:function(event){
        if(event.key===Qt.Key_Alt&&deviceDrag){deviceDrag.preview(deviceDrag.last,0);event.accepted=true}
    }
    function abortDeviceDrag(){
        if(!deviceDrag)return false
        deviceDrag.aborted=true
        deviceDrag=null;guides.dragResult=null;offsets=({})
        return true
    }
    property int hoveredCable:0
    // Keep a reference to the real hit area, including the end of a shared
    // wireless link. Do not copy every mouse move into the application state.
    property var hoverTarget:null
    readonly property int cableTarget:cabling&&hoverTarget?.isDevice?hoverTarget.targetId:0
    readonly property string cableTargetPort:cableTarget?hoverTarget.portName:""
    readonly property bool canInspect:app.tool==="select"&&!app.testing&&!app.moving&&!deviceDrag&&
        !area.pressed&&!hoverTarget?.pressed&&!!(hoverTarget||(sparse&&hover.hovered)||nodes[app.selected]||byWire[app.selected])
    function inspect(preview){
        const hit=hoverTarget
        // The menu key acts on the selection. Space previews whatever is
        // under the pointer, falling back to the selection in empty space.
        if(hit&&(preview||!app.selected)){
            app.quickActions.present(hit,hit.mouseX,hit.mouseY,hit.targetId,hit.portName||"",hit.linkId||0,preview)
            return
        }
        // In the overview there is no delegate for each device. Resolve the
        // closest marker once on invocation, never on every pointer movement.
        if(sparse&&hover.hovered&&(preview||!app.selected)){
            const p=hover.point.position,marker=overviewLayer.nearest(p.x,p.y)
            if(marker){app.quickActions.present(board,p.x,p.y,marker.id,"",0,preview);return}
        }
        const id=app.selected,wire=byWire[id]
        if(!nodes[id]&&!wire)return
        const a=pos(wire?wire.a:id),b=wire?pos(wire.b):a
        app.quickActions.present(board,Math.max(0,Math.min(width,panX+(a.x+b.x)*zoom/2)),
            Math.max(0,Math.min(height,panY+(a.y+b.y)*zoom/2)),id,"",0,preview)
    }
    function dismissTip(){tooltip.hide("")}
    // Trace only one path. A jack under the pointer takes precedence over
    // the cable selected in the inspector, including on parallel links.
    readonly property int inspectedWire:{
        if(app.testing||app.tool!=="select"||relief||Object.keys(offsets).length)return 0
        const id=app.quickActions.visible?app.quickActions.highlightedWire:tooltip.open?tooltip.line.id:hoveredCable||(app.pane==="wire"?app.selected:0)
        const line=byWire[id]
        return line&&line.kind!=="wifi"?line.id:0
    }
    property var points:sim.devices.slice()
    property var wires:sim.links.slice()
    property bool large:points.length>80||wires.length>160
    property bool sparse:large&&(zoom<.39||visibleNodes.length>120)
    property var visibleNodes:[]
    property var visibleWires:[]
    readonly property var paintedNodes:large?(sparse?[]:visibleNodes):points
    readonly property var paintedWires:large?(sparse?[]:visibleWires):wires
    // Measure neighbouring rows in the same pass as the horizontal limits.
    // Only captions move to make room. Chassis, jacks and RF coordinates stay put.
    readonly property var labelSlots:{
        let limits={}
        if(overview||paintedNodes.length<2)return limits
        const unit=labelScale*deviceScale
        let seats=paintedNodes.map(d=>({id:d.id,p:offsets[d.id]||d})).sort((a,b)=>a.p.x-b.p.x)
        for(const seat of seats)limits[seat.id]={width:152,above:Infinity,below:Infinity}
        for(let i=0;i<seats.length;i++){
            const a=seats[i]
            for(let j=i+1;j<seats.length;j++){
                const b=seats[j],span=Math.floor((b.p.x-a.p.x)/unit)-6
                if(span>=152)break
                const gap=Math.abs(b.p.y-a.p.y)/deviceScale
                if(gap<=(planMode?24:44)*labelScale){
                    limits[a.id].width=Math.max(32,Math.min(span,limits[a.id].width))
                    limits[b.id].width=Math.max(32,Math.min(span,limits[b.id].width))
                }else if(!planMode&&span<80){
                    const upper=limits[a.p.y<b.p.y?a.id:b.id]
                    const lower=limits[a.p.y<b.p.y?b.id:a.id]
                    upper.below=Math.min(upper.below,gap)
                    lower.above=Math.min(lower.above,gap)
                }
            }
        }
        return limits
    }
    // Updating a numeric Repeater model even by one rebuilt every socket
    // and label in the viewport. Keep delegates by document id across moves.
    // The device and cable maps in Bridge are ordered by id.
    ListModel {id:nodeRows}
    ListModel {id:wireRows}
    property bool viewportReady:false
    function updateRows(rows,items){
        if(!viewportReady)return
        let at=0
        for(let item of items){
            const id=item.id
            while(at<rows.count&&rows.get(at).objectKey<id)rows.remove(at)
            if(at>=rows.count||rows.get(at).objectKey!==id)rows.insert(at,{objectKey:id})
            ++at
        }
        if(at<rows.count)rows.remove(at,rows.count-at)
    }
    onPaintedNodesChanged:updateRows(nodeRows,paintedNodes)
    onPaintedWiresChanged:updateRows(wireRows,paintedWires)
    Component.onCompleted:{
        viewportReady=true
        updateRows(nodeRows,paintedNodes)
        updateRows(wireRows,paintedWires)
    }
    readonly property var wireSpacing:{
        let families={},offset={}
        for(let l of wires){
            let family=Math.min(l.a,l.b)+"-"+Math.max(l.a,l.b)
            if(!families[family])families[family]=[]
            families[family].push(l)
        }
        for(let family in families){
            let pack=families[family],step=Math.min(19,57/pack.length)
            for(let i=0;i<pack.length;i++)offset[pack[i].id]=(i-(pack.length-1)/2)*step
        }
        return offset
    }
    function wirePoint(wire,id){
        let v=pos(id),lane=(wireSpacing[wire]||0)*deviceScale
        if(!lane||!byWire[wire])return v
        let l=byWire[wire]
        let a=pos(Math.min(l.a,l.b)),b=pos(Math.max(l.a,l.b))
        let dx=b.x-a.x,dy=b.y-a.y,len=Math.max(1,Math.sqrt(dx*dx+dy*dy))
        return Qt.point(v.x-lane*dy/len,v.y+lane*dx/len)
    }
    property var nodes: {
        let map={}
        for(let d of points)map[d.id]=d
        return map
    }
    // Only explicit placements call this. Reopening a topology, changing
    // its viewport or restoring history must never start hundreds of cues.
    component DeviceMount:Item {required property Equipment equipment;required property Item caption}
    component WireMount:Item {required property Item caption;required property Repeater lamps}
    Component {id:connector;PatchLatch {network:boardEvents.network}}
    function latch(key){
        if(!Theme.motion||sparse||overview||!byWire[key]||byWire[key].kind==="wifi")return
        const index=paintedWires.findIndex(w=>w.id===key)
        const mount=index<0?null:(wireViews.itemAt(index) as WireMount)
        if(!mount)return
        const a=mount.lamps.itemAt(0),b=mount.lamps.itemAt(1)
        if(!a||!b)return
        const space=(b.x-a.x)/2
        connector.createObject(a,{side:0,link:key,room:space})
        connector.createObject(b,{side:1,link:key,room:space})
    }
    Component {id:arrival;DeviceArrival {graph:board}}
    property var variants:({})
    function welcomeDevice(key,kind){
        if(!Theme.motion||!nodes[key]?.power)return
        if(large)refreshViewport()
        const index=paintedNodes.findIndex(d=>d.id===key)
        const face=index<0?null:(deviceViews.itemAt(index) as DeviceMount)?.equipment
        if(!face&&!sparse)return
        const variant=variants[kind]||0
        variants[kind]=(variant+1)%3
        arrival.createObject(face||world,{tile:face||null,nodeKey:key,kind:kind,variant:variant})
    }
    property var flights:[]
    property var queue:[]
    property var active:({})
    property var trail:[]
    property var portStates:{
        let map={}
        for(let l of wires){map[l.a+"-"+l.pa]=l.left;map[l.b+"-"+l.pb]=l.right}
        return map
    }
    property var linkIds:{
        let map={}
        for(let l of wires){map[l.a+"-"+l.pa]=l.id;map[l.b+"-"+l.pb]=l.id}
        return map
    }
    PortTip {id:tooltip;objectName:"portTip";graph:board}
    onPointsChanged:{if(tooltip.device&&!nodes[tooltip.device])tooltip.hide("");Qt.callLater(refreshViewport)}
    property var byWire:{
        let map={}
        for(let l of wires)map[l.id]=l
        return map
    }
    property bool overview:zoom<.43
    property real legibility: Math.max(1,Math.min(1.43,.88/zoom))
    property color liveInk: active.decision&&(/отклонён|не найден|исчерпан|отключил|заблокирован/.test(active.decision))?Theme.red:active.proto==="ARP"?(Theme.dark?"#ffc566":"#b4660c"):active.proto==="ICMP"?(Theme.dark?"#73e8ff":"#00739e"):Theme.accent
    property var pointer:Qt.point(0,0)
    property bool cabling:app.tool==="cable"
    property bool placing:Theme.labels[app.tool]!==undefined
    property bool groupTool:app.tool==="group"
    property bool probing:app.tool==="probe"
    property bool hint:probing||cabling||placing||groupTool||app.tool==="note"||app.tool==="hand"
    property real topInset:hint||toolsVisible?60:10
    property int padBottom:58
    function worldX(x){return (x-panX)/zoom}
    function worldY(y){return (y-panY)/zoom}
    // A long wall at plan zoom can exceed a GPU texture. Rasterise only
    // the visible span, keeping the 9 px hatching and 14 px dashes in phase.
    function patternWindow(origin,dx,dy,length){
        if(!planMode||length<=4096)return {start:0,span:length}
        const span=Math.max(4096,Math.ceil(Math.hypot(width,height)/(zoom*markerScale))+252)
        if(length<=span)return {start:0,span:length}
        const cx=worldX(width/2)-origin.x,cy=worldY(height/2)-origin.y
        const center=(cx*dx+cy*dy)/(Math.max(.001,Math.hypot(dx,dy))*markerScale)
        const start=126*Math.floor(Math.max(0,Math.min(center,length)-span/2)/126)
        return {start:start,span:Math.min(length-start,span)}
    }
    function align(x){return Math.round(x/snapUnits)*snapUnits}
    function pos(id){
        let n=offsets[id]||nodes[id]
        return n?Qt.point(n.x,n.y):Qt.point(0,0)
    }
    function togglePlan(){
        const saved=planView
        if(!saved){
            planView={zoom:zoom,x:panX,y:panY,w:width,h:height,fitted:fitted}
            fit()
            return
        }
        fitted=false
        planView=null
        zoom=saved.zoom
        panX=saved.x+(width-saved.w)/2
        panY=saved.y+(height-saved.h)/2
        fitted=saved.fitted
        if(fitted&&(width!==saved.w||height!==saved.h))fit()
    }
    function fitPlan(){
        // Frame physical endpoints, with a screen-space margin for names.
        // A radio horizon or a large group note must not shrink a small room.
        let left=Infinity,top=Infinity,right=-Infinity,bottom=-Infinity
        const include=(x,y)=>{
            left=Math.min(left,x);right=Math.max(right,x)
            top=Math.min(top,y);bottom=Math.max(bottom,y)
        }
        for(const d of points)include(d.x,d.y)
        for(const w of sim.walls){include(w.x,w.y);include(w.x2,w.y2)}
        if(!isFinite(left)){left=-40;right=40;top=-30;bottom=30}
        const available=height-topInset-padBottom,cx=(left+right)/2,cy=(top+bottom)/2
        let target=Math.min(maxZoom,(width-48)/Math.max(20,right-left),(available-48)/Math.max(20,bottom-top))
        // Only reserve a full caption margin where there is a device rather
        // than a wall at the outside edge of the floor.
        for(const d of points){
            if(d.x!==cx)target=Math.min(target,(width/2-72)/Math.abs(d.x-cx))
            if(d.y!==cy)target=Math.min(target,(available/2-48)/Math.abs(d.y-cy))
        }
        zoom=Math.max(.012,target)
        panX=Math.round(width/2-cx*zoom)
        panY=Math.round(topInset+available/2-cy*zoom)
        fitted=true
    }
    function fit(){
        if(width<1||height<1)return
        if(planMode){fitPlan();return}
        let minX=Infinity,minY=Infinity,maxX=-Infinity,maxY=-Infinity
        for(let d of points){minX=Math.min(minX,d.x-84);maxX=Math.max(maxX,d.x+84);minY=Math.min(minY,d.y-43);maxY=Math.max(maxY,d.y+91)}
        for(let w of sim.walls){minX=Math.min(minX,w.x-22,w.x2-22);maxX=Math.max(maxX,w.x+22,w.x2+22);minY=Math.min(minY,w.y-22,w.y2-22);maxY=Math.max(maxY,w.y+22,w.y2+22)}
        for(let n of sim.notes){minX=Math.min(minX,n.x);minY=Math.min(minY,n.y);maxX=Math.max(maxX,n.x+(n.w||196));maxY=Math.max(maxY,n.y+(n.h||48))}
        if(radioMode&&!large)for(let d of radios){
            if(!showCoverage&&!Theme.station(app.info.type)&&app.selected!==d.id)continue
            // A room is framed by its devices, never by the horizon of an ideal radio.
            let r=d.measured?132:d.radius
            minX=Math.min(minX,d.x-r);maxX=Math.max(maxX,d.x+r)
            minY=Math.min(minY,d.y-r);maxY=Math.max(maxY,d.y+r)
        }
        if(minX===Infinity){minX=-200;maxX=200;minY=-130;maxY=130}
        zoom=Math.max(.012,Math.min(1.16,(width-48)/Math.max(1,maxX-minX),(height-topInset-padBottom-36)/Math.max(1,maxY-minY)))
        panX=Math.round(width/2-(minX+maxX)*zoom/2)
        panY=Math.round(topInset+(height-topInset-padBottom)/2-(minY+maxY)*zoom/2)
        fitted=true
    }
    function centerDevice(d){fitted=false;zoom=Math.max(zoom,1);panX=width/2-d.x*zoom;panY=height/2-d.y*zoom}
    function endpointVisible(id){
        const p=pos(id),x=panX+p.x*zoom,y=panY+p.y*zoom
        return x>=60&&x<=width-60&&y>=topInset+36&&y<=height-padBottom-56&&!overview
    }
    function revealEndpoint(id){
        if(app.selected!==id||!nodes[id]||endpointVisible(id))return
        const p=pos(id)
        fitted=false
        if(overview)zoom=1
        panX=width/2-p.x*zoom;panY=height/2-p.y*zoom
    }
    // Keep one return point only when following a cable moved the viewport.
    // Store its world centre so opening the inspector cannot skew the return.
    property var returnPoint:null
    function followEnd(wire,far){
        const next=far?wire.b:wire.a,origin=far?wire.a:wire.b
        const tab=wire.kind==="wifi"?"radio":"config"
        const spot={id:origin,port:far?wire.pa:wire.pb,tab:tab,remote:next,wire:wire.id,
            x:worldX(width/2),y:worldY(height/2),zoom:zoom}
        const farAway=!endpointVisible(next)
        app.select(next,tab,far?wire.pb:wire.pa)
        Qt.callLater(()=>{
            if(board.app.selected!==next||!board.nodes[next]||!board.byWire[spot.wire])return
            if(!farAway&&board.endpointVisible(next))return
            board.revealEndpoint(next)
            board.returnPoint=spot
            returnTimer.restart()
        })
    }
    function goBack(){
        const p=returnPoint
        if(!p||!nodes[p.id])return
        returnPoint=null
        app.select(p.id,p.tab,p.port)
        fitted=false;zoom=Math.min(maxZoom,p.zoom)
        panX=width/2-p.x*zoom;panY=height/2-p.y*zoom
        revealEndpoint(p.id)
        forceActiveFocus()
    }
    function toggleCoverage(){
        if(meterTool||wallTool)app.cancelTool()
        if(displayRadio){showCoverage=false;suppressCoverage=true}
        else {suppressCoverage=false;showCoverage=true;fit()}
    }
    function scaleAt(factor,x,y){
        let wx=worldX(x),wy=worldY(y)
        zoom=Math.max(.012,Math.min(maxZoom,zoom*factor))
        panX=x-wx*zoom;panY=y-wy*zoom;fitted=false
    }
    readonly property bool previewing:guides.preview
    function placement(x,y,keys){return guides.place(x,y,keys)}
    function drag(ids,dx,dy,keys=0,devices=false){
        let updated={}
        if(devices&&ids.length===1&&nodes[ids[0]]){
            const d=nodes[ids[0]]
            const spot=guides.place(d.x+dx/zoom,d.y+dy/zoom,keys,d.id)
            updated[d.id]={id:d.id,x:spot.x,y:spot.y}
            offsets=updated
            guides.dragResult=spot
            return
        }
        guides.dragResult=null
        for(let id of ids){
            let d=nodes[id]||sim.notes.find(n=>n.id===id)||sim.walls.find(n=>n.id===id)
            if(d)updated[id]={id:id,x:d.x+align(dx/zoom),y:d.y+align(dy/zoom)}
        }
        offsets=updated
    }
    function finishDrag(){
        let items=Object.keys(offsets).map(k=>offsets[k])
        guides.dragResult=null
        offsets={}
        if(items.length){fitted=false;sim.moveItems(items);uiAudio.play("place")}
    }
    function fly(wire,dir,proto,serial){
        if(!visible||app.pane==="reserve")return
        let entry=sim.hop(serial)
        if(!entry.serial)return
        if(app.simulation){
            if((app.filterWire>0&&wire!==app.filterWire)||(app.protocol&&proto!==app.protocol))return
            display(entry);return
        }
        if(!Theme.motion){app.traceStep(serial);return}
        let background=["STP","RSTP","PVST+","Rapid PVST+","OSPF","OSPFv3","RIP","EIGRP","HSRP","HSRPv2","PAgP","LACP","DTP","VTP"].includes(proto)
        if(background&&(app.hasProbe&&(app.stream||app.probeResult.running)||queue.length>2))return
        if(queue.length>=22)queue.splice(0,queue.length-16)
        queue.push(entry)
        if(!flights.length)nextVisual()
    }
    function nextVisual(){
        if(!queue.length||!sim.running||app.simulation||flights.length)return
        let entry=queue.shift()
        // Compress bursts but keep the length difference for a given load.
        const pressure=queue.length>15 ? .5:queue.length>8 ? .67:1
        liveDuration=Math.max(80,Math.round((entry.visualMs||320)*pressure))
        display(entry)
    }
    function display(entry,sticky=false){
        if(!entry||!byWire[entry.wire])return
        if(app.simulation)for(let f of flights)if(f){f.visible=false;f.destroy()}
        if(app.simulation)flights=[]
        active=entry
        if(!sticky){
            app.traceStep(entry.serial)
            if(!entry.finished)updateDecision.restart()
        }
        if(trail.length&&trail[trail.length-1].b!==entry.a)trail=[]
        trail=trail.slice(-4).concat(entry)
        let item=packetView.createObject(board,{entry:entry,sticky:sticky||!sim.running,
            delay:app.simulation?Math.round((entry.visualMs||320)*1.65):liveDuration})
        flights=flights.concat(item)
        if(Theme.motion&&!item.sticky&&!entry.radio){
            txDevice=entry.a;txWire=entry.wire;txOff.restart()
        }
        clearActive.stop()
    }
    // Two short, shared LED pulses per visible hop. The receive pulse
    // requires an actual delivery, including when a link loses a frame.
    property int txDevice:0
    property int txWire:0
    property int rxDevice:0
    property int rxWire:0
    Timer {id:txOff;interval:120;onTriggered:board.txDevice=0}
    Timer {id:rxOff;interval:145;onTriggered:board.rxDevice=0}
    function received(entry){
        if(!Theme.motion||entry.radio||!byWire[entry.wire])return
        const finalState=entry.finished?entry:sim.hop(entry.serial)
        if(!finalState.received||finalState.lost)return
        rxDevice=entry.b;rxWire=entry.wire;rxOff.restart()
    }
    function focusFrame(entry){clearPackets();display(entry,true)}
    function clearPackets(){
        clearActive.stop();queue=[];trail=[];active=({})
        txOff.stop();rxOff.stop();txDevice=0;rxDevice=0
        for(let f of flights)if(f){f.visible=false;f.destroy()}
        flights=[]
    }
    property int liveDuration:320
    Timer {id:updateDecision;interval:80;onTriggered:{
        if(app.currentHop.serial)app.currentHop=sim.hop(app.currentHop.serial)
    }}
    Timer {
        id:clearActive
        // Count from arrival. A pause longer than the whole flight must not
        // leave its highlight stuck on a cable forever.
        interval:app.simulation?Math.max(150,Math.round(220/sim.speed)):660
        onTriggered:if(sim.running&&!board.flights.length){board.active=({});board.trail=[]}
    }
    Connections {target:sim;function onPlayback(){
        // Frames captured by a manual step during a pause can be queued
        // before there is an active flight. Start that queue on resume.
        if(sim.running&&board.flights.length&&board.flights[0].sticky)board.clearPackets()
        if(sim.running&&!app.simulation&&!board.flights.length)board.nextVisual()
        if(sim.running&&board.active.serial&&!board.flights.length)clearActive.restart()
    }}
    function refreshViewport(){
        if(!large||zoom<.39){visibleNodes=[];visibleWires=[];return}
        let left=worldX(-200),top=worldY(-200),right=worldX(width+200),bottom=worldY(height+200)
        let view=points.filter(p=>p.x>=left&&p.y>=top&&p.x<=right&&p.y<=bottom)
        if(view.length>120){visibleNodes=view;visibleWires=[];return}
        if(view.length!==visibleNodes.length||view.some((v,i)=>v!==visibleNodes[i]))visibleNodes=view
        let links=wires.filter(l=>{
            let a=nodes[l.a],b=nodes[l.b]
            return a&&b&&Math.min(a.x,b.x)<right&&Math.max(a.x,b.x)>left&&Math.min(a.y,b.y)<bottom&&Math.max(a.y,b.y)>top
        })
        if(links.length!==visibleWires.length||links.some((v,i)=>v!==visibleWires[i]))visibleWires=links
    }
    function repaint(){surface.requestPaint();if(large&&!refreshTimer.running)refreshTimer.start()}
    Timer{id:refreshTimer;interval:125;onTriggered:board.refreshViewport()}
    onWiresChanged:Qt.callLater(refreshViewport)
    property real previousWidth:0
    property real previousHeight:0
    property bool previousCollapse:false
    // A click in the overview can open the inspector and then zoom to a node
    // in the same event. A queued resize must respect that newer camera choice.
    function refitIfNeeded(){if(fitted)fit()}
    onWidthChanged:{
        const panelChange=previousCollapse!==app.collapsed
        previousCollapse=app.collapsed
        if(fitted)Qt.callLater(refitIfNeeded)
        else if(previousWidth>0){
            // Opening and closing the inspector must not pan a manual view.
            // Move only as far as necessary to reveal an obscured selection.
            if(panelChange&&app.freeCanvas&&!planMode){
                if(!app.collapsed&&app.selected){
                    const item=nodes[app.selected]||sim.notes.find(n=>n.id===app.selected)||sim.walls.find(n=>n.id===app.selected)
                    const wire=byWire[app.selected]
                    if(wire){
                        // Keep both devices in frame after latching the cable.
                        // A deliberately zoomed-in span stays at the same scale.
                        const a=pos(wire.a).x*zoom,b=pos(wire.b).x*zoom
                        const left=Math.min(a,b),right=Math.max(a,b)
                        const margin=Math.max(72,58*zoom)
                        if(right-left+2*margin<=width&&left+panX>=0&&right+panX<=previousWidth)
                            panX=Math.max(margin-left,Math.min(panX,width-margin-right))
                        else if(left+panX>width-margin&&left+panX<previousWidth)
                            panX=width-margin-left
                    }else if(item)panX=Math.min(panX,width-72-(item.x+(item.x2??item.x))*.5*zoom)
                }
            }else panX+=(width-previousWidth)/2
        }
        previousWidth=width;Qt.callLater(refreshViewport)
    }
    onHeightChanged:{
        if(fitted)Qt.callLater(refitIfNeeded)
        else if(previousHeight>0)panY+=(height-previousHeight)/2
        previousHeight=height;Qt.callLater(refreshViewport)
    }
    onRadioModeChanged:if(fitted)Qt.callLater(refitIfNeeded)
    onTopInsetChanged:if(fitted)Qt.callLater(refitIfNeeded)
    onZoomChanged:{tooltip.hide("");repaint()}
    onPanXChanged:{tooltip.hide("");repaint()}
    onPanYChanged:{tooltip.hide("");repaint()}
    onGridChanged:repaint()
    Connections {target:Theme;function onDarkChanged(){surface.requestPaint()}}
    Canvas {
        id:surface;anchors.fill:parent
        opacity:board.displayRadio&&!board.heatMap?.65:1
        onPaint:{
            let ctx=getContext("2d");ctx.reset()
            if(!board.grid)return
            const step=board.cellPixels
            ctx.strokeStyle=Theme.dark?"#212b35":"#e7ebee";ctx.lineWidth=1;ctx.beginPath()
            for(let x=board.panX%step;x<width;x+=step){ctx.moveTo(Math.round(x)+.5,0);ctx.lineTo(Math.round(x)+.5,height)}
            for(let y=board.panY%step;y<height;y+=step){ctx.moveTo(0,Math.round(y)+.5);ctx.lineTo(width,Math.round(y)+.5)}
            ctx.stroke()
        }
    }
    TopologyOverview {id:overviewLayer;graph:board;visible:board.sparse;anchors.fill:parent}
    WheelHandler {
        onWheel:function(e){board.scaleAt(e.angleDelta.y>0?1.12:1/1.12,point.position.x,point.position.y);e.accepted=true}
    }
    HoverHandler {id: hover; onPointChanged: board.pointer=point.position}
    MouseArea {
        id:area;anchors.fill:parent;acceptedButtons:Qt.LeftButton|Qt.MiddleButton|Qt.RightButton
        property point down
        property point last
        // Keep the initiating button and operation fixed until release.
        property int gestureButton:Qt.NoButton
        property string gesture:""
        readonly property bool panning:gesture==="pan"
        readonly property bool boxing:gesture==="box"
        cursorShape:panning?Qt.ClosedHandCursor:boxing?Qt.CrossCursor:app.tool==="hand"?Qt.OpenHandCursor:
                    board.hint||board.wallTool||board.meterTool?Qt.CrossCursor:Qt.ArrowCursor
        onPressed:function(e){
            if(gestureButton!==Qt.NoButton)return
            down=last=Qt.point(e.x,e.y)
            gestureButton=e.button
            if(e.button===Qt.RightButton){
                if(board.app.tool==="select")gesture="context"
                else app.cancelTool()
                return
            }
            board.forceActiveFocus()
            if(app.tool==="select"){
                const left=e.button===Qt.LeftButton
                const frame=left&&(e.modifiers&(Qt.ShiftModifier|Qt.ControlModifier))
                gesture=left===board.leftPan&&!frame?"waitPan":"waitBox"
            }else if(e.button===Qt.MiddleButton||app.tool==="hand")gesture="pan"
            else if(board.groupTool)gesture="waitBox"
            else if(board.wallTool)board.fitted=false
        }
        function updateGesture(x,y){
            last=Qt.point(x,y)
            const dx=x-down.x,dy=y-down.y
            if(dx*dx+dy*dy>=36){
                if(gesture==="waitPan")gesture="pan"
                else if(gesture==="waitBox")gesture="box"
            }
            if(panning&&(dx||dy)){
                board.fitted=false
                board.panX+=dx;board.panY+=dy
                down=last
            }
        }
        onPositionChanged:function(e){updateGesture(e.x,e.y)}
        onReleased:function(e){
            if(e.button!==gestureButton)return
            updateGesture(e.x,e.y)
            const wasBox=boxing,wasPan=panning,context=gesture==="context"
            gesture="";gestureButton=Qt.NoButton
            if(context&&Math.hypot(e.x-down.x,e.y-down.y)<6){
                const marker=board.sparse?overviewLayer.nearest(e.x,e.y):null
                board.app.quickActions.present(area,e.x,e.y,marker?.id||0)
            }
            if(wasPan||(!wasBox&&e.button!==Qt.LeftButton))return
            let x=board.worldX(e.x),y=board.worldY(e.y)
            if(board.wallTool){
                let spec=Object.assign({},board.partitions[board.materialIndex]||board.partitions[3],{x:board.align(board.worldX(down.x)),y:board.align(board.worldY(down.y)),x2:board.align(x),y2:board.align(y)})
                spec.storey=board.drawingStorey
                let id=sim.wall(spec)
                if(id>0)uiAudio.play("wall")
                if(id>0&&!(e.modifiers&Qt.ShiftModifier)){app.cancelTool();app.select(id)}
                return
            }
            if(board.meterTool){board.sampleHere(Qt.point(e.x,e.y),true);return}
            if(wasBox){
                if(board.groupTool){
                    app.pendingNote={x:board.worldX(box.x),y:board.worldY(box.y),w:Math.max(100,box.width/board.zoom),h:Math.max(80,box.height/board.zoom)}
                    app.openModal("note")
                }else{
                    let ids=[]
                    for(let n of sim.devices.concat(sim.notes,sim.walls)){
                        let px=n.x*board.zoom+board.panX,py=n.y*board.zoom+board.panY
                        if(px>=box.x&&px<=box.x+box.width&&py>=box.y&&py<=box.y+box.height)ids.push(n.id)
                    }
                    app.selectMany(ids)
                }
            }else if(board.placing)app.put(app.tool,x,y,e.modifiers)
            else if(app.tool==="note"||board.groupTool){app.pendingNote={x:x,y:y,w:board.groupTool?280:0,h:board.groupTool?180:0};app.openModal("note")}
            else if(board.sparse){
                let found=overviewLayer.nearest(e.x,e.y)
                if(found){app.clickNode(found.id,e.modifiers);board.centerDevice(found)}
                else if(board.cabling||board.probing)app.sourceId=0
                else app.clearPick()
            }
            else if(board.cabling||board.probing)app.sourceId=0
            else app.clearPick()
        }
        onCanceled:{gesture="";gestureButton=Qt.NoButton}
    }
    Item {
        x:board.panX;y:board.panY;scale:board.zoom;transformOrigin:Item.TopLeft
        Repeater {
            id:noteBoxes
            model:sim.notes
            delegate:Rectangle {
                id:note
                readonly property real titleBottom:caption.y+caption.height
                required property var modelData
                property bool group:modelData.w>0
                property bool selected:app.selection.includes(modelData.id)
                x:(board.offsets[modelData.id]||modelData).x;y:(board.offsets[modelData.id]||modelData).y
                width:group?modelData.w:Math.min(230,caption.implicitWidth+26)
                height:group?modelData.h:caption.height+16
                radius:group?10:4
                color:group?(Theme.dark?"#94212d36":"#b9ffffff"):(Theme.dark?"#594725":"#fff2c6")
                border.color:selected?Theme.accent:group?(Theme.dark?"#425665":"#c5d2db"):(Theme.dark?"#785c27":"#ddc47b")
                border.width:selected?2:1
                Txt {
                    id:caption;objectName:"noteCaption"+note.modelData.id
                    x:groupSafe?16:12;y:groupSafe?13:8
                    property bool groupSafe:note.group
                    width:parent.width-2*x;text:note.modelData.text;font.pixelSize:(groupSafe?14:13)*board.legibility
                    color:groupSafe?Theme.sub:Theme.ink;font.weight:groupSafe?Font.DemiBold:Font.Normal
                    wrapMode:Text.Wrap;maximumLineCount:groupSafe?2:14;elide:Text.ElideRight
                }
                MouseArea{
                    width:parent.width;height:note.group?44:parent.height
                    enabled:app.tool==="select";cursorShape:Qt.SizeAllCursor
                    property point down
                    property var members:[]
                    property bool deferPick:false
                    onPressed:function(e){
                        down=mapToItem(board,e.x,e.y)
                        const multi=e.modifiers&(Qt.ControlModifier|Qt.ShiftModifier)
                        deferPick=board.deferPick&&!note.selected&&!multi
                        if(!deferPick&&(!note.selected||multi))app.clickNode(note.modelData.id,e.modifiers)
                        members=deferPick?[note.modelData.id]:app.selection.slice()
                        if(note.group&&!(e.modifiers&Qt.AltModifier)){
                            for(let d of board.points){
                                if(!members.includes(d.id)&&d.x>=note.x&&d.x<=note.x+note.width&&d.y>=note.y&&d.y<=note.y+note.height)members.push(d.id)
                            }
                        }
                    }
                    onPositionChanged:function(e){if(!pressed)return;let p=mapToItem(board,e.x,e.y);board.drag(members,p.x-down.x,p.y-down.y)}
                    onReleased:{
                        const pick=deferPick?note.modelData.id:0
                        board.finishDrag()
                        if(pick)app.select(pick)
                    }
                    onCanceled:board.offsets=({})
                }
            }
        }
    }
    NetCat {id:companion;graph:board}
    BenchGuides {
        id:guides;graph:board
        inside:hover.hovered&&!area.panning
        modifiers:hover.point.modifiers
    }
    Item {
        id:world
        x:board.panX;y:board.panY;scale:board.zoom;transformOrigin:Item.TopLeft
        Repeater {
            id:fields
            model:board.relief?0:board.sources.length
            delegate:RadioField {
                required property int index
                graph:board;radio:board.sources[index]||({})
            }
        }
        Loader {
            active:board.showDistances&&board.rangeOrigin!==0
            x:-board.panX/board.zoom;y:-board.panY/board.zoom
            scale:1/board.zoom;transformOrigin:Item.TopLeft
            width:board.width;height:board.height
            sourceComponent:DistanceRings {graph:board;badge:meterRay.badgeRect}
        }
        Repeater {
            model:board.sparse&&!board.displayRadio?0:board.barriers.length
            delegate:Partition{
                required property int index
                graph:board;spec:board.barriers[index]||({x:0,y:0,x2:0,y2:0})
                // In the plan a wall can be grabbed where a link crosses it.
                z:board.planMode?(selected?1.5:1):0
                enabled:!board.planMode||(spec.storey||1)===board.radioStorey
                opacity:board.displayRadio&&!selected&&(spec.storey||1)!==board.radioStorey ? 0.28 : 1
            }
        }
        Partition {graph:board;visible:!!board.draftWall;draft:true;spec:board.draftWall||({x:0,y:0,x2:0,y2:0,title:""})}
        Loader{
            active:app.pane==="planner"&&!!app.plan.name
            sourceComponent:Component{PlanOverlay{graph:board}}
        }
        Repeater {
            id:wireViews
            model:wireRows
            delegate:WireMount {
                id:wire
                caption:wireCaption
                lamps:ends
                required property int objectKey
                property var modelData:board.byWire[objectKey]||({})
                visible:modelData.id!==undefined
                property var a:board.wirePoint(modelData.id,modelData.a)
                property var b:board.wirePoint(modelData.id,modelData.b)
                // Work in local pixels from endpoint A so that dashes, LEDs
                // and mouse targets stay small without moving endpoint B.
                scale:board.markerScale
                property real dx:(b.x-a.x)/scale
                property real dy:(b.y-a.y)/scale
                property real len:Math.sqrt(dx*dx+dy*dy)
                property bool selected:app.selection.includes(modelData.id)
                property bool traced:board.inspectedWire>0&&board.inspectedWire===objectKey
                property bool hot:traced||wireMouse.containsMouse||(selected&&!board.app.testing&&!board.inspectedWire)
                readonly property bool failed:app.testing?app.reserve.wire===modelData.id&&app.reserveSample.phase===1:!!modelData.cut
                readonly property int pathIndex:app.testing?app.reservePath.indexOf(modelData.id):-1
                readonly property bool highlighted:pathIndex>=0
                opacity:app.testing&&!highlighted&&!failed ? .39 : 1
                property bool wireless:modelData.kind==="wifi"
                property bool activeNow:!app.testing&&modelData.id===board.active.wire
                property bool recent:!app.testing&&board.trail.some(r=>r.wire===modelData.id)
                property bool down:app.testing?failed:modelData.left==="down"||modelData.right==="down"
                x:a.x;y:a.y
                Item{
                    id:cableAxis
                    width:wire.len;height:16;y:-8
                    transformOrigin:Item.Left;rotation:Math.atan2(wire.dy,wire.dx)*180/Math.PI
                    Rectangle {
                        visible:!wire.wireless||wire.activeNow||wire.recent||wire.highlighted
                        width:parent.width;height:wire.activeNow||wire.highlighted?5:wire.hot?4:wire.recent?3:2.3;anchors.verticalCenter:parent.verticalCenter;radius:2
                        color:wire.failed||wire.down?Theme.red:wire.highlighted?(app.reserveSample.ok?Theme.green:Theme.amber):wire.hot?Theme.accent:wire.activeNow?board.liveInk:wire.recent?Theme.green:Theme.dark?"#8499aa":"#687f90"
                        opacity:wire.down ? .64 : 1
                        Behavior on color {enabled:Theme.motion;ColorAnimation {duration:100}}
                    }
                    Rectangle {
                        visible:wire.activeNow && !wire.down;anchors.verticalCenter:parent.verticalCenter
                        width:parent.width;height:12;color:board.liveInk;opacity:.13;radius:6
                    }
                    Canvas {
                        visible:wire.wireless&&!wire.activeNow&&!wire.recent&&!wire.highlighted
                        property color tint:wire.hot?Theme.accent:wire.modelData.left==="joining"?Theme.amber:Theme.device("ap")
                        readonly property var strip:board.planMode&&parent.width>4096?
                            board.patternWindow(wire.a,wire.dx,wire.dy,parent.width):null
                        x:strip?.start??0;width:strip?.span??parent.width;height:parent.height
                        onTintChanged:requestPaint()
                        onVisibleChanged:if(visible)requestPaint()
                        onWidthChanged:if(visible)requestPaint()
                        onPaint:{
                            if(!visible)return
                            let ctx=getContext("2d");ctx.reset();ctx.strokeStyle=tint;ctx.lineWidth=2.5
                            ctx.beginPath();for(let x=0;x<width;x+=14){ctx.moveTo(x,8);ctx.lineTo(Math.min(width,x+7),8)}ctx.stroke()
                        }
                    }
                    Rectangle {
                        visible:wire.failed||wire.highlighted
                        width:24*board.legibility;height:width;radius:width/2;anchors.centerIn:parent
                        color:wire.failed?Theme.red:app.reserveSample.ok?Theme.green:Theme.amber
                        border.color:Theme.paper;border.width:2
                        rotation:-parent.rotation
                        Glyph {visible:wire.failed;anchors.centerIn:parent;symbol:"x";ink:Theme.dark?Theme.navy:"white";size:17}
                        Txt {visible:!wire.failed;anchors.centerIn:parent;text:wire.pathIndex+1;strong:true;font.pixelSize:Math.round(13*board.legibility);color:Theme.dark?Theme.navy:"white"}
                    }
                    MouseArea {
                        objectName:"wire"+wire.modelData.id
                        id:wireMouse;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                        enabled:app.tool==="select"
                        readonly property int targetId:wire.objectKey
                        acceptedButtons:Qt.LeftButton|Qt.RightButton
                        onEntered:{board.hoverTarget=wireMouse;if(!wire.wireless)board.hoveredCable=targetId}
                        onExited:{
                            if(board.hoverTarget===wireMouse)board.hoverTarget=null
                            if(board.hoveredCable===targetId)board.hoveredCable=0
                        }
                        onClicked:function(e){
                            if(e.button===Qt.RightButton)board.app.quickActions.present(wireMouse,e.x,e.y,targetId)
                            else app.select(targetId)
                        }
                    }
                    Repeater {
                        id:ends
                        model:2
                        delegate:Rectangle{
                            required property int index
                            id:led
                            property int device:index?wire.modelData.b||0:wire.modelData.a||0
                            property string port:index?wire.modelData.pb||"":wire.modelData.pa||""
                            property string token:"end"+wire.modelData.id+"x"+index
                            readonly property bool below:Math.abs(wire.dy)>Math.abs(wire.dx)&&((index===0&&wire.dy>0)||(index===1&&wire.dy<0))
                            property real offset:Math.min(wire.len*.38,(below?96:board.nodes[device]?.type==="switch"?60:50)*board.deviceScale/wire.scale)
                            x:(index?wire.len-offset:offset)-width/2;y:(cableAxis.height-height)/2
                            width:12;height:12;radius:6;color:wire.failed?Theme.red:wire.highlighted?Theme.green:Theme.status(index?wire.modelData.right:wire.modelData.left)
                            border.color:Theme.paper;border.width:2
                            Rectangle {
                                objectName:"wireHalo"+wire.objectKey+"-"+led.index
                                visible:wire.traced
                                anchors.centerIn:parent;width:parent.width+6;height:width;radius:width/2
                                color:"transparent";border.width:1.6;border.color:wire.failed||wire.down?Theme.red:Theme.accent
                            }
                            MouseArea{
                                id:lampHit
                                objectName:"wireLed"+wire.modelData.id+"-"+led.index
                                anchors.fill:parent;anchors.margins:-4
                                enabled:app.tool==="select"||board.cabling
                                hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                                readonly property int targetId:led.device
                                readonly property string portName:led.port
                                readonly property int linkId:wire.objectKey
                                acceptedButtons:board.cabling?Qt.LeftButton:Qt.LeftButton|Qt.RightButton
                                onEntered:{
                                    board.hoverTarget=lampHit
                                    tooltip.pointTo(led.device,led.port,mapToItem(board,mouseX,mouseY),led.token)
                                }
                                onExited:{if(board.hoverTarget===lampHit)board.hoverTarget=null;tooltip.hide(led.token)}
                                onPressed:tooltip.hide(led.token)
                                onClicked:function(e){
                                    if(e.button===Qt.RightButton){board.app.quickActions.present(lampHit,e.x,e.y,targetId,portName,linkId);return}
                                    if(board.cabling){app.message("Этот порт уже занят. Выберите свободный.",true);return}
                                    let p=sim.info(led.device).ports?.find(p=>p.name===led.port)
                                    uiAudio.play("select");app.select(led.device,p?.radio?"radio":"config",led.port)
                                }
                            }
                        }
                    }
                }
                Rectangle {
                    id:wireCaption
                    visible:!tooltip.open&&((wire.wireless&&wire.hot)||(board.showPorts&&board.zoom>=.52&&(!board.wireSpacing[wire.modelData.id]||wire.hot)))&&
                            (wire.wireless||!wire.hot)
                    x:wire.dx/2-width/2;y:wire.dy/2-height-7
                    scale:board.legibility
                    width:portText.width+12;height:23;color:Theme.paper;border.color:Theme.edge;radius:4
                    Txt {id:portText;anchors.centerIn:parent;small:true;mono:true;text:wire.wireless?(board.nodes[wire.modelData.b]?.signal||0)+" дБм":(wire.modelData.pa||"")+" ↔ "+(wire.modelData.pb||"")}
                }
            }
        }
        Loader {
            id:payOut
            active:board.cabling&&app.sourceId>0&&!!board.nodes[app.sourceId]
            x:-board.panX/board.zoom;y:-board.panY/board.zoom
            scale:1/board.zoom;transformOrigin:Item.TopLeft
            width:board.width;height:board.height
            sourceComponent:ReelCable {graph:board}
        }
        Repeater {
            id:deviceViews
            model:nodeRows
            delegate:DeviceMount {
                id:dev
                equipment:tile
                caption:labelBox
                required property int objectKey
                property var modelData:board.nodes[objectKey]||({name:"",type:""})
                visible:modelData.id!==undefined
                property int uid:modelData.id||0
                property bool selected:app.selection.includes(uid)||app.sourceId===uid
                property color deviceInk:Theme.device(modelData.type)
                property bool passing:board.active.b===uid||board.active.a===uid
                property bool warned:app.pane==="issues" && app.problems.some(p=>p.id===uid)
                property bool incompatible:board.cabling&&app.sourceId>0&&app.sourceId!==uid&&(
                    (app.cableType==="straight"||app.cableType==="cross")&&
                    (["switch","ap"].includes(modelData.type)===["switch","ap"].includes(board.nodes[app.sourceId]?.type))!==(app.cableType==="cross") ||
                    !(sim.info(uid).ports||[]).some(p=>!p.sub&&!p.loopback&&!p.gre&&!p.used&&!p.radio))
                x:board.pos(uid).x;y:board.pos(uid).y
                z:board.planMode?2:0
                scale:board.deviceScale
                opacity:modelData.power?1:.64
                Rectangle {
                    visible:dev.passing
                    anchors.centerIn:tile;width:tile.width+13;height:tile.height+13
                    radius:tile.radius+6;color:board.liveInk;opacity:0.14
                }
                Rectangle {
                    visible:dev.uid===app.study.focusId&&!dev.selected&&board.zoom>.48
                    anchors.centerIn:tile;width:tile.width+13;height:tile.height+13
                    color:"transparent";border.width:2;border.color:Theme.green;radius:tile.radius+5
                    Glyph {symbol:"caret-down";size:19;ink:Theme.green;anchors.horizontalCenter:parent.horizontalCenter;y:-21}
                }
                Equipment {
                    id:tile;anchors.centerIn:parent
                    graph:board;item:dev.modelData;selected:dev.selected
                    over:board.app.quickActions.visible?board.app.quickActions.subject===dev.uid:
                        dragArea.containsMouse||board.returnPoint?.remote===dev.uid
                    passing:dev.passing;warning:dev.warned||dev.incompatible
                    hoveredPort:board.app.quickActions.visible?board.app.quickActions.highlightedPort:
                        dragArea.portName||(board.returnPoint?.remote===dev.uid?board.app.desiredPort:"")
                }
                Rectangle {
                    id:adjusting
                    objectName:"powerMark"+dev.uid
                    visible:dev.uid>0&&board.controlId===dev.uid
                    readonly property bool client:dev.uid===board.receiverId
                    readonly property color ink:client||dev.uid===board.reading.id?Theme.device("ap"):Theme.dark?"#ff8b9b":"#b5264e"
                    anchors.centerIn:tile;width:tile.width+10;height:tile.height+10
                    color:"transparent";border.width:2*board.legibility;border.color:ink;radius:tile.radius+4
                    Rectangle {
                        anchors.horizontalCenter:parent.horizontalCenter
                        anchors.bottom:parent.top;anchors.bottomMargin:4
                        width:markText.implicitWidth+14;height:22;radius:5;color:Theme.paper
                        border.color:parent.ink
                        scale:1/(board.zoom*dev.scale);transformOrigin:Item.Bottom
                        Txt {
                            id:markText;anchors.centerIn:parent;strong:true;font.pixelSize:12;mono:true
                            color:adjusting.ink
                            text:!adjusting.visible?"":(adjusting.client?board.receiverPower:board.preview[dev.uid]?.dbm??dev.modelData.dbm??15).toString().replace(".",",")+" дБм"
                        }
                    }
                }
                Rectangle {
                    id:labelBox
                    objectName:"labelBox"+dev.uid
                    readonly property var slot:board.labelSlots[dev.uid]
                    readonly property real available:slot?.width??152
                    readonly property real reach:38+42*scale
                    readonly property bool crowded:!!slot&&slot.below<reach+36
                    readonly property bool above:crowded&&slot.above>2*reach+4&&!adjusting.visible&&
                        dev.uid!==app.study.focusId&&board.panY+(dev.y-reach*dev.scale)*board.zoom>=board.topInset
                    visible:!board.overview||dev.selected
                    y:above?-38-height*scale:38;x:-width/2;scale:board.labelScale;transformOrigin:Item.Top
                    width:Math.min(available,Math.max(nodeTitle.implicitWidth,addr.visible?addr.implicitWidth:0)+10)
                    height:addr.visible?42:23;radius:3;color:Theme.dark?"#ed202b35":"#f5ffffff"
                    Txt {
                        id:nodeTitle;width:parent.width-6;height:22;anchors.horizontalCenter:parent.horizontalCenter
                        horizontalAlignment:Text.AlignHCenter;elide:Text.ElideRight;text:dev.modelData.name
                        font.pixelSize:15;fontSizeMode:Text.HorizontalFit;minimumPixelSize:12
                        strong:true;color:dev.selected?Theme.accent:Theme.ink
                    }
                    Txt {
                        id:addr;objectName:"nodeAddress"+dev.uid
                        y:22;anchors.horizontalCenter:parent.horizontalCenter;mono:true;muted:true;font.pixelSize:13
                        text:{
                            if(dev.modelData.type==="ap")return (dev.modelData.ssid||"")+
                                (board.multipleStoreys&&board.displayRadio?" · "+(dev.modelData.storey||1)+" эт.":"")
                            if(app.pane==="guide"&&app.showingFlow&&app.hasProbe){
                                if(dev.uid===app.sourceProbe&&app.probeResult.sourceIp)return app.probeResult.sourceIp
                                if(dev.uid===app.targetProbe&&app.probeResult.ip)return app.probeResult.ip
                            }
                            return dev.modelData.ip||dev.modelData.ip6||""
                        }
                        width:Math.min(parent.width-8,implicitWidth);elide:Text.ElideMiddle
                        visible:!board.planMode&&text!==""&&board.zoom>=.52&&!board.app.testing&&
                            (!labelBox.crowded||labelBox.above)&&labelBox.available>=58&&
                            (labelBox.available>=152||implicitWidth+8<=labelBox.available)
                    }
                }
                MouseArea{
                    id:dragArea;objectName:"node"+dev.uid;x:-width/2;y:-34;width:Math.max(76,tile.width+4);height:94;hoverEnabled:true
                    enabled:app.tool==="select"||board.cabling||board.probing
                    cursorShape:board.probing?(Theme.hosts.includes(dev.modelData.type)?Qt.CrossCursor:Qt.ForbiddenCursor):board.cabling?(dev.incompatible?Qt.ForbiddenCursor:Qt.CrossCursor):pressed?Qt.ClosedHandCursor:Qt.PointingHandCursor
                    property point down
                    property bool dragging:false
                    property bool aborted:false
                    property point last
                    property var members:[]
                    property bool keepLesson:false
                    property string token:"node"+dev.uid
                    readonly property int targetId:dev.uid
                    readonly property bool isDevice:true
                    property string portName:""
                    function hoverPort(x,y){
                        let point=mapToItem(tile,x,y)
                        portName=board.probing&&!tile.multiple?"":tile.portAt(point.x,point.y)
                        tooltip.pointTo(dev.uid,portName,mapToItem(board,x,y),token)
                    }
                    onEntered:{board.hoverTarget=dragArea;hoverPort(mouseX,mouseY)}
                    onExited:{if(board.hoverTarget===dragArea)board.hoverTarget=null;portName="";tooltip.hide(token)}
                    ToolTip.visible:containsMouse&&!pressed&&!portName&&!tooltip.open&&!app.quickActions.visible;ToolTip.delay:625
                    ToolTip.text:board.probing?(!Theme.hosts.includes(dev.modelData.type)?"Выберите конечный узел":!dev.modelData.ip&&!dev.modelData.ip6?"Настроить адрес":app.sourceId?"Получатель ICMP":"Отправитель ICMP"):dev.incompatible?"Порт занят или нужен другой кабель":Theme.labels[dev.modelData.type]+" · "+dev.modelData.name+
                        (dev.modelData.type==="ap"&&dev.modelData.ssid?"\nСеть   "+dev.modelData.ssid:"")+
                        (dev.modelData.ip?"\nIPv4   "+dev.modelData.ip:"")+(dev.modelData.ip6?"\nIPv6   "+dev.modelData.ip6:"")+"\n"+(board.cabling?"Выбрать конец кабеля":"ПКМ · Действия     Пробел · Обзор")
                    function preview(p,keys){
                        last=p
                        board.drag(members,p.x-down.x,p.y-down.y,keys,true)
                    }
                    onPressed:function(e){
                        board.forceActiveFocus();hoverPort(e.x,e.y);tooltip.hide(token)
                        down=mapToItem(board,e.x,e.y);dragging=false;keepLesson=false;aborted=false
                    }
                    onPositionChanged:function(e){
                        if(!pressed){hoverPort(e.x,e.y);return}
                        if(aborted||board.cabling||board.probing)return
                        let p=mapToItem(board,e.x,e.y)
                        if(!dragging&&Math.abs(p.x-down.x)+Math.abs(p.y-down.y)<4)return
                        // Keep the live readings in view during a radio exercise.
                        // A click still opens the inspector and a group stays selected.
                        if(!dragging){
                            keepLesson=dev.modelData.type==="ap"&&board.app.pane==="lab"&&sim.lesson.wavePractice===true
                            if(!dev.selected&&!board.deferPick&&!keepLesson)board.app.select(dev.uid)
                            members=(board.deferPick||keepLesson)&&!dev.selected?[dev.uid]:board.app.selection.slice()
                            board.deviceDrag=dragArea
                        }
                        dragging=true
                        preview(p,e.modifiers)
                    }
                    onReleased:function(e){
                        if(aborted)return
                        if(dragging){
                            const pick=board.deferPick&&!dev.selected&&!keepLesson?dev.uid:0
                            if(board.deviceDrag===dragArea)preview(mapToItem(board,e.x,e.y),e.modifiers)
                            board.deviceDrag=null
                            board.finishDrag()
                            if(pick)board.app.select(pick)
                            return
                        }
                        if(!dev.incompatible&&(!board.cabling||!app.sourceId))uiAudio.play(dev.modelData.type)
                        if(dev.incompatible){app.message("Проверьте свободные порты или смените тип кабеля.",true);return}
                        if(board.probing){
                            hoverPort(e.x,e.y)
                            app.clickNode(dev.uid,e.modifiers,portName)
                        }else if(portName&&!(e.modifiers&(Qt.ControlModifier|Qt.ShiftModifier))){
                            if(board.cabling){
                                if(board.linkIds[dev.uid+"-"+portName]){
                                    // In the first guided builds the learner is asked to click the
                                    // body of a switch. Its centre overlaps an actual jack.
                                    let guide=app.study,step=guide.step
                                    if(guide.starting&&guide.open&&step.action==="cable"&&app.cableType==="auto"&&
                                            app.sourceId===step.id&&Number(step.extra)===dev.uid&&dev.modelData.type==="switch"){
                                        app.clickNode(dev.uid,e.modifiers)
                                        if(app.pane==="wire")app.message("Этот разъём занят. Кабель подключён к свободному порту.")
                                    }else app.message("Порт занят. Выберите свободный индикатор.",true)
                                    return
                                }
                                app.clickNode(dev.uid,e.modifiers,portName)
                            }else app.select(dev.uid,tile.radio?"radio":"config",portName)
                        }else app.clickNode(dev.uid,e.modifiers)
                    }
                    onDoubleClicked:function(e){if(!board.cabling&&!board.probing){app.select(dev.uid,"cli");dragging=true}}
                    onCanceled:if(board.deviceDrag===dragArea)board.abortDeviceDrag()
                }
                MouseArea {
                    anchors.fill:dragArea
                    enabled:app.tool==="select"&&!app.testing
                    acceptedButtons:Qt.RightButton
                    onClicked:function(e){
                        const p=mapToItem(tile,e.x,e.y)
                        board.app.quickActions.present(this,e.x,e.y,dev.uid,tile.portAt(p.x,p.y))
                    }
                }
            }
        }
        MeterRay {id:meterRay;graph:board;visible:board.meterTool;z:board.planMode?3:0}
    }
    // The popup takes one snapshot of visible chassis and labels at opening.
    // Moving the mouse through its rows must not move the menu underneath it.
    function menuBounds(){
        const boxes=[]
        for(let i=0;i<deviceViews.count;i++){
            const mount=deviceViews.itemAt(i) as DeviceMount
            if(!mount?.visible)continue
            const face=mount.equipment,caption=mount.caption
            const r=face.mapToItem(app.surface,0,0,face.width,face.height)
            const name=caption.visible?caption.mapToItem(app.surface,0,0,caption.width,caption.height):r
            boxes.push({id:face.uid,left:Math.min(r.x,name.x)-9,right:Math.max(r.x+r.width,name.x+name.width)+9,
                        top:Math.min(r.y,name.y)-9,bottom:Math.max(r.y+r.height,name.y+name.height)+9})
        }
        return boxes
    }
    // Return the occupied vertical intervals for this measurement only.
    // Include a group's actual wrapped title, not the whole background.
    function titleBands(left,right,includeDevices=false){
        const blocked=[]
        for(let i=0;i<noteBoxes.count;i++){
            const item=noteBoxes.itemAt(i)
            if(!item||item.x*zoom+panX>right||(item.x+item.width)*zoom+panX<left)continue
            const start=item.y*zoom+panY
            blocked.push({top:start-5,bottom:start+(item.group?item.titleBottom:item.height)*zoom+5})
        }
        if(!includeDevices)return blocked
        function reserve(item){
            if(!item?.visible)return
            const rect=item.mapToItem(board,0,0,item.width,item.height)
            if(rect.x<=right+5&&rect.x+rect.width>=left-5)
                blocked.push({top:rect.y-6,bottom:rect.y+rect.height+6})
        }
        for(let i=0;i<deviceViews.count;i++){
            const mount=deviceViews.itemAt(i) as DeviceMount
            if(!mount?.visible)continue
            reserve(mount.equipment)
            reserve(mount.caption)
        }
        if(showPorts)for(let i=0;i<wireViews.count;i++)
            reserve((wireViews.itemAt(i) as WireMount)?.caption)
        return blocked
    }
    CablePreview {graph:board;reel:payOut.item as ReelCable;visible:!tooltip.open&&!app.testing&&!app.quickActions.visible}
    RadioMonitor {objectName:"radioMonitor";graph:board}
    Rectangle {
        visible:app.testing;anchors.horizontalCenter:parent.horizontalCenter;y:12;color:Theme.paper;radius:5;border.color:Theme.edge;width:stageTitle.implicitWidth+24;height:35
        Txt {id:stageTitle;anchors.centerIn:parent;strong:true;text:"Копия сети    ·    "+(["До обрыва","Обрыв","После возврата"][app.reserveSample.phase]||"")+"    ·    "+(app.returnRoute?"Ответ":"Запрос");font.pixelSize:13}
    }
    Rectangle {
        id:redrawNote
        visible:!board.radioReady&&delayPassed
        property bool delayPassed:false
        anchors.left:parent.left;anchors.leftMargin:14;anchors.bottom:parent.bottom
        anchors.bottomMargin:board.heatMap&&board.width>560?96:60
        radius:4;color:Theme.paper;border.color:Theme.edge;width:redrawCaption.implicitWidth+20;height:26
        Txt {id:redrawCaption;anchors.centerIn:parent;small:true;text:"Обновляем покрытие…"}
        Timer {
            running:!board.radioReady;interval:220
            onTriggered:redrawNote.delayPassed=true
        }
        Connections {target:board;function onRadioReadyChanged(){if(board.radioReady)redrawNote.delayPassed=false}}
    }
    Loader {
        id:surfaceView
        anchors.fill:parent;z:20;active:board.relief&&board.canProject
        sourceComponent:WaveSurface{graph:board}
    }
    RadioTools {graph:board;visible:board.toolsVisible&&!board.relief;y:12;anchors.horizontalCenter:parent.horizontalCenter;z:8}
    Rectangle {
        visible:board.displayRadio&&board.heatMap&&board.sources.length>0&&board.width>560
        anchors.left:parent.left;anchors.leftMargin:14;anchors.bottom:parent.bottom;anchors.bottomMargin:60
        radius:4;color:Theme.paper;border.color:Theme.edge;width:key.width+20;height:30
        Row{
            id:key;anchors.centerIn:parent;spacing:7
            Txt {text:"Запас";small:true;muted:true}
            Repeater{
                model:[["#df6318","0"],["#dbad28","+8"],["#118c80","+20"],["#245bbd","+32 дБ"]]
                delegate:Row{
                    required property var modelData
                    spacing:4
                    Rectangle{width:12;height:12;radius:1;color:parent.modelData[0];anchors.verticalCenter:parent.verticalCenter}
                    Txt{text:parent.modelData[1];small:true;mono:true}
                }
            }
        }
    }
    Component {
        id:packetView
        Item {
            id:packet;objectName:"flight"
            required property var entry
            required property bool sticky
            required property int delay
            property point a:board.wirePoint(entry.wire,entry.a)
            property point b:board.wirePoint(entry.wire,entry.b)
            property real progress:sticky ? .5:0
            readonly property real t:Theme.motion?pad+(1-2*pad)*progress:.5
            property real dx:(b.x-a.x)*board.zoom
            property real dy:(b.y-a.y)*board.zoom
            property real len:Math.sqrt(dx*dx+dy*dy)
            property real pad:Math.min(.46,46*board.zoom*board.deviceScale/Math.max(1,len))
            property color ink:board.liveInk
            x:board.panX+a.x*board.zoom+dx*t
            y:board.panY+a.y*board.zoom+dy*t
            z:5
            Item {
                rotation:Math.atan2(packet.dy,packet.dx)*180/Math.PI
                Rectangle {
                    width:23;height:23;x:-11.5;y:-11.5;radius:12;color:packet.ink
                    border.color:Theme.paper;border.width:2
                    Glyph {symbol:"arrow-right";ink:Theme.dark?Theme.navy:"white";size:15;anchors.centerIn:parent}
                }
            }
            Rectangle {
                x:-width/2;y:-43;width:nameTag.width+22;height:24;radius:5;color:Theme.navy
                border.color:packet.ink;visible:board.active.serial===packet.entry.serial && packet.len>64
                Txt {id:nameTag;text:packet.entry.proto;strong:true;color:"white";small:true;anchors.centerIn:parent}
                MouseArea {
                    anchors.fill:parent;enabled:app.tool==="select"
                    cursorShape:Qt.PointingHandCursor;onClicked:app.showPacket(packet.entry.serial)
                }
            }
            // Only the visible arrow and its label open the packet. Leave the
            // surrounding wire selectable, including while probing or cabling.
            MouseArea {
                x:-13;y:-13;width:26;height:26;enabled:app.tool==="select"
                cursorShape:Qt.PointingHandCursor;onClicked:app.showPacket(packet.entry.serial)
            }
            FrameAnimation {
                running:packet.visible&&!packet.sticky&&sim.running
                onTriggered:{
                    let speed=app.simulation?sim.speed:1
                    packet.progress=Math.min(1,packet.progress+Math.min(.15,frameTime)*1000*speed/packet.delay)
                    if(packet.progress===1){
                        board.received(packet.entry)
                        packet.visible=false;board.flights=board.flights.filter(x=>x!==packet);packet.destroy()
                        if(!app.simulation)board.nextVisual()
                        if(!board.flights.length)clearActive.restart()
                    }
                }
            }
        }
    }
    Rectangle {
        id:box;visible:area.boxing
        x:Math.min(area.down.x,area.last.x);y:Math.min(area.down.y,area.last.y)
        width:Math.abs(area.down.x-area.last.x);height:Math.abs(area.down.y-area.last.y)
        border.color:Theme.accent;color:"#16d34621"
    }
    Column {
        visible:!sim.devices.length&&!sim.notes.length&&!sim.walls.length&&!board.previewing
        anchors.centerIn:parent;spacing:10
        Glyph {symbol:"graph";size:62;ink:Theme.sub;anchors.horizontalCenter:parent.horizontalCenter}
        Txt {text:"Добавьте первое устройство";font.pixelSize:21;strong:true;anchors.horizontalCenter:parent.horizontalCenter}
        Txt {text:"Перетащите ПК из панели слева или откройте пример.";muted:true;font.pixelSize:13}
        Btn {symbol:"graduation-cap";text:"Выбрать пример";outline:true;anchors.horizontalCenter:parent.horizontalCenter;onClicked:app.openModal("library")}
    }
    Timer {
        id:returnTimer;interval:7500
        onTriggered:if(backButton.hovered||backButton.activeFocus)restart();else board.returnPoint=null
    }
    Rectangle {
        id:returnNotice
        readonly property var point:board.returnPoint
        visible:!!point&&!!board.nodes[point.id]&&!!board.byWire[point.wire]&&!board.hint&&
            !board.relief&&!app.quickActions.visible&&!app.modal&&!app.moving
        anchors.horizontalCenter:parent.horizontalCenter;y:board.topInset+4
        height:36;width:backButton.implicitWidth+8;radius:7
        color:Theme.paper;border.color:Theme.edge
        Btn {
            id:backButton;objectName:"backToSocket";compact:true;anchors.centerIn:parent;symbol:"arrow-left"
            readonly property string origin:board.nodes[returnNotice.point?.id]?.name||""
            text:"Назад к "+backFont.elidedText(origin,Qt.ElideMiddle,Math.max(40,board.width-200))+
                "  ·  "+(returnNotice.point?.port||"")
            help:"Вернуться к исходному разъёму  ·  Alt+←"
            onClicked:board.goBack()
            FontMetrics {id:backFont;font.family:Theme.family;font.pixelSize:12;font.weight:Font.Medium}
        }
        Shortcut {sequence:"Alt+Left";enabled:returnNotice.visible&&board.app.canEdit;onActivated:board.goBack()}
    }
    Rectangle {
        visible:board.hint
        y:12;anchors.horizontalCenter:parent.horizontalCenter;radius:6
        width:Math.min(board.width-20,actionText.implicitWidth+54);height:40;color:Theme.navy
        Txt {id:actionText;x:14;width:parent.width-52;anchors.verticalCenter:parent.verticalCenter;elide:Text.ElideRight;color:"white";font.pixelSize:13
            text:board.probing?(app.sourceId?"Выберите получателя ping от "+(board.nodes[app.sourceId]?.name||""):"Выберите отправителя ping на схеме"):board.cabling?(app.sourceId?"Теперь выберите второе устройство":"Выберите первое устройство"):board.groupTool?"Растяните рамку вокруг сети":app.tool==="hand"?"Перетащите холст мышью":app.tool==="note"?"Выберите место для заметки":"Разместите устройство: "+(Theme.labels[app.tool]||"")}
        Btn {anchors.right:parent.right;anchors.verticalCenter:parent.verticalCenter;compact:true;inverse:true;symbol:"x";onClicked:app.cancelTool();help:"Отменить  ·  Esc"}
    }
    Rectangle {
        anchors.left:parent.left;anchors.leftMargin:14;anchors.bottom:parent.bottom;anchors.bottomMargin:14
        height:38;width:zoomControls.width+8;color:Theme.paper;radius:6;border.color:Theme.edge
        Row {
            id:zoomControls;anchors.centerIn:parent;spacing:2
            Btn {symbol:"minus";compact:true;help:"Отдалить";onClicked:board.scaleAt(1/1.2,board.width/2,board.height/2)}
            Btn {text:Math.round(board.zoom*100)+"%";width:54;compact:true;help:"Установить 100%";onClicked:board.scaleAt(1/board.zoom,board.width/2,board.height/2)}
            Btn {symbol:"plus";compact:true;help:"Приблизить";onClicked:board.scaleAt(1.2,board.width/2,board.height/2)}
            Btn {symbol:"corners-out";compact:true;help:"Вся схема  ·  Ctrl+0";onClicked:board.fit()}
            Btn {objectName:"Сетка";symbol:"grid-four";compact:true;active:board.grid;help:(board.grid?"Скрыть":"Показать")+" сетку. Сторона клетки — "+board.cellLabel+".";onClicked:{board.grid=!board.grid;app.remember()}}
            Rectangle {visible:ruler.visible;anchors.verticalCenter:parent.verticalCenter;width:1;height:22;color:Theme.edge}
            ScaleBar {id:ruler;graph:board;visible:board.toolsVisible||(board.width>=500&&(board.cabling||app.pane==="wire"||Object.keys(board.offsets).length>0))}
        }
    }
    Rectangle {
        anchors.right:parent.right;anchors.rightMargin:14;anchors.bottom:parent.bottom;anchors.bottomMargin:14
        height:38;width:wireOptions.width+8;color:Theme.paper;radius:6;border.color:Theme.edge
        Row {
            id:wireOptions;anchors.centerIn:parent;spacing:2
            Btn {helpArt:"heatmap";visible:board.radios.length>0;symbol:"wifi-high";text:board.width>(ruler.visible?575:540)?"Покрытие":"";compact:true;active:board.displayRadio;help:"Карта Wi-Fi, преграды и измерение сигнала";onClicked:board.toggleCoverage()}
            Btn {id:portsButton;compact:true;symbol:"plugs";text:ruler.visible&&board.width<490?"":"Порты";active:board.showPorts;help:"Показать имена портов на кабелях";onClicked:board.showPorts=!board.showPorts}
        }
    }
}
