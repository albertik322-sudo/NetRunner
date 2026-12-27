import QtQuick
import QtQuick.Controls

Rectangle {
    id:card
    objectName:"termBubble"
    parent:Overlay.overlay
    z:29000
    property var owner:null
    property var entry:({})
    property bool showing:false
    visible:showing&&!!owner&&owner.visible
    color:"#f51a2a38"
    border.color:"#536a7d";radius:7
    width:Math.min(367,parent ? parent.width-32 : 367)
    height:words.height+27
    function ask(source) {
        owner=source
        showing=false
        delay.restart()
    }
    function leave(source){
        if(!source || owner===source){delay.stop();showing=false;owner=null}
    }
    function present(){
        if(!owner||!owner.visible||!parent)return
        entry=lexicon.entries[owner.termIndex]
        let origin=owner.mapToItem(parent,0,0)
        x=Math.floor(Math.max(12,Math.min(parent.width-width-12,origin.x+owner.width/2-width/2)))
        let below=origin.y+owner.height+7
        y=Math.floor(below+height<parent.height-12?below:Math.max(12,origin.y-height-7))
        showing=true
    }
    Component.onCompleted:Theme.bubble=card
    Timer {id:delay;interval:215;onTriggered:card.present()}
    Column {
        id:words
        x:15;y:12;width:parent.width-30;spacing:6
        Txt {text:card.entry.name||"";strong:true;font.pixelSize:16;color:"white";width:parent.width;wrapMode:Text.Wrap}
        Txt {text:card.entry.english||"";color:"#94e7dc";width:parent.width;wrapMode:Text.Wrap;font.pixelSize:13}
        Txt {text:card.entry.meaning||"";color:"white";width:parent.width;wrapMode:Text.Wrap;lineHeight:1.21;font.pixelSize:13}
        Rectangle {width:parent.width;height:1;color:"#445766"}
        Txt {text:"Пример из жизни";strong:true;color:"#94e7dc";font.pixelSize:12}
        Txt {text:card.entry.life||card.entry.example||"";color:"#e1ebf3";width:parent.width;wrapMode:Text.Wrap;lineHeight:1.18;font.pixelSize:13}
        Txt {text:"F1    Теория и практика по теме";color:"#94e7dc";strong:true;font.pixelSize:12;topPadding:2}
    }
}
