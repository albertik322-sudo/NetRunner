import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Popup {
    id:sheet
    required property var app
    parent:Overlay.overlay;anchors.centerIn:parent
    padding:0;modal:true;focus:true
    closePolicy:kind==="updates"&&["downloading","installing"].includes(updater.state)?Popup.NoAutoClose:Popup.CloseOnEscape
    property string kind:app.modal
    property var titles:({"updates":updater.state==="downloading"?"Загружаем обновление":updater.state==="error"?"Обновление отложено":updater.available?"Доступна новая версия":"Обновления "+Application.displayName,"exchange":"Обмен на схеме","subnet":sim.practiceId===30?"Размер сети":"Граница подсети","letter":"Как компьютер находит соседа","arp":"Как работает ARP","gallery":"Готовые сети","welcome":"Знакомство с "+Application.displayName,"library":"Практикум","teacher":"Редактор заданий","connect":"Соединить устройства","title":"Название схемы","name":"Имя устройства","conflict":"Файл изменился на диске","confirm":"Сохранить изменения?","recovery":"Найдена резервная копия","packet":"Разбор кадра","config":"Конфигурация устройства","batch":"Выполнить команды","calc":"Расчёт подсети","note":app.pendingNote.w?"Область сети":"Заметка","settings":"Настройки редактора"})
    property var story:kind==="letter"?body.item:null
    property var walker:kind==="arp"?body.item:null
    property var practice:kind==="library"?body.item:null
    property var subnetLab:kind==="subnet"?body.item:null
    property var exchangeStudy:kind==="exchange"?body.item:null
    function reportStep(){
        if(story)return story.page+1
        if(walker)return walker.step+1
        if(exchangeStudy)return exchangeStudy.pos+1
        return 0
    }
    function reportSample(){return kind==="gallery"?body.item?.current?.key||"":""}
    property bool wide:["exchange","subnet","letter","arp","teacher","library","packet","gallery"].includes(kind)
    property bool tall:wide||kind==="config"||kind==="batch"
    width:Math.min(app.viewWidth-60,kind==="welcome"?824:kind==="success"?518:kind==="updates"?530:wide?890:tall?690:490)
    height:Math.min(app.viewHeight-50,kind==="welcome"?488:tall?700:Math.max(180,body.implicitHeight+(kind==="success"?58:96)))
    background:Rectangle {color:Theme.paper;radius:9;border.color:Theme.edge}
    Overlay.modal:Rectangle {color:"#730b1521"}
    onClosed:{
        app.study.calculator=""
        if(!opened){
            const updates=sheet.kind==="updates"
            app.modal=""
            if(updates)app.dismissUpdate()
        }
    }
    contentItem:Item {
        objectName:"dialogBody"
        RowLayout{
            anchors.left:parent.left;anchors.right:parent.right;anchors.margins:sheet.kind==="success"?10:22;height:sheet.kind==="success"?48:60;z:2
            Image {
                objectName:"studyCat";visible:sheet.kind==="library"
                Layout.preferredWidth:44;Layout.preferredHeight:44;Layout.rightMargin:4
                source:visible?"qrc:/art/netcat/study.png":""
                fillMode:Image.PreserveAspectFit;mipmap:true;Accessible.ignored:true
            }
            Txt {font.pixelSize:20;font.weight:Font.Bold;text:sheet.titles[sheet.kind]||"";Layout.fillWidth:true}
            Btn {
                symbol:"bug";objectName:"reportInDialog";help:"Сообщить о проблеме в этом окне  ·  Ctrl+F12"
                visible:sheet.kind!=="success"&&!(sheet.kind==="updates"&&["downloading","installing","error","current"].includes(updater.state))
                onClicked:app.reportProblem()
            }
            Btn {visible:sheet.kind!=="updates";symbol:"x";help:"Закрыть  ·  Esc";onClicked:app.closeModal()}
        }
        Rule {y:60;visible:sheet.kind!=="success"}
        Loader {
            id:body;x:24;y:sheet.kind==="success"?30:76;width:parent.width-48
            height:sheet.tall||sheet.kind==="welcome"?parent.height-96:implicitHeight
            sourceComponent:({
                "success":successSheet,"updates":updateSheet,"exchange":exchange,"subnet":subnet,"letter":letter,"arp":walk,"gallery":gallery,"welcome":welcome,"library":library,"teacher":teacher,"packet":packet,"calc":calculator,
                "conflict":conflict,"confirm":confirm,"recovery":recovery,"note":rename,"title":rename,"name":rename,
                "settings":preferences,"connect":connectPorts,"config":running,"batch":running
            })[sheet.kind]||null
        }
    }
    Component {id:successSheet;LessonSuccess {app:sheet.app}}
    Component {id:updateSheet;UpdateSheet{app:sheet.app}}
    Component {id:exchange;TrafficLesson {app:sheet.app}}
    Component {id:subnet;SubnetLab {app:sheet.app}}
    Component {id:letter;ArpStory {app:sheet.app}}
    Component {id:walk;ArpWalk {app:sheet.app}}
    Component {
        id:conflict
        Column {
            spacing:18
            Para {text:"В другом окне или другой программе сохранили новую версию схемы. Ваши правки остались здесь. Сохраните их в отдельном файле, чтобы оставить обе версии."}
            RowLayout {
                width:parent.width
                Item {Layout.fillWidth:true}
                Btn {objectName:"conflictStay";text:"Остаться";onClicked:{app.action=null;app.closeModal()}}
                Btn {objectName:"conflictCopy";text:"Сохранить копию";primary:true;onClicked:{app.closeModal();app.saveAs(app.fileAction,true)}}
            }
        }
    }
    Component {
        id:confirm
        Column {
            spacing:18
            Para {
                text:sim.practiceId&&!sim.path
                    ?"Не удалось обновить черновик «"+sim.title+"». Возможно, работа открыта в другом окне. Сохраните свою схему отдельным файлом, чтобы не потерять изменения."
                    :"В схеме «"+sim.title+"» есть несохранённые изменения. Если продолжить без сохранения, они будут потеряны."
            }
            RowLayout {
                width:parent.width
                Btn {text:"Не сохранять";danger:true;onClicked:app.proceed()}
                Item {Layout.fillWidth:true}
                Btn {text:"Отмена";onClicked:{app.action=null;app.closeModal()}}
                Btn {text:"Сохранить";primary:true;onClicked:app.saveFirst()}
            }
        }
    }
    Component {
        id:recovery
        Column {
            spacing:18
            Para {text:"В прошлый раз редактор закрылся с несохранёнными изменениями. Открыть последнюю автоматически сохранённую схему?"}
            RowLayout {
                width:parent.width
                Btn {text:"Удалить копию";danger:true;onClicked:if(sim.resolveRecovery(false))app.closeModal()}
                Item {Layout.fillWidth:true}
                Btn {text:"Восстановить";primary:true;onClicked:if(sim.resolveRecovery(true))app.closeModal()}
            }
        }
    }
    Component {
        id:rename
        Column {
            id:editForm
            readonly property string kind:sheet.kind
            readonly property bool addingNote:kind==="note"
            spacing:14
            Field {
                id:entry;width:parent.width
                text:editForm.kind==="name"?app.info.name||"":editForm.kind==="title"?sim.title:""
                placeholderText:editForm.addingNote?"Например, Сеть бухгалтерии":"Название"
                maximumLength:editForm.kind==="name"?31:editForm.kind==="title"?120:300
                Component.onCompleted:{forceActiveFocus();selectAll()}
                onAccepted:accept.clicked()
            }
            Para {visible:editForm.kind==="name";text:"Допустимы буквы, цифры, дефис, точка и подчёркивание."}
            Btn {
                id:accept;anchors.right:parent.right;text:editForm.addingNote?"Добавить":"Сохранить";primary:true;enabled:!!entry.text.trim()
                sound:editForm.addingNote?"":"tap"
                onClicked:{
                    if(!enabled)return
                    if(editForm.addingNote){
                        let n=app.pendingNote
                        let id=sim.annotate(entry.text,n.x,n.y,n.w,n.h)
                        if(id>0){uiAudio.play("page");app.cancelTool();app.select(id);app.closeModal()}
                    }else if(sim.configure(app.selected,{op:editForm.kind,title:entry.text,name:entry.text}))app.closeModal()
                }
            }
        }
    }
    Component {
        id:preferences
        Flickable {
            implicitHeight:Math.min(preferencesBody.implicitHeight,Math.max(1,app.viewHeight-146))
            contentHeight:preferencesBody.implicitHeight;contentWidth:width
            clip:true;boundsBehavior:Flickable.StopAtBounds
            ScrollBar.vertical:ScrollBar {}
            Column {
            id:preferencesBody
            width:parent.width-6;spacing:4
            RowLayout {
                width:parent.width
                Txt {text:"Масштаб интерфейса";strong:true;Layout.fillWidth:true}
                Choice {
                    id:displayScale;objectName:"interfaceScale"
                    readonly property var options:[80,90,100,110,125,140,150,160]
                    model:options.map(n=>n+" %")
                    Layout.preferredWidth:108
                    currentIndex:options.indexOf(app.requestedPercent)
                    help:"Размер текста, кнопок и панелей. Масштаб самой схемы меняется колесом мыши."
                    onActivated:app.setPercent(options[currentIndex])
                }
                Btn {symbol:"arrow-counter-clockwise";help:"Вернуть масштаб 100 %";onClicked:app.setPercent(100)}
            }
            Para {
                small:true
                text:Math.round(app.uiScale*100)<app.requestedPercent?"В этом окне помещается "+Math.round(app.uiScale*100)+" %. Разверните окно или нажмите F11. Выбранный масштаб сохранится.":"Нажмите F11 для полного экрана. Колесо мыши меняет масштаб схемы."
            }
            Rule {}
            RowLayout {
                visible:uiAudio.supported
                width:parent.width;spacing:10
                Check {objectName:"soundEnabled";sound:"";text:"Звуки интерфейса";checked:app.sounds;onClicked:{app.setSound(checked,app.volume||32);if(checked)uiAudio.play("preview")}}
                Slider {
                    id:loudness;objectName:"soundLevel";Layout.fillWidth:true
                    from:0;to:100;stepSize:1;value:app.volume;enabled:app.sounds
                    Accessible.name:"Громкость звуков интерфейса"
                    onMoved:app.setSound(true,value)
                    onPressedChanged:if(!pressed&&enabled)uiAudio.play("preview")
                    background:Rectangle{
                        x:loudness.leftPadding;y:Math.round((loudness.height-height)/2)
                        width:loudness.availableWidth;height:4;radius:2;color:Theme.edge
                        Rectangle {width:parent.width*loudness.visualPosition;height:parent.height;radius:2;color:loudness.enabled?Theme.action:Theme.sub}
                    }
                    handle:Rectangle{
                        x:loudness.leftPadding+loudness.visualPosition*(loudness.availableWidth-width);y:Math.round((loudness.height-height)/2)
                        width:16;height:16;radius:8;color:loudness.enabled?Theme.action:Theme.sub;border.width:loudness.visualFocus?2:0;border.color:Theme.ink
                    }
                }
                Txt {text:app.sounds?app.volume+" %":"Выкл.";Layout.preferredWidth:47;horizontalAlignment:Text.AlignRight;muted:true;small:true}
                Btn {objectName:"soundPreview";sound:"";compact:true;enabled:app.sounds&&app.volume>0;symbol:enabled?"speaker-high":"speaker-slash";help:"Прослушать по очереди компьютер, маршрутизатор, кабель, установку и завершение задания";onClicked:uiAudio.play("preview")}
            }
            RowLayout {
                width:parent.width;spacing:10
                Check {objectName:"startFullscreen";text:"Запускать на весь экран";checked:app.startFullscreen;onClicked:app.preferFullscreen(checked);help:"При следующем открытии скрыть рамку окна и панель задач. F11 вернёт их на место."}
                Item {Layout.fillWidth:true}
                Check {text:"Стартовое окно";checked:app.showWelcome;onClicked:app.allowWelcome(checked);help:"Показывать знакомство с NetRunner при запуске"}
            }
            RowLayout {
                width:parent.width;spacing:10
                Check {text:"Полная панель инструментов";checked:app.fullPanel;onClicked:{app.fullPanel=checked;app.remember()}}
                Item {Layout.fillWidth:true}
                Check {objectName:"darkToggle";text:"Тёмная тема";checked:Theme.dark;onClicked:app.toggleTheme()}
            }
            RowLayout {
                width:parent.width;spacing:10
                Check {text:"Пояснять термины при наведении";checked:Theme.definitions;onClicked:{Theme.definitions=checked;app.remember()}}
                Item {Layout.fillWidth:true}
                Check {text:"Показывать сетку";checked:app.board.grid;onClicked:{app.board.grid=checked;app.remember()}}
            }
            Check {
                text:"Привязывать к сетке и соседним устройствам";checked:app.board.snap
                help:"Тонкие линии помогают выровнять ряд и интервалы. Для точного размещения одного устройства удерживайте Alt."
                onClicked:{app.board.snap=checked;app.remember()}
            }
            RowLayout {
                id:catSettings
                readonly property var editor:sheet.app
                width:parent.width;spacing:10
                Check {
                    objectName:"showNetCat";text:"NetCat на схеме";checked:catSettings.editor.showCat
                    help:"Перенесите кота мышью или нажмите, чтобы поиграть. При отключении кот исчезнет со схемы, из подсказок и пустого журнала."
                    onClicked:catSettings.editor.setCat(checked)
                }
                Item {Layout.fillWidth:true}
                component CatLook:Btn {
                    id:look
                    required property var editor
                    required property bool classic
                    objectName:classic?"classicNetCat":"neonNetCat"
                    text:classic?"Классика":"Неон"
                    active:editor.classicCat===classic
                    compact:true;sound:"select";leftPadding:44;rightPadding:20
                    Layout.preferredHeight:42;Layout.preferredWidth:classic?133:112
                    Accessible.role:Accessible.RadioButton
                    Accessible.checkable:true;Accessible.checked:active
                    Accessible.name:"Облик NetCat «"+text+"»"
                    help:(classic?"Первый пиксельный NetCat.":"NetCat с неоновыми усами и имплантом.")+
                         (editor.showCat?"":" Включите «NetCat на схеме», чтобы увидеть его.")
                    onClicked:editor.setClassicCat(classic)
                    Image {
                        objectName:look.objectName+"Preview"
                        anchors.left:parent.left;anchors.leftMargin:4;anchors.verticalCenter:parent.verticalCenter
                        width:40;height:35;mipmap:true;Accessible.ignored:true
                        source:look.classic?"image://netcat/classic-preview":"image://netcat/atlas-preview"
                    }
                    Glyph {
                        anchors.right:parent.right;anchors.rightMargin:5;anchors.verticalCenter:parent.verticalCenter
                        visible:look.active;symbol:"check";size:15;ink:Theme.accent
                    }
                }
                TabStrip {
                    objectName:"catLooks"
                    CatLook {classic:false;editor:catSettings.editor}
                    CatLook {classic:true;editor:catSettings.editor}
                }
            }
            Check {text:"Анимация пакетов и интерфейса";objectName:"motionToggle";checked:Theme.motion;onClicked:{Theme.motion=checked;app.remember()}}
            Rule {}
            RowLayout {
                visible:updater.enabled;spacing:5;width:parent.width
                Check {
                    objectName:"autoUpdates";text:"Проверять обновления при запуске"
                    checked:updater.automatic;onClicked:updater.automatic=checked
                    help:"Проверка идёт в фоне. Для работы без интернета менять эту настройку не нужно."
                }
                Item {Layout.fillWidth:true}
                Btn {
                    objectName:"checkUpdates";compact:true;outline:true;symbol:"download-simple"
                    text:updater.available?"Обновить":"Проверить";help:"Проверить обновления NetRunner"
                    onClicked:app.showUpdates()
                }
            }
            Check {
                objectName:"versionStats";visible:updater.enabled
                width:parent.width
                text:"Делиться версией при проверке и загрузке обновлений"
                checked:updater.statistics;onClicked:updater.statistics=checked
                enabled:!updater.statisticsSaveFailed
                help:"Помогает оценить, какими версиями пользуются. Сервер видит адрес подключения, как при обычной проверке. Схемы и личные файлы не отправляются."
            }
            RowLayout {
                width:parent.width;visible:updater.enabled
                Txt {
                    small:true;Layout.fillWidth:true;wrapMode:Text.WordWrap
                    color:updater.statisticsSaveFailed?Theme.amber:Theme.sub
                    text:updater.statisticsSaveFailed?
                        "Выбор не сохранился. Сейчас передача отключена. При следующем запуске может вернуться прежняя настройка.":
                        "Если включить, после встроенного обновления один раз сообщим и прежнюю версию. Без дополнительных запросов и идентификатора устройства."
                }
                Btn {
                    objectName:"retryVersionSave";visible:updater.statisticsSaveFailed
                    text:"Повторить";compact:true;outline:true
                    help:"Ещё раз сохранить выбор на этом устройстве"
                    onClicked:updater.saveStatistics()
                }
            }
            Rule {}
            RowLayout {
                width:parent.width;spacing:4
                Txt {
                    objectName:"developerCredit";small:true;muted:true;Layout.fillWidth:true;elide:Text.ElideRight
                    text:Application.displayName+" "+Qt.application.version+"   ·   "+(incident.deferred||updater.failureStage?"":"Разработчик  ")+"raskek"+
                         (incident.deferred||updater.failureStage?"":"   ·   Автосохранение каждые 15 с")
                }
                Btn {
                    objectName:"lastUpdateIssue";visible:!!updater.failureStage;symbol:"bug";compact:true;fg:Theme.accent
                    text:"Сообщить о сбое";help:"Последний сбой обновления в этом сеансе. Можно открыть отчёт, даже если сеть уже заработала."
                    onClicked:app.reportUpdate(false)
                }
                Btn {
                    objectName:"pendingUpdateIssue";visible:incident.deferred;symbol:"clock";outline:true;compact:true
                    text:"Отложенный отчёт";help:"Просмотреть, отправить или удалить отложенный отчёт об обновлении"
                    onClicked:app.reportUpdate(true)
                }
            }
            }
        }
    }
    Component {
        id:connectPorts
        Column {
            id:conn;spacing:12
            property var a:sim.info(app.pendingCable.a||0)
            property var b:sim.info(app.pendingCable.b||0)
            function free(device){return (device.ports||[]).filter(p=>!p.sub&&!p.loopback&&!p.gre&&!p.used&&!p.radio).map(p=>p.name)}
            GridLayout {
                width:parent.width;columns:3;columnSpacing:8;rowSpacing:5
                Txt {
                    objectName:"cableEndA";text:conn.a.name||"";strong:true;wrapMode:Text.Wrap
                    Layout.fillWidth:true;Layout.preferredWidth:180;Layout.alignment:Qt.AlignBottom
                }
                Item {}
                Txt {
                    objectName:"cableEndB";text:conn.b.name||"";strong:true;wrapMode:Text.Wrap
                    Layout.fillWidth:true;Layout.preferredWidth:180;Layout.alignment:Qt.AlignBottom
                }
                Choice {
                    id:pa;objectName:"cablePortA";model:conn.free(conn.a);currentIndex:Math.max(0,model.indexOf(app.pendingCable.pa))
                    Accessible.name:"Порт устройства "+(conn.a.name||"");Layout.fillWidth:true;Layout.preferredWidth:180
                }
                Glyph {symbol:"plugs-connected";ink:Theme.sub}
                Choice {
                    id:pb;objectName:"cablePortB";model:conn.free(conn.b);currentIndex:Math.max(0,model.indexOf(app.pendingCable.pb))
                    Accessible.name:"Порт устройства "+(conn.b.name||"");Layout.fillWidth:true;Layout.preferredWidth:180
                }
            }
            readonly property real metres:Theme.planMetres(a,b)
            readonly property real manualMetres:Number(distance.text.replace(",","."))
            readonly property bool invalid:distance.visible&&!(manualMetres>=1&&manualMetres<=100)
            RowLayout {
                width:parent.width
                Choice {
                    id:lengthMode;objectName:"cableMode";model:["По схеме","Задать вручную"];Layout.fillWidth:true
                    help:"Длина по схеме меняется при переносе устройств. Вручную можно учесть запас кабеля."
                }
                Txt {visible:lengthMode.currentIndex===0;text:Theme.distanceLabel(conn.metres);strong:true}
                Field {
                    visible:lengthMode.currentIndex===1;id:distance;objectName:"connectMetres";text:"5";Layout.preferredWidth:100
                    placeholderText:"12,5";help:"Длина медного кабеля в метрах от 1 до 100"
                    Accessible.name:"Длина кабеля в метрах";onAccepted:if(submitCable.enabled)submitCable.clicked()
                }
                Txt {visible:distance.visible;text:"м"}
            }
            Para {
                objectName:conn.invalid?"lengthIssue":""
                color:conn.invalid?Theme.red:Theme.sub
                text:conn.invalid?"Введите длину от 1 до 100 м. Например, 12,5.":distance.visible?"Эта длина сохранится, даже если передвинуть устройства.":conn.metres>100?"Свыше 100 м связь моделируется без потерь. Для реальной линии нужен промежуточный коммутатор или оптика.":"Показаны свободные порты. Передвиньте устройство, и длина линии изменится."
            }
            Btn {id:submitCable;sound:"";text:"Подключить";symbol:"plugs";primary:true;enabled:pa.count>0&&pb.count>0&&!conn.invalid;anchors.right:parent.right
                onClicked:{
                    if(!enabled)return
                    let n=distance.visible?conn.manualMetres:5
                    let id=sim.connectPorts(conn.a.id,pa.currentText,conn.b.id,pb.currentText,app.cableType==="manual"?"auto":app.cableType,n,distance.visible)
                    if(id>0){uiAudio.play("plug");app.cancelTool();app.select(id);app.closeModal();app.board.latch(id)}
                }
            }
        }
    }
    Component {
        id:running
        ColumnLayout {
            spacing:12
            property bool batch:sheet.kind==="batch"
            Para {Layout.fillWidth:true;text:parent.batch?"Введите команды по одной на строку. Они выполнятся в текущем режиме консоли.":"Полная конфигурация "+(app.info.name||"")+". Применение заменит настройки этого устройства и перезапустит симуляцию. Для частичных изменений используйте CLI."}
            Memo {id:commands;mono:true;Layout.fillWidth:true;Layout.fillHeight:true;text:parent.batch?"":sim.config(app.selected)}
            RowLayout {
                Layout.fillWidth:true
                Btn {text:"Экспорт в TXT";symbol:"export";visible:sheet.kind==="config";onClicked:app.saveAs("txt")}
                Item {Layout.fillWidth:true}
                Btn {text:"Отмена";onClicked:app.closeModal()}
                Btn {text:sheet.kind==="batch"?"Выполнить":"Применить";primary:true;enabled:commands.text.trim().length>0;onClicked:{
                    if(sheet.kind==="batch"){sim.execute(app.selected,commands.text);app.closeModal()}
                    else if(sim.configure(app.selected,{op:"config",text:commands.text}))app.closeModal()
                }}
            }
        }
    }
    Component {
        id:calculator
        Column {
            spacing:12
            property var calc:sim.calculate(ip.text,prefix.text)
            RowLayout {
                width:parent.width;spacing:12
                // Both inputs can contain a dotted quad, regardless of caption length.
                ColumnLayout {
                    Layout.fillWidth:true;Layout.preferredWidth:180;spacing:5
                    Txt {text:"IPv4-адрес";small:true;strong:true}
                    Field {
                        id:ip;objectName:"subnetAddress";Layout.fillWidth:true
                        font.family:Theme.mono;Accessible.name:"IPv4-адрес"
                        text:app.study.calculator.split("/")[0]||"192.168.10.11"
                        placeholderText:"192.168.10.11"
                    }
                }
                ColumnLayout {
                    Layout.fillWidth:true;Layout.preferredWidth:180;spacing:5
                    Txt {text:"Префикс или маска";small:true;strong:true}
                    Field {
                        id:prefix;objectName:"subnetPrefix";Layout.fillWidth:true
                        font.family:Theme.mono;Accessible.name:"Префикс или маска"
                        text:app.study.calculator.split("/")[1]||"24"
                        placeholderText:"24 или 255.255.255.0"
                        help:"Для одной и той же подсети можно ввести 24 или 255.255.255.0."
                    }
                }
            }
            Rule {}
            Para {text:parent.calc.error||"";visible:text!=="";color:Theme.red}
            Repeater {
                model:parent.calc.error?[]:[["Сеть","network"],["Маска","mask"],["Обратная маска","wild"],["Первый адрес","first"],["Последний адрес","last"],["Broadcast","broadcast"],["Доступно адресов","hosts"]]
                delegate:RowLayout {
                    id:resultRow
                    required property var modelData
                    width:parent.width
                    Txt {text:resultRow.modelData[0];muted:true;Layout.fillWidth:true}
                    Txt {objectName:resultRow.modelData[1]==="network"?"calculatedNetwork":"";text:parent.parent.calc[resultRow.modelData[1]]||"";mono:true}
                }
            }
            Para {text:"В /31 оба адреса допустимы для соединения точка-точка. Префикс /32 обозначает один узел."}
        }
    }
    Component {id:welcome;Welcome {app:sheet.app}}
    Component {id:gallery;Gallery {app:sheet.app}}
    Component {id:library;Practice {app:sheet.app}}
    Component {id:packet;PacketView {app:sheet.app}}

    Component {id:teacher;Teacher {app:sheet.app}}
}
