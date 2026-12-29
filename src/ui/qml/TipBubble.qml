import QtQuick
import QtQuick.Controls

Rectangle {
    id:tip;objectName:"tipBubble"
    parent: Overlay.overlay
    z:28000
    property var owner:null
    property var graph:null
    property bool showing:false
    property bool preview:false
    // One shared image, loaded only after the pointer has actually dwelled.
    // Reserve its space before measuring the text so the bubble never jumps.
    readonly property string action:graph?.app?.showCat&&!preview?(owner?.helpArt||""):""
    readonly property int inset:action?66:0
    visible:showing&&!!owner&&owner.visible&&(preview||owner.hovered)&&!owner.down&&!owner.pressed&&(!Theme.bubble||!Theme.bubble.visible)
    color:"#f01b2c39"
    border.color:"#536a7d";radius:6
    width:Math.min(action?350:321,Math.ceil(copy.implicitWidth)+26+inset)
    height:Math.max(action?76:0,Math.ceil(copy.contentHeight)+20)
    function ask(source,help){
        if(!help||!source.visible)return
        owner=source
        showing=false
        copy.text=help
        delay.restart()
    }
    function leave(source){
        if(owner===source||!source){delay.stop();showing=false;owner=null}
    }
    // Prefer a nearby gap without covering a device name or address. Only
    // consider visible devices and run on opening, never on a frame tick.
    function clearLabels(preferred){
        if(!graph||graph.sparse||graph.paintedNodes.length>120)return preferred
        const base=graph.mapToItem(parent,0,0),bottom=graph.mapToItem(parent,0,graph.height-graph.padBottom).y
        const scale=graph.mapToItem(parent,1,0).x-base.x
        const z=graph.zoom*scale,legible=z*graph.legibility
        const from=base.y+9,to=bottom-height-6
        if(to<from)return preferred
        const spans=[]
        const options=[Math.max(from,Math.min(to,preferred))]
        for(const node of graph.paintedNodes){
            const cx=base.x+graph.panX*scale+node.x*z
            if(cx+80*legible<x||cx-80*legible>x+width)continue
            const cy=base.y+graph.panY*scale+node.y*z
            const start=Math.floor(cy-45*z-9-height)
            const end=Math.ceil(cy+38*z+42*legible+10)
            options.push(start,end)
            spans.push({start:start,end:end})
        }
        options.sort((a,b)=>Math.abs(a-preferred)-Math.abs(b-preferred))
        for(const y of options)
            if(y>=from&&y<=to&&Math.abs(y-preferred)<height+118&&!spans.some(s=>s.start<y&&y<s.end))return y
        return preferred
    }
    function present(){
        if(!owner||!owner.visible||(!preview&&!owner.hovered)||!parent)return
        let p=owner.mapToItem(parent,0,0,owner.width,owner.height)
        x=Math.floor(Math.max(8,Math.min(parent.width-width-8,p.x+(p.width-width)/2)))
        let under=p.y+p.height+7
        y=Math.floor(under+height<parent.height-9?under:Math.max(8,p.y-height-7))
        // Keep the goal and its editable fields in view while comparing a
        // live example. Measure the actual dock edge, including UI scaling.
        if(["whyStep","formExampleTip","fillExample"].includes(owner.objectName)){
            let dock=owner.parent
            while(dock&&dock.objectName!=="inspectorScroll")dock=dock.parent
            const left=dock?dock.mapToItem(parent,0,0).x:0
            if(left>width+22){
                x=Math.round(left-width-12)
                y=clearLabels(Math.round(Math.max(8,Math.min(parent.height-height-8,p.y+(p.height-height)/2))))
            }
        }
        showing=true
        closeTimer.restart()
    }
    Component.onCompleted:Theme.tip=tip
    Timer {id:delay;interval:415;onTriggered:tip.present()}
    Timer {id:closeTimer;interval:8500;onTriggered:tip.showing=false}
    Image {
        id:mascot;objectName:"tipNetCat"
        x:10;anchors.verticalCenter:parent.verticalCenter;width:58;height:58
        visible:!!tip.action
        source:tip.visible&&tip.action?"qrc:/art/netcat/actions/"+tip.action+".png":""
        fillMode:Image.PreserveAspectFit;mipmap:true;Accessible.ignored:true
        onVisibleChanged:if(visible&&Theme.motion)arrive.restart()
        NumberAnimation {id:arrive;target:mascot;property:"scale";from:.92;to:1;duration:145;easing.type:Easing.OutCubic}
    }
    Txt {
        id:copy;x:13+tip.inset;anchors.verticalCenter:parent.verticalCenter
        width:Math.max(1,parent.width-26-tip.inset)
        font.pixelSize:13;color:"white";textFormat:Text.PlainText;wrapMode:Text.Wrap;lineHeight:1.24
    }
}
