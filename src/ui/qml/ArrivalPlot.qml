pragma ComponentBehavior: Bound
import QtQuick

Rectangle {
    id:plot
    objectName:"arrivalPlot"
    required property var routes
    readonly property var paths:routes.paths
    readonly property real range:Math.max(1,Math.ceil(paths[paths.length-1]?.delay||0))
    readonly property real strongest:paths.reduce((peak,p)=>Math.max(peak,p.dbm),-200)
    readonly property real span:Math.max(10,Math.ceil((strongest-paths.reduce((lo,p)=>Math.min(lo,p.dbm),strongest))/5)*5)
    readonly property real elapsed:routes.surface.pulse?routes.surface.travel/.299792458-(routes.sample.arrivalNs||0):-1
    radius:5;color:Theme.desk
    function xAt(time){return 12+Math.max(0,width-24)*time/range}
    // At equal antenna and probe heights the two horizontal reflections
    // can arrive together. Keep the physical x axis and cycle the markers.
    function groupAt(x){
        if(!paths.length)return []
        const nearest=paths.reduce((a,b)=>Math.abs(xAt(a.delay)-x)<=Math.abs(xAt(b.delay)-x)?a:b)
        return paths.filter(path=>Math.abs(xAt(path.delay)-xAt(nearest.delay))<2)
    }
    readonly property var group:routes.ray?groupAt(xAt(routes.ray.delay)):[]
    Txt {
        x:9;y:5;small:true;strong:true;text:"Задержка копий"
    }
    Txt {
        anchors.right:parent.right;anchors.rightMargin:9;y:5;small:true;mono:true;muted:true
        text:"разброс "+plot.routes.surface.format(plot.routes.sample.spread,1)+" нс"
    }
    Repeater {
        model:3
        delegate:Rectangle {
            required property int index
            x:12;y:27+index*20;width:Math.max(1,plot.width-24);height:1
            color:index===2?Theme.edge:Theme.line
        }
    }
    Repeater {
        model:plot.paths
        delegate:Item {
            id:tap
            required property var modelData
            readonly property bool chosen:plot.routes.surface.pathKey===modelData.key
            readonly property color ink:plot.routes.colorFor(modelData)
            x:plot.xAt(modelData.delay);y:67
            z:chosen?3:1
            opacity:chosen||!plot.routes.ray?1:.42
            Rectangle {
                height:7+32*Math.max(0,1-(plot.strongest-tap.modelData.dbm)/plot.span)
                y:-height;width:tap.chosen?3:2;x:-width/2;color:tap.ink
                Rectangle {
                    anchors.centerIn:parent;anchors.verticalCenterOffset:-parent.height/2
                    height:tap.chosen?10:6;width:height;radius:height/2
                    color:tap.chosen?Theme.paper:tap.ink;border.color:tap.ink;border.width:2
                }
            }
        }
    }
    Rectangle {
        visible:plot.elapsed>=0&&plot.elapsed<=plot.range
        x:plot.xAt(plot.elapsed);y:24;width:1;height:45;color:Theme.ink
    }
    Txt {x:9;anchors.bottom:parent.bottom;anchors.bottomMargin:4;small:true;muted:true;mono:true;text:"0 нс"}
    Txt {
        anchors.horizontalCenter:parent.horizontalCenter
        anchors.bottom:parent.bottom;anchors.bottomMargin:4
        small:true;muted:true;visible:plot.group.length>1
        text:"На отметке "+(plot.group.findIndex(path=>path.key===plot.routes.surface.pathKey)+1)+" из "+plot.group.length
    }
    Txt {anchors.right:parent.right;anchors.rightMargin:9;anchors.bottom:parent.bottom;anchors.bottomMargin:4;small:true;mono:true;muted:true;text:"+"+plot.range+" нс"}
    MouseArea {
        anchors.fill:parent;anchors.topMargin:21
        cursorShape:Qt.PointingHandCursor
        onClicked:event=>{
            if(!plot.paths.length)return
            const hits=plot.groupAt(event.x)
            const index=hits.findIndex(path=>path.key===plot.routes.surface.pathKey)
            plot.routes.inspect(hits[(index+1)%hits.length].key)
        }
    }
}
