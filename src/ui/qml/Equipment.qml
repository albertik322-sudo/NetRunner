pragma ComponentBehavior: Bound
import QtQuick
Item {
    id:casework
    required property var graph
    required property var item
    required property bool selected
    required property bool over
    required property bool warning
    required property bool passing
    required property string hoveredPort
    readonly property string kind:item.type
    readonly property bool sw:kind==="switch"
    readonly property bool router:Theme.routing(kind)
    readonly property bool ap:kind==="ap"
    readonly property bool server:kind==="server"
    readonly property bool rack:sw||router
    readonly property bool notebook:kind==="laptop"
    readonly property bool radio:noteBookRadio()
    readonly property int uid:item.id||0
    readonly property int radius:rack?4:ap?9:4
    readonly property color ink:Theme.device(kind)
    readonly property color outline:warning?Theme.red:selected?Theme.accent:passing?graph.liveInk:over?ink:"transparent"
    readonly property var ports:item.jacks||defaultPorts()
    readonly property int columns:sw?Math.ceil(ports.length/2):ports.length
    readonly property real step:sw?12:router?14:13
    readonly property bool multiple:!rack&&!ap&&columns>1
    readonly property real xStart:multiple?(width-columns*step)/2:sw?width-7-columns*step:router?(width-columns*step)/2:server?width-19:ap?width/2-6.5:width-18
    readonly property real yStart:multiple?height-15:sw?12:router?height-17:server?height-18:ap?height-14:notebook?height-18:height-14
    readonly property real rowHeight:sw?15:13
    function noteBookRadio(){return Theme.station(kind)&&!!item.wireless}
    function defaultPorts(){
        let base=sw?["Fa0/1","Fa0/2","Fa0/3","Fa0/4","Fa0/5","Fa0/6","Fa0/7","Fa0/8","Gi0/1","Gi0/2"]:router?["Gi0/0","Gi0/1","Gi0/2","Gi0/3"]:ap?["Gi0/0"]:[radio?"wlan0":"eth0"]
        for(let i=1;i<=(item.modules||0);i++)base.push(rack?"Fa"+i+"/0":"eth"+i)
        return base
    }
    function portAt(x,y){
        if(!ports.length||graph.overview)return ""
        let c=Math.floor((x-xStart)/step),r=Math.floor((y-yStart)/rowHeight)
        if(c<0||c>=columns||r<0||r>(sw?1:0))return ""
        return ports[r*columns+c]||""
    }
    width:multiple?Math.max(server?58:70,columns*step+12):sw?38+step*columns:router?Math.max(76,columns*step+16):server?58:ap?61:70
    height:multiple?70:sw?53:router?58:server?60:ap?57:60
    Rectangle {
        anchors.fill:parent;anchors.margins:-5
        color:casework.selected?Theme.tint:casework.over?Theme.hover:"transparent"
        border.width:casework.selected||casework.warning?2:1.6;border.color:casework.outline
        visible:casework.warning||casework.selected||casework.passing||casework.over
        radius:casework.radius+3
    }
    Chassis {anchors.fill:parent;tile:casework}
    Repeater {
        model:casework.ports.length
        delegate:Item {
            id:socket
            required property int index
            readonly property string name:casework.ports[index]||""
            readonly property string stateName:casework.graph.portStates[casework.uid+"-"+name]||""
            readonly property bool active:name===casework.hoveredPort&&casework.over
            readonly property bool lit:stateName!==""
            readonly property int link:casework.graph.linkIds[casework.uid+"-"+name]||0
            readonly property bool traced:!!link&&casework.graph.inspectedWire===link
            readonly property bool touched:!!link&&Theme.motion&&
                ((casework.graph.txDevice===casework.uid&&casework.graph.txWire===link)||
                 (casework.graph.rxDevice===casework.uid&&casework.graph.rxWire===link))
            readonly property color lamp:!lit?(casework.radio?"#f2ae4e":casework.rack?"#667b8b":Theme.dark?"#495d6e":"#b9c7d0"):
                stateName==="forwarding"?(casework.rack||casework.server?"#55f2ad":"#079466"):stateName==="down"||stateName==="disabled"?"#ff735d":"#ffc255"
            x:casework.xStart+(index%casework.columns)*casework.step
            y:casework.yStart+Math.floor(index/casework.columns)*casework.rowHeight
            width:casework.step;height:casework.rowHeight
            Rectangle {
                visible:casework.rack
                x:1;y:1;width:parent.width-2;height:parent.height-3;radius:1.5
                color:"#0e2531";border.width:1;border.color:socket.active?"white":socket.lit?"#96b5ba":"#617e8b"
                Rectangle {anchors.horizontalCenter:parent.horizontalCenter;y:2;width:Math.max(3,parent.width-5);height:3;color:socket.lit?"#afc3c4":"#324956"}
            }
            Rectangle {
                objectName:"jack"+casework.uid+"-"+socket.name
                width:casework.rack?parent.width-5:casework.ap?14:10
                height:casework.rack?3.5:casework.ap?5:6.5
                radius:casework.rack?0.7:1.5
                anchors.horizontalCenter:parent.horizontalCenter
                y:casework.rack?parent.height-7:3
                color:socket.touched?"#fff1c1":socket.lamp
                border.width:casework.rack?0:1
                border.color:casework.server?"#213344":Theme.dark?"#13202d":"#ffffff"
            }
            Rectangle {
                anchors.fill:parent;visible:socket.active||socket.traced
                radius:2;color:"transparent";border.width:1.5
                border.color:socket.traced?(socket.stateName==="down"||socket.stateName==="disabled"?"#ff735d":
                              casework.rack||casework.server?"#59f2e5":Theme.accent):casework.rack||casework.server?"white":Theme.accent
            }
        }
    }
    Rectangle {
        visible:casework.warning||!casework.item.power
        width:22;height:22;radius:11;x:parent.width-13;y:-7;color:Theme.paper;border.color:Theme.red
        Glyph {symbol:casework.item.power?"warning":"power";ink:Theme.red;size:16;anchors.centerIn:parent}
    }
}

