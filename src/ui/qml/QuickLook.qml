pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

// Refresh counters in place. A tick must not take the user back to port 1.
Column {
    id:sheet
    objectName:"quickPreview"
    required property var actions
    readonly property var node:actions.node
    readonly property var line:actions.line
    readonly property var socket:actions.jack
    readonly property var ports:socket?[socket]:(actions.data.ports||[]).filter(p=>
        !p.sub&&!p.gre&&!p.loopback&&(node?.type!=="ap"||!p.radio||p.used))
    readonly property bool endpoint:!node&&!!line
    readonly property int n:endpoint?2:ports.length
    readonly property int used:ports.filter(p=>p.used).length
    readonly property var current:ports[rows.currentIndex]
    readonly property string heading:{
        if(endpoint)return (line.speed||0)+" Мбит/с    ·    "+(actions.data.frames||0)+" кадров"
        if(socket)return line?(actions.wifi?"Радиоканал":"Кабель")+"    ·    "+Theme.distanceLabel(line.length)
            :(socket.speed||0)+" Мбит/с"
        if(!node)return ""
        if(node.type==="ap"&&node.frequency)return "Канал "+node.channel+"    ·    "+node.frequency+" МГц    ·    ширина "+node.rfWidth+" МГц"
        const primary=node.ip&&ports.find(p=>p.ip===node.ip)
        if(primary?.gateway)return "Шлюз "+primary.name+"    "+primary.gateway
        return "Занято портов   "+used+" из "+ports.length
    }
    function move(step){if(n)rows.currentIndex=(rows.currentIndex+step+n)%n}
    function choose(){
        if(endpoint){actions.execute(rows.currentIndex?"b":"a");return}
        if(socket&&line){actions.execute("peer");return}
        const id=actions.subject,port=current
        actions.close()
        actions.graph.forceActiveFocus(Qt.ShortcutFocusReason)
        if(actions.graph.nodes[id])actions.app.select(id,port?.radio?"radio":"config",port?.name||"")
    }
    spacing:5
    RowLayout {
        width:parent.width-20;x:10;height:26
        Txt {objectName:"quickSummary";text:sheet.heading;small:true;strong:true;Layout.fillWidth:true;elide:Text.ElideMiddle}
        Txt {visible:rows.count>6;text:(rows.currentIndex+1)+" / "+rows.count;mono:true;small:true;muted:true}
    }
    ListView {
        id:rows
        width:parent.width;height:Math.min(count,6)*41;clip:true
        currentIndex:0;keyNavigationEnabled:false
        model:sheet.n
        boundsBehavior:Flickable.StopAtBounds
        highlightMoveDuration:Theme.motion?80:0
        ScrollIndicator.vertical:ScrollIndicator {}
        delegate:Rectangle {
            id:row
            required property int index
            readonly property var jack:sheet.ports[index]||({})
            readonly property var wire:sheet.line
            readonly property string port:sheet.endpoint?(index?wire.pb:wire.pa):jack.name||""
            readonly property string state:sheet.endpoint?(index?wire.right:wire.left):jack.state||""
            readonly property bool free:!sheet.endpoint&&!jack.used&&!!jack.up&&!!sheet.node?.power
            readonly property string status:sheet.endpoint?(wire.cut?"Линия отключена":Theme.port(state)||"Нет связи"):
                Theme.socketStatus(jack,sheet.node?.power,wire?.cut)
            readonly property string other:{
                if(sheet.endpoint)return sheet.actions.graph.nodes[index?wire.b:wire.a]?.name||""
                if(sheet.socket&&wire){
                    const a=wire.a===sheet.actions.subject&&wire.pa===port
                    return (sheet.actions.graph.nodes[a?wire.b:wire.a]?.name||"")+"  ·  "+(a?wire.pb:wire.pa)
                }
                return jack.ip||jack.peer||""
            }
            width:rows.width;height:41;radius:6
            color:ListView.isCurrentItem?Theme.tint:hover.containsMouse?Theme.hover:"transparent"
            Accessible.role:Accessible.ListItem
            Accessible.name:port+" "+status+" "+other
            Accessible.onPressAction:{rows.currentIndex=index;sheet.choose()}
            RowLayout {
                anchors.fill:parent;anchors.leftMargin:10;anchors.rightMargin:12;spacing:9
                Rectangle {implicitWidth:8;implicitHeight:8;radius:4;color:row.free?Theme.edge:Theme.status(row.state)}
                Txt {text:row.port;mono:true;strong:true;font.pixelSize:13}
                Txt {text:row.other;Layout.fillWidth:true;horizontalAlignment:Text.AlignRight;elide:Text.ElideMiddle;small:true}
                Txt {text:row.status;small:true;color:row.free?Theme.sub:Theme.status(row.state)}
            }
            MouseArea {
                id:hover;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                onPositionChanged:if(containsMouse&&!pressed)rows.currentIndex=row.index
                onClicked:{rows.currentIndex=row.index;sheet.choose()}
            }
        }
    }
    RowLayout {
        width:parent.width-20;x:10;height:26;visible:!!sheet.current
        Txt {mono:true;small:true;text:"RX  "+(sheet.current?.rx||0)+"    TX  "+(sheet.current?.tx||0);Layout.fillWidth:true;elide:Text.ElideRight}
        Txt {small:true;muted:true;text:"кадров"}
    }
    Rectangle {width:parent.width-14;x:7;height:1;color:Theme.line}
    RowLayout {
        width:parent.width-20;x:10;height:26
        Txt {
            small:true;muted:true;text:"Пробел · Закрыть";font.underline:exitHit.containsMouse
            Accessible.role:Accessible.Button;Accessible.name:"Закрыть просмотр";Accessible.onPressAction:sheet.actions.close()
            MouseArea {
                id:exitHit;anchors.fill:parent;anchors.margins:-5;hoverEnabled:true
                cursorShape:Qt.PointingHandCursor;onClicked:sheet.actions.close()
            }
        }
        Item {Layout.fillWidth:true}
        Txt {
            small:true;strong:true;color:Theme.accent;text:sheet.socket&&sheet.line?"Enter · К соседу":"Enter · Открыть"
            font.underline:openHit.containsMouse
            Accessible.role:Accessible.Button;Accessible.name:text;Accessible.onPressAction:sheet.choose()
            MouseArea {
                id:openHit;anchors.fill:parent;anchors.margins:-5;hoverEnabled:true
                cursorShape:Qt.PointingHandCursor;onClicked:sheet.choose()
            }
        }
    }
}
