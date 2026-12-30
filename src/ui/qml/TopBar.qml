import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Item {
    id:top
    required property var app
    property alias findButton:findIt
    property bool menuOpen:fileMenu.opened
    function saved(){wordmark.confirmWrite()}
    height:108
    Rectangle {
        id:header
        width:parent.width;height:56;color:Theme.navy
        RowLayout{
            objectName:"titleControls"
            anchors.fill:parent;anchors.leftMargin:16;anchors.rightMargin:14;spacing:6
            Row {spacing:8;Layout.rightMargin:12
                Image {
                    objectName:"runnerLogo";source:"qrc:/art/netcat/compact.png"
                    width:34;height:34;sourceSize:Qt.size(96,96);anchors.verticalCenter:parent.verticalCenter
                    fillMode:Image.PreserveAspectFit;mipmap:true;Accessible.ignored:true
                }
                Wordmark {
                    id:wordmark;objectName:"runnerWordmark"
                    pixels:top.app.viewWidth<1150?19:21;anchors.verticalCenter:parent.verticalCenter
                }
            }
            Rectangle {implicitWidth:1;implicitHeight:24;color:"#42515c";Layout.rightMargin:6}
            Btn {id:fileBtn;text:"Файл";symbol:"caret-down";inverse:true;onClicked:fileMenu.open()}
            Btn {helpArt:"open";visible:app.fullPanel;symbol:"folder-open";inverse:true;help:"Открыть схему  ·  Ctrl+O";onClicked:app.openFile()}
            Btn {helpArt:"save";visible:app.fullPanel||sim.dirty;symbol:"floppy-disk";inverse:true;help:"Сохранить  ·  Ctrl+S";onClicked:app.save()}
            Item {
                Layout.fillWidth:true;Layout.minimumWidth:54;implicitHeight:32;Layout.preferredWidth:180
                Row {
                    anchors.centerIn:parent;spacing:5
                    Txt {
                        id:projectTitle
                        text:(sim.dirty?"•  ":"")+sim.title;strong:true;color:"white";elide:Text.ElideMiddle
                        anchors.verticalCenter:parent.verticalCenter
                        width:Math.min(implicitWidth,Math.max(1,parent.parent.width-(rename.visible?rename.width+5:0)))
                        readonly property bool hovered:titleHover.hovered
                        onHoveredChanged:Theme.explainHover(projectTitle,truncated?text:"")
                        HoverHandler {id:titleHover;blocking:false}
                    }
                    Btn {id:rename;visible:app.fullPanel;symbol:"pencil-simple";inverse:true;compact:true;help:"Переименовать схему";onClicked:app.openModal("title")}
                }
            }
            Btn {helpArt:"practice";symbol:"graduation-cap";text:"Практикум";inverse:true;onClicked:app.openModal("library");help:"Примеры и лабораторные работы"}
            Btn {visible:!app.exam;symbol:"book-open";text:"База знаний";objectName:"openKnowledge";inverse:true;help:"Теория, задания и руководство  ·  F1";onClicked:app.openDictionary()}
            Btn {
                objectName:"reportProblem";symbol:"bug";inverse:true;helpArt:"report"
                text:app.viewWidth>=(app.fullPanel?1230:1100)?"Сообщить о проблеме":app.fullPanel?"":"Сообщить"
                help:"Сообщить о проблеме  ·  Ctrl+F12\nОпишите, что произошло, и проверьте данные перед отправкой."
                Accessible.name:"Сообщить о проблеме"
                onClicked:app.reportProblem()
            }
            ThemeSwitch {app:top.app;Layout.leftMargin:4;Layout.rightMargin:4}
            Btn {symbol:app.fullscreen?"corners-in":"corners-out";objectName:"fullscreen";inverse:true;help:app.fullscreen?"Вернуться в окно  ·  F11":"На весь экран  ·  F11";onClicked:app.toggleFullscreen()}
            Btn {
                visible:updater.available;objectName:"updateBadge";symbol:"download-simple";inverse:true
                iconInk:"#ffac8f";help:"Доступна версия "+updater.version+". Посмотреть изменения"
                onClicked:app.showUpdates()
            }
            Btn {helpArt:"settings";symbol:"gear";inverse:true;help:"Параметры редактора";onClicked:app.openModal("settings")}
        }
    }
    Popup {
        id:fileMenu;x:fileBtn.mapToItem(top,0,0).x;y:50;width:272;padding:6
        background:Rectangle {color:Theme.paper;border.color:Theme.edge;radius:7}
        contentItem:Column {
            Repeater {
                model:[["file-plus","Новая схема","Ctrl+N"],["folder-open","Открыть…","Ctrl+O"],["floppy-disk","Сохранить","Ctrl+S"],["floppy-disk-back","Сохранить как…","Ctrl+Shift+S"],["export","Экспорт PCAP",""],["chalkboard-teacher","Создать задание",""],["graph","Стартовое окно",""],["pencil-simple","Название схемы",""],["graph","Готовые сети",""]]
                delegate:Btn {
                    required property var modelData
                    required property int index
                    width:parent.width;alignLeft:true;symbol:modelData[0];text:modelData[1]
                    help:index===4?app.captureHelp:""
                    Txt {text:modelData[2];muted:true;small:true;anchors.right:parent.right;anchors.rightMargin:10;anchors.verticalCenter:parent.verticalCenter}
                    onClicked:{
                        fileMenu.close()
                        if(index===0)app.loadExample(-1)
                        if(index===1)app.openFile()
                        if(index===2)app.save()
                        if(index===3)app.saveAs("project")
                        if(index===4)app.saveAs("pcap")
                        if(index===5)app.openModal("teacher")
                        if(index===6)app.openModal("welcome")
                        if(index===7)app.openModal("title")
                        if(index===8)app.openModal("gallery")
                    }
                }
            }
        }
    }
    component Divider: Rectangle {implicitWidth:1;implicitHeight:23;color:Theme.edge;Layout.leftMargin:6;Layout.rightMargin:6}
    Rectangle {
        anchors.top:header.bottom;width:parent.width;height:52;color:Theme.paper
        Rule {anchors.bottom:parent.bottom}
        RowLayout {
            objectName:"editControls"
            anchors.fill:parent;anchors.leftMargin:12;anchors.rightMargin:12;spacing:3
            Btn {symbol:"squares-four";active:!app.rail;help:"Свернуть или раскрыть палитру";onClicked:app.showPalette(app.rail)}
            Divider {}
            Btn {symbol:"cursor";text:app.viewWidth<1350&&app.fullPanel?"":"Выбор";active:app.tool==="select";onClicked:app.changeTool("select");help:app.board.leftPan?"Выбор  ·  Esc\nПотяните за пустое место левой кнопкой, чтобы сдвинуть схему. Для рамки зажмите колёсико или удерживайте Shift с левой кнопкой.":"Выбор  ·  Esc\nПотяните левой кнопкой, чтобы выделить рамкой. Зажмите колёсико для сдвига схемы."}
            Btn {visible:app.fullPanel||app.tool==="hand";symbol:"hand-palm";active:app.tool==="hand";onClicked:app.changeTool("hand");help:"Перемещать холст. Также доступно средней кнопкой мыши."}
            Btn {helpArt:"cable";symbol:"plugs-connected";objectName:"Кабель";text:app.viewWidth<1170&&app.fullPanel?"":"Кабель";active:app.tool==="cable";onClicked:app.changeTool(active?"select":"cable");help:"Подключить кабель  ·  C\nВыберите два устройства или нажмите прямо на свободные разъёмы."}
            Btn {helpArt:"ping";symbol:"envelope-simple";text:app.viewWidth<1120&&app.fullPanel?"":"Ping";objectName:"probeTool";active:app.tool==="probe";onClicked:app.startProbeTool();help:"Проверить связь  ·  P\nСначала выберите отправителя, затем получателя. При доступном узле и разрешённом ICMP вы увидите ответ."}
            Btn {visible:app.fullPanel||app.tool==="note";symbol:"note-pencil";text:app.viewWidth<1460?"":"Заметка";active:app.tool==="note";onClicked:app.changeTool("note");help:"Нажмите в свободном месте схемы, чтобы добавить подпись"}
            Btn {visible:app.fullPanel||app.tool==="group";symbol:"rectangle";active:app.tool==="group";onClicked:app.changeTool("group");help:"Обозначить область сети. Растяните рамку на холсте."}
            Divider {}
            Btn {helpArt:"hint";id:findIt;objectName:"actionFinder";symbol:"magnifying-glass";text:app.viewWidth>=(app.fullPanel?1320:1180)?"Действия":"";help:"Поиск действий  ·  Ctrl+K\nНайти настройку, добавить заметку или выделить область.";onClicked:app.tools()}
            Btn {visible:app.fullPanel||sim.undoAvailable;symbol:"arrow-counter-clockwise";enabled:sim.undoAvailable;help:"Отменить изменение  ·  Ctrl+Z";onClicked:sim.undo(false)}
            Btn {visible:app.fullPanel||sim.redoAvailable;symbol:"arrow-clockwise";enabled:sim.redoAvailable;help:"Повторить изменение  ·  Ctrl+Y";onClicked:sim.undo(true)}
            Btn {visible:app.fullPanel;symbol:"copy";enabled:app.selection.length>0&&app.pane!=="wire";help:"Дублировать выделение  ·  Ctrl+D";onClicked:app.copy()}
            Btn {helpArt:"delete";visible:app.fullPanel||app.selection.length>0;symbol:"trash";enabled:app.selection.length>0;help:"Удалить выбранное  ·  Delete";sound:"";onClicked:app.remove()}
            Item {Layout.fillWidth:true}
            Btn {
                id:assist;visible:!app.exam;objectName:"suggest";symbol:"wrench";text:app.fullPanel?app.viewWidth>=1610?"Автодонастройка":"":app.viewWidth>=1320?"Автонастройка":""
                active:app.pane==="planner";help:"Автодонастройка  ·  Ctrl+Shift+A\nПосмотреть варианты подключения и настройки на копии сети"
                onClicked:active?app.clearPick():app.openPlanner()
                Rectangle {visible:app.planHint&&!assist.active;width:8;height:8;radius:4;color:Theme.device("ap");border.color:Theme.paper;anchors.top:parent.top;anchors.topMargin:3;anchors.right:parent.right;anchors.rightMargin:1}
            }
            Btn {
                visible:app.exam;objectName:"examBrief";active:app.pane==="lab"&&!app.collapsed
                text:"Экзамен";symbol:"graduation-cap";help:"Вернуться к условиям экзамена"
                onClicked:{app.clearPick();app.collapsed=false;app.revealInspector()}
            }
            Btn {visible:!app.exam;symbol:"stethoscope";objectName:app.compact?"Диагностика":"Почему не работает?";text:app.viewWidth<(app.fullPanel?1240:1150)?"":app.fullPanel&&app.viewWidth>=1500?"Почему не работает?":"Диагностика";help:"Найти ошибки и перейти к настройке";onClicked:app.diagnose()}
            Divider {}
            Rectangle {
                implicitWidth:switches.width+6;implicitHeight:38;radius:6;color:Theme.desk;border.color:Theme.edge
                TabStrip {
                    id:switches;objectName:"modeTabs";spacing:0;anchors.centerIn:parent
                    Btn {text:"Реальное время";symbol:"pulse";active:!app.simulation;Layout.preferredHeight:32;onClicked:app.beginSimulation(false);help:"Наблюдайте за сетью, пока время идёт непрерывно."}
                    Btn {helpArt:"packet";text:"Симуляция";symbol:"steps";active:app.simulation;Layout.preferredHeight:32;onClicked:app.beginSimulation(true);help:"Остановить время и открыть журнал пакетов"}
                }
            }
            Btn {
                symbol:"sidebar-simple"
                help:!app.collapsed?"Свернуть правую панель":
                     app.optionalGuide?"Показать подсказки для схемы":"Развернуть правую панель"
                onClicked:app.collapsed=!app.collapsed
            }
        }
    }
}
