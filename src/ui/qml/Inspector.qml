import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
Rectangle {
    id: side
    required property var app
    color:Theme.paper
    function reportTab(){return dev&&body.item?.reportTab?body.item.reportTab():""}
    function reportStep(){return dev&&body.item?.reportStep?body.item.reportStep():0}
    function reportPort(){return dev&&body.item?.reportPort?body.item.reportPort():0}
    function home(){scroll.cancelFlick();scroll.contentY=0}
    function endOfPage(){scroll.contentY=Math.max(0,scroll.contentHeight-scroll.height)}
    function showGoal(index){if(body.item&&body.item.showGoal)body.item.showGoal(index)}
    function reveal(item,margin=10){
        if(!item||!item.visible)return
        let y=item.mapToItem(body,0,0).y
        scroll.cancelFlick()
        scroll.contentY=Math.max(0,Math.min(scroll.contentHeight-scroll.height,y-margin))
    }
    // Keep Tab and Shift+Tab navigation inside the viewport. Moving a row
    // under the pointer during a mouse press would break its pending click.
    function followKeyboard(){
        const item=side.app.activeFocusItem
        if(!item?.visible||item.height>scroll.height)return
        if(item.focusReason!==Qt.TabFocusReason&&item.focusReason!==Qt.BacktabFocusReason)return
        let owner=item.parent
        while(owner&&owner!==body)owner=owner.parent
        if(!owner)return
        const y=item.mapToItem(scroll,0,0).y
        const margin=item instanceof TextInput?28:10
        if(y<margin)side.reveal(item,Math.min(margin,scroll.height-item.height))
        else if(y+item.height>scroll.height)side.reveal(item,Math.max(0,scroll.height-item.height-10))
    }
    property var selectedData:app.info
    property bool dev:app.pane==="device"&&!!selectedData.type
    property bool host:Theme.hosts.includes(selectedData.type)
    property bool accessPoint:selectedData.type==="ap"
    property bool server:selectedData.type==="server"
    property bool router:Theme.routing(selectedData.type)
    property bool isSwitch:selectedData.type==="switch"
    property bool lab:!!sim.lesson.goal
    property bool flow:app.demo||app.showingFlow||app.stream
    property bool built:sim.devices.length>1&&sim.links.length>0
    readonly property bool demo:sim.presetKey==="demo"&&!sim.dirty&&!sim.path
    property var titles:({"planner":"Автодонастройка","reserve":"Проверка резерва","wall":"Преграда","meter":"Измерение Wi-Fi","guide":flow?"Путь пакета":app.sample?app.sample.name:demo?"Знакомство со схемой":built?"Проверка сети":"Как собрать сеть","lab":app.exam?"Экзамен":"Задание","wire":selectedData.kind==="wifi"?"Канал Wi-Fi":"Кабель","many":"Выбрано: "+app.selection.length,"issues":"Диагностика","note":selectedData.w?"Область сети":"Заметка"})
    property bool peripheral:Theme.peripherals.includes(selectedData.type)
    property var tabs:peripheral?[["config","IPv4"],["equipment",({"printer":"Печать","phone":"Звонок","camera":"Камера","iot":"Датчик"})[selectedData.type]],["cli","Терминал"],["physical","Корпус"]]:accessPoint?[["radio","Wi-Fi"],["table","Таблицы"],["physical","Корпус"]]:host?[["config","IPv4"],["cli","Терминал"],["web","Веб"],["physical","Корпус"]]:router?[["config","Порты"],["routes","Маршруты"],["cli","CLI"],["physical","Корпус"]]:[["config","Порты"],["table","Таблицы"],["cli","CLI"],["physical","Корпус"]]
    Connections {
        target:side.app
        enabled:side.visible&&scroll.contentHeight>scroll.height
        function onActiveFocusItemChanged(){Qt.callLater(side.followKeyboard)}
    }
    Rectangle {width:1;height:parent.height;color:Theme.edge}
    Column {
        id:bar;width:parent.width-32;x:16;y:14;spacing:10
        RowLayout{
            width:parent.width;spacing:6
            DeviceMark {visible:side.dev;kind:side.dev?side.selectedData.type||"":"";size:30;hardware:side.selectedData?.equipment||({});radio:!!side.selectedData?.wireless}
            Glyph {visible:!side.dev;symbol:app.pane==="lab"?"graduation-cap":app.pane==="guide"?"":app.pane==="planner"?"wrench":app.pane==="reserve"?"pulse":app.pane==="wire"?"plugs-connected":app.pane==="issues"?"stethoscope":"selection";size:22;ink:Theme.accent}
            Txt {
                id:paneTitle
                text:side.dev?side.selectedData.name:side.titles[side.app.pane]||""
                font.weight:Font.Bold;font.pixelSize:side.app.compact?16:18
                elide:side.dev?Text.ElideMiddle:Text.ElideRight;Layout.fillWidth:true
                readonly property bool hovered:titleHover.hovered
                onHoveredChanged:Theme.explainHover(paneTitle,truncated?text:"")
                HoverHandler {id:titleHover;blocking:false}
            }
            Btn {visible:!!app.sample&&side.flow&&app.pane==="guide";text:"К опыту";symbol:"arrow-left";compact:true;onClicked:app.toSample()}
            Btn {
                visible:app.study.guidedForm;objectName:"moreStudyFields";compact:true;outline:true
                text:app.study.expanded?"Только шаг":"Все настройки"
                help:app.study.expanded?"Оставить только то, что нужно сейчас":"Показать все вкладки и настройки устройства"
                onClicked:{app.study.expanded=!app.study.expanded;side.home()}
            }
            Btn {symbol:app.widePanel?"sidebar-simple":"arrows-out-simple";visible:side.dev&&(!app.study.guidedForm||side.width>=435);help:app.widePanel?"Сузить панель":"Расширить панель";compact:true;onClicked:app.widePanel=!app.widePanel}
            Btn {symbol:"pencil-simple";visible:side.dev&&!app.study.focusForm&&(!app.study.guidedForm||side.width>=435);help:"Переименовать устройство";compact:true;onClicked:app.openModal("name")}
            Btn {symbol:"power";visible:side.dev&&!app.study.focusForm;iconInk:side.selectedData.power?Theme.green:Theme.red;help:side.selectedData.power?"Выключить питание":"Включить питание";compact:true;onClicked:sim.configure(app.selected,{op:"power"})}
            Btn {symbol:"x";visible:app.pane!=="guide"&&app.pane!=="lab";help:"Снять выделение";compact:true;onClicked:{if(app.tool==="meter")app.cancelTool();else app.clearPick()}}
        }
        TabStrip {
            objectName:"deviceTabs";width:parent.width;visible:side.dev&&!app.study.focusForm;spacing:1
            Repeater {
                model:side.tabs
                delegate:Btn {
                    required property var modelData
                    compact:true;text:modelData[1];Layout.fillWidth:true
                    helpArt:({"cli":"console","routes":"route","radio":"router"})[modelData[0]]||""
                    help:({"equipment":"Управление устройством и журнал обмена с другими узлами","config":side.host?"Выбрать сетевую карту, настроить адрес и проверить связь":"Включить порт и настроить передачу данных","radio":"Задать имя сети, настройки подключения и канал Wi-Fi","table":"Посмотреть выученные адреса и состояние сети","routes":"Добавить статический маршрут и проверить таблицу маршрутизации","web":"Открыть сайт внутри схемы и настроить прокси","cli":"Ввести команды и просмотреть ответы устройства","physical":"Питание, разъёмы и модули расширения"})[modelData[0]]||""
                    Layout.minimumWidth:36
                    active:app.section===modelData[0]||((app.section==="subinterfaces"||app.section==="ipv6"&&side.router)&&modelData[0]==="config")||(app.section==="proxy"&&modelData[0]==="web");onClicked:{app.section=modelData[0];app.desiredPort=""}
                }
            }
        }
        TabStrip {
            objectName:"deviceMore";width:parent.width;spacing:3;visible:side.dev&&!app.study.focusForm
            Btn {visible:Theme.station(side.selectedData.type);objectName:"radioStationTab";text:"Wi-Fi";symbol:"wifi-high";compact:true;active:app.section==="radio";onClicked:app.section="radio"
                helpArt:"wifi";help:"Посмотреть доступные сети, выбрать точку доступа и подключиться к ней."}
            Btn {visible:side.isSwitch;objectName:"switchingTab";text:"Коммутация";compact:true;help:"Виртуальные сети, дерево STP, группы каналов и VTP";active:app.section==="switching";onClicked:app.section="switching"}
            Btn {visible:side.isSwitch;objectName:"protectionTab";text:"Защита";symbol:"shield-check";compact:true;help:"DHCP Snooping, DAI, IP Source Guard, учебная проверка и журнал блокировок";active:app.section==="protection";onClicked:app.section="protection"}
            Btn {helpArt:side.selectedData.type==="firewall"?"firewall":"route";visible:side.router;objectName:"routerProtocols";text:side.selectedData.type==="firewall"?"Экран и протоколы":"Протоколы";compact:true;help:"Маршрутизация OSPF, OSPFv3 для IPv6, RIPv2, EIGRP и BGP, фильтрация ACL, резервный шлюз HSRP, NAT и VPN";active:app.section==="protocols";onClicked:app.section="protocols"}
            Btn {visible:side.accessPoint||side.isSwitch;objectName:"snmpEntry";text:side.accessPoint||parent.width>363?"SNMP":"";active:app.section==="snmp";symbol:"pulse";compact:true;help:"IPv4 управления, агент SNMP, нагрузка портов и события";onClicked:app.section="snmp"}
            Btn {visible:side.server;text:"Службы";help:"Настроить выдачу адресов, имена, сайт, время, журнал и файлы";symbol:"gear";compact:true;active:app.section==="services";onClicked:app.section="services"}
            Btn {visible:side.host||side.router;objectName:"networkTools";text:!side.router&&(!side.server&&!Theme.station(side.selectedData.type)||parent.width>378)?"Инструменты":"";symbol:"wrench";help:"Инструменты сети, время, журнал и передача файлов";compact:true;active:app.section==="tools"||app.section==="snmp";onClicked:app.section="tools"}
            Btn {visible:side.host||side.router;text:side.router&&(parent.width<360||side.selectedData.type==="firewall")?"":"Файлы";help:"Открыть локальные файлы устройства. Для передачи между узлами доступен TFTP.";symbol:"folder-open";compact:true;active:app.section==="files";onClicked:app.section="files"}
            Btn {visible:!side.host&&!side.accessPoint;text:side.isSwitch&&parent.width<460?"":side.router?(parent.width<338||side.selectedData.type==="firewall"?"":"Конфиг."):side.app.compact?"":"Конфигурация";help:"Посмотреть, сохранить или заменить всю конфигурацию устройства";symbol:"file-text";compact:true;onClicked:app.openModal("config")}
            Item {Layout.fillWidth:true}

        }
        RowLayout{
            width:parent.width;spacing:4
            visible:side.lab&&app.pane!=="lab"
            Btn {text:app.exam?"К экзамену":"К заданию";objectName:"backToLesson";symbol:"arrow-left";compact:true;onClicked:app.study.back()}
            Stars {objectName:"stepStars";maximum:app.exam?5:3;size:parent.width<300?16:18;visible:true;value:app.learning.reviewed&&!app.exam?sim.bestResult.stars||0:app.learning.fill;animate:true;description:app.learning.tip}
            Item {Layout.fillWidth:true}
            Btn {
                objectName:"deviceNext";primary:app.study.guidedForm&&!!app.study.feedback?.ok;text:"Дальше";symbol:parent.width<300?"":"arrow-right";compact:true;help:app.study.guide?.steps[app.study.index+1]?.title||""
                visible:!app.learning.reviewed&&app.study.active&&app.study.open&&app.study.index+1<app.study.count&&(sim.practiceId!==26||app.study.arpManual)
                onClicked:app.study.visit(app.study.index+1)
            }
            Btn {visible:!app.exam&&(!app.study.focusForm||app.study.index+1===app.study.count);sound:"";objectName:"deviceGrade";symbol:"check-circle";help:"Проверить решение";compact:true;onClicked:{app.study.back();app.checkLab()}}
        }
        Rule {}
    }
    Flickable {
        id:scroll;objectName:"inspectorScroll"
        anchors {top:bar.bottom;bottom:parent.bottom;left:parent.left;right:parent.right;leftMargin:16;rightMargin:12;topMargin:12;bottomMargin:12}
        contentWidth:width;contentHeight:body.height;clip:true;boundsBehavior:Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {policy:ScrollBar.AsNeeded}
        Loader {
            id:body;width:parent.width-5
            Connections {target:sim;function onReset(){side.home()}}
            Connections {target:side.app.study;function onIndexChanged(){if(side.app.pane==="lab")scroll.contentY=0}}
            Connections {target:side.app;function onResultsChanged(){if(side.app.pane==="lab"&&side.app.results.length)scroll.contentY=0}}
            property string key:app.pane+"#"+app.selected+"#"+app.section
            onKeyChanged:{scroll.contentY=0;active=false;active=true}
            sourceComponent: app.pane==="planner"?plannerPage:app.pane==="reserve"?reservePage:app.pane==="meter"?meterPage:app.pane==="wall"?wallPage:side.dev ? devicePage : app.pane==="lab" ? (app.exam?examPage:taskPage) : app.pane==="issues" ? issuesPage : app.pane==="guide" ? (side.flow?flowPage:app.sample?samplePage:guidePage) : objectPage
        }
    }
    Component {id:plannerPage;PlannerPanel {app:side.app}}
    Component {id:reservePage;ReservePanel {app:side.app}}
    Component {id:meterPage;MeterPanel {app:side.app}}
    Component {id:wallPage;WallPanel {app:side.app}}
    Component {id:samplePage;ExperimentGuide {app:side.app}}
    Component {id:flowPage;FlowGuide {app:side.app;campus:side.demo||sim.presetKey==="01-campus"}}
    Component {id:devicePage;DevicePanel {app:side.app;space:scroll.height}}
    Component {
        id:guidePage
        Column {
            spacing:14
            Para {text:side.demo?"Два сегмента соединены через R4. Отправьте пакет с ПК1 на Сервер6 и проследите его путь.":side.built?"Выберите два конечных узла. Проследите за запросом ping и ответом на него.":"Начните с двух ПК. Разместите их на холсте и соедините кабелем."}
            Rectangle {
                visible:side.demo;width:parent.width;height:90;radius:6;color:Theme.desk
                Row {
                    x:14;y:12;spacing:9
                    Glyph {symbol:"desktop";ink:Theme.device("pc");size:22}
                    Txt {text:"ПК1";strong:true;width:80;anchors.verticalCenter:parent.verticalCenter}
                    Txt {text:"192.168.10.11";mono:true;anchors.verticalCenter:parent.verticalCenter}
                }
                Rule {y:44;width:parent.width-28;x:14}
                Row {
                    x:14;y:56;spacing:9
                    Glyph {symbol:"hard-drives";ink:Theme.device("server");size:22}
                    Txt {text:"Сервер6";strong:true;width:80;anchors.verticalCenter:parent.verticalCenter}
                    Txt {text:"192.168.20.10";mono:true;anchors.verticalCenter:parent.verticalCenter}
                }
            }
            Btn {width:parent.width;primary:true;symbol:side.demo||side.built?"envelope-simple":"desktop";text:side.demo?"Отправить ping":side.built?"Выбрать узлы для ping":"Разместить ПК";onClicked:side.demo?app.testPing():side.built?app.startProbeTool():app.changeTool("pc");height:40}
            Btn {visible:side.demo;width:parent.width;symbol:"globe";text:"Открыть lab.local на ПК1";outline:true;onClicked:{app.select(1,"web");sim.browse(1,"lab.local");if(!sim.running)sim.play(true,1)}}
            Item {width:1;height:2}
            Rule {}
            Txt {text:side.demo||side.built?"Как работать со схемой":"Первые шаги";strong:true;font.pixelSize:15}
            Repeater {
                model:side.demo||side.built?[["cursor-click","Выберите устройство, чтобы изменить настройки."],["terminal-window","Дважды нажмите на устройство, чтобы открыть консоль."],["envelope-simple","В режиме симуляции нажмите на кадр в журнале для разбора по слоям."]]:[["plugs-connected","Выберите «Кабель» и по очереди нажмите на два ПК."],["sliders-horizontal","Задайте адреса 192.168.1.1 и 192.168.1.2 с префиксом 24."],["terminal-window","Откройте терминал первого ПК и введите ping 192.168.1.2."]]
                delegate:RowLayout{
                    required property var modelData
                    width:parent.width;spacing:11
                    Glyph {symbol:modelData[0];ink:Theme.sub;size:20;Layout.alignment:Qt.AlignTop}
                    Para {text:modelData[1];Layout.fillWidth:true}
                }
            }
            Rule {}
            Btn {visible:side.built;alignLeft:true;symbol:"list-bullets";width:parent.width;text:"Найти устройство   Ctrl+F";onClicked:app.findDevice()}
            Btn {alignLeft:true;symbol:"graph";width:parent.width;text:"Готовые сети";onClicked:app.openModal("gallery")}
            Btn {alignLeft:true;symbol:"graduation-cap";width:parent.width;text:"Открыть практикум";iconInk:Theme.accent;onClicked:app.openModal("library")}
            Btn {alignLeft:true;symbol:"file-plus";width:parent.width;text:"Начать с пустой схемы";visible:sim.devices.length>0;onClicked:app.loadExample(-1)}
        }
    }
    Component {id:taskPage;Assignment {app:side.app}}
    Component {id:examPage;ExamPanel {app:side.app}}
    Component {
        id:issuesPage
        Column {
            spacing:12
            Para {text:app.problems.length?"Замечания  ·  "+app.problems.length:"Явных ошибок в адресах и подключениях нет. Проверьте путь командой tracert и посмотрите журнал пакетов.";strong:true;muted:false}
            Btn {width:parent.width;text:"Проверить ещё раз";symbol:"arrows-clockwise";onClicked:app.diagnose();outline:true}
            Repeater {
                model:app.problems.slice().sort((x,y)=>y.severity-x.severity||Number(!!y.port)-Number(!!x.port))
                delegate:Column {
                    required property var modelData
                    width:parent.width;spacing:7
                    Rule {}
                    Para {text:modelData.name+" · "+modelData.title;strong:true;color:modelData.severity===2?Theme.red:Theme.amber}
                    Para {text:modelData.fix}
                    Btn {
                        objectName:"Перейти"
                        text:modelData.port?"Открыть "+modelData.port:modelData.part==="dns"?"Проверить DNS":modelData.protocol?"Перейти к "+modelData.protocol.toUpperCase():modelData.section==="cable"?"Подключить кабель":"Перейти"
                        symbol:"arrow-right";compact:true;help:modelData.fix;onClicked:app.gotoIssue(modelData)
                    }
                }
            }
        }
    }
    Component {
        id:objectPage
        Column {
            spacing:12
            property var wire:side.selectedData
            Column {
                visible:app.pane==="wire";width:parent.width;spacing:12
                Txt {text:side.selectedData.kind==="wifi"?"Беспроводная связь":side.selectedData.kind==="cross"?"Кроссовый Ethernet":"Прямой Ethernet";strong:true;font.pixelSize:16}
                Para {visible:side.selectedData.kind==="wifi";text:Theme.distanceLabel(side.selectedData.length)+"    ·    "+(side.selectedData.speed||0)+" Мбит/с"}
                CablePanel {visible:app.pane==="wire"&&side.selectedData.kind!=="wifi";width:parent.width;app:side.app;lineData:side.selectedData}
                Para {visible:side.selectedData.kind==="wifi";text:visible?(sim.info(side.selectedData.b).radio?.state||""):""}
                Para {
                    visible:side.selectedData.kind==="wifi";small:true
                    text:{
                        let t=app.heartbeat
                        if(!visible)return ""
                        let s=sim.info(app.selected)
                        return "Повторы "+(s.retries||0)+"  ·  Коллизии "+(s.collisions||0)+"  ·  Потери "+((s.errors||0)+(s.discarded||0))+
                            "\nСуммарное время передач точки и клиентов "+Theme.nsLabel(s.airtimeNs||0)+
                            (s.hiddenOverlaps||s.rtsSent||s.captures?"\nНа всей точке за время наблюдения"+
                                "\nПомехи от скрытых станций "+(s.hiddenOverlaps||0)+"  ·  Успешный захват "+(s.captures||0)+
                                "\nRTS "+(s.rtsSent||0)+"  ·  CTS "+(s.ctsSent||0)+"  ·  Без ответа "+(s.rtsLost||0):"")+
                            (s.foreignWait||s.foreignOverlaps?"\nСоседние сети на этой точке"+
                                "\nОжиданий "+(s.foreignWait||0)+"  ·  Наложений "+(s.foreignOverlaps||0)+
                                "\nОшибок из-за помех "+(s.foreignLosses||0)+"  ·  Потеряно ACK "+(s.ackLoss||0):"")
                    }
                }
                Repeater {
                    model:app.pane==="wire"?["a","b"]:[]
                    delegate:Column {
                        id:end
                        required property string modelData
                        property int number:side.selectedData[modelData]||0
                        property string status:side.selectedData[modelData==="a"?"left":"right"]||""
                        width:parent.width;spacing:4
                        Rule {}
                        Btn {
                            readonly property string deviceName:sim.info(end.number).name||""
                            readonly property string suffix:" · "+(side.selectedData["p"+end.modelData]||"")
                            width:parent.width;alignLeft:true;symbol:"arrow-right"
                            objectName:deviceName+suffix
                            text:endpointFont.elidedText(deviceName,Qt.ElideMiddle,Math.max(0,width-48-endpointFont.advanceWidth(suffix)))+suffix
                            help:text!==objectName?objectName:""
                            Accessible.name:objectName
                            onClicked:app.board.followEnd(side.selectedData,end.modelData==="b")
                            FontMetrics {id:endpointFont;font.family:Theme.family;font.pixelSize:13;font.weight:Font.Medium}
                        }
                        Txt {text:Theme.port(end.status)||"";color:Theme.status(end.status);small:true;leftPadding:10}
                    }
                }
                Para {text:{let t=app.heartbeat;return "Кадры в обоих направлениях: "+(sim.info(app.selected).frames||0)}}
                Column {
                    visible:side.selectedData.kind!=="wifi";width:parent.width;spacing:9
                    Btn {objectName:"openFault";width:parent.width;text:"Проверить резерв";primary:true;symbol:"pulse";onClicked:app.startExperiment();help:"Проверить связь при временном отключении кабеля на копии сети"}
                    Btn {objectName:"toggleLine";width:parent.width;outline:true;text:side.selectedData.cut?"Восстановить линию":"Отключить линию";symbol:side.selectedData.cut?"plugs-connected":"link-break";onClicked:sim.configure(app.selected,{op:"line",enabled:!!side.selectedData.cut});help:"Порты и кабель сохранятся на схеме"}
                    Para {visible:!!side.selectedData.cut;text:"Линия отключена вручную. Сигнал не проходит в обоих направлениях.";color:Theme.amber}
                }
                Btn {width:parent.width;text:"Показать трафик";outline:true;symbol:"pulse";onClicked:{app.beginSimulation(true);app.filterWire=app.selected;app.protocol=""}}
            }
            Column {
                visible:app.pane==="note";width:parent.width;spacing:9
                Memo {id:textNote;width:parent.width;text:side.selectedData.text||""}
                Row {visible:!!side.selectedData.w;spacing:8
                    Field {id:boxW;width:108;text:String(Math.round(side.selectedData.w||0));help:"Ширина области"}
                    Field {id:boxH;width:108;text:String(Math.round(side.selectedData.h||0));help:"Высота области"}
                }
                Btn {width:parent.width;text:"Применить";primary:true;onClicked:sim.configure(app.selected,{op:"note",text:textNote.text,w:boxW.text,h:boxH.text})}
            }
            Column {
                width:parent.width;visible:app.pane==="many"&&app.selection.filter(n=>!!app.board.nodes[n]).length>1;spacing:10
                Txt {text:"Выровнять устройства";strong:true}
                RowLayout {
                    width:parent.width
                    Btn {text:"В ряд";outline:true;Layout.fillWidth:true;onClicked:app.adjustGroup(false,false);help:"Поставить устройства на одной горизонтали"}
                    Btn {text:"В столбец";outline:true;Layout.fillWidth:true;onClicked:app.adjustGroup(true,false);help:"Поставить устройства на одной вертикали"}
                }
                Txt {visible:app.selection.length>2;text:"Равные интервалы";strong:true}
                RowLayout {
                    visible:app.selection.length>2;width:parent.width
                    Btn {text:"По ширине";outline:true;Layout.fillWidth:true;onClicked:app.adjustGroup(true,true)}
                    Btn {text:"По высоте";outline:true;Layout.fillWidth:true;onClicked:app.adjustGroup(false,true)}
                }
                Rule {}
            }
            Btn {width:parent.width;visible:app.pane==="many"&&!app.exam;symbol:"wrench";text:"Автодонастройка группы";outline:true;onClicked:app.openPlanner()}
            Btn {width:parent.width;visible:app.pane==="many";symbol:"copy";text:"Дублировать группу";outline:true;onClicked:app.copy()}
            Para {visible:app.pane==="many";text:"Устройства копируются со связями. Статические IP у копий ПК и серверов сбрасываются."}
            Btn {width:parent.width;symbol:"trash";danger:true;text:side.selectedData.kind==="wifi"?"Отключить Wi-Fi":"Удалить";sound:"";onClicked:app.remove()}
        }
    }
}
