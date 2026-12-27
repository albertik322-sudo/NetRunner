import QtQuick
Rectangle {
    id:preview
    required property var topology
    property var devices:topology.devices||[]
    property var walls:topology.walls||[]
    property var links:topology.links||[]
    property var extent:{
        let xs=devices.map(n=>n.x),ys=devices.map(n=>n.y)
        for(let w of walls){xs.push(w.x,w.x2);ys.push(w.y,w.y2)}
        if(!xs.length)return {x:0,y:0,w:1,h:1}
        let left=Math.min(...xs),top=Math.min(...ys)
        return {x:left,y:top,w:Math.max(...xs)-left,h:Math.max(...ys)-top}
    }
    readonly property real scaleFactor:Math.min((width-90)/Math.max(extent.w,1),(height-90)/Math.max(extent.h,1))
    readonly property real dx:(width-extent.w*scaleFactor)/2-extent.x*scaleFactor
    readonly property real dy:(height-extent.h*scaleFactor)/2-extent.y*scaleFactor-5
    readonly property bool dark:Theme.dark
    function px(x){return dx+x*scaleFactor}
    function py(y){return dy+y*scaleFactor}
    color:Theme.desk
    radius:6
    clip:true
    onScaleFactorChanged:ink.requestPaint()
    onLinksChanged:ink.requestPaint()
    onDarkChanged:ink.requestPaint()
    Canvas {
        id:ink;anchors.fill:parent
        onPaint:{
            let c=getContext("2d")
            c.reset()
            c.strokeStyle=Theme.sub;c.lineWidth=4
            for(let w of preview.walls){
                c.beginPath();c.moveTo(preview.px(w.x),preview.py(w.y));c.lineTo(preview.px(w.x2),preview.py(w.y2));c.stroke()
            }
            let pairs={},offsets={}
            for(let l of preview.links){
                let k=Math.min(l.a,l.b)+"/"+Math.max(l.a,l.b);pairs[k]=(pairs[k]||0)+1
            }
            for(let l of preview.links){
                let a=preview.devices.find(n=>n.id===Math.min(l.a,l.b)),b=preview.devices.find(n=>n.id===Math.max(l.a,l.b))
                if(!a||!b)continue
                let k=a.id+"/"+b.id,offset=(offsets[k]||0)-(pairs[k]-1)/2
                offsets[k]=(offsets[k]||0)+1
                let angle=Math.atan2(b.y-a.y,b.x-a.x)
                let dx=-Math.sin(angle)*offset*7,dy=Math.cos(angle)*offset*7
                c.strokeStyle=l.kind==="wifi"?Theme.device("ap"):Theme.green
                c.lineWidth=1.8;c.setLineDash(l.kind==="wifi"?[5,4]:[])
                c.beginPath();c.moveTo(preview.px(a.x)+dx,preview.py(a.y)+dy);c.lineTo(preview.px(b.x)+dx,preview.py(b.y)+dy);c.stroke()
            }
        }
        onWidthChanged:requestPaint()
        onHeightChanged:requestPaint()
    }
    Repeater {
        model:preview.devices
        delegate:Rectangle {
            id:tile
            required property var modelData
            width:34;height:31;radius:5;color:Theme.desk
            x:Math.round(preview.px(modelData.x)-width/2);y:Math.round(preview.py(modelData.y)-height/2)
            DeviceMark {kind:tile.modelData.type;size:31;anchors.centerIn:parent}
            Rectangle {
                anchors.horizontalCenter:parent.horizontalCenter
                y:33;width:nm.implicitWidth+4;height:nm.implicitHeight;color:Theme.desk
                Txt {id:nm;anchors.centerIn:parent;text:tile.modelData.name;font.pixelSize:11;strong:true}
            }
        }
    }
}

