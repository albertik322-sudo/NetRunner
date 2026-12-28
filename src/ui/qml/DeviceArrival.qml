import QtQuick

// Manual placement and palette hover share this gesture. The canvas is created
// on demand and dies with the panel or after the last animation frame.
// Socket lamps, network state, hit testing and the event clock are untouched.
Canvas {
    id:cue
    required property var graph
    required property Equipment tile
    required property int nodeKey
    required property string kind
    required property int variant
    readonly property bool miniature:graph===null
    objectName:miniature?"paletteCue-"+kind:"arrival"+nodeKey
    enabled:false
    readonly property bool compact:!tile
    readonly property real detail:compact?1:miniature?2:Math.max(1.5,Math.min(4,Math.ceil(graph.zoom*1.5)))
    readonly property real unitWidth:tile?.width||0
    readonly property real unitHeight:tile?.height||0
    readonly property point pivot:compact?graph.pos(nodeKey):Qt.point(unitWidth*.5,unitHeight*.5)
    width:Math.ceil((compact?54:kind==="ap"?168:kind==="phone"?130:unitWidth+38)*detail)
    height:Math.ceil((compact?54:kind==="ap"?148:kind==="phone"?112:unitHeight+26)*detail)
    x:pivot.x-width*.5;y:pivot.y-height*.5
    scale:compact?1/graph.zoom:1/detail
    transformOrigin:Item.Center
    visible:Theme.motion&&(miniature||
            (!!graph.nodes[nodeKey]?.power&&graph.nodes[nodeKey].type===kind&&graph.sparse===compact))
    antialiasing:true
    property real progress
    NumberAnimation on progress {
        id:play
        from:0;to:1
        duration:cue.compact?480:cue.kind==="ap"?960:cue.kind==="phone"?900:cue.kind==="printer"?840:760
        onFinished:cue.destroy()
    }
    onProgressChanged:if(visible)requestPaint()
    onPaint:{
        const c=getContext("2d")
        c.reset()
        const t=progress,v=variant,night=Theme.dark
        const mint="#69ffdf",ice="#e1fff9",sky="#72e0ff",gold="#ffcb83"
        const signal=night?"#53e4e6":"#007c91"
        const tau=Math.PI*2
        function clamp(x){return Math.max(0,Math.min(1,x))}
        function ramp(x){x=clamp(x);return x*x*(3-2*x)}
        function windowAt(x){return ramp(x*5)*ramp((1-x)*2.1)}
        function stroke(ink,size,alpha){
            c.globalAlpha=clamp(alpha);c.strokeStyle=ink;c.lineWidth=miniature?Math.max(size,Math.min(3.2,size*1.48)):size;c.stroke()
        }
        function line(x1,y1,x2,y2,ink,size,alpha){
            c.beginPath();c.moveTo(x1,y1);c.lineTo(x2,y2);stroke(ink,size,alpha)
        }
        function dot(x,y,r,ink,alpha){
            c.globalAlpha=clamp(alpha);c.fillStyle=ink;c.beginPath();c.arc(x,y,r,0,tau);c.fill()
        }
        function arc(x,y,r,a,b,ink,size,alpha){
            c.beginPath();c.arc(x,y,r,a,b);stroke(ink,size,alpha)
        }
        function glint(x,y,ink,alpha,r){
            dot(x,y,3*r,ink,alpha*.10);dot(x,y,1.8*r,ink,alpha*.29)
            dot(x,y,r,ink,alpha);dot(x,y,r*.54,ice,alpha)
        }
        function phase(i,n){
            const u=i/(n-1)
            return v===0?u:v===1?1-u:Math.abs(2*u-1)
        }
        const alpha=windowAt(t)
        c.lineCap="round";c.lineJoin="round"
        c.translate(width/2,height/2)
        c.scale(detail,detail)
        if(compact){
            const r=6+17*(1-(1-t)*(1-t))
            arc(0,0,r,0,tau,signal,2,alpha)
            return
        }
        c.translate(-unitWidth*.5,-unitHeight*.5)
        const mid=unitWidth*.5
        if(kind==="ap"){
            // Two crests leave the aerials. Keep the centre clear so the
            // Wi-Fi glyph can still be read over the actual coverage map.
            for(let i=0;i<2;++i){
                const p=clamp((t-.225*i)/.775)
                const fade=windowAt(p)
                if(!fade)continue
                for(let side of [-1,1]){
                    // The wave stays inside the row, clear of the label and adjacent icons.
                    const spread=1-Math.pow(1-p,1.52)
                    const off=v===0?0:v===1?(miniature?9:14):(miniature?18:25)
                    const x=mid+side*off,y=v===0?28:v===1?21:(miniature?13:10)
                    const r=miniature?(v===0?14:v===1?10:6)+(v===0?23:v===1?20:16)*spread
                                     :(v===0?20:8)+(v===0?49:v===1?50:43)*spread
                    const facing=-tau*.25+side*(v===0?.73:v===1?.92:1.04)
                    const span=v===0?.66:v===1?.69:.79
                    const a=facing-span,b=facing+span
                    arc(x,y,r,a,b,signal,7,fade*.12)
                    arc(x,y,r,a,b,signal,2.4,fade*.95)
                    arc(x,y,r-1.1,a+.07,b-.07,night?ice:"#5bcfdd",.95,fade*.88)
                }
            }
        }else if(kind==="switch"){
            // Use the metal contacts above each socket. The real link lamps
            // below them remain visible, including during an immediate plug.
            for(let i=0;i<tile.ports.length;++i){
                const col=i%tile.columns,row=Math.floor(i/tile.columns)
                const p=(t-.43*phase(col,tile.columns)-.095*row)/.475
                const a=windowAt(p)
                if(!a)continue
                const x=tile.xStart+(col+.5)*tile.step,y=tile.yStart+row*tile.rowHeight+4.5
                line(x-2,y,x+2,y,sky,9,.16*a)
                line(x-2,y,x+2,y,mint,3.2,a)
                line(x-1,y,x+1,y,ice,1.3,a)
            }
        }else if(kind==="router"){
            // Follow the four directions of the routing symbol.
            for(let i=0;i<4;++i){
                const delay=v===0?0:v===1?.15*(i%2):.072*i
                const p=clamp((t-delay)/.76),a=windowAt(p)
                if(!a)continue
                const d=10+(i%2?5:18)*(1-(1-p)*(1-p))
                c.save();c.translate(mid,23.5);c.rotate(i*tau*.25)
                line(7,0,d-1,0,sky,4,.27*a)
                line(7,0,d-1,0,mint,1.4,a)
                c.beginPath();c.moveTo(d-3.5,-3.6);c.lineTo(d,0);c.lineTo(d-3.5,3.6)
                stroke(ice,2.1,a);c.restore()
            }
            glint(mid,23.5,mint,alpha,2.1)
        }else if(kind==="server"){
            for(let i=0;i<3;++i){
                const p=clamp((t-.19*phase(i,3))/.62),a=windowAt(p)
                const y=14.3+i*11,x=v===1?34-23*p:10+23*p
                line(10,y,34,y,sky,5,.25*a)
                line(x+(v===1?6:-4),y,x,y,sky,1.9,a)
                glint(x,y,ice,a,1.65)
                glint(unitWidth-12,y,mint,windowAt((p-.25)/.75),2.1)
            }
        }else if(kind==="pc"){
            // A thin power-on line expands across the display, then reveals
            // the real terminal glyph as the last scan line leaves the panel.
            const p=ramp(t/.78),y=v===1?39-34*p:5+34*p
            c.save();c.beginPath();c.rect(mid-27,5,55,34);c.clip()
            c.fillStyle="#132f40";c.globalAlpha=ramp((1-t)*4)*.95
            if(v===2){
                c.fillRect(mid-27,5,55,17*(1-p));c.fillRect(mid-27,22+17*p,55,17*(1-p))
            }else c.fillRect(mid-27,v===1?5:y,55,34*(1-p))
            for(let edge of v===2?[22-17*p,22+17*p]:[y]){
                line(mid-27,edge,mid+28,edge,sky,9,alpha*.29)
                line(mid-27,edge,mid+28,edge,night?mint:"#109d9b",2,alpha)
                line(mid-13,edge,mid+13,edge,ice,1,alpha*.94)
            }
            c.restore()
        }else if(kind==="laptop"){
            // A diagonal highlight on the lid and a staggered backlight.
            c.save();c.beginPath();c.rect(9,5,52,29);c.clip()
            const x=v===1?80-90*t:-10+90*t
            line(x-7,35,x+6,3,ice,13,alpha*.20)
            line(x+3,35,x+16,3,ice,2,alpha*.49)
            c.restore()
            for(let i=0;i<11;++i)for(let j=0;j<3;++j){
                if(j===2&&i>2&&i<8)continue
                const a=windowAt((t-.05-.4*phase(i,11)-.065*j)/.42)
                const xk=13.7+4.22*i-.48*j,y=41.2+j*2
                line(xk-.7,y,xk+.7,y,mint,1.55,a)
            }
            line(25,45,43,45,sky,1.5,windowAt((t-.33)/.60))
        }else if(kind==="firewall"){
            // Trace the rim, then the two strokes of the shield's check.
            for(let side of [-1,1]){
                const delay=v===0?0:((v===1)===(side<0)?0:.14)
                const p=ramp((t-delay)/.64),a=windowAt((t-delay)/.86)
                c.beginPath();c.moveTo(mid,9)
                c.lineTo(mid+side*12*clamp(p*3),9)
                if(p>1/3)c.lineTo(mid+side*12,9+12*clamp(3*p-1))
                if(p>2/3){
                    const d=3*p-2
                    c.quadraticCurveTo(mid+side*12*(1-d*d*.34),21+8*d,mid+side*12*(1-d),21+13*d)
                }
                stroke(gold,5,a*.32);stroke("#ffe6a9",1.9,a)
            }
            const a=windowAt((t-.22)/.78),k=ramp((t-.22)/.42)
            c.beginPath();c.moveTo(mid-5.2,21)
            c.lineTo(mid-5.2+3.9*clamp(k*3),21+3.8*clamp(k*3))
            if(k>1/3)c.lineTo(mid-1.3+6.6*(1.5*k-.5),24.8-7.7*(1.5*k-.5))
            stroke(ice,2.4,a)
        }else if(kind==="printer"){
            // Feed a page from the slot and print lines as the paper moves.
            const feed=ramp(t/.67),end=39+23.5*feed-5.9*ramp((t-.67)/.33)
            const a=ramp(t*10)*ramp((1-t)*6)
            c.beginPath();c.moveTo(15,39);c.lineTo(46.5,39)
            c.lineTo(46.5-.20*(end-39),end);c.lineTo(15-.37*(end-39),end);c.closePath()
            c.fillStyle=night?"#dcebf0":"#ffffff";c.globalAlpha=a;c.fill()
            stroke(night?"#5c8799":"#668ea2",1,a)
            for(let i=0;i<3;++i){
                const y=end-13+i*3.8
                if(y<=40.5)continue
                const x=18.5-(y-42)*.35
                const span=[[21,15,23],[16,23,12],[23,21,14]][v][i]
                line(x,y,x+span,y,i?"#407688":"#118b99",1.7,a)
            }
            line(13,40,47,40,mint,2,alpha)
        }else if(kind==="phone"){
            // Two short, silent rings on the receiver side.
            const x=12,y=16
            for(let i=0;i<2;++i){
                const p=clamp((t-.34*i)/.66),a=windowAt(p)
                const r=miniature?9+12*p:13+17*p
                const turn=v===0?0:v===1?-.22:.29
                arc(x,y,r,Math.PI+turn,4.62+turn,signal,5,a*.17)
                arc(x,y,r,Math.PI+turn,4.62+turn,signal,2.3,a)
                arc(x,y,r+5,Math.PI+.2+turn,4.42+turn,signal,1.5,a*.82)
                line(32,18,56,18,ice,7,a*.55)
                for(let k=0;k<3;++k)dot(39+k*5,19,1.4,"#007c85",a)
            }
        }else if(kind==="camera"){
            // Find focus at the optical centre of the tilted camera body.
            const x=21.3,y=26.6
            const p=ramp(t/.64),r=20-10*p+1.4*ramp((t-.64)/.36)
            const angle=v===1?-t*tau*.36:v===2?t*tau*.56:t*tau*.35
            for(let k=0;k<4;++k){
                const turn=k*tau*.25+angle
                arc(x,y,r,turn,turn+.99,mint,1.75,alpha)
            }
            arc(x,y,5+7*(1-p),0,tau,sky,1.1,alpha*.82)
            glint(x+4*Math.cos(angle),y+4*Math.sin(angle),ice,alpha,1.35)
        }else if(kind==="iot"){
            // Sweep a sample across the LCD. Never replace the measurement
            // with a made-up temperature or change the real sensor lamp.
            const a=ramp(t*7)*ramp((1-t)*4)
            c.fillStyle="#143f44";c.globalAlpha=a;c.fillRect(15,15,40,15)
            const shape=[[0,0,-1,0,4,-5,2,-1,0,0],[0,2,0,-3,0,4,0,-2,0,1],[0,0,4,4,-2,-2,1,1,0,0]][v]
            const at=9*clamp(t/.74)
            c.beginPath();c.moveTo(17,22.5)
            let x=17,y=22.5
            for(let i=1;i<=Math.ceil(at);++i){
                const k=Math.min(i,at)
                x=17+k*4;y=22.5-shape[i-1]-(shape[i]-shape[i-1])*(k-i+1)
                c.lineTo(x,y)
            }
            stroke(mint,1.6,a);glint(x,y,ice,a,1.1)
        }
    }
}
