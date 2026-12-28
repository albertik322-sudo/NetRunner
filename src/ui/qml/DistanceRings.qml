pragma ComponentBehavior: Bound
import QtQuick

// A plan overlay, independent of propagation, wall attenuation and animation.
// Paint only the visible annulus, including when its centre is off screen.
Canvas {
    id:rings
    required property var graph
    required property rect badge
    objectName:"distanceRings"
    readonly property point origin:graph.pos(graph.rangeOrigin)
    readonly property real cx:graph.panX+origin.x*graph.zoom
    readonly property real cy:graph.panY+origin.y*graph.zoom
    readonly property real pixelsPerMetre:graph.zoom*Theme.unitsPerMetre
    readonly property real interval:{
        const needed=76/Math.max(.01,pixelsPerMetre)
        const unit=Math.pow(10,Math.floor(Math.log10(needed)))
        return unit*(needed<=unit?1:needed<=unit*2?2:needed<=unit*5?5:10)
    }
    readonly property real spacing:interval*pixelsPerMetre
    readonly property real nearest:Math.hypot(Math.max(-cx,cx-width,0),Math.max(-cy,cy-height,0))
    readonly property real farthest:Math.hypot(Math.max(cx,width-cx),Math.max(cy,height-cy))
    readonly property int first:Math.max(1,Math.ceil(nearest/spacing))
    readonly property int last:Math.floor(farthest/spacing)
    readonly property bool night:Theme.dark
    onCxChanged:requestPaint()
    onCyChanged:requestPaint()
    onSpacingChanged:requestPaint()
    onNightChanged:requestPaint()
    onWidthChanged:requestPaint()
    onHeightChanged:requestPaint()
    onPaint:{
        const ctx=getContext("2d")
        ctx.reset()
        ctx.strokeStyle=night?"#b5d8e7":"#21485e"
        ctx.globalAlpha=night?.58:.57
        ctx.lineWidth=1.2
        ctx.setLineDash([5,4])
        for(let i=first;i<=last;++i){
            ctx.beginPath()
            ctx.arc(cx,cy,i*spacing,0,Math.PI*2)
            ctx.stroke()
        }
    }
    // Each label stays on its circle. Try adjacent angles before hiding
    // a label behind the meter, a device or a wall.
    readonly property var obstacles:{
        const z=graph.zoom
        const rects=[]
        if(badge.width)rects.push(badge)
        for(let device of graph.paintedNodes){
            const p=graph.pos(device.id)
            const half=Math.max(26,46*z)
            rects.push(Qt.rect(graph.panX+p.x*z-half,graph.panY+p.y*z-half,2*half,3*half))
        }
        return rects
    }
    function clearAt(x,y,w){
        if(x<w||x>width-w||y<graph.topInset+14||y>height-graph.padBottom-13)return false
        for(let b of obstacles){
            if(x>b.x-w&&x<b.x+b.width+w&&y>b.y-13&&y<b.y+b.height+13)return false
        }
        const wx=graph.worldX(x),wy=graph.worldY(y)
        if(graph.meterTool&&graph.reading.id){
            const dx=graph.samplePoint.x-origin.x,dy=graph.samplePoint.y-origin.y
            const t=Math.max(0,Math.min(1,((wx-origin.x)*dx+(wy-origin.y)*dy)/Math.max(1,dx*dx+dy*dy)))
            if(Math.hypot(wx-origin.x-t*dx,wy-origin.y-t*dy)*graph.zoom<w)return false
        }
        for(let wall of graph.barriers){
            const dx=wall.x2-wall.x,dy=wall.y2-wall.y
            const t=Math.max(0,Math.min(1,((wx-wall.x)*dx+(wy-wall.y)*dy)/Math.max(1,dx*dx+dy*dy)))
            if(Math.hypot(wx-wall.x-t*dx,wy-wall.y-t*dy)*graph.zoom<w+5*graph.zoom)return false
        }
        return true
    }
    function labelPosition(radius,halfWidth){
        const angle=Math.atan2((cy<height/2?height-74:80)-cy,(cx<width/2?width-36:36)-cx)
        for(let offset of [0,-.32,.32,-.64,.64,-1,1,-1.5,1.5,-2,2,-2.5,2.5,Math.PI]){
            const x=cx+radius*Math.cos(angle+offset),y=cy+radius*Math.sin(angle+offset)
            if(clearAt(x,y,halfWidth+4))return Qt.point(x,y)
        }
        return Qt.point(-100,-100)
    }
    Repeater {
        model:Math.max(0,rings.last-rings.first+1)
        delegate:Rectangle {
            required property int index
            readonly property int number:rings.first+index
            readonly property real r:number*rings.spacing
            readonly property point location:rings.labelPosition(r,width/2)
            x:Math.round(location.x-width/2)
            y:Math.round(location.y-height/2)
            visible:location.x>=0
            width:label.implicitWidth+12;height:19;radius:4
            color:rings.night?"#e6203542":"#eaf6fbfc"
            Txt {
                id:label;anchors.centerIn:parent;font.pixelSize:12;strong:true
                color:rings.night?"#d1ebfa":"#21485e"
                text:Theme.distanceLabel(Math.hypot(parent.number*rings.interval,
                        3*(rings.graph.radioStorey-(rings.graph.radios.find(d=>d.id===rings.graph.rangeOrigin)?.storey||1))))
            }
        }
    }
}
