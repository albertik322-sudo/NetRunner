import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtCore

Popup {
    id:sheet
    required property var app
    parent:Overlay.overlay;anchors.centerIn:parent
    objectName:"problemSheet"
    width:Math.min(app.viewWidth-48,604)
    height:sent?256:discarding?216:postponed||broken?250:Math.min(app.viewHeight-38,details?608:updateOnly?548:536)
    padding:0;modal:true;focus:true
    closePolicy:Popup.NoAutoClose
    background:Rectangle {color:Theme.paper;radius:9;border.color:Theme.edge}
    Overlay.modal:Rectangle {color:"#730b1521"}
    readonly property bool comparing:incident.state==="comparing"
    readonly property bool sending:incident.state==="sending"||comparing
    readonly property bool sent:incident.state==="sent"
    readonly property bool failed:incident.state==="error"
    readonly property var summary:incident.summary
    readonly property var network:summary.network||({})
    readonly property var course:summary.course||({})
    readonly property bool updateOnly:summary.updateOnly===true
    readonly property bool resumed:summary.resumed===true
    readonly property bool broken:summary.broken===true
    readonly property var result:summary.result||({})
    readonly property bool verifiedOnly:updateOnly&&summary.count===0
    property bool postponed:false
    property bool details:false
    property bool raw:false
    property bool discarding:false
    property bool copied:false
    property bool savedCopy:false
    readonly property string localDetail:incident.localDetail
    property string location:""
    property var restore:null
    property var lines:[]
    readonly property string deviceName:Theme.labels[app.info.type]||"Устройство"
    readonly property bool tooLong:description.text.length>3000

    // Collect only navigation codes. Never capture a key press, field text,
    // a search term, a command line or the contents of a problem message.
    Connections {
        target:sheet.app
        function onPaneChanged(){incident.eventCode("pane",app.pane,app.selected)}
        function onSelectedChanged(){incident.eventCode("selection","",app.selected)}
        function onToolChanged(){incident.eventCode("tool",app.tool,app.sourceId)}
        function onSectionChanged(){if(app.pane==="device")incident.eventCode("section",app.section,app.selected)}
        function onProtocolPageChanged(){incident.eventCode("protocol",app.protocolPage,app.selected)}
        function onModalChanged(){incident.eventCode("dialog",app.modal||"closed",0)}
        function onInKnowledgeChanged(){incident.eventCode("knowledge",app.inKnowledge?"open":"close",0)}
        function onSimulationChanged(){incident.eventCode("simulation",app.simulation?"step":"live",0)}
    }
    Connections {
        target:sheet.app.study
        function onIndexChanged(){incident.eventCode("step","lesson",app.study.index+1)}
        function onQuizChanged(){incident.eventCode("quiz",app.study.quiz?"open":"close",app.study.index+1)}
    }
    Connections {
        target:updater
        function onChanged(){if(!["downloading","checking"].includes(updater.state))incident.eventCode("update",updater.state,0)}
    }

    function describe(view,dialog){
        if(view.knowledge){
            if(view.manual)return "База знаний  /  Руководство"
            const term=app.book.shelf.article.term||app.book.shelf.article.name||view.topic
            return "База знаний"+(term?"  /  "+term:"")+(view.question?"  /  Вопрос "+view.question:"")
        }
        if(view.dialog==="finder")return "Поиск действий"
        if(view.dialog)return (dialog.titles[view.dialog]||"Итоги задания")+(view.panelStep?"  ·  Страница "+view.panelStep:"")
        if(view.pane==="device"){
            let name=({config:"Настройка",cli:"Терминал",radio:"Wi-Fi",web:"Веб",physical:"Корпус",routes:"Маршруты",
                protocols:"Протоколы",services:"Службы",table:"Таблицы",ipv6:"IPv6",switching:"Коммутация",
                subinterfaces:"Подынтерфейсы",proxy:"Прокси"})[view.section]||"Параметры"
            if(view.tab)name+="  /  "+(view.tab==="tunnel"?"VPN":view.tab.toUpperCase())
            return deviceName+" №"+view.selected+"  /  "+name
        }
        const panes={meter:"Замер Wi-Fi",wall:"Преграда",planner:"Автодонастройка",issues:"Диагностика",
            reserve:"Проверка резерва",lab:"Задание",wire:"Соединение",many:"Выделение",note:"Заметка"}
        if(view.pane==="guide"&&app.sample)return app.sample.name
        return panes[view.pane]||(view.simulation?"Симуляция":"Схема")
    }
    function present(dialog,inspector,finding){
        const board=app.board,study=app.study,learning=app.learning,book=app.book.shelf
        const hasTask=!!sim.lesson.goal
        const reading=board.reading,site=board.radios.find(row=>row.id===reading.id)||({})
        const view={
            pane:app.pane,section:app.pane==="device"?app.section:"",tab:inspector.reportTab(),
            dialog:finding?"finder":app.modal,tool:app.tool,palette:app.leftTab,selected:app.selected,
            protocolStep:inspector.reportStep(),selectedPort:inspector.reportPort(),selectionCount:app.selection.length,
            source:app.sourceId||((app.hasProbe||app.stream)?app.sourceProbe:0),
            target:(app.hasProbe||app.stream)?app.targetProbe:0,simulation:app.simulation,
            protocol:app.section==="protocols"&&app.pane==="device"?inspector.reportTab():app.protocol,
            filterWire:app.filterWire,frame:app.modal==="packet"?app.packet:app.pinned,
            dark:Theme.dark,advanced:app.fullPanel,fullscreen:app.fullscreen,collapsed:app.collapsed,
            scale:app.uiScale,zoom:board.zoom,panX:board.panX,panY:board.panY,grid:board.grid,snap:board.snap,
            showDistances:board.showDistances,radioView:!board.displayRadio?"":board.airPage?"air":board.heatMap?"level":board.pathsPage?"paths":"waves",
            meter:board.meterId,receiver:board.receiverId,controller:board.controlId,tuning:board.tuning,
            reading:reading.id?{id:reading.id,x:board.samplePoint.x,y:board.samplePoint.y,metres:reading.metres,
                signal:reading.signal,sinr:reading.sinr,mbps:reading.mbps,tx:site.dbm,receiverPower:board.receiverPower,
                band:site.band,channel:site.channel,width:site.rfWidth,available:reading.available,locked:board.locked}:({}),
            demo:app.demo,stream:app.stream,motion:Theme.motion,errorVisible:!!app.toast&&app.isError,
            archive:!!dialog.practice?.archive,libraryLevel:dialog.practice?.level||0,panelStep:dialog.reportStep(),
            knowledge:app.inKnowledge,manual:app.inKnowledge&&app.book.manual,
            topic:app.inKnowledge&&!app.book.manual?book.key:app.practiceTopic,
            practicing:app.inKnowledge&&!app.book.manual&&book.practicing,
            question:app.inKnowledge&&!app.book.manual&&book.practicing?book.number+1:0,
            sample:dialog.reportSample()||sim.presetKey,sampleStep:app.practiceStep,
            step:hasTask&&study.active?study.index+1:0,steps:learning.count,done:learning.done,
            complete:learning.complete,stars:app.award.stars||0,guided:learning.guided,checks:learning.checks,
            quiz:!!study.quiz,update:updater.state
        }
        if(!incident.capture(view))return
        restore=app.activeFocusItem
        location=describe(view,dialog)
        if(course.id||course.custom){
            const name=course.title||"Авторское задание"
            const progress=course.step?"Шаг "+course.step+(course.steps&&course.guided?" из "+course.steps:""):
                           course.steps?"Выполнено "+course.done+" из "+course.steps:""
            location=(view.pane==="lab"&&!view.dialog&&!view.knowledge?"":location+"\n")+name+(progress?"  ·  "+progress:"")
        }
        includeDiagram.checked=network.nodes+network.links+network.walls+network.frames>0
        if(Theme.tip)Theme.tip.leave(null)
        if(Theme.bubble)Theme.bubble.leave(null)
        open()
    }
    function presentUpdate(saved){
        if(!incident.captureUpdate(saved))return
        restore=app.activeFocusItem
        description.text=summary.comment||""
        location=summary.stage||"Обновление NetRunner"
        includeDiagram.checked=false
        if(Theme.tip)Theme.tip.leave(null)
        if(Theme.bubble)Theme.bubble.leave(null)
        open()
    }
    function updateSummary(){
        const f=result
        if(!f.at)return ""
        const time=Qt.formatDateTime(new Date(f.at),"dd.MM.yyyy  HH:mm:ss")
        return time+"   ·   "+(f.automatic?"Автоматически":"Вручную")+"   ·   "+(f.elapsedMs||0)+" мс"+
            (f.http?"   ·   HTTP "+f.http:"")
    }
    FileDialog {
        id:saveCopy;title:sheet.updateOnly?"Сохранить отчёт об обновлении":"Сохранить отчёт о проблеме";fileMode:FileDialog.SaveFile
        options:FileDialog.DontUseNativeDialog;defaultSuffix:"json";nameFilters:["Отчёт NetRunner (*.json)"]
        currentFolder:StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        onAccepted:sheet.savedCopy=incident.saveReport(selectedFile,description.text,includeDiagram.checked)
    }
    function showDetails(){
        raw=false;details=true;summaryList.contentY=0
    }
    function showRaw(){
        if(!lines.length)lines=(updateOnly?incident.previewUpdate(description.text):incident.preview(includeDiagram.checked)).trim().split("\n")
        raw=true
        technical.positionViewAtBeginning()
        technical.forceActiveFocus()
    }
    function requestClose(){
        if(saveCopy.visible)return
        if(sending){incident.cancel();return}
        if(details){details=false;lines=[];description.editor.forceActiveFocus();return}
        if(discarding){discarding=false;description.editor.forceActiveFocus();return}
        if(!sent&&!postponed&&!resumed&&description.text.trim().length){discarding=true;back.forceActiveFocus();return}
        close()
    }
    onOpened:if(!broken)description.editor.forceActiveFocus()
    onClosed:{
        description.text="";location="";details=false;discarding=false;copied=false;savedCopy=false;postponed=false;lines=[]
        incident.discard()
        let previous=restore;restore=null
        if(previous&&previous.visible&&previous.enabled)previous.forceActiveFocus()
    }
    onSentChanged:if(sent&&opened)done.forceActiveFocus()
    onComparingChanged:if(!comparing&&opened&&!discarding&&!postponed)Qt.callLater(function(){
        if(sheet.opened&&!sheet.sending&&!sheet.details&&!sheet.discarding)description.editor.forceActiveFocus()
    })
    contentItem:Item {
        objectName:"problemBody"
        Keys.onEscapePressed:sheet.requestClose()
        RowLayout{
            anchors.left:parent.left;anchors.right:parent.right;anchors.leftMargin:24;anchors.rightMargin:15
            height:62;spacing:10
            Glyph {symbol:sheet.sent?"check-circle":sheet.postponed?"clock":"bug";size:24;ink:sheet.sent?Theme.green:Theme.accent}
            Txt {
                Layout.fillWidth:true;font.pixelSize:20;font.weight:Font.Bold
                text:sheet.sent?"Отчёт получен":sheet.discarding?(sheet.resumed?"Удалить отложенный отчёт?":"Закрыть без отправки?"):
                     sheet.postponed?"Отчёт отложен":sheet.details?"Данные отчёта":sheet.resumed?"Отложенный отчёт":
                     sheet.verifiedOnly?"Диагностика обновления":sheet.updateOnly?"Сбой обновления":"Сообщить о проблеме"
            }
            Btn {symbol:"x";objectName:"closeReport";visible:!sheet.sending;help:sheet.details?"Вернуться к описанию":"Закрыть  ·  Esc";onClicked:sheet.requestClose()}
        }
        Rule {y:61}
        ColumnLayout {
            anchors.fill:parent;anchors.margins:24;anchors.topMargin:79;spacing:10
            visible:!sheet.sent&&!sheet.details&&!sheet.discarding&&!sheet.postponed&&!sheet.broken
            Txt {
                objectName:"reportLocation";text:sheet.location;strong:true;font.pixelSize:15
                Layout.fillWidth:true;maximumLineCount:3;elide:Text.ElideRight;wrapMode:Text.Wrap;lineHeight:1.15
            }
            Txt {
                Layout.fillWidth:true;muted:true;small:true;elide:Text.ElideRight
                text:sheet.updateOnly?sheet.updateSummary():"NetRunner "+Qt.application.version+"   ·   "+(sheet.summary.environment?.os==="windows"?"Windows":sheet.summary.environment?.os||"")+"   ·   Устройств "+(sheet.network.nodes||0)+"   ·   Соединений "+(sheet.network.links||0)
            }
            Txt {
                objectName:"updateFailureExplanation";visible:sheet.updateOnly
                Layout.fillWidth:true;wrapMode:Text.Wrap;lineHeight:1.16;text:sheet.summary.explanation||""
            }
            RowLayout {
                Layout.fillWidth:true;spacing:9
                visible:sheet.updateOnly&&(incident.canCompare||sheet.comparing||!!sheet.summary.comparison)
                Btn {
                    objectName:"windowsCheck";symbol:"arrows-clockwise";compact:true;outline:true
                    visible:!sheet.summary.comparison;text:sheet.comparing?"Проверяем…":"Сравнить с Windows"
                    enabled:incident.canCompare
                    help:"Windows запросит у entingof.space только подписанный список версий. Отчёт не отправится."
                    onClicked:incident.compareWindows()
                }
                Txt {
                    objectName:"windowsResult";Layout.fillWidth:true;small:true;wrapMode:Text.Wrap
                    text:sheet.summary.comparison||"Проверить список версий другим способом без отправки отчёта."
                    color:sheet.summary.comparedOk?Theme.green:Theme.sub
                }
            }
            RowLayout {
                Layout.fillWidth:true;Layout.topMargin:7
                Txt {text:sheet.resumed?"Ваш комментарий":sheet.updateOnly?"Комментарий по желанию":"Что пошло не так?";strong:true;Layout.fillWidth:true}
                Txt {text:description.text.length+" / 3000";small:true;mono:true;color:sheet.tooLong?Theme.red:Theme.sub}
            }
            Memo {
                id:description;objectName:"reportComment";Layout.fillWidth:true;Layout.fillHeight:true
                editor.objectName:"reportInput";editor.Accessible.name:"Описание проблемы"
                editor.activeFocusOnTab:true
                placeholderText:sheet.resumed?"Без комментария":sheet.verifiedOnly?"Какая версия дала сбой и что произошло? Без паролей и личных данных.":sheet.updateOnly?"Открывается ли сайт в браузере на этом ПК? Без паролей и личных данных.":"Что случилось и чего вы ожидали? Не пишите пароли и личные данные."
                readOnly:sheet.sending||sheet.resumed
            }
            RowLayout {
                Layout.fillWidth:true;spacing:8
                Check {
                    id:includeDiagram;visible:!sheet.updateOnly;objectName:"reportDiagram";text:sheet.summary.partial?"Приложить часть схемы":"Приложить структуру схемы"
                    enabled:!sheet.sending&&(sheet.network.nodes+sheet.network.links+sheet.network.walls+sheet.network.frames>0)
                    help:"Типы устройств, расположение и связи, параметры Wi-Fi и метки последних кадров. Имена, адреса и содержимое пакетов исключены."
                }
                Btn {
                    objectName:sheet.updateOnly?"exportUpdateReport":"exportProblemReport";compact:true
                    visible:sheet.updateOnly||sheet.failed
                    enabled:!sheet.sending&&!sheet.tooLong&&(sheet.updateOnly||description.text.trim().length>0)
                    text:"Сохранить JSON";symbol:"floppy-disk"
                    help:"Сохранить диагностику и комментарий в читаемом файле на компьютере. Ничего не отправляется."
                    onClicked:{
                        const prefix=sheet.updateOnly?"/NetRunner-update-":"/NetRunner-report-"
                        saveCopy.currentFile=saveCopy.currentFolder+prefix+Qt.formatDateTime(new Date(),"yyyyMMdd-HHmmss")+".json"
                        saveCopy.open()
                    }
                }
                Btn {
                    objectName:"deferUpdateReport";compact:true;visible:sheet.updateOnly&&!sheet.resumed&&incident.canDefer
                    enabled:!sheet.sending&&!sheet.tooLong;text:"Отложить";symbol:"clock"
                    help:"Сохранить под защитой профиля Windows. Отправить позже вручную можно в настройках."
                    onClicked:if(incident.deferUpdate(description.text)){sheet.postponed=true;postponedDone.forceActiveFocus()}
                }
                Btn {
                    objectName:"removeUpdateDraft";compact:true;visible:sheet.resumed;danger:true;text:"Удалить"
                    enabled:!sheet.sending;onClicked:{sheet.discarding=true;back.forceActiveFocus()}
                }
                Item {Layout.fillWidth:true}
                Btn {
                    text:"Что отправится";objectName:"reportPreview";compact:true;symbol:"file-text";fg:Theme.accent
                    enabled:!sheet.sending;onClicked:sheet.showDetails()
                }
            }
            Txt {
                Layout.fillWidth:true;wrapMode:Text.Wrap;small:true;lineHeight:1.2;muted:true
                text:sheet.updateOnly?(sheet.resumed?"Отправим сохранённые данные без изменений. После подтверждения сервера локальный черновик будет удалён.":
                    "Приложим версии программы и системы, этапы подключения и результат проверки. Без IP-адресов, имён компьютеров и данных схемы."):
                    "К комментарию добавим сведения о запуске, открытый раздел и недавние действия. Скриншоты, файлы и текст терминала останутся на компьютере."
            }
            Rule {Layout.fillWidth:true;Layout.topMargin:3;Layout.bottomMargin:2}
            RowLayout {
                Layout.fillWidth:true;spacing:10
                Txt {
                    objectName:"reportStatus";small:true;Layout.fillWidth:true;wrapMode:Text.Wrap
                    color:sheet.tooLong?Theme.red:sheet.localDetail?(sheet.savedCopy?Theme.green:Theme.red):sheet.failed?Theme.red:Theme.sub
                    text:sheet.tooLong?"Сократите комментарий до 3000 символов.":sheet.localDetail?sheet.localDetail:sheet.failed?incident.detail:sheet.comparing?"Проверяем доступ к entingof.space…":sheet.sending?"Отправляем на entingof.space…":"На сервер entingof.space"
                }
                Btn {text:sheet.sending?"Остановить":sheet.resumed?"Закрыть":"Отмена";objectName:"reportCancel";onClicked:sheet.requestClose()}
                Btn {
                    primary:true;text:sheet.comparing?"Отправить":sheet.sending?"Отправка…":sheet.failed?"Повторить":"Отправить"
                    objectName:"sendReport";enabled:!sheet.sending&&(sheet.updateOnly||description.text.trim().length>0)&&!sheet.tooLong
                    onClicked:incident.send(description.text,includeDiagram.checked)
                }
            }
        }
        ColumnLayout {
            anchors.fill:parent;anchors.margins:24;anchors.topMargin:78;spacing:12;visible:sheet.details
            RowLayout {
                Layout.fillWidth:true
                TabStrip {
                    Btn {text:"Обзор";active:!sheet.raw;objectName:"reportSummary";onClicked:sheet.raw=false}
                    Btn {text:"Точные данные";active:sheet.raw;objectName:"reportRaw";onClicked:sheet.showRaw()}
                }
                Item {Layout.fillWidth:true}
                Txt {text:"entingof.space";muted:true;small:true}
            }
            Flickable {
                id:summaryList;objectName:"diagnosticSummary";visible:!sheet.raw;clip:true
                Layout.fillHeight:true;Layout.fillWidth:true
                contentWidth:width;contentHeight:groups.implicitHeight
                boundsBehavior:Flickable.StopAtBounds
                ScrollBar.vertical:ScrollBar {}
                Column {
                    id:groups;width:summaryList.width-12;spacing:16
                    component Section:Column {
                        required property string label
                        required property string body
                        width:parent.width;spacing:4
                        Txt {text:parent.label;strong:true}
                        Txt {width:parent.width;text:parent.body;wrapMode:Text.Wrap;muted:true;lineHeight:1.2}
                    }
                    Section {
                        label:sheet.verifiedOnly?"Что проверяли":"Где возникла проблема"
                        body:sheet.location+(sheet.course.steps?"\nВыполнено "+sheet.course.done+" из "+sheet.course.steps+".":"")
                    }
                    Section {
                        visible:!sheet.updateOnly
                        label:"Условия запуска"
                        body:{
                            const e=sheet.summary.environment||{},v=sheet.summary.view||{}
                            return "NetRunner "+Qt.application.version+"   ·   "+(e.os==="windows"?"Windows":e.os||"")+" "+(e.release||"")+
                                "   ·   "+(e.arch||"")+"   ·   Qt "+(e.qt||"")+"\nОкно "+(e.width||0)+" × "+(e.height||0)+
                                ", масштаб "+Math.round((v.scale||1)*100)+" %, "+(v.dark?"тёмная":"светлая")+" тема. Также передадим параметры экрана и графики."
                        }
                    }
                    Section {
                        visible:sheet.updateOnly
                        label:sheet.verifiedOnly?"Результат проверки":"Где остановилось обновление"
                        body:sheet.updateSummary()+"\n"+(sheet.summary.explanation||"")+(sheet.summary.comparison?"\n"+sheet.summary.comparison:"")
                    }
                    Section {
                        visible:sheet.updateOnly
                        label:"Техническая информация"
                        body:{
                            const e=sheet.summary.environment||{},f=sheet.result
                            return "NetRunner "+(e.version||"")+(f.target?" → "+f.target:"")+"   ·   "+(f.portable?"Переносная копия":"Установленная версия")+
                                   "\n"+(e.os==="windows"?"Windows":e.os||"")+" "+(e.release||"")+"   ·   "+(e.arch||"")+"   ·   Qt "+(e.qt||"")+
                                   (sheet.verifiedOnly?"\nДанные относятся к этой копии NetRunner. Сбоев в этом сеансе не было.":
                                     "\nНеудачных попыток в отчёте "+(sheet.summary.count||0)+". Для каждой сохраняются этап, время, код ошибки и доступные сведения о подключении или файле.")
                        }
                    }
                    Section {
                        visible:sheet.updateOnly
                        label:"Что останется на компьютере"
                        body:"Схема, прогресс, журнал действий редактора, IP-адреса, имена сетей и пользователей, пути к файлам, содержимое ответов и сертификатов. Проверьте текст своего комментария перед отправкой."
                    }
                    Section {
                        visible:!sheet.updateOnly
                        label:"Действия в NetRunner"
                        body:"Переходы, операции и места ошибок за последние 15 минут. Всего событий в отчёте "+(sheet.summary.events||0)+". Введённые команды и тексты полей исключены."
                    }
                    Section {
                        visible:!sheet.updateOnly
                        label:includeDiagram.checked?"Структура схемы":"Без структуры схемы"
                        body:includeDiagram.checked?
                            (sheet.summary.partial?"Схема большая, поэтому приложим часть сети вокруг выбранного объекта. ":"")+
                            "Типы устройств, их положение и связи, параметры Wi-Fi и метки последних кадров. Без имён, адресов и содержимого пакетов.":
                            "Оставим общие счётчики, режим симуляции и контекст выбранного элемента. Расположение узлов, связи и кадры исключены."
                    }
                    Section {
                        label:"Как хранятся данные"
                        body:(sheet.updateOnly?"Вкладка «Точные данные» показывает отчёт вместе с комментарием и случайным номером. ":"К этим данным добавятся ваш комментарий и случайный номер отчёта. ")+
                             "Отчёт доступен разработчику на сервере. Записи старше 90 дней удаляются при следующем приёме."
                    }
                }
            }
            Rectangle {
                visible:sheet.raw;color:Theme.desk;border.color:Theme.edge;radius:5;Layout.fillHeight:true;Layout.fillWidth:true
                ListView {
                    id:technical;objectName:"diagnosticPreview";anchors.fill:parent;anchors.margins:9
                    clip:true;model:sheet.lines;reuseItems:true;keyNavigationEnabled:true
                    boundsBehavior:Flickable.StopAtBounds
                    ScrollBar.vertical:ScrollBar {}
                    delegate:Txt {
                        required property string modelData
                        width:ListView.view.width-13;mono:true;small:true;text:modelData;wrapMode:Text.Wrap
                    }
                }
            }
            Btn {symbol:"arrow-left";objectName:"reportBack";text:"К описанию";onClicked:sheet.requestClose()}
        }
        ColumnLayout {
            anchors.fill:parent;anchors.margins:24;anchors.topMargin:82;spacing:10;visible:sheet.discarding
            Txt {text:sheet.resumed?"Черновик будет удалён с этого компьютера. На сервер ничего не отправится.":"Комментарий и собранные данные будут удалены из этой формы.";wrapMode:Text.Wrap;Layout.fillWidth:true}
            Txt {visible:!!sheet.localDetail;text:sheet.localDetail;small:true;Layout.fillWidth:true;wrapMode:Text.Wrap}
            Item {Layout.fillHeight:true}
            RowLayout {
                Item {Layout.fillWidth:true}
                Btn {text:"Удалить черновик";danger:true;objectName:"discardReport";onClicked:if(!sheet.resumed||incident.removeDeferred())sheet.close()}
                Btn {id:back;text:"Вернуться";primary:true;objectName:"keepReport";onClicked:sheet.requestClose()}
            }
        }
        ColumnLayout {
            anchors.fill:parent;anchors.margins:24;anchors.topMargin:82;spacing:9
            visible:(sheet.postponed||sheet.broken)&&!sheet.discarding
            Txt {
                Layout.fillWidth:true;wrapMode:Text.Wrap;lineHeight:1.22
                text:sheet.broken?"Не удалось прочитать отложенный отчёт в этом профиле Windows. Его можно удалить или оставить на компьютере.":
                    "Черновик сохранён в профиле Windows. Когда связь восстановится, откройте «Настройки» → «Отложенный отчёт» и нажмите «Отправить»."
            }
            Item {Layout.fillHeight:true}
            RowLayout {
                Btn {
                    objectName:"clearBrokenReport";text:"Удалить";visible:sheet.broken;danger:true
                    onClicked:{sheet.discarding=true;back.forceActiveFocus()}
                }
                Item {Layout.fillWidth:true}
                Btn {id:postponedDone;text:"Закрыть";primary:true;objectName:"postponedDone";onClicked:sheet.close()}
            }
        }
        ColumnLayout {
            anchors.fill:parent;anchors.margins:24;anchors.topMargin:82;spacing:9;visible:sheet.sent
            Txt {text:"Спасибо! По этому номеру мы найдём ваш отчёт.";wrapMode:Text.Wrap;Layout.fillWidth:true}
            RowLayout {
                TextEdit {
                    id:receipt;objectName:"reportReceipt";readOnly:true;selectByMouse:true;textFormat:TextEdit.PlainText
                    text:incident.receipt;color:Theme.ink;font.family:Theme.mono;font.pixelSize:19
                }
                Btn {text:sheet.copied?"Скопировано":"Скопировать";compact:true;symbol:sheet.copied?"check":"copy"
                    onClicked:{receipt.selectAll();receipt.copy();receipt.deselect();sheet.copied=true}}
            }
            Item {Layout.fillHeight:true}
            Txt {visible:!!sheet.localDetail;text:sheet.localDetail;small:true;Layout.fillWidth:true;wrapMode:Text.Wrap}
            Btn {id:done;primary:true;Layout.alignment:Qt.AlignRight;text:sheet.updateOnly?"Закрыть":"Вернуться к работе";objectName:"reportDone";onClicked:sheet.close()}
        }
    }
}
