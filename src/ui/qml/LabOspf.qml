pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

// OSPFv2 after convergence. The shared segment starts in the same state
// as shared() in test_ospf.cpp, before the fifth router joins.
Column {
    id:lab
    objectName:"labOspf"
    required property string entry
    readonly property string objective:{
        switch(entry){
        case "dr": return "Отключите R1 и посмотрите, кто займёт место DR."
        case "ospf_two": return "Найдите соседа R3, с которым достаточно состояния 2-Way."
        case "ospf_drother": return "Выберите соседа, с которым обычный участник R3 полностью сверяет базу."
        case "ospf_p2p": return "Получите Full между двумя роутерами без выборов DR и BDR."
        case "ospf_asbr": return "Передайте статический маршрут R1 в филиал как внешний маршрут OSPF."
        case "ospf_stub": return "Сохраните выход к внешней сети без отдельного маршрута к ней на R3."
        default: return ""
        }
    }
    readonly property bool solved:{
        switch(entry){
        case "dr": return segment.dr===2
        case "ospf_two": return !segment.full
        case "ospf_drother": return segment.full
        case "ospf_p2p": return direct.point
        case "ospf_asbr": return areas.externalAtR3
        case "ospf_stub": return areas.defaultAtR3&&areas.externalAtR2
        default: return false
        }
    }
    onEntryChanged:{
        travel.stop()
        segment.phase=0
        segment.peer=entry==="ospf_drother"?4:1
        direct.point=false
        areas.announce=entry==="ospf_stub"
        areas.stub=false
    }

    property real fraction:0
    function showFlow(){
        if(visible&&Theme.motion)travel.restart()
    }
    onVisibleChanged:if(!visible)travel.stop()
    Connections {target:Theme;function onMotionChanged(){if(!Theme.motion)travel.stop()}}
    NumberAnimation {
        id:travel
        target:lab;property:"fraction";from:0;to:1
        duration:segment.visible?490:1050;easing.type:Easing.InOutSine
    }

    component RouterMark:Item {
        required property point pos
        required property string caption
        property bool powered:true
        x:pos.x;y:pos.y
        DeviceMark {kind:"router";size:46;x:-23;y:-23;powered:parent.powered}
        Txt {text:parent.caption;x:-width/2;y:21;strong:true;font.pixelSize:13}
    }

    Column {
        id:segment
        visible:elect||lab.entry==="ospf_two"||lab.entry==="ospf_drother"
        width:parent.width;spacing:8
        readonly property bool elect:lab.entry==="dr"
        // 0 = original election, 1 = R1 gone, 2 = R1 returned.
        property int phase:0
        readonly property int dr:phase===0?1:2
        readonly property int bdr:phase===0?2:3
        property int peer:1
        readonly property bool full:peer===dr||peer===bdr
        RowLayout {
            width:parent.width;visible:segment.elect
            Txt {
                Layout.fillWidth:true;strong:true
                text:"DR · R"+segment.dr+"        BDR · R"+segment.bdr
            }
            Btn {
                compact:true;outline:true;objectName:"ospfR1Power"
                text:segment.phase===1?"Вернуть R1":"Отключить R1"
                onClicked:{segment.phase=segment.phase===1?2:1;lab.showFlow()}
            }
        }
        RowLayout {
            width:parent.width;visible:!segment.elect
            Txt {text:"Сосед R3";strong:true}
            TabStrip {
                Repeater {
                    model:[1,2,4]
                    delegate:Btn {
                        required property int modelData
                        objectName:"ospfPeer"+modelData
                        text:"R"+modelData;active:segment.peer===modelData;compact:true
                        onClicked:{segment.peer=modelData;lab.showFlow()}
                    }
                }
            }
            Txt {
                Layout.fillWidth:true;horizontalAlignment:Text.AlignRight;strong:true;color:Theme.accent
                text:"R3 ↔ R"+segment.peer+"  ·  "+(segment.full?"Full":"2-Way")
            }
        }
        Item {
            id:bus
            width:parent.width;height:128
            function at(n){return width*(n-.5)/4}
            Rectangle {
                x:bus.at(1);y:88;width:bus.at(4)-x;height:3;radius:1;color:Theme.edge
            }
            // Highlight a neighbour relationship, not a unicast Hello.
            Rectangle {
                visible:!segment.elect
                x:bus.at(3);y:88;height:3;radius:1;color:Theme.accent
                width:Math.abs(bus.at(segment.peer)-x)
                transformOrigin:Item.Left
                transform:Scale {
                    xScale:(segment.peer<3?-1:1)*(travel.running?lab.fraction:1)
                }
            }
            Repeater {
                model:4
                delegate:Item {
                    id:unit
                    required property int index
                    readonly property int number:index+1
                    readonly property bool off:number===1&&segment.phase===1
                    readonly property bool leading:number===segment.dr||number===segment.bdr
                    readonly property bool lit:segment.elect?leading:number===3||number===segment.peer
                    readonly property color ink:off?Theme.red:lit?Theme.accent:Theme.sub
                    x:bus.at(number)
                    Rectangle {x:-1;y:64;width:2;height:25;color:unit.off?Theme.edge:unit.ink}
                    Rectangle {x:-5;y:84;width:10;height:10;radius:5;color:unit.ink}
                    DeviceMark {
                        x:-22;y:22;kind:"router";size:44;powered:!unit.off
                        scale:travel.running&&unit.lit?1+.1*Math.sin(lab.fraction*Math.PI):1
                    }
                    Txt {
                        text:"R"+unit.number+" · "+(unit.off?"выключен":unit.number===segment.dr?"DR":unit.number===segment.bdr?"BDR":"DROTHER")
                        x:-width/2;strong:true;color:unit.ink;font.pixelSize:13
                    }
                    Txt {
                        x:-width/2;y:101;small:true;muted:true
                        text:segment.elect?"Приоритет "+[30,20,1,0][unit.index]
                            :unit.number===3?"Наш роутер":unit.leading?"Full с R3":"2-Way с R3"
                    }
                }
            }
        }
        Para {
            muted:false
            text:{
                if(segment.elect){
                    if(segment.phase===0)return "В общей сети R1 уже выбран ведущим (DR), а R2 его резервом (BDR). У R4 приоритет 0, поэтому он не участвует в выборах."
                    if(segment.phase===1)return "Соседи перестали получать Hello от R1. После истечения таймера ожидания резервный R2 стал DR. Теперь его страхует R3. Верните R1 и сравните роли."
                    return "R1 вернулся с самым высоким приоритетом, но действующие DR и BDR сохранили свои роли. Новый участник не вытесняет их."
                }
                if(segment.full)return "R"+segment.peer+" выполняет роль "+(segment.peer===segment.dr?"DR":"BDR")+". Обычный участник R3 сверяет базу связей с обоими выбранными роутерами. После сверки состояние меняется на Full."
                return "R3 и R4 видят свои идентификаторы в приветствиях друг друга. Для двух обычных участников (DROTHER) состояние 2-Way нормально. Базу связей каждый сверяет с DR и BDR."
            }
        }
    }

    Column {
        id:direct
        visible:lab.entry==="ospf_p2p";width:parent.width;spacing:8
        property bool point:false
        RowLayout {
            width:parent.width
            Txt {text:"Тип сети на обоих концах";strong:true;Layout.fillWidth:true}
            TabStrip {
                Btn {
                    objectName:"ospfBroadcast";compact:true;text:"Broadcast";active:!direct.point
                    onClicked:{direct.point=false;lab.showFlow()}
                }
                Btn {
                    objectName:"ospfPoint";compact:true;text:"Точка — точка";active:direct.point
                    onClicked:{direct.point=true;lab.showFlow()}
                }
            }
        }
        Item {
            id:wire
            width:parent.width;height:94
            readonly property point a:Qt.point(width*.13,42)
            readonly property point b:Qt.point(width*.87,42)
            TopicLink {
                from:wire.a;to:wire.b;present:travel.running;showArrow:false
                backward:lab.fraction>=.5
                fraction:lab.fraction<.5?lab.fraction*2:lab.fraction*2-1
            }
            RouterMark {pos:wire.a;caption:direct.point?"R1 · P2P":"R1 · DR"}
            RouterMark {pos:wire.b;caption:direct.point?"R2 · P2P":"R2 · BDR"}
            Txt {anchors.horizontalCenter:parent.horizontalCenter;y:7;text:"Full · базы сверены";color:Theme.green;strong:true}
            Txt {
                anchors.horizontalCenter:parent.horizontalCenter;y:62;muted:true;small:true
                text:direct.point?"Без выборов":"Выбраны DR и BDR"
            }
        }
        Para {
            muted:false
            text:direct.point?"На линии P2P ровно два участника. Они сверяют базы напрямую и достигают Full без DR и BDR. В NetRunner такой тип выбирается автоматически на прямом кабеле между роутерами."
                :"Здесь явно задан Broadcast. Даже при двух участниках OSPF проводит выборы для общей сети. Смените тип сети и сравните роли на том же кабеле."
        }
    }

    // R1 has a usable static route. R2 belongs to area 0 and area 1.
    // In a stub area the ABR originates a default even without a type 5.
    Column {
        id:areas
        visible:lab.entry==="ospf_asbr"||lab.entry==="ospf_stub"
        width:parent.width;spacing:8
        property bool announce:false
        property bool stub:false
        readonly property bool externalAtR2:announce
        readonly property bool externalAtR3:externalAtR2&&!stub
        readonly property bool defaultAtR3:stub
        RowLayout {
            width:parent.width;spacing:6
            Btn {
                objectName:"ospfRedistribute";compact:true;outline:true
                text:"Статика R1 в OSPF";active:areas.announce
                symbol:active?"check-circle":"plus"
                help:active?"Остановить объявление статического маршрута":"Объявить статический маршрут 198.51.100.0/24"
                onClicked:{areas.announce=!areas.announce;lab.showFlow()}
            }
            Item {Layout.fillWidth:true}
            Txt {text:"Область 1";strong:true;font.pixelSize:13}
            TabStrip {
                Btn {
                    objectName:"ospfNormal";compact:true;text:"Обычная";active:!areas.stub
                    onClicked:{areas.stub=false;lab.showFlow()}
                }
                Btn {
                    objectName:"ospfStub";compact:true;text:"Тупиковая";active:areas.stub
                    onClicked:{areas.stub=true;lab.showFlow()}
                }
            }
        }
        Item {
            id:zones
            width:parent.width;height:126
            readonly property point r1:Qt.point(width*.105,68)
            readonly property point r2:Qt.point(width*.5,68)
            readonly property point r3:Qt.point(width*.895,68)
            Rectangle {width:parent.width/2;height:parent.height;radius:6;color:Theme.paper;border.color:Theme.edge}
            Txt {x:12;y:8;text:"Область 0 · магистраль";small:true;muted:true}
            Txt {x:parent.width*.55;y:8;text:"Область 1 · филиал";small:true;muted:true}
            TopicLink {
                from:zones.r1;to:zones.r2;enabledPath:areas.externalAtR2
                present:travel.running;fraction:lab.fraction*2
            }
            TopicLink {
                from:zones.r2;to:zones.r3;enabledPath:areas.externalAtR3||areas.defaultAtR3
                ink:areas.stub?Theme.device("pc"):Theme.green
                present:travel.running;fraction:areas.stub?lab.fraction:lab.fraction*2-1
            }
            RouterMark {pos:zones.r1;caption:areas.announce?"R1 · ASBR":"R1"}
            RouterMark {pos:zones.r2;caption:"R2 · ABR"}
            RouterMark {pos:zones.r3;caption:"R3"}
            Txt {
                x:parent.width*.30-width/2;y:36;strong:true;small:true
                text:areas.externalAtR2?"LSA типа 5":"Нет LSA типа 5"
                color:areas.externalAtR2?Theme.green:Theme.sub
            }
            Txt {
                x:parent.width*.70-width/2;y:36;strong:true;small:true
                text:areas.defaultAtR3?"LSA типа 3":areas.externalAtR3?"LSA типа 5":"Нет LSA типа 5"
                color:areas.stub?Theme.device("pc"):areas.externalAtR3?Theme.green:Theme.sub
            }
        }
        Txt {
            width:parent.width;horizontalAlignment:Text.AlignHCenter;strong:true;font.pixelSize:13
            text:areas.defaultAtR3?"R3 · 0.0.0.0/0 через R2":areas.externalAtR3?"R3 · 198.51.100.0/24 через R2":"R3 · нет пути к 198.51.100.0/24"
        }
        Para {
            muted:false
            text:{
                if(areas.stub&&!areas.announce)return "R2 объявил путь по умолчанию, но сам не знает пути к 198.51.100.0/24. Включите передачу статического маршрута R1 в OSPF."
                if(areas.stub)return "R2 знает внешний путь к 198.51.100.0/24. В тупиковую область он не пропускает LSA типа 5. Как граница областей (ABR), R2 сам объявляет путь по умолчанию через LSA типа 3."
                if(areas.announce)return "R1 стал ASBR и объявил статический маршрут в OSPF через LSA типа 5. R2 передал это объявление в обычную область 1. Теперь R3 знает отдельный путь к внешней сети."
                return "У R1 есть статический маршрут к 198.51.100.0/24. Пока он известен только R1. Включите его передачу в OSPF и проследите за объявлением."
            }
        }
    }
}
