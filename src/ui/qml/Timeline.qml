import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Rectangle {
    id:timeline
    required property var app
    color:Theme.paper
    property int epoch:0
    property int page:0
    readonly property var current:{let t=epoch;return visible?sim.tracePage(page):({})}
    readonly property var rows:current.rows||[]
    readonly property bool paging:!!current.more||page>0
    readonly property bool limited:Object.keys(sim.traceMask).length>0
    readonly property bool optionsOpen:options.visible
    property bool narrow:width<846
    readonly property bool compactBar:width<620
    property var earlier:null
    function follow(id,wire){
        let snapshot=earlier||{protocol:app.protocol,cable:app.filterWire,fields:sim.traceMask,page:page,count:sim.count,expired:sim.overwritten}
        const error=sim.setTraceMask({exchange:id})
        if(error){app.message(error,true);return}
        earlier=snapshot
        app.protocol=""
        if(wire!==app.filterWire)app.filterWire=0
        app.closeModal()
    }
    function leaveExchange(){
        let restore=earlier
        if(restore){
            app.protocol=restore.protocol
            app.filterWire=restore.cable
        }
        sim.setTraceMask(restore?restore.fields:{})
        if(restore&&restore.count===sim.count&&restore.expired===sim.overwritten)page=restore.page
        earlier=null
    }
    function move(delta){
        if(sim.running)sim.play(false,sim.speed)
        page=Math.max(0,page+delta)
        packets.positionViewAtBeginning()
    }
    onVisibleChanged:if(!visible){page=0;options.close()}
    Connections {
        target:sim
        function onTraffic(){
            if(!timeline.visible)return
            if(!sim.count||sim.running)timeline.page=0
            timeline.epoch++
        }
        function onTraceFilterChanged(){
            if(!sim.traceMask.exchange)timeline.earlier=null
            timeline.page=0;timeline.epoch++;packets.positionViewAtBeginning()
        }
        function onTraceLimitChanged(){timeline.page=0}
        function onPlayback(){if(sim.running)timeline.page=0}
    }
    TraceOptions {id:options;app:timeline.app}
    Rule {}
    RowLayout {
        id:toolbar;objectName:"packetControls";x:10;y:6;width:parent.width-20;height:34;spacing:timeline.width<525?2:timeline.compactBar?3:5
        Btn {compact:true;text:timeline.narrow?"":sim.running?"Пауза":"Пуск";primary:true;symbol:sim.running?"pause":"play";onClicked:sim.play(!sim.running,sim.speed);help:"Воспроизвести или приостановить"}
        Btn {objectName:"timelineStep";compact:true;text:timeline.compactBar?"":"Шаг";symbol:"skip-forward";outline:true;help:"Шаг до следующего кадра, максимум 1 с  ·  F8";onClicked:app.singleStep()}
        Choice {model:["0,1×","0,5×","1×","2×","5×","10×"];Layout.preferredWidth:74;Layout.preferredHeight:30;currentIndex:Math.max(0,[0.1,0.5,1,2,5,10].indexOf(sim.speed));onActivated:sim.play(sim.running,[0.1,0.5,1,2,5,10][currentIndex])}
        Item {Layout.fillWidth:true}
        Btn {visible:app.filterWire>0;symbol:timeline.narrow?"plugs-connected":"x";text:timeline.narrow?"":"Кабель "+app.filterWire;help:"Кабель "+app.filterWire+". Нажмите, чтобы показать все линии.";compact:true;active:true;onClicked:app.filterWire=0}
        Btn {
            objectName:"clearExchange";visible:!!sim.traceMask.exchange
            compact:true;active:true;symbol:timeline.compactBar?"swap":"x";text:timeline.compactBar?"":"Обмен"
            help:(sim.traceMask.exchangeLabel||"")+"\nНажмите, чтобы вернуться к прежним фильтрам."
            onClicked:timeline.leaveExchange()
        }
        Choice {id:filter;objectName:"timelineProtocol";listWidth:151
            help:"Фильтр по названию в столбце «Протокол». Чтобы увидеть все кадры с нужным заголовком, откройте фильтры журнала."
            model:["Все","ARP","ICMP","TCP","UDP","DNS","DHCP","HTTP","TLS","SSH","Telnet","FTP","FTP-DATA","VLESS","STP","RSTP","PVST+","Rapid PVST+","OSPF","EIGRP","BGP","LDP","MPLS","IKEv2","ESP","NAT-T","RIP","GRE","WireGuard","AWG2","HSRP","NTP","SNMP","Syslog","TFTP","EAPOL","LACP","PAgP","DTP","VTP","IPP","CoAP","SIP","RTSP","RTP","RTCP","IPv6","ICMPv6","NDP","DHCPv6","OSPFv3","iPerf3","IPv4","LLC","Ethernet"]
            Layout.preferredHeight:30;Layout.preferredWidth:app.protocol==="Rapid PVST+"?127:108;currentIndex:Math.max(0,model.indexOf(app.protocol));onActivated:app.protocol=currentIndex?currentText:""}
        Btn {
            compact:true;objectName:"traceOptions";symbol:"sliders-horizontal"
            text:timeline.narrow?"":timeline.limited?"Фильтр":"Журнал"
            active:timeline.limited;outline:timeline.limited
            iconInk:!timeline.limited&&sim.overwritten?Theme.amber:fg
            help:"Фильтры и объём журнала. Сейчас "+sim.count+" из "+sim.traceLimit+(sim.overwritten?". Вытеснено "+sim.overwritten+" кадров.":".")
            onClicked:options.open()
        }
        Btn {compact:true;symbol:"export";text:timeline.narrow?"":"PCAP";help:app.captureHelp;onClicked:app.saveAs("pcap")}
        Btn {compact:true;symbol:"trash";help:"Очистить журнал";onClicked:{sim.clearEvents();app.newTrace()}}
        Btn {compact:true;symbol:"x";help:"Вернуться в реальное время";onClicked:app.beginSimulation(false)}
    }
    component Cells:RowLayout {
        property var entry:({})
        property bool heading:false
        readonly property bool shortened:origin.truncated||destination.truncated||summary.truncated
        anchors.fill:parent;anchors.leftMargin:timeline.compactBar?10:14;anchors.rightMargin:12;spacing:timeline.compactBar?5:8
        Txt {text:heading?"Время, с":entry.time||"";mono:!heading;small:true;muted:true;Layout.preferredWidth:timeline.narrow?75:94;elide:Text.ElideRight}
        Txt {text:heading?"Протокол":entry.proto||"";small:true;strong:!heading;color:heading?Theme.sub:Theme.protocol(text);Layout.preferredWidth:94;elide:Text.ElideRight}
        Txt {id:origin;text:heading?"Откуда":entry.from||"";small:true;muted:heading;Layout.preferredWidth:timeline.compactBar?83:timeline.narrow?108:145;elide:Text.ElideMiddle}
        Txt {id:destination;text:heading?"Куда":entry.to||"";small:true;muted:heading;Layout.preferredWidth:timeline.compactBar?83:timeline.narrow?108:145;elide:Text.ElideMiddle}
        Txt {id:summary;text:heading?(timeline.paging&&timeline.narrow?"":"Содержание"):entry.summary||"";small:true;muted:true;Layout.fillWidth:true;elide:Text.ElideRight}
        RowLayout {
            visible:heading&&timeline.paging;spacing:1
            Btn {objectName:"traceNewer";compact:true;symbol:"caret-left";enabled:timeline.page>0;Layout.preferredHeight:26;help:"К более новым кадрам";onClicked:timeline.move(-1)}
            Txt {visible:timeline.width>598;small:true;mono:true;muted:true;text:(timeline.page*300+1)+"–"+(timeline.page*300+timeline.rows.length)}
            Btn {objectName:"traceOlder";compact:true;symbol:"caret-right";enabled:!!timeline.current.more;Layout.preferredHeight:26;help:"Пауза и следующие 300 более ранних кадров";onClicked:timeline.move(1)}
        }
        Glyph {visible:!heading||!timeline.paging;symbol:heading?"":"caret-right";ink:Theme.sub;size:15}
    }
    Rectangle {
        id:labels;y:46;height:28;width:parent.width;color:Theme.desk
        Cells {heading:true}
    }
    ListView {
        id:packets
        anchors.top:labels.bottom;anchors.bottom:parent.bottom;width:parent.width;clip:true
        model:timeline.rows;boundsBehavior:Flickable.StopAtBounds
        ScrollBar.vertical:ScrollBar {}
        delegate:Rectangle {
            id:row
            objectName:"event"+modelData.serial
            required property var modelData
            readonly property bool hovered:hit.containsMouse
            readonly property bool pressed:hit.pressed
            width:ListView.view.width;height:31;color:app.currentHop.serial===modelData.serial?Theme.tint:hit.containsMouse?Theme.hover:Theme.paper
            onModelDataChanged:if(Theme.tip?.owner===row)Theme.tip.leave(row)
            onHoveredChanged:Theme.explainHover(row,hovered&&cells.shortened?
                (modelData.from||"—")+" → "+(modelData.to||"—")+"\n"+(modelData.summary||""):"")
            Cells {id:cells;entry:row.modelData}
            Rule {anchors.bottom:parent.bottom;color:Theme.line}
            MouseArea {id:hit;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:app.showPacket(row.modelData.serial)}
        }
    }
    Column {
        id:emptyLog
        visible:timeline.visible&&packets.count===0
        anchors.centerIn:packets;width:Math.max(0,packets.width-32);spacing:4
        Image {
            objectName:"timelineNetCat";anchors.horizontalCenter:parent.horizontalCenter
            // The hint keeps its full width and wraps before we decide if the cat fits.
            width:Math.max(0,Math.min(96,Math.floor(packets.height-emptyHint.height-16)));height:width
            source:emptyLog.visible&&timeline.app.showCat&&!timeline.compactBar&&width>=56&&
                   !sim.count&&!timeline.paging&&!timeline.limited&&!timeline.app.protocol&&!timeline.app.filterWire
                   ?"qrc:/art/netcat/actions/sleep.png":""
            visible:status===Image.Ready
            sourceSize:Qt.size(192,192);fillMode:Image.PreserveAspectFit;mipmap:true;Accessible.ignored:true
        }
        Para {
            id:emptyHint;width:parent.width;horizontalAlignment:Text.AlignHCenter
            text:sim.count?sim.traceMask.exchange?"Пока нет подходящих кадров. Нажмите «Шаг» или снимите фильтр обмена.":timeline.limited?"Пакетов с такими полями нет. Проверьте фильтры журнала.":"В этом фильтре пакетов нет. Выберите «Все».":"Отправьте ping, затем нажмите «Шаг» или «Пуск». Нажмите на строку для разбора кадра."
        }
    }
}
