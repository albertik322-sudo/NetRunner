import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

Popup {
    id:book
    required property var app
    parent:Overlay.overlay;anchors.centerIn:parent
    width:Math.min(app.viewWidth-54,1000);height:Math.min(app.viewHeight-46,718)
    padding:0;modal:true;focus:true
    closePolicy:Popup.CloseOnEscape
    background:Rectangle {color:Theme.paper;radius:9;border.color:Theme.edge}
    Overlay.modal:Rectangle {color:"#730b1521"}
    readonly property alias shelf:words
    property bool manual:false
    property var restore:null
    readonly property bool canLeave:["","library","welcome","gallery","packet","success","exchange","subnet","calc","letter","arp"].includes(app.modal)
    function present(term="",key=""){
        if(Theme.bubble)Theme.bubble.leave(null)
        if(Theme.tip)Theme.tip.leave(null)
        if(!visible){
            topics.refreshMarks()
            restore=app.activeFocusItem
            open()
        }
        manual=false
        if(key)words.follow(key)
        else if(term)words.searchFor(term)
        else if(!words.key)words.home()
        words.focusSearch()
    }
    function reset(){
        close()
        manual=false;words.reset()
    }
    function jump(kind){
        if(!canLeave)return
        restore=null;close()
        app.openModal(kind)
    }
    function launch(data){
        if(!canLeave)return
        restore=null;close()
        if(data.lesson){
            const progress=app.progress[data.lesson]
            app.resume(data.lesson,!!progress?.bestSaved&&!progress?.draft&&sim.practiceId!==data.lesson)
        }else if(data.preset){
            if(sim.presetKey===data.preset){
                app.closeModal();app.toSample();app.collapsed=false
                app.practiceStep=data.step;app.practiceTopic=data.name
            }else app.loadPreset(data.preset,data.step,data.name)
        }
    }
    onClosed:{
        if(Theme.bubble)Theme.bubble.leave(null)
        if(Theme.tip)Theme.tip.leave(null)
        if(restore?.visible&&restore.enabled)restore.forceActiveFocus(Qt.OtherFocusReason)
        restore=null
    }
    contentItem:Item {
        objectName:"knowledgeBody"
        readonly property var host:book
        RowLayout {
            anchors.left:parent.left;anchors.right:parent.right;height:62
            anchors.leftMargin:24;anchors.rightMargin:15;spacing:6
            Txt {text:"База знаний";font.pixelSize:21;font.weight:Font.Bold;Layout.preferredWidth:app.viewWidth<1150?192:243}
            TabStrip {
            objectName:"knowledgeTabs"
            Btn {
                text:"Теория и практика";active:!book.manual;objectName:"knowledgeTopics";symbol:"book-open"
                onClicked:{book.manual=false;words.focusSearch()}
            }
            Btn {text:"Руководство";active:book.manual;objectName:"knowledgeManual";symbol:"question";onClicked:book.manual=true}
            }
            Item {Layout.fillWidth:true}
            Btn {symbol:"calculator";text:"Расчёт подсети";objectName:"knowledgeCalc";visible:!book.manual;enabled:book.canLeave;onClicked:book.jump("calc")}
            Btn {symbol:"bug";objectName:"reportInKnowledge";help:"Сообщить о проблеме в базе знаний  ·  Ctrl+F12";onClicked:app.reportProblem()}
            Btn {symbol:"x";objectName:"knowledgeClose";help:"Вернуться к работе  ·  Esc";onClicked:book.close()}
        }
        Rule {y:61}
        Vocabulary {
            id:words
            book:parent.host;app:parent.host.app
            anchors.fill:parent;anchors.topMargin:62;visible:!book.manual
        }
        Loader {
            active:book.manual
            anchors.fill:parent;anchors.margins:24;anchors.topMargin:82
            id:manualView
            readonly property var popup:book
            sourceComponent:Component {Reference {app:manualView.popup.app;book:manualView.popup}}
        }
    }
}
