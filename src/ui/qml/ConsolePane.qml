import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import NetTracer 1.0 as Native

Column {
    id:shell
    required property var app
    required property int uid
    required property bool host
    required property real space
    property int px:14
    property bool wrap:true
    property bool follow:true
    property bool finding:false
    property bool recall:false
    property int position:0
    property string draft:""
    property var past:[]
    readonly property string prompt:{let t=app.heartbeat;return sim.prompt(uid)}
    readonly property var account:{let t=app.heartbeat;return sim.applicationInfo(uid)}
    readonly property bool requesting:!!account.pending
    readonly property var remote:account.terminal||({})
    readonly property bool activeSession:!!remote.active
    readonly property bool answering:!!remote.ask
    readonly property bool restricted:answering||requesting
    readonly property string content:{let t=app.heartbeat;return sim.output(uid)}
    readonly property int matches:query.text?screenText.text.toLowerCase().split(query.text.toLowerCase()).length-1:0
    property bool listing:false
    readonly property var choices:{
        let mode=prompt
        if(recall)return past.slice().reverse().filter(c=>c.toLowerCase().includes(input.text.toLowerCase())).map(c=>({command:c,insert:c,hint:""}))
        if(!listing)return []
        return sim.commandList(uid,input.text)
    }
    readonly property bool floating:listing||recall
    property bool compact:width<360
    readonly property string intro:requesting?"Введите учебный код. Для отмены нажмите Esc.":activeSession?"Удалённый узел    "+remote.address:host?"Введите help и нажмите Enter, чтобы увидеть список команд.":"Введите ? для списка команд в текущем режиме. После слова и пробела ? покажет варианты продолжения."
    spacing:9
    function scrollOutput(command){
        if(!follow||finding)return
        const end=Math.max(0,screen.contentHeight-screen.height)
        const first=command?highlight.helpStart(command,host):-1
        if(first<0){screen.contentY=end;return}
        screen.contentX=0
        screen.contentY=Math.max(0,Math.min(end,Math.floor(screenText.positionToRectangle(first).y)))
        follow=end-screen.contentY<20
    }
    function last(command=""){
        follow=true
        Qt.callLater(scrollOutput,command)
    }
    function sync(){
        past=sim.history(uid).slice()
        position=past.length
    }
    function closeTools(){
        listing=false;recall=false;finding=false;input.forceActiveFocus()
    }
    function run(line){
        if(!line.trim())return
        const local=restricted||activeSession?"":line
        input.clear();draft=""
        closeTools();sim.execute(uid,line);if(!restricted&&!activeSession)app.learning.command(uid,line);sync();last(local)
    }
    function choose(row){
        if(!row||!row.insert)return
        input.text=row.insert
        input.cursorPosition=input.text.length
        closeTools()
    }
    function openCommands(){
        if(restricted)return
        finding=false;recall=false;listing=!listing;input.forceActiveFocus()
        menu.currentIndex=0
    }
    function historySearch(){
        if(restricted)return
        finding=false;listing=false;recall=!recall;input.forceActiveFocus()
        menu.currentIndex=0
    }
    function search(){
        listing=false;recall=false;finding=true;query.forceActiveFocus();query.selectAll()
    }
    function findNext(backward,first){
        let s=query.text.toLowerCase(),body=screenText.text.toLowerCase()
        if(!s||!body.includes(s)){screenText.deselect();return}
        let pos=first?body.indexOf(s):backward?body.lastIndexOf(s,screenText.selectionStart-1):body.indexOf(s,screenText.selectionEnd)
        if(pos<0)pos=backward?body.lastIndexOf(s):body.indexOf(s)
        follow=false
        screenText.select(pos,pos+s.length)
        let r=screenText.positionToRectangle(pos)
        screen.contentY=Math.max(0,Math.min(screen.contentHeight-screen.height,r.y-screen.height*.38))
        if(!wrap)screen.contentX=Math.max(0,r.x-35)
    }
    function receiveStep(){
        const request=app.study.pointer?.terminalStep
        if(!request||request.id!==uid||app.pane!=="device"||app.section!=="cli")return
        app.study.pointer={}
        if(app.exam||Theme.examMode||sim.lesson.goal||app.study.active||app.sample?.key!==request.key)return
        const step=app.sample.steps[request.index]
        if(step?.[2]!=="cli"||step[3]!==uid)return
        // The first and last lines are instructions, not commands.
        const lines=step[1].split("\n")
        if(lines.length<3)return
        memo.commands=lines.slice(1,-1)
        memo.after=lines[lines.length-1]
    }
    Component.onCompleted:{
        receiveStep()
        sync();last()
        let tip=app.study.pointer
        if(tip.id===uid&&tip.section==="cli"&&tip.command){input.text=tip.command;input.cursorPosition=input.text.length}
    }
    Connections{
        target:sim
        function onTick(){if(shell.past.length!==sim.history(shell.uid).length)shell.sync()}
    }
    Shortcut {sequence:"Ctrl+F";enabled:shell.visible&&app.freeKeys;onActivated:shell.search()}
    Shortcut {sequence:"F3";enabled:shell.visible&&shell.finding&&app.freeKeys;onActivated:shell.findNext(false,false)}
    Shortcut {sequence:"Ctrl+R";enabled:shell.visible&&app.freeKeys;onActivated:shell.historySearch()}
    Shortcut {sequence:"Ctrl+L";enabled:shell.visible&&app.freeKeys;onActivated:{sim.clearOutput(shell.uid);shell.closeTools()}}
    Shortcut {sequence:"Escape";enabled:shell.visible&&app.freeKeys;onActivated:{
        if(shell.restricted){shell.run(shell.requesting?"exit":"no")}
        else if(shell.floating||shell.finding)shell.closeTools()
        else if(input.text)input.clear()
        else app.clearPick()
    }}
    RowLayout{
        id:toolbar
        width:parent.width;spacing:1
        Txt {text:shell.activeSession?(shell.remote.secure?"SSH":"Telnet"):shell.host?(shell.compact?"Консоль":"Командная строка"):"Консоль IOS";strong:true;Layout.fillWidth:true;elide:Text.ElideRight;font.pixelSize:13}
        Btn {symbol:shell.activeSession?"x":"lock";objectName:"openRemote";visible:!shell.requesting&&(shell.host||Theme.routing(app.info.type));compact:true
            help:shell.activeSession?"Завершить сеанс":"Подключиться к другому узлу по SSH или Telnet"
            onClicked:if(shell.activeSession)shell.run("disconnect");else app.study.point({id:shell.uid,section:"tools",part:"remote"},"")}
        Btn {symbol:"magnifying-glass";objectName:"searchTerminal";compact:true;active:shell.finding;onClicked:shell.finding?shell.closeTools():shell.search();help:"Найти в выводе  ·  Ctrl+F"}
        Btn {symbol:"copy";compact:true;onClicked:{
            if(!screenText.selectedText){screenText.selectAll();screenText.copy();screenText.deselect()}else screenText.copy()
            app.message("Вывод скопирован")
        } help:"Скопировать выделенный текст или весь вывод"}
        Btn {symbol:"export";compact:true;enabled:!!shell.content;help:"Сохранить вывод в TXT";onClicked:app.saveAs("console")}
        Btn {symbol:"dots-three";compact:true;help:"Вид консоли и очистка";onClicked:preferences.open()
            Popup {
                id:preferences;width:239;x:parent.width-width;y:parent.height+3;margins:4;padding:9
                background:Rectangle {color:Theme.paper;radius:6;border.color:Theme.edge}
                contentItem:Column{
                    spacing:4
                    RowLayout {
                        width:parent.width
                        Txt {text:"Шрифт  "+shell.px;Layout.fillWidth:true}
                        Btn {symbol:"minus";compact:true;enabled:shell.px>11;onClicked:shell.px--}
                        Btn {symbol:"plus";compact:true;enabled:shell.px<23;onClicked:shell.px++}
                    }
                    Check {checked:shell.wrap;text:"Переносить строки";onClicked:{shell.wrap=checked;screen.contentX=0}}
                    Btn {width:parent.width;compact:true;alignLeft:true;symbol:"file-text";text:"Ввести блок команд";enabled:!shell.restricted;onClicked:{preferences.close();app.openModal("batch")}}
                    Btn {width:parent.width;compact:true;alignLeft:true;symbol:"trash";text:"Очистить  ·  Ctrl+L";onClicked:{sim.clearOutput(shell.uid);preferences.close();shell.closeTools()}}
                }
            }
        }
    }
    RowLayout {
        width:parent.width;spacing:3;visible:shell.finding
        Field {
            id:query;objectName:"terminalQuery";Layout.fillWidth:true;placeholderText:"Найти в выводе"
            onTextEdited:shell.findNext(false,true)
            onAccepted:shell.findNext(false,false)
        }
        Txt {text:shell.matches;muted:true;small:true;visible:!!query.text}
        Btn {symbol:"caret-left";compact:true;enabled:shell.matches>0;help:"Предыдущее";onClicked:shell.findNext(true,false)}
        Btn {symbol:"caret-right";compact:true;enabled:shell.matches>0;help:"Следующее  ·  F3";onClicked:shell.findNext(false,false)}
        Btn {symbol:"x";compact:true;onClicked:shell.closeTools();help:"Закрыть поиск"}
    }
    Rectangle {
        id:memo;objectName:"terminalStepMemo"
        property var commands:[]
        property string after:""
        readonly property real room:shell.space-toolbar.height-promptLine.height-entryLine.height-4*shell.spacing
                                    -(extraLine.visible?extraLine.height+shell.spacing:0)
        visible:commands.length>0&&!Theme.examMode&&!shell.app.exam&&!sim.lesson.goal&&!shell.app.study.active
                &&!shell.activeSession&&!shell.restricted&&!shell.floating&&!shell.finding
        width:parent.width;height:toggle.height+(toggle.checked?notes.height+6:0)
        color:Theme.desk;border.color:Theme.edge;radius:5
        Btn {
            id:toggle;objectName:"terminalStepToggle"
            width:parent.width;compact:true;alignLeft:true;checkable:true;checked:true
            text:"Команды по порядку  ·  "+memo.commands.length;symbol:checked?"caret-down":"caret-right"
            Accessible.description:checked?"Свернуть памятку":"Показать команды этого шага"
            onClicked:input.forceActiveFocus()
        }
        Flickable {
            id:notes;objectName:"terminalStepScroll"
            y:toggle.height;width:parent.width;clip:true;visible:toggle.checked
            height:Math.min(contentHeight,158,Math.max(40,memo.room-126))
            contentWidth:width;contentHeight:lines.height
            boundsBehavior:Flickable.StopAtBounds
            ScrollBar.vertical:ScrollBar {policy:notes.contentHeight>notes.height+1?ScrollBar.AlwaysOn:ScrollBar.AlwaysOff}
            Column {
                id:lines;x:9;width:notes.width-22;spacing:2
                Repeater {
                    model:memo.commands
                    delegate:RowLayout {
                        id:commandRow
                        required property int index
                        required property string modelData
                        width:parent.width;spacing:5
                        Txt {text:commandRow.index+1;small:true;color:Theme.accent;Layout.preferredWidth:14;Layout.alignment:Qt.AlignTop}
                        Txt {text:commandRow.modelData;mono:true;font.pixelSize:13;wrapMode:Text.Wrap;Layout.fillWidth:true;Layout.preferredWidth:1}
                    }
                }
                Txt {width:parent.width;text:memo.after;small:true;muted:true;wrapMode:Text.Wrap;topPadding:3}
            }
        }
    }
    Rectangle {
        width:parent.width;radius:5;color:"#112431"
        height:memo.visible?Math.max(68,memo.room-memo.height):
            Math.max(shell.answering?115:96,shell.space-(shell.space<358?138:212)-(shell.finding?45:0)-(shell.answering?42:0))
        Flickable {
            id:screen;objectName:"terminalViewport";clip:true;anchors.fill:parent;anchors.margins:11
            contentHeight:screenText.height+6;contentWidth:screenText.width+6;boundsBehavior:Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {id:vert}
            ScrollBar.horizontal: ScrollBar {visible:!shell.wrap}
            onContentYChanged:if(moving||vert.pressed)shell.follow=contentHeight-contentY-height<20
            TextEdit {
                id:screenText;objectName:"terminalText";width:(shell.wrap||shell.answering)?screen.width-8:Math.max(screen.width-8,implicitWidth)
                readOnly:true;selectByMouse:true;persistentSelection:true
                color:"#eff6f8";font.family:Theme.mono;font.pixelSize:shell.answering?Math.min(14,shell.px):shell.px
                selectionColor:"#f8c15d";selectedTextColor:"#10212a"
                wrapMode:shell.wrap||shell.answering?TextEdit.Wrap:TextEdit.NoWrap;textFormat:TextEdit.PlainText
                text:shell.answering?(shell.remote.previous?"Ключ SSH изменился · "+shell.remote.address+"\n\nПрежний отпечаток\n"+shell.remote.previous+"\n\nНовый отпечаток\n":"Ключ SSH · "+shell.remote.address+"\n\n")+shell.remote.proof:shell.intro+(shell.space>=358&&!shell.activeSession&&!shell.requesting?"\nTab дополняет, ↑ и ↓ листают историю.":"")+(shell.content?"\n\n"+shell.content:"")
                onTextChanged:if(shell.follow&&!shell.finding)shell.last()
            }
            Native.ConsoleHighlight {id:highlight;source:screenText.textDocument}
        }
        Rectangle{
            visible:shell.floating;color:Theme.paper;radius:4;border.color:Theme.edge
            anchors.fill:parent;anchors.margins:2
            RowLayout{
                id:listTitle;x:9;y:3;width:parent.width-15;height:34
                Txt {text:shell.recall?"История команд":"Доступные команды";strong:true;Layout.fillWidth:true}
                Btn {symbol:"x";compact:true;onClicked:shell.closeTools();help:"Закрыть  ·  Esc"}
            }
            ListView{
                id:menu;objectName:"commandList";clip:true
                anchors{top:listTitle.bottom;bottom:parent.bottom;left:parent.left;right:parent.right;margins:5}
                model:shell.choices;boundsBehavior:Flickable.StopAtBounds
                onCountChanged:currentIndex=count?0:-1
                ScrollBar.vertical:ScrollBar{}
                delegate:Rectangle{
                    required property var modelData
                    required property int index
                    width:menu.width-8;height:row.height+15;radius:3
                    color:index===menu.currentIndex||mouse.containsMouse?Theme.hover:Theme.paper
                    Column {
                        id:row;x:8;y:6;width:parent.width-16;spacing:2
                        Txt {text:modelData.command;mono:true;strong:true;color:Theme.green;width:parent.width;wrapMode:Text.Wrap}
                        Para {visible:!!modelData.hint;text:modelData.hint||"";small:true}
                    }
                    MouseArea {id:mouse;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:shell.choose(modelData)}
                }
                Para {visible:menu.count===0;text:shell.recall?"История пуста или нет совпадений.":"Нет вариантов. Измените введённый текст или нажмите Esc."}
            }
        }
    }
    RowLayout {
        width:parent.width;spacing:6;visible:shell.answering
        Btn {objectName:"trustHost";text:"Ключ совпадает";symbol:"lock";primary:true;Layout.fillWidth:true;onClicked:shell.run("yes")}
        Btn {objectName:"rejectHost";text:"Отмена";outline:true;onClicked:shell.run("no")}
    }
    RowLayout {
        id:promptLine
        width:parent.width;spacing:3
        Txt {mono:true;Layout.fillWidth:true;elide:Text.ElideMiddle;text:shell.prompt;color:Theme.green;strong:true}
        Btn {
            objectName:"terminalEnd";visible:!shell.follow&&!shell.floating&&screen.contentHeight>screen.height
            symbol:"caret-down";text:shell.compact?"":"В конец";compact:true;active:true
            help:"Перейти к последней строке и следить за выводом"
            onClicked:{shell.closeTools();shell.last()}
        }
        Btn {objectName:"terminalHelp";visible:!shell.restricted;text:"Команды";symbol:"question";compact:true;help:"Вставить команду для текущего режима";active:shell.listing;onClicked:shell.openCommands()}
        Btn {visible:!shell.restricted;symbol:"clock";compact:true;help:"Искать в истории  ·  Ctrl+R";active:shell.recall;onClicked:shell.historySearch()}
    }
    RowLayout {
        id:entryLine
        width:parent.width
        Field {
            id:input;objectName:"consoleInput";Layout.fillWidth:true;font.family:Theme.mono;font.pixelSize:shell.px
            echoMode:shell.requesting?TextInput.Password:TextInput.Normal
            placeholderText:shell.requesting?"Учебный код":shell.answering?"yes или no":shell.activeSession?"Команда или help":shell.recall?"Фильтр истории":shell.host?"Команда или help":"Команда или ?"
            maximumLength:2048
            Component.onCompleted:forceActiveFocus()
            onAccepted:{
                if(shell.floating&&menu.currentIndex>=0)shell.choose(shell.choices[menu.currentIndex])
                else shell.run(text)
            }
            onTextEdited:{shell.position=shell.past.length;shell.draft=shell.requesting?"":text}
            Keys.onPressed:function(e){
                if(shell.restricted){
                    if([Qt.Key_Up,Qt.Key_Down,Qt.Key_Tab].includes(e.key))e.accepted=true
                    return
                }
                if(e.key===Qt.Key_Up||e.key===Qt.Key_Down){
                    if(shell.floating)menu.currentIndex=Math.min(menu.count-1,Math.max(0,menu.currentIndex+(e.key===Qt.Key_Up?-1:1)))
                    else{
                        if(shell.position===shell.past.length)shell.draft=text
                        shell.position=Math.min(shell.past.length,Math.max(0,shell.position+(e.key===Qt.Key_Up?-1:1)))
                        text=shell.position===shell.past.length?shell.draft:shell.past[shell.position]
                        cursorPosition=text.length
                    }
                    e.accepted=true;return
                }
                if(e.key===Qt.Key_Tab){
                    if(shell.floating&&menu.currentIndex>=0)shell.choose(shell.choices[menu.currentIndex])
                    else{
                        let value=sim.complete(shell.uid,text)
                        if(value===text||!text)shell.openCommands()
                        else{text=value;cursorPosition=text.length}
                    }
                    e.accepted=true;return
                }
                if(e.key===Qt.Key_Z&&(e.modifiers&Qt.ControlModifier)&&!shell.host){shell.run("end");e.accepted=true}
                if(e.key===Qt.Key_Question&&!shell.host){shell.closeTools();sim.execute(shell.uid,text+"?");shell.last(text+"?");e.accepted=true}
            }
        }
        Btn {symbol:"arrow-right";primary:true;objectName:"sendCommand";help:"Выполнить  ·  Enter";onClicked:input.accepted()}
    }
    RowLayout{
        id:extraLine
        width:parent.width;spacing:6;visible:(shell.space>=358&&!shell.restricted)||!sim.running
        Btn {visible:!shell.restricted;compact:true;text:shell.compact?"Блок команд":"Ввести несколько команд";symbol:"file-text";outline:true;onClicked:app.openModal("batch")}
        Item {Layout.fillWidth:true}
        Btn {compact:true;visible:!sim.running;symbol:"play";text:"Пуск";help:"Запустить время для передачи пакетов";onClicked:sim.play(true,sim.speed)}
    }
    Para {visible:shell.space>=358&&!memo.visible;text:shell.answering?"Сравните отпечаток целиком с указанным в настройках SSH сервера. Если он отличается, отмените вход.":shell.requesting?"Используйте код из настроек службы на схеме. Не вводите настоящий пароль.":shell.activeSession?"Введите help для списка команд. Команда exit вернёт вас к местной консоли.":sim.running?(shell.host?"Проверьте адрес через ipconfig. Для проверки связи введите ping и адрес узла.":shell.prompt.endsWith(">")?"Для настройки введите enable, затем configure terminal.":shell.prompt.includes("(")?"exit поднимает на один уровень. end завершает настройку.":"Введите show для просмотра или configure terminal для настройки."):"Симуляция на паузе. Нажмите «Шаг» или «Пуск», чтобы отправить пакеты.";small:true}
}
