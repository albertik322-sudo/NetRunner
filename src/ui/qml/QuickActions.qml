pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One menu for the whole workspace. Opening it must not change the selection,
// close a lesson or reload the form the user is still editing.
Popup {
    id:menu
    required property var app
    required property var network
    readonly property QuickLook currentPeek:peek.item as QuickLook
    readonly property var graph:app.board
    property int subject:0
    property string port:""
    property int trace:0
    readonly property string highlightedPort:preview&&node?currentPeek?.current?.name||port:port
    readonly property int highlightedWire:trace||(highlightedPort?graph.linkIds[subject+"-"+highlightedPort]:0)||0
    property var endpoints:null
    property string ipv4:""
    property string ipv6:""
    property point anchor
    property var obstacles:[]
    property point at
    property bool preview:false
    property int cursor:0
    property var commands:[]
    readonly property var node:subject&&visible?graph.nodes[subject]:null
    readonly property var line:trace&&visible?graph.byWire[trace]:null
    readonly property bool wifi:line?.kind==="wifi"
    readonly property var data:{
        if(!visible||!subject)return ({})
        const tick=app.heartbeat,rev=app.revision
        return network.info(subject)
    }
    readonly property var jack:port?(data.ports||[]).find(p=>p.name===port):null
    readonly property string title:node?node.name:line?(wifi?"Канал Wi-Fi":"Кабель"):"На схеме"
    readonly property string subtitle:{
        if(jack)return Theme.socketStatus(jack,data.power,line?.cut)+(jack.ip?"   ·   "+jack.ip:"")
        if(node)return !node.power?"Питание выключено":node.ip||node.ip6||node.managed||node.ssid||Theme.labels[node.type]||""
        if(line){
            if(wifi)return graph.nodes[line.b]?.ssid||"Беспроводное соединение"
            return Theme.distanceLabel(line.length)+"   ·   "+Theme.nsLabel(line.propagationNs)+(line.cut?"   ·   Отключён":"")
        }
        return graph.points.length?"Масштаб "+Math.round(graph.zoom*100)+" %":"Новая схема"
    }
    function present(owner,x,y,id,name="",link=0,peek=false){
        if(!app.freeKeys||app.testing||app.moving||app.tool!=="select"||graph.relief||graph.deviceDrag)return
        const local=owner.mapToItem(graph,x,y)
        const target=graph.nodes[id],wire=graph.byWire[id]
        if(id&&!target&&!wire)return
        const info=target?network.info(id):{}
        const socket=name?info.ports?.find(p=>p.name===name):null
        if(name&&!socket)return
        subject=id
        port=name
        trace=wire?id:link||(name?graph.linkIds[id+"-"+name]:0)||0
        endpoints=graph.byWire[trace]||null
        ipv4=(socket?socket.ip:target?.ip||target?.managed)||""
        ipv6=(socket?(target.ipv6?network.ipv6Info(id).ports?.find(p=>p.port===name)?.address:""):target?.ip6)||""
        at=Qt.point(graph.worldX(local.x),graph.worldY(local.y))
        anchor=owner.mapToItem(app.surface,x,y)
        obstacles=id&&graph.contains(local)?graph.menuBounds():[]
        preview=peek
        graph.dismissTip()
        build(target,socket,info,graph.byWire[trace])
        cursor=0
        open()
        surface.forceActiveFocus(Qt.PopupFocusReason)
    }
    function build(device,socket,info,cable){
        const list=[]
        function add(id,icon,label,group=false,suffix=""){
            list.push({id:id,icon:icon,label:label,group:group,suffix:suffix})
        }
        function end(key,far){
            const uid=far?cable.b:cable.a
            add(key,"arrow-right","К "+(graph.nodes[uid]?.name||""),false,far?cable.pb:cable.pa)
        }
        if(!device&&!cable){
            add("note","note-pencil","Заметка здесь")
            add("group","selection","Область сети здесь")
            if(graph.points.length){
                add("fit","corners-out","Вся схема",true,"Ctrl+0")
                add("ports","plugs",graph.showPorts?"Скрыть названия портов":"Показать названия портов")
                add("search","magnifying-glass","Найти устройство",false,"Ctrl+F")
            }
        }else if(!device){
            add("link","sliders-horizontal",cable.kind==="wifi"?"Сведения о канале":"Настроить кабель")
            end("a",false)
            end("b",true)
            add("traffic","pulse","Трафик этой линии",true)
        }else{
            const kind=device.type,ap=kind==="ap",host=Theme.hosts.includes(kind)
            const free=p=>!p.sub&&!p.gre&&!p.loopback&&!p.used&&!p.radio
            add("config",ap||socket?.radio?"wifi-high":"sliders-horizontal",
                ap?"Настроить точку доступа":socket?.radio?"Настроить Wi-Fi":socket?"Настроить порт":host?"Настроить адрес":"Настроить порты")
            if(!socket){
                if(!ap)add("cli","terminal-window",host?"Терминал":"Командная строка")
                if(kind==="switch")add("table","list-bullets","Таблицы коммутатора")
                if(Theme.routing(kind))add("routes","path","Таблица маршрутизации")
                if(kind==="server")add("services","hard-drives","Службы сервера")
                if(Theme.station(kind))add("radio","wifi-high","Настроить Wi-Fi")
                if(Theme.peripherals.includes(kind))add("equipment","gear","Функции устройства")
                if(ap&&device.power&&device.wireless)add("coverage","radio",graph.displayRadio?"Скрыть покрытие":"Показать покрытие")
            }
            if(socket?free(socket):info.ports?.some(free))
                add("cable","plugs",socket?"Кабель от этого порта":"Протянуть кабель",true)
            if(socket&&cable){
                const wireless=cable.kind==="wifi"
                add("link",wireless?"wifi-high":"plugs-connected",wireless?"Сведения о канале":"Свойства кабеля",true)
                end("peer",cable.a===subject&&cable.pa===port)
                add("traffic","pulse","Трафик этой линии")
            }
            if(host&&device.power&&(ipv4||ipv6))add("ping","pulse","Ping отсюда")
            if(ipv4)add("copy","copy","Скопировать IPv4",true,ipv4)
            if(ipv6)add("copy6","copy","Скопировать IPv6",!ipv4,ipv6)
            if(!socket)add("rename","pencil-simple","Переименовать",!ipv4&&!ipv6)
        }
        if(subject)add("look","eye","Быстрый просмотр",true,"Пробел")
        commands=list
    }
    function execute(key){
        if(!visible)return
        if(key==="look"){
            preview=!preview
            cursor=0
            return
        }
        const id=subject,name=port,wire=line,origin=at
        const radio=!!jack?.radio
        close()
        // A peer may have disappeared while the live wireless network changed.
        if(id&&!graph.nodes[id]&&!graph.byWire[id])return
        // Navigation returns keys to the canvas. Dismissing a menu instead
        // restores the previous focus, including an unfinished form.
        if(key!=="copy"&&key!=="copy6")graph.forceActiveFocus(Qt.ShortcutFocusReason)
        if(key==="note"||key==="group"){
            const group=key==="group"
            app.pendingNote={x:origin.x,y:origin.y,w:group?280:0,h:group?180:0}
            app.openModal("note")
        }else if(key==="fit")graph.fit()
        else if(key==="ports")graph.showPorts=!graph.showPorts
        else if(key==="search")app.findDevice()
        else if(key==="copy"||key==="copy6"){
            // Copy exactly the address shown, even if a DHCP lease changed.
            const addr=key==="copy"?ipv4:ipv6
            if(!addr)return
            clipboard.text=addr;clipboard.selectAll();clipboard.copy();clipboard.deselect();clipboard.text=""
            app.message("IP-адрес скопирован  ·  "+addr)
        }else if(key==="coverage")graph.toggleCoverage()
        else if(key==="cable"||key==="ping"){
            if(key==="ping")app.stream=false
            app.changeTool(key==="ping"?"probe":"cable")
            app.clickNode(id,0,name)
        }else if(key==="rename"){
            app.select(id);app.openModal("name")
        }else if(key==="config")app.select(id,radio?"radio":"config",name)
        else if(["link","traffic","peer","a","b"].includes(key)){
            if(!wire||!graph.byWire[wire.id])return
            if(key==="link"){app.select(wire.id);return}
            if(key==="traffic"){app.beginSimulation(true);app.filterWire=wire.id;app.protocol="";return}
            const far=key==="b"||(key==="peer"&&wire.a===id&&wire.pa===name)
            graph.followEnd(wire,far)
        }else app.select(id,key)
    }
    Connections {
        target:menu.network
        enabled:menu.visible
        function onReset(){menu.close()}
        function onEdited(){menu.close()}
    }
    Connections {
        target:menu.app
        enabled:menu.visible
        function onToolChanged(){menu.close()}
        function onModalChanged(){if(menu.app.modal)menu.close()}
    }
    Connections {
        target:menu.graph
        enabled:menu.visible&&menu.trace>0
        function onByWireChanged(){
            // A roaming station can keep the same link ID after the AP changes.
            const now=menu.graph.byWire[menu.trace],was=menu.endpoints
            if(!now||!was||now.a!==was.a||now.b!==was.b||now.pa!==was.pa||now.pb!==was.pb)menu.close()
        }
    }
    parent:Overlay.overlay
    modal:true;dim:false;focus:true
    closePolicy:Popup.CloseOnEscape|Popup.CloseOnPressOutside
    width:Math.min(app.viewWidth-20,preview?346:298)
    height:surface.implicitHeight+2*padding
    padding:6
    function edge(start,extent,limit){
        return Math.round(Math.max(10,Math.min(limit-extent-10,start+extent+22<=limit?start+12:start-extent-12)))
    }
    // Prefer a free side of the symbol. Near a horizontal cable, a position
    // above or below the line often keeps both port names readable.
    readonly property point placement:{
        const w=width,h=height,maxX=app.viewWidth-w-10,maxY=app.viewHeight-h-10
        const x0=edge(anchor.x,w,app.viewWidth)
        const y0=preview?Math.max(10,Math.min(maxY,anchor.y-h/2)):edge(anchor.y,h,app.viewHeight)
        if(!obstacles.length)return Qt.point(x0,Math.round(y0))
        const source=obstacles.find(r=>r.id===subject)
        const ends=r=>endpoints&&(r.id===endpoints.a||r.id===endpoints.b)
        let l=anchor.x-12,r=anchor.x+12,t=anchor.y-12,b=anchor.y+12
        for(const box of obstacles){
            if(source?box.id!==subject:!ends(box))continue
            l=Math.min(l,box.left);r=Math.max(r,box.right)
            t=Math.min(t,box.top);b=Math.max(b,box.bottom)
        }
        const mid=Math.max(10,Math.min(maxX,anchor.x-w/2))
        let best=Infinity,spot=Qt.point(x0,Math.round(y0))
        function tryAt(cx,cy){
            if(cx<10||cy<10||cx>maxX||cy>maxY)return
            // Among equally clear positions, favour a short pointer movement.
            const dx=Math.max(0,cx-anchor.x,anchor.x-cx-w)
            const dy=Math.max(0,cy-anchor.y,anchor.y-cy-h)
            let cost=Math.min(.99,Math.hypot(dx,dy)/Math.max(app.viewWidth,app.viewHeight))
            for(const box of obstacles){
                if(cx>=box.right||cx+w<=box.left||cy>=box.bottom||cy+h<=box.top)continue
                cost+=box.id===subject?1000:ends(box)?100:1
            }
            if(cost<best){best=cost;spot=Qt.point(Math.round(cx),Math.round(cy))}
        }
        tryAt(r,y0);tryAt(l-w,y0)
        tryAt(mid,b);tryAt(mid,t-h)
        tryAt(x0,y0)
        return spot
    }
    x:placement.x;y:placement.y
    enter:Transition {NumberAnimation {property:"opacity";from:.4;to:1;duration:Theme.motion?95:0}}
    background:Rectangle {
        color:Theme.paper;radius:11;border.color:Theme.edge
        Rectangle {z:-1;anchors.fill:parent;anchors.margins:-3;anchors.verticalCenterOffset:3;radius:14;color:Theme.dark?"#28000000":"#0b102c43"}
        Rectangle {z:-1;x:-1;y:3;width:parent.width+2;height:parent.height+1;radius:12;color:Theme.dark?"#30000000":"#15102c43"}
    }
    contentItem:FocusScope {
        id:surface
        objectName:"quickSurface";implicitHeight:content.implicitHeight
        Keys.onPressed:function(event){
            const key=event.key
            if(key===Qt.Key_Escape)menu.close()
            else if(key===Qt.Key_Space&&menu.subject){
                if(!event.isAutoRepeat){if(menu.preview)menu.close();else menu.execute("look")}
            }else if(menu.preview&&key===Qt.Key_Backspace)menu.execute("look")
            else if([Qt.Key_Up,Qt.Key_Down,Qt.Key_Tab,Qt.Key_Backtab].includes(key)){
                const d=key===Qt.Key_Up||key===Qt.Key_Backtab?-1:1
                if(menu.preview)menu.currentPeek?.move(d)
                else menu.cursor=(menu.cursor+d+menu.commands.length)%menu.commands.length
            }else if(key===Qt.Key_Return||key===Qt.Key_Enter){
                if(!event.isAutoRepeat){
                    if(menu.preview)menu.currentPeek?.choose()
                    else menu.execute(menu.commands[menu.cursor].id)
                }
            }else return
            event.accepted=true
        }
        TextEdit {id:clipboard;visible:false;textFormat:TextEdit.PlainText;readOnly:true}
        Column {
            id:content;width:parent.width
            RowLayout {
                width:parent.width-18;x:9;height:54;spacing:10
                DeviceMark {
                    visible:!!menu.node;kind:menu.node?.type||"";size:34
                    hardware:menu.node?.equipment||({});radio:!!menu.node?.wireless
                }
                Glyph {
                    visible:!menu.node;symbol:!menu.subject?"grid-four":menu.wifi?"wifi-high":"plugs-connected"
                    size:22;ink:Theme.accent
                }
                Column {
                    Layout.fillWidth:true;spacing:1
                    Txt {width:parent.width;text:menu.title;strong:true;elide:Text.ElideMiddle}
                    Txt {objectName:"quickSubtitle";width:parent.width;text:menu.subtitle;small:true;muted:true;elide:Text.ElideMiddle}
                }
                Txt {visible:!!menu.port;mono:true;strong:true;small:true;color:Theme.accent;text:menu.port}
            }
            Rectangle {width:parent.width-14;x:7;height:1;color:Theme.edge}
            Item {width:1;height:4}
            Loader {
                id:peek;active:menu.visible&&menu.preview;visible:active;width:parent.width
                sourceComponent:QuickLook {actions:menu}
            }
            Repeater {
                model:menu.visible&&!menu.preview?menu.commands:[]
                delegate:Column {
                    id:option
                    required property int index
                    required property var modelData
                    width:content.width
                    Item {
                        visible:option.modelData.group;width:parent.width;height:9
                        Rectangle {anchors.centerIn:parent;width:parent.width-14;height:1;color:Theme.line}
                    }
                    Rectangle {
                        id:actionRow;objectName:"quick-"+option.modelData.id
                        readonly property bool current:menu.cursor===option.index
                        width:parent.width;height:34;radius:6
                        color:hit.pressed?Theme.hover:current?Theme.tint:"transparent"
                        Accessible.role:Accessible.MenuItem;Accessible.selected:current
                        Accessible.name:option.modelData.label+" "+option.modelData.suffix
                        Accessible.onPressAction:menu.execute(option.modelData.id)
                        RowLayout {
                            anchors.fill:parent;anchors.leftMargin:10;anchors.rightMargin:10;spacing:10
                            Glyph {size:17;ink:actionRow.current?Theme.accent:Theme.sub;symbol:option.modelData.icon}
                            Txt {
                                Layout.fillWidth:true;text:option.modelData.label;elide:Text.ElideMiddle
                                color:actionRow.current?Theme.accent:Theme.ink;font.pixelSize:13
                                font.weight:Font.Medium
                            }
                            Txt {
                                visible:!!text;small:true;muted:true;text:option.modelData.suffix
                                mono:option.modelData.id!=="look";Layout.maximumWidth:116;elide:Text.ElideMiddle
                            }
                        }
                        MouseArea {
                            id:hit;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                            onPositionChanged:menu.cursor=option.index
                            onEntered:menu.cursor=option.index
                            onClicked:menu.execute(option.modelData.id)
                        }
                    }
                }
            }
        }
    }
}
