import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Experiments.js" as Samples
import "TopicVisuals.js" as Art

Item {
    id:shelf
    required property var app
    required property var book
    property string key:""
    property var history:[]
    property var words:[]
    property bool protocols:false
    property bool adjusting:false
    property bool practicing:false
    property int number:0
    property int picked:-1
    readonly property var article:topics.topic(key)
    readonly property var cases:article.cases||[]
    readonly property var exercise:cases[number]||({})
    readonly property var scores:topics.marks
    readonly property bool correct:picked>=0&&picked===exercise.right
    readonly property bool answered:!!scores[exercise.token||""]
    readonly property bool done:!!cases.length&&scores[key]===cases.length
    readonly property var lab:article.lesson?app.track.find(it=>it.id===article.lesson):null
    readonly property var sample:article.preset?Samples.get(article.preset):null
    readonly property var step:sample?.steps[article.step-1]||null
    readonly property bool hasLink:!!lab||!!step
    readonly property int firstPending:cases.findIndex(c=>!scores[c.token])
    function reset(){
        adjusting=true;filter.clear();group.currentIndex=0;protocols=false;adjusting=false
        words=[];history=[];key="";practicing=false;number=0;picked=-1
    }
    function focusSearch(){filter.forceActiveFocus();filter.selectAll()}
    function home(){reset();refresh()}
    function selectAt(n,record=false){
        if(!words.length){key="";return}
        let at=Math.max(0,Math.min(n,words.length-1))
        const item=words[at]
        if(record&&key&&key!==item.key)history=history.concat([key]).slice(-25)
        if(Theme.bubble)Theme.bubble.leave(null)
        practicing=false;number=0;picked=-1;key=item.key
        list.currentIndex=at;list.positionViewAtIndex(at,ListView.Contain)
        page.contentY=0
    }
    function refresh(wanted=""){
        if(adjusting)return
        words=topics.find(filter.text,group.currentIndex,protocols)
        const i=wanted?words.findIndex(it=>it.key===wanted):0
        selectAt(Math.max(0,i))
        Qt.callLater(alignCurrent)
    }
    function alignCurrent(){
        if(list.currentIndex>=0)list.positionViewAtIndex(list.currentIndex,ListView.Contain)
    }
    function follow(id){
        if(!id)return
        if(key&&id!==key)history=history.concat([key]).slice(-25)
        showKey(id)
    }
    function showKey(id){
        adjusting=true;filter.clear();group.currentIndex=0;protocols=false;adjusting=false
        refresh(id)
    }
    function back(){
        if(!history.length)return
        let last=history[history.length-1]
        history=history.slice(0,-1);showKey(last)
    }
    function searchFor(text){
        adjusting=true;group.currentIndex=0;protocols=false;filter.text=text;adjusting=false;refresh()
    }
    function startPractice(i=-1){
        if(!cases.length)return
        number=i<0?Math.max(0,firstPending):i
        picked=-1;practicing=true;page.contentY=0
        if(Theme.bubble)Theme.bubble.leave(null)
        Qt.callLater(focusFirst)
    }
    function focusFirst(){
        if(practicing&&shelf.visible&&answers.count)answers.itemAt(0)?.focusAnswer()
    }
    function theory(){
        picked=-1;practicing=false;page.contentY=0
        if(Theme.bubble)Theme.bubble.leave(null)
        begin.forceActiveFocus()
    }
    function choose(i){
        const already=answered
        picked=i
        const ok=topics.answer(key,number,i)
        uiAudio.play(ok&&!already?"solved":"select")
        Qt.callLater(revealFeedback)
    }
    function revealFeedback(){
        if(!practicing||picked<0)return
        const bottom=page.contentHeight
        if(bottom>page.contentY+page.height)page.contentY=Math.max(0,bottom-page.height)
    }
    function useLink(){
        if(hasLink&&book.canLeave)book.launch(article)
    }
    function nextTerm(){
        if(!words.length)return
        let n=list.currentIndex
        for(let i=1;i<words.length;++i){
            const idx=(n+i)%words.length,it=words[idx]
            if(scores[it.key]!==it.count){selectAt(idx,true);return}
        }
        selectAt((n+1)%words.length,true)
    }

    Rectangle {
        id:rail
        width:275;anchors.top:parent.top;anchors.bottom:parent.bottom;anchors.bottomMargin:6;anchors.left:parent.left;anchors.leftMargin:1
        color:Theme.desk
        ColumnLayout {
            anchors.fill:parent;anchors.topMargin:17;anchors.bottomMargin:10;spacing:9
            Field {
                id:filter;objectName:"dictionaryFilter"
                placeholderText:"Термин, протокол или пример"
                Layout.fillWidth:true;Layout.leftMargin:15;Layout.rightMargin:15
                font.pixelSize:13;rightPadding:clearQuery.visible?35:10
                onTextEdited:shelf.refresh()
                Keys.onDownPressed:shelf.selectAt(list.currentIndex+1)
                Keys.onUpPressed:shelf.selectAt(list.currentIndex-1)
                Keys.onReturnPressed:if(shelf.key)shelf.startPractice()
                Keys.onEnterPressed:if(shelf.key)shelf.startPractice()
                Btn {
                    id:clearQuery;visible:!!filter.text;anchors.right:parent.right;anchors.rightMargin:3;anchors.verticalCenter:parent.verticalCenter
                    symbol:"x";compact:true;help:"Очистить запрос";objectName:"clearTopicSearch"
                    onClicked:{filter.clear();shelf.refresh();shelf.focusSearch()}
                }
            }
            Choice {
                id:group;objectName:"topicChapter";model:["Все разделы"].concat(Array.from(topics.chapters))
                Layout.fillWidth:true;Layout.leftMargin:15;Layout.rightMargin:15
                onActivated:shelf.refresh()
            }
            RowLayout {
                Layout.fillWidth:true;Layout.leftMargin:15;Layout.rightMargin:15
                Btn {
                    objectName:"onlyProtocols";text:"Протоколы";active:shelf.protocols;compact:true;outline:!active
                    symbol:active?"check":"";help:"Показать только протоколы. Нажмите ещё раз для всех терминов."
                    onClicked:{shelf.protocols=!shelf.protocols;shelf.refresh()}
                }
                Item {Layout.fillWidth:true}
                Txt {text:shelf.words.length+" из "+topics.count;muted:true;font.pixelSize:12}
            }
            ListView {
                id:list;objectName:"topicResults"
                clip:true;model:shelf.words;spacing:1;reuseItems:true
                Layout.fillWidth:true;Layout.fillHeight:true;Layout.leftMargin:7;Layout.rightMargin:4
                boundsBehavior:Flickable.StopAtBounds;ScrollBar.vertical:ScrollBar {}
                keyNavigationEnabled:false
                Keys.onUpPressed:shelf.selectAt(currentIndex-1)
                Keys.onDownPressed:shelf.selectAt(currentIndex+1)
                Keys.onReturnPressed:if(shelf.key)shelf.startPractice()
                Keys.onEnterPressed:if(shelf.key)shelf.startPractice()
                delegate:AbstractButton {
                    id:entry
                    required property var modelData
                    required property int index
                    readonly property bool current:shelf.key===modelData.key
                    readonly property bool solved:shelf.scores[modelData.key]===modelData.count
                    width:list.width-11;height:Math.max(36,title.implicitHeight+12)
                    text:modelData.name;objectName:"topic-"+modelData.key
                    Accessible.name:text+(solved?". Практика пройдена":"")
                    focusPolicy:Qt.ClickFocus;hoverEnabled:true
                    background:Rectangle {color:entry.current?Theme.tint:entry.hovered?Theme.hover:"transparent";radius:4}
                    contentItem:Item {
                        Txt {
                            id:title;x:12;anchors.verticalCenter:parent.verticalCenter;width:parent.width-40
                            text:entry.text;color:entry.current?Theme.accent:Theme.ink;strong:entry.current
                            font.pixelSize:14;wrapMode:Text.Wrap
                        }
                        Glyph {visible:entry.solved;symbol:"check";size:17;ink:Theme.green;anchors.right:parent.right;anchors.rightMargin:9;anchors.verticalCenter:parent.verticalCenter}
                    }
                    HoverHandler {cursorShape:Qt.PointingHandCursor}
                    onClicked:{shelf.selectAt(index,true);uiAudio.play("select");list.forceActiveFocus()}
                }
            }
            Rule {Layout.fillWidth:true}
            Txt {
                Layout.leftMargin:19;text:"Решено задач   "+topics.solved+" / "+topics.total
                font.pixelSize:13;muted:true
            }
        }
    }
    Rectangle {x:rail.x+rail.width;width:1;height:parent.height-3;color:Theme.edge}
    Column {
        visible:!shelf.key;width:445;spacing:12;x:rail.width+36;y:45
        Txt {text:"Ничего не нашлось";strong:true;font.pixelSize:22}
        Para {text:"Попробуйте часть слова, сокращение или пример из жизни. Проверьте, не ограничен ли поиск одним разделом.";font.pixelSize:15}
        Btn {symbol:"arrow-counter-clockwise";text:"Сбросить фильтры";outline:true;objectName:"resetTopicSearch";onClicked:{shelf.home();shelf.focusSearch()}}
    }
    ColumnLayout {
        anchors.fill:parent;anchors.leftMargin:rail.width+32;anchors.rightMargin:26
        anchors.topMargin:15;anchors.bottomMargin:17;spacing:9;visible:!!shelf.key
        RowLayout {
            Layout.fillWidth:true;spacing:9
            Btn {symbol:"arrow-left";compact:true;visible:shelf.practicing||!!shelf.history.length
                text:shelf.practicing?"К теории":"";objectName:"topicBack";help:shelf.practicing?"Вернуться к объяснению":"К предыдущей теме"
                onClicked:shelf.practicing?shelf.theory():shelf.back()}
            Txt {
                Layout.fillWidth:true;elide:Text.ElideRight;font.pixelSize:13;muted:true
                text:shelf.practicing?shelf.article.name||"":shelf.article.group||""
            }
            Glyph {visible:shelf.done;symbol:"check";size:17;ink:Theme.green}
            Txt {
                text:shelf.practicing?"Задача "+(shelf.number+1)+" из "+shelf.cases.length:shelf.done?"Задачи решены":"Решено  "+(shelf.scores[shelf.key]||0)+" / "+shelf.cases.length
                color:shelf.done?Theme.green:Theme.sub;font.pixelSize:13
            }
        }
        Flickable {
            id:page;objectName:"topicPage"
            Layout.fillWidth:true;Layout.fillHeight:true;contentWidth:width
            contentHeight:(shelf.practicing?test.height:theoryBody.height)+8
            boundsBehavior:Flickable.StopAtBounds;clip:true;ScrollBar.vertical:ScrollBar {policy:page.contentHeight>page.height+1?ScrollBar.AlwaysOn:ScrollBar.AlwaysOff}
            Column {
                id:theoryBody;visible:!shelf.practicing;width:page.width-18;spacing:13
                Column {
                    width:parent.width;spacing:3
                    Txt {objectName:"topicName";width:parent.width;text:shelf.article.name||"";font.pixelSize:28;font.weight:Font.Bold;wrapMode:Text.Wrap}
                    Txt {width:parent.width;text:shelf.article.english||"";color:Theme.green;font.pixelSize:14;wrapMode:Text.Wrap}
                }
                Para {text:shelf.article.meaning||"";muted:false;font.pixelSize:15;lineHeight:1.25;followTerm:shelf.follow}
                Row {
                    width:parent.width;spacing:15
                    Rectangle {width:3;height:story.height;color:Theme.green;radius:1}
                    Column {
                        id:story;width:parent.width-18;spacing:3
                        Txt {text:"Пример из жизни";strong:true;color:Theme.green;font.pixelSize:14}
                        Para {text:shelf.article.life||"";muted:false;font.pixelSize:14;lineHeight:1.22;followTerm:shelf.follow}
                    }
                }
                Repeater {
                    model:Art.get(shelf.key)?[Art.get(shelf.key)]:[]
                    delegate:TopicFigure {
                        required property var modelData
                        width:theoryBody.width;info:modelData;entry:shelf.key
                    }
                }
                Column {
                    width:parent.width;spacing:5
                    Txt {text:"В сети";strong:true;font.pixelSize:14}
                    Para {text:shelf.article.example||"";font.pixelSize:14;lineHeight:1.22;followTerm:shelf.follow}
                    Flow {
                        visible:["arp","arpcache"].includes(shelf.key)&&shelf.book.canLeave;width:parent.width;spacing:8
                        Btn {text:"Опыт с запиской";symbol:"envelope-simple";compact:true;onClicked:shelf.book.jump("letter")}
                        Btn {text:"Разбор по кадрам";symbol:"stack";compact:true;onClicked:shelf.book.jump("arp")}
                    }
                }
                Para {
                    visible:shelf.hasLink
                    text:shelf.lab?"Работа «"+shelf.lab.name+"». "+shelf.lab.description:shelf.step?"Опыт «"+shelf.sample.name+"». Шаг "+shelf.article.step+". "+shelf.step[1]:""
                    define:false;font.pixelSize:13;lineHeight:1.2
                }
            }
            Column {
                id:test;visible:shelf.practicing;width:page.width-18;spacing:11
                Para {text:shelf.exercise.prompt||"";objectName:"topicPrompt";font.pixelSize:18;strong:true;muted:false;lineHeight:1.25}
                Repeater {
                    id:answers
                    model:shelf.practicing?shelf.exercise.choices||[]:[]
                    delegate:AnswerRow {
                        prefix:"caseOption";termPrefix:"caseTerm-";width:test.width;chosen:shelf.picked===index;correct:shelf.correct
                        onPicked:index=>shelf.choose(index)
                    }
                }
                Column {
                    id:feedback;width:parent.width;spacing:5
                    Txt {
                        text:shelf.picked<0?(shelf.answered?"Уже решено. Можно повторить.":"Выберите ответ. Число попыток не ограничено."):shelf.correct?"Верно":"Попробуйте ещё раз"
                        font.pixelSize:14;strong:shelf.picked>=0;color:shelf.picked<0?Theme.sub:shelf.correct?Theme.green:Theme.amber
                    }
                    Para {visible:shelf.picked>=0;text:shelf.exercise.why||"";objectName:"topicReason";font.pixelSize:15;muted:false;followTerm:shelf.follow}
                }
            }
        }
        Rule {Layout.fillWidth:true}
        RowLayout {
            Layout.fillWidth:true;Layout.topMargin:4;spacing:9
            Btn {
                id:begin;objectName:"topicPractice";visible:!shelf.practicing
                text:shelf.done?"Повторить":shelf.firstPending>0?"Продолжить":"Потренироваться"
                primary:!shelf.done;outline:shelf.done;symbol:"graduation-cap";enabled:!!shelf.cases.length
                onClicked:shelf.startPractice()
            }
            Btn {
                objectName:"caseAnother";visible:shelf.practicing&&shelf.correct&&shelf.cases.length>1&&(shelf.firstPending>=0||shelf.number+1<shelf.cases.length)
                text:"Дальше";primary:true;symbol:"arrow-right"
                onClicked:shelf.startPractice(shelf.firstPending>=0?shelf.firstPending:shelf.number+1)
            }
            Btn {
                objectName:"caseRetry";visible:shelf.practicing&&!shelf.correct&&shelf.picked>=0
                text:"Ещё попытка";symbol:"arrow-counter-clockwise";active:true;onClicked:shelf.startPractice(shelf.number)
            }
            Btn {
                objectName:"topicLink";visible:shelf.hasLink;enabled:shelf.book.canLeave
                text:shelf.lab?(shelf.app.progress[shelf.article.lesson]?.complete?"К решению":"Открыть работу"):"Опыт на схеме"
                symbol:shelf.lab?"graduation-cap":"graph";outline:!primary
                primary:shelf.done&&(!shelf.practicing||shelf.correct&&shelf.number+1===shelf.cases.length)
                help:!enabled?"Сначала завершите действие в предыдущем окне":shelf.lab?shelf.lab.name:shelf.step?shelf.sample.name+"  ·  "+shelf.step[0]:""
                onClicked:shelf.useLink()
            }
            Item {Layout.fillWidth:true}
            Btn {
                objectName:"nextTopic";visible:shelf.words.length>1&&shelf.done&&(!shelf.practicing||shelf.correct&&shelf.number+1===shelf.cases.length)
                text:"Другая тема";symbol:"arrow-right";onClicked:shelf.nextTerm()
            }
            Txt {
                visible:!shelf.practicing&&!shelf.done;muted:true;font.pixelSize:12
                text:"F1 на термине откроет его тему"
            }
        }
    }
}
