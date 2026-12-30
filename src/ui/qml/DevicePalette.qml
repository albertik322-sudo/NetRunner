import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Rectangle {
    id:pal
    required property var app
    color:Theme.paper
    function showMore(){scroll.contentY=Math.max(0,scroll.contentHeight-scroll.height)}
    function searchDevice(){app.showPalette(true);app.leftTab="list";search.forceActiveFocus();search.selectAll()}
    property bool cabling:app.tool==="cable"
    property var tips:({"phone":"Вызовите другой IP-телефон по SIP и проследите передачу речи по RTP.","printer":"Отправьте документ на печать и откройте очередь принтера.","camera":"На ПК выберите камеру. Сигнал управления идёт по RTSP, тестовая таблица по RTP.","iot":"Установите показание датчика и прочитайте его с ПК по CoAP.","firewall":"Разделите сеть на зоны и настройте, какие соединения разрешены между ними.","ap":"Объединяет ноутбуки по Wi-Fi и соединяет их с проводной сетью.","pc":"Конечный узел. Настройте IP, проверьте связь через ping.","server":"Включите DNS, DHCP или веб-сервер HTTP.","laptop":"Компьютер с Ethernet и Wi-Fi. Выберите способ связи в настройках.","switch":"Соединяет устройства в локальной сети. Поддерживает VLAN и STP.","router":"Передаёт пакеты между подсетями. После подключения включите порт."})
    Rectangle {anchors.right:parent.right;width:1;height:parent.height;color:Theme.edge}
    Column {
        id:head;width:parent.width-24;x:12;y:14;spacing:12
        RowLayout {
            width:parent.width
            Txt {text:pal.cabling?"Кабели":"Устройства";font.pixelSize:17;font.weight:Font.Bold;Layout.fillWidth:true;leftPadding:4}
            Btn {
                symbol:pal.cabling?"x":pal.app.leftTab==="devices"?"list-bullets":"squares-four";compact:true
                help:pal.cabling?"Закончить подключение":pal.app.leftTab==="devices"?"Список устройств на схеме":"Палитра устройств"
                onClicked:{
                    if(pal.cabling)pal.app.cancelTool()
                    else if(pal.app.leftTab==="devices")pal.app.findDevice()
                    else pal.app.leftTab="devices"
                }
            }
        }
        Rule {}
    }
    Flickable {
        id:scroll;objectName:"paletteArea"
        anchors {top:head.bottom;bottom:foot.top;left:parent.left;right:parent.right;margins:10}
        clip:true;contentWidth:width;contentHeight:entries.height;boundsBehavior:Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        Column {
            id:entries;width:parent.width;spacing:4
            Repeater {
                model:pal.cabling||app.leftTab!=="devices"?[]:Theme.palette
                delegate:Column {
                    id:unit
                    required property var modelData
                    required property int index
                    property bool device:typeof modelData==="string"
                    property string type:device?modelData:modelData.type
                    width:entries.width;spacing:3
                    Txt {visible:unit.device && (unit.index===0||unit.index===3||unit.index===7);text:unit.index===0?"Компьютеры":unit.index===7?"Периферия и IoT":"Сетевое оборудование";font.pixelSize:12;strong:true;muted:true;leftPadding:7;topPadding:unit.index?12:4;bottomPadding:3}
                    Rectangle {
                        width:parent.width;height:app.viewHeight<865?35:39;radius:5
                        color:(unit.device?app.tool===unit.type:app.selected===unit.modelData.id)?Theme.tint:mouse.containsMouse?Theme.hover:"transparent"
                        RowLayout {
                            anchors.fill:parent;anchors.leftMargin:7;anchors.rightMargin:4;spacing:app.compact?7:10
                            DeviceMark {
                                id:mark;kind:unit.type;size:app.compact?29:33
                                hoverArea:mouse;scrolling:scroll.moving
                                scale:Theme.motion?(mouse.pressed?0.94:mouse.containsMouse?1.09:1):1
                                Behavior on scale {enabled:Theme.motion;NumberAnimation {duration:mouse.pressed?65:155;easing.type:Easing.OutCubic}}
                            }
                            Txt {id:caption;objectName:"name-"+unit.type;text:unit.device?Theme.labels[unit.type]:unit.modelData.name;font.pixelSize:app.compact?12:13;font.weight:Font.Medium;Layout.fillWidth:true;elide:Text.ElideRight}
                            Glyph {
                                visible:!app.compact&&caption.implicitWidth+mark.width+size+parent.spacing*2+1<=parent.width
                                opacity:mouse.containsMouse?1:0;symbol:unit.device?"plus":"caret-right";ink:Theme.sub;size:16;Behavior on opacity {enabled:Theme.motion;NumberAnimation {duration:100}}}
                        }
                        ToolTip.visible:mouse.containsMouse&&!mouse.pressed;ToolTip.delay:550;ToolTip.text:unit.device?pal.tips[unit.type]:unit.modelData.name
                        MouseArea {
                            id:mouse;objectName:"palette"+unit.type;anchors.fill:parent;hoverEnabled:true;cursorShape:pressed?Qt.ClosedHandCursor:Qt.OpenHandCursor
                            property point down
                            onPressed:function(e){
                                // A scrolled Flickable can otherwise take a diagonal mouse drag
                                // away from the palette row. Keep touch flicks and wheel scrolling.
                                preventStealing=unit.device&&e.source===Qt.MouseEventNotSynthesized
                                down=Qt.point(e.x,e.y)
                                if(unit.device)app.dragKind=unit.type
                            }
                            onPositionChanged:function(e){
                                if(!pressed||!unit.device)return
                                app.dragModifiers=e.modifiers
                                app.dragPoint=mapToItem(app.surface,e.x,e.y)
                                if(Math.abs(e.x-down.x)+Math.abs(e.y-down.y)>6)app.moving=true
                            }
                            onCanceled:{app.moving=false;app.dragKind=""}
                            onReleased:function(e){
                                if(!unit.device){uiAudio.play(unit.type);app.select(unit.modelData.id);app.board.centerDevice(unit.modelData);return}
                                let p=mapToItem(app.board,e.x,e.y)
                                if(app.moving&&app.board.contains(p))app.put(unit.type,app.board.worldX(p.x),app.board.worldY(p.y),e.modifiers)
                                else if(!app.moving){uiAudio.play(unit.type);app.changeTool(app.tool===unit.type?"select":unit.type)}
                                app.moving=false;app.dragKind=""
                            }
                        }
                    }
                }
            }
            Column {
                visible:pal.cabling;width:parent.width;spacing:8
                Repeater {
                    model:[["auto","Авто","Порты и кабель подбираются автоматически."],["manual","Выбор портов","Выберите порты вручную. Тип определится сам."],["straight","Прямой","Для соединения ПК или роутера с коммутатором."],["cross","Кроссовый","Для двух ПК, двух коммутаторов или ПК и роутера."]]
                    delegate:Column {
                        required property var modelData
                        width:parent.width;spacing:3
                        Btn {text:modelData[1];symbol:modelData[0]==="auto"?"lightning":"plugs";alignLeft:true;width:parent.width;active:app.cableType===modelData[0];onClicked:{app.cableType=modelData[0];app.sourceId=0}}
                        Para {text:modelData[2];leftPadding:9;rightPadding:4;font.pixelSize:12;bottomPadding:7}
                    }
                }
            }
            Para {
                objectName:"paletteHint";visible:!pal.cabling&&app.leftTab==="devices"&&(!sim.lesson.goal||app.fullPanel)
                readonly property string instruction:"Перетащите устройство на схему или выберите его и нажмите на холст."
                readonly property bool shortened:scroll.height-y<(app.compact?90:72)
                text:shortened?"Перетащите на схему":instruction
                leftPadding:7;rightPadding:5;topPadding:shortened?6:12;font.pixelSize:12
                HoverHandler {id:tipHover}
                ToolTip.visible:shortened&&tipHover.hovered;ToolTip.delay:420;ToolTip.text:instruction
            }
            Para {visible:false;text:"На схеме пока нет устройств."}
        }
    }
    function reveal(node){
        if(app.tool==="probe"||app.tool==="cable")app.clickNode(node.id,0)
        else app.select(node.id)
        app.board.centerDevice(node)
    }
    Column {
        visible:!pal.cabling&&app.leftTab==="list"
        anchors.top:head.bottom;anchors.bottom:foot.top;anchors.left:parent.left;anchors.right:parent.right
        anchors.margins:12;spacing:9
        Field {id:search;objectName:"deviceSearch";width:parent.width;placeholderText:"Имя или IPv4";onAccepted:if(found.count)pal.reveal(found.model[0])}
        ListView {
            id:found;width:parent.width;height:parent.height-search.height-10;clip:true
            boundsBehavior:Flickable.StopAtBounds
            model:parent.visible?app.board.points.filter(d=>(d.name+" "+(d.ip||"")).toLowerCase().includes(search.text.trim().toLowerCase())):[]
            ScrollBar.vertical:ScrollBar {}
            delegate:Rectangle {
                id:result
                required property var modelData
                readonly property bool hovered:hover.containsMouse
                width:ListView.view.width-6;height:48;radius:5
                color:app.selected===modelData.id?Theme.tint:hover.containsMouse?Theme.hover:Theme.paper
                DeviceMark {
                    kind:result.modelData.type;size:26;x:4;anchors.verticalCenter:parent.verticalCenter
                    hoverArea:hover;scrolling:found.moving;powered:result.modelData.power!==false
                }
                Column {
                    x:36;width:parent.width-40;anchors.verticalCenter:parent.verticalCenter
                    Txt {id:nodeName;text:result.modelData.name;strong:true;elide:Text.ElideMiddle;width:parent.width;font.pixelSize:13}
                    Txt {id:nodeDetail;text:result.modelData.ip||Theme.labels[result.modelData.type]||"";muted:true;small:true;elide:Text.ElideMiddle;width:parent.width}
                }
                onHoveredChanged:Theme.explainHover(result,nodeName.truncated||nodeDetail.truncated?nodeName.text+"\n"+nodeDetail.text:"")
                MouseArea {id:hover;objectName:"listed"+result.modelData.id;anchors.fill:parent;cursorShape:Qt.PointingHandCursor;hoverEnabled:true;onClicked:pal.reveal(result.modelData)}
            }
            Para {visible:!parent.count;text:"Устройство не найдено."}
        }
    }
    Column {
        id:foot;anchors.bottom:parent.bottom;anchors.bottomMargin:12;x:12;width:parent.width-24;spacing:5
        Rule {}
        Btn {helpArt:"new";width:parent.width;alignLeft:true;symbol:"file-plus";text:"Новая схема";help:"Начать с пустого холста  ·  Ctrl+N";onClicked:app.loadExample(-1)}
        Btn {visible:app.fullPanel||!!sim.lesson.goal;width:parent.width;alignLeft:true;symbol:"calculator";text:"Расчёт подсети";help:"Получить маску, диапазон адресов и размер подсети";onClicked:app.openModal("calc")}
        Btn {visible:app.fullPanel&&!app.exam;width:parent.width;alignLeft:true;symbol:"chalkboard-teacher";text:"Редактор заданий";help:"Создать свою лабораторную с проверкой";onClicked:app.openModal("teacher")}
    }
}
