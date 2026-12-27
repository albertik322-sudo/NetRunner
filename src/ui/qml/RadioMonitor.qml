import QtQuick
import QtQuick.Layouts
Item {
    id:sensor
    required property var graph
    property var before:graph.initialRadio
    property var now:({})
    property int delta:now.id?now.signal-before.signal:0
    property real px:graph.panX+graph.anchorPoint.x*graph.zoom
    property real py:graph.panY+graph.anchorPoint.y*graph.zoom
    readonly property color ink:!now.available?"#ffafa3":delta<0?"#ffd982":"#6ff1bd"
    function update(){
        if(!visible||!before.id)return
        let walls=graph.draftWall?graph.barriers.concat([graph.draftWall]):graph.barriers
        now=sim.previewRadio(graph.anchorPoint.x,graph.anchorPoint.y,before.id,graph.radioMap(),walls,before.clientPower??15,before.receiver||0)
    }
    function schedule(){if(visible&&!timer.running)timer.start()}
    Timer {id:timer;interval:35;onTriggered:sensor.update()}
    Connections{
        target:sensor.graph
        enabled:sensor.visible
        function onOffsetsChanged(){sensor.schedule()}
        function onPreviewChanged(){sensor.schedule()}
        function onBarriersChanged(){sensor.schedule()}
        function onDraftWallChanged(){sensor.schedule()}
    }
    Connections {
        target:sim
        enabled:sensor.visible
        function onChanged(){sensor.schedule()}
    }
    onBeforeChanged:schedule()
    onVisibleChanged:schedule()
    visible:!!before.id&&!graph.meterTool&&graph.displayRadio
    anchors.fill:parent
    z:7
    Rectangle {
        width:18;height:18;radius:9
        x:sensor.px-9;y:sensor.py-9
        color:"#ec122938";border.width:2;border.color:"white"
        Rectangle {width:8;height:8;radius:4;color:sensor.ink;anchors.centerIn:parent}
    }
    Rectangle {
        id:card
        width:body.width+52;height:body.height+20;radius:5;color:"#ed122938"
        x:Math.max(8,Math.min(parent.width-width-8,sensor.px+(sensor.px+width+28>parent.width?-width-16:16)))
        y:Math.max(63,Math.min(parent.height-height-58,sensor.py-(sensor.py<height+92?-18:height+15)))
        Column{
            id:body;x:12;y:9;spacing:4
            Txt {
                text:(sensor.now.name||sensor.before.name||"")+"  ·  "+(sensor.now.id?(sensor.now.band===60?"6 ГГц":sensor.now.band===50?"5 ГГц":"2,4 ГГц")+"  ·  "+sensor.now.mbps+" Мбит/с":"точка выключена")
                color:"#d0e1eb";small:true;elide:Text.ElideRight;width:Math.min(implicitWidth,235)
            }
            Row{
                spacing:8
                Txt {text:(sensor.before.signal||0)+" → "+(sensor.now.id?sensor.now.signal:"…")+" дБм";strong:true;color:"white"}
                Txt {text:sensor.now.id?(sensor.delta>0?"+":"")+sensor.delta+" дБ":"";strong:true;color:sensor.ink}
            }
        }
        Btn {id:close;objectName:"closeRadioMonitor";anchors.right:parent.right;anchors.rightMargin:4;anchors.verticalCenter:parent.verticalCenter;compact:true;inverse:true;symbol:"x";help:"Завершить сравнение";onClicked:graph.initialRadio=({})}
    }
}
