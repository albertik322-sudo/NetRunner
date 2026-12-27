import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Rectangle {
    id:timeline
    required property var app
    color:Theme.paper
    property int epoch:0
    property var rows:{let t=epoch;return visible?sim.events(app.protocol,app.filterWire):[]}
    property bool narrow:width<715
    Connections {target:sim;function onTraffic(){if(timeline.visible)timeline.epoch++}}
    Rule {}
    RowLayout {
        id:toolbar;objectName:"packetControls";x:10;y:6;width:parent.width-20;height:34;spacing:5
        Btn {compact:true;text:timeline.narrow?"":sim.running?"Пауза":"Пуск";primary:true;symbol:sim.running?"pause":"play";onClicked:sim.play(!sim.running,sim.speed);help:"Воспроизвести или приостановить"}
        Btn {compact:true;text:"Шаг";symbol:"skip-forward";outline:true;help:"До следующего кадра, максимум 1 с  ·  F8";onClicked:app.singleStep()}
        Choice {model:["0,1×","0,5×","1×","2×","5×","10×"];Layout.preferredWidth:74;Layout.preferredHeight:30;currentIndex:Math.max(0,[0.1,0.5,1,2,5,10].indexOf(sim.speed));onActivated:sim.play(sim.running,[0.1,0.5,1,2,5,10][currentIndex])}
        Item {Layout.fillWidth:true}
        Btn {visible:app.filterWire>0;symbol:"x";text:timeline.narrow?"":"Кабель "+app.filterWire;help:"Все линии";compact:true;active:true;onClicked:app.filterWire=0}
        Choice {id:filter;model:["Все","ARP","ICMP","TCP","UDP","DNS","DHCP","HTTP","TLS","SSH","Telnet","FTP","FTP-DATA","VLESS","STP","RSTP","OSPF","EIGRP","BGP","LDP","MPLS","IKEv2","ESP","NAT-T","RIP","GRE","WireGuard","AWG2","HSRP","NTP","SNMP","Syslog","TFTP","EAPOL","LACP","PAgP","DTP","VTP","IPP","CoAP","SIP","RTSP","RTP","IPv6","ICMPv6","NDP","DHCPv6"];Layout.preferredHeight:30;Layout.preferredWidth:108;currentIndex:Math.max(0,model.indexOf(app.protocol));onActivated:app.protocol=currentIndex?currentText:""}
        Btn {compact:true;symbol:"export";text:timeline.narrow?"":"PCAP";help:app.captureHelp;onClicked:app.saveAs("pcap")}
        Btn {compact:true;symbol:"trash";help:"Очистить журнал";onClicked:{sim.clearEvents();app.newTrace()}}
        Btn {compact:true;symbol:"x";help:"Вернуться в реальное время";onClicked:app.beginSimulation(false)}
    }
    component Cells:RowLayout {
        property var entry:({})
        property bool heading:false
        anchors.fill:parent;anchors.leftMargin:14;anchors.rightMargin:12;spacing:8
        Txt {text:heading?"Время, с":entry.time||"";mono:!heading;small:true;muted:true;Layout.preferredWidth:timeline.narrow?75:94;elide:Text.ElideRight}
        Txt {text:heading?"Протокол":entry.proto||"";small:true;strong:!heading;color:heading?Theme.sub:Theme.protocol(text);Layout.preferredWidth:76}
        Txt {text:heading?"Откуда":entry.from||"";small:true;muted:heading;Layout.preferredWidth:timeline.narrow?108:145;elide:Text.ElideRight}
        Txt {text:heading?"Куда":entry.to||"";small:true;muted:heading;Layout.preferredWidth:timeline.narrow?108:145;elide:Text.ElideRight}
        Txt {text:heading?"Содержание":entry.summary||"";small:true;muted:true;Layout.fillWidth:true;elide:Text.ElideRight}
        Glyph {symbol:heading?"":"caret-right";ink:Theme.sub;size:15}
    }
    Rectangle {
        id:labels;y:46;height:28;width:parent.width;color:Theme.desk
        Cells {heading:true}
    }
    ListView {
        anchors.top:labels.bottom;anchors.bottom:parent.bottom;width:parent.width;clip:true
        model:timeline.rows;boundsBehavior:Flickable.StopAtBounds
        ScrollBar.vertical:ScrollBar {}
        delegate:Rectangle {
            id:row
            objectName:"event"+modelData.serial
            required property var modelData
            width:ListView.view.width;height:31;color:app.currentHop.serial===modelData.serial?Theme.tint:hit.containsMouse?Theme.hover:Theme.paper
            Cells {entry:row.modelData}
            Rule {anchors.bottom:parent.bottom;color:Theme.line}
            MouseArea {id:hit;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:app.showPacket(row.modelData.serial)}
        }
        Para {
            visible:!parent.count;anchors.centerIn:parent;width:parent.width-32;horizontalAlignment:Text.AlignHCenter
            text:sim.count?"В этом фильтре пакетов нет. Выберите «Все».":"Отправьте ping, затем нажмите «Шаг» или «Пуск». Нажмите на строку для разбора кадра."
        }
    }
}
