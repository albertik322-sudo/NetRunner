import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

Column {
    id:flow
    objectName:"topicFlow"
    required property var info
    readonly property var nodes:info.nodes
    readonly property var frames:info.frames
    property int index:0
    readonly property var frame:frames[index]||frames[0]
    readonly property bool last:index+1===frames.length
    readonly property bool playing:sequence.running&&!sequence.paused
    readonly property color ink:index%2===0?Theme.device("pc"):Theme.green
    property bool autoPlay:false
    property real fraction:0.45
    spacing:6
    function step(n,advance){
        sequence.stop()
        autoPlay=advance
        index=Math.max(0,Math.min(frames.length-1,n))
        fraction=0.45
        if(Theme.motion&&visible){fraction=0;sequence.start()}
    }
    function toggle(){
        if(sequence.running){
            if(sequence.paused){autoPlay=true;sequence.resume()}
            else sequence.pause()
        }else step(last?0:index,true)
    }
    function rest(){
        sequence.stop()
        autoPlay=false;fraction=.45
    }
    onVisibleChanged:if(!visible)rest()
    Connections {target:Theme;function onMotionChanged(){if(!Theme.motion)flow.rest()}}
    SequentialAnimation {
        id:sequence
        NumberAnimation {target:flow;property:"fraction";from:0;to:1;duration:1080;easing.type:Easing.InOutSine}
        PauseAnimation {duration:flow.autoPlay?1850:220}
        onFinished:if(flow.autoPlay&&!flow.last)flow.step(flow.index+1,true)
    }
    RowLayout {
        width:parent.width;spacing:4
        Txt {text:flow.info.title;strong:true;Layout.fillWidth:true;elide:Text.ElideRight;font.pixelSize:14}
        Btn {
            visible:Theme.motion;active:flow.playing;compact:true;objectName:"diagramPlay"
            symbol:flow.playing?"pause":flow.last&&!sequence.running?"arrow-counter-clockwise":"play"
            help:flow.playing?"Пауза":flow.last?"Повторить обмен":"Показать обмен"
            onClicked:flow.toggle()
        }
        Btn {symbol:"caret-left";compact:true;objectName:"diagramPrevious";help:"Предыдущий шаг";enabled:flow.index>0;onClicked:flow.step(flow.index-1,false)}
        Txt {text:flow.index+1+" / "+flow.frames.length;mono:true;muted:true;font.pixelSize:13}
        Btn {
            symbol:flow.last?"arrow-counter-clockwise":"caret-right";outline:true;compact:true;objectName:"diagramNext"
            help:flow.last?"В начало":"Следующий шаг";onClicked:flow.step(flow.last?0:flow.index+1,false)
        }
    }
    Item {
        id:diagram
        readonly property bool diamond:!!flow.info.diamond
        width:parent.width;height:diamond?158:flow.info.branch?108:75
        function position(n){
            if(diamond)return Qt.point(width*[.133,.5,.5,.867][n],[69,24,111,69][n])
            if(flow.info.branch){
                const x=[.095,.395,.72,.72][n]
                return Qt.point(x*width,[44,44,26,81][n])
            }
            const padding=Math.min(width/flow.nodes.length/2,80)
            return Qt.point(padding+n*(width-2*padding)/(flow.nodes.length-1),24)
        }
        Repeater {
            model:flow.info.paths
            delegate:TopicLink {
                required property string modelData
                from:diagram.position(Number(modelData[0]));to:diagram.position(Number(modelData[1]))
                backward:flow.frame[2].includes(modelData[1]+modelData[0])
                enabledPath:backward||flow.frame[2].includes(modelData)
                // One request traverses the two links on its path in sequence.
                // Parallel delivery diagrams (ARP, DHCP) keep a shared clock.
                readonly property int hop:flow.frame[2].indexOf(backward?modelData[1]+modelData[0]:modelData)
                ink:flow.ink;present:true;pad:flow.nodes.length>4?20:26
                fraction:diagram.diamond?flow.fraction*flow.frame[2].length-hop:flow.fraction
            }
        }
        Repeater {
            model:flow.nodes
            delegate:Item {
                id:unit
                required property var modelData
                required property int index
                readonly property point pos:diagram.position(index)
                readonly property bool side:flow.info.branch&&!diagram.diamond&&index>1
                readonly property bool receiver:flow.frame[2].some(e=>Number(e[1])===index)
                x:pos.x;y:pos.y
                DeviceMark {
                    x:-width/2;y:-height/2;kind:unit.modelData[0];size:flow.nodes.length>4?39:45
                    scale:flow.playing&&unit.receiver&&flow.fraction>.83?1.09:1
                    Behavior on scale {enabled:Theme.motion;NumberAnimation {duration:140;easing.type:Easing.OutCubic}}
                }
                Txt {
                    text:unit.modelData[1];width:diagram.diamond?Math.floor(diagram.width*(index===0||index===3 ? .26 : .44))-2:unit.side?diagram.width-unit.x-30:Math.floor(diagram.width/(flow.info.branch?4:flow.nodes.length))-2
                    x:unit.side?29:-width/2;y:unit.side?-height/2:26
                    horizontalAlignment:unit.side?Text.AlignLeft:Text.AlignHCenter;elide:Text.ElideRight
                    font.pixelSize:13;color:unit.receiver?flow.ink:Theme.ink;strong:unit.receiver
                }
            }
        }
    }
    Txt {
        text:flow.frame[0];font.pixelSize:14;color:flow.ink;strong:true;width:parent.width;wrapMode:Text.Wrap
    }
    Txt {
        objectName:"frameExplanation";text:flow.frame[1];width:parent.width;wrapMode:Text.Wrap;lineHeight:1.19
        font.pixelSize:13;muted:true
    }
}
