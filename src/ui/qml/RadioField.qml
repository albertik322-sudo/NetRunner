import QtQuick

Item {
    id:field
    readonly property alias lossTexture:atlas
    required property var graph
    required property var radio
    readonly property point center:graph.pos(radio.id||0)
    readonly property bool software:GraphicsInfo.api===GraphicsInfo.Software
    readonly property var activeRadio:observed?Object.assign({},radio,{wifi6:graph.reading.wifi6,streams:graph.reading.streams}):radio
    readonly property var lens:sim.radioLens(activeRadio)
    readonly property bool inspect:graph.airPage&&!graph.heatMap
    readonly property bool observed:graph.meterTool&&graph.reading.id===radio.id
    readonly property bool pulse:observed&&graph.pulseActive&&!graph.heatMap&&!graph.airPage
    readonly property var peers:{
        const defer=observed?new Set((graph.reading.neighbors||[]).filter(n=>n.shared).map(n=>n.id)):null
        return graph.radios.filter(d=>d.id!==radio.id&&d.band===radio.band&&!defer?.has(d.id))
    }
    readonly property bool independent:!software&&observed&&peers.length===1
    readonly property bool shared:!observed&&peers.length>0
    readonly property real peerGain:independent?(peers[0].dbm??15)-15:0
    // Keep an extra strip around the view and move it in increments. This
    // preserves spatial resolution in a room even with a long free-space path.
    readonly property var frame:{
        if(!radio.id)return ({})
        const visibleX=graph.width/graph.zoom,visibleY=graph.height/graph.zoom
        const dx=Math.max(16,Math.ceil(visibleX/7)),dy=Math.max(16,Math.ceil(visibleY/7))
        let x=dx*Math.floor((graph.worldX(0)-center.x)/dx-.5)
        let y=dy*Math.floor((graph.worldY(0)-center.y)/dy-.5)
        let w=9*dx,h=9*dy
        const natural=graph.relief&&graph.naturalScale
        if(natural){
            const focus=graph.focusPoint
            // A ten-wavelength patch around the receiver. Sample the full
            // RF model here, including all retained echoes and edge paths.
            w=lens.spacing*10/40
            h=w*.8
            x=focus.x-center.x-w*.5
            y=focus.y-center.y-h*.5
        }else if(graph.relief){
            // Preserve a common physical scale across bands. Limit the
            // sampling area so a short carrier never aliases at campus zoom.
            const extent=Math.max(300,Math.min(600,w))
            w=extent
            h=extent*Math.max(.65,Math.min(.94,graph.height/graph.width))
            const target=graph.focusPoint
            x=Math.max(-w*.68,Math.min(-w*.32,(target.x-center.x-w)*.5))
            y=Math.max(-h*.68,Math.min(-h*.32,(target.y-center.y-h)*.5))
        }
        const options=(software?1:0)+(inspect?2:0)+(graph.heatMap?4:0)+(radio.reflections?8:0)+
                      (observed?16:0)+(pulse&&!software?32:0)+(natural?64:0)
        const resolution=graph.relief?1.2:Math.min(3.2,Math.max(.012,Math.round(graph.zoom*12)/12))
        let data=[[options,x,y,w,h,resolution,
                   graph.sources.length,"v2",software?graph.receiverPower:15,software&&(!Theme.motion||pulse)?0:1,graph.radioStorey].join(",")]
        function includeSite(d,power){
            let p=graph.pos(d.id)
            let flags=(d.measured?1:0)+(d.reflections?2:0)+(d.wifi6?4:0)
            data.push(["s",d.id,(p.x-center.x).toFixed(2),(p.y-center.y).toFixed(2),
                      d.band,d.channel,d.rfWidth,power,d.load??10,flags,d.streams||1,d.storey||1].join(","))
        }
        // Gain is a shader uniform unless power can change CCA decisions.
        includeSite(activeRadio,natural||software||shared?radio.dbm:15)
        if(!pulse&&!graph.relief)for(let peer of peers)includeSite(peer,independent?15:peer.dbm)
        const walls=graph.draftWall?graph.barriers.concat([graph.draftWall]):graph.barriers
        const media=["drywall","glass","wood","brick","concrete","metal"]
        // Preserve submillimetre wall shifts when phase matters at true scale.
        const precision=natural?7:2
        for(let part of walls){
            data.push(["w",(part.x-center.x).toFixed(precision),(part.y-center.y).toFixed(precision),
                (part.x2-center.x).toFixed(precision),(part.y2-center.y).toFixed(precision),
                part.db24,part.db5,part.db6??part.db5,media.indexOf(part.material),
                part.rough||0,part.specimen||0,part.storey||1].join(","))
        }
        return {url:"image://radioloss/"+data.join("/"),left:x,top:y,w:w,h:h,pulse:field.pulse,relief:graph.relief,natural:natural,
                rise:((radio.storey||1)-graph.radioStorey)*3*Theme.unitsPerMetre}
    }
    property var sent:({})
    property var rendered:({})
    readonly property var view:rendered.url?rendered:frame
    readonly property string sourceKey:frame.url||""
    readonly property bool ready:!!rendered.url&&rendered.url===sourceKey&&atlas.status===Image.Ready
    // Reuse the last field only while its overscan still covers the screen.
    // A clipped texture after zooming out looks like a real radio boundary.
    readonly property bool coversView:graph.relief?!!rendered.relief:!!rendered.url&&!rendered.relief&&
        graph.panX+x*graph.zoom<=.5&&graph.panY+y*graph.zoom<=.5&&
        graph.panX+(x+width)*graph.zoom>=graph.width-.5&&
        graph.panY+(y+height)*graph.zoom>=graph.height-.5
    objectName:"field"+(radio.id||0)
    width:view.w||0;height:view.h||0
    x:center.x+(view.left||0);y:center.y+(view.top||0)
    function refresh(){
        if(!frame.url||sent.url===frame.url)return
        if(atlas.status===Image.Loading){defer.restart();return}
        sent=frame
        atlas.source=sent.url
    }
    onSourceKeyChanged:if(!defer.running)defer.start()
    Component.onCompleted:refresh()
    Timer {id:defer;interval:38;onTriggered:field.refresh()}
    Image {
        id:atlas
        anchors.fill:parent
        visible:field.software&&field.coversView
        opacity:field.pulse?.32:1
        retainWhileLoading:true
        asynchronous:true;cache:false;smooth:true
        onStatusChanged:if(status===Image.Ready){
            field.rendered=field.sent
            if(!field.ready)defer.restart()
        }
    }
    ShaderEffect {
        anchors.fill:parent;visible:!field.graph.relief&&!field.software&&field.coversView&&field.view.pulse===field.pulse
        property variant lossMap:atlas
        property real clockPhase:field.pulse?0:field.graph.carrierClock
        property real pulseMetres:field.view.pulse?field.graph.pulseMetres:-1
        property real leftEdge:field.view.left||0
        property real topEdge:field.view.top||0
        property real spanX:field.width
        property real spanY:field.height
        property real zoom:graph.zoom
        property real spacing:field.lens.spacing
        property real mhz:field.lens.frequency
        property real dbm:radio.dbm??15
        property real clientDbm:graph.receiverPower
        property real adjustment:field.peerGain
        property real oneMetre:field.lens.one
        property real slope:field.lens.slope
        property real cutoff:field.lens.threshold
        property real background:field.lens.floor
        property real measured:radio.measured?1:0
        property real heat:graph.heatMap?1:0
        property real air:field.inspect?1:0
        property real dark:Theme.dark?1:0
        property real waves:Theme.motion?1:0
        property real reflections:graph.showEchoes&&radio.reflections?1:0
        property real inset:.51/Math.max(4,atlas.sourceSize.height)
        property real density:1/Math.sqrt(Math.max(1,graph.sources.length))
        property real heightDifference:field.view.rise||0
        fragmentShader:"qrc:/art/radio.frag.qsb"
    }
}
