import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Column {
    id:shelf
    required property var app
    property int uid:app.selected
    property var listing:app.info.files||[]
    property bool binary:false
    property string original:""
    spacing:11
    function open(name){
        let data=sim.fileData(uid,name)
        filename.text=data.name||""
        original=filename.text
        binary=!!data.binary
        content.text=binary?"Двоичный файл, "+data.size+" байт. Его можно передать по сети.":data.text||""
    }
    RowLayout{
        width:parent.width
        Txt {text:"Виртуальный диск";strong:true;Layout.fillWidth:true}
        Btn {compact:true;text:"Новый";symbol:"file-plus";onClicked:shelf.open("")}
    }
    Para {visible:!shelf.listing.length;text:"Здесь можно создать текстовый файл или принять его по сети. Диск хранится внутри схемы."}
    Repeater {
        model:shelf.listing
        delegate:Rectangle {
            id:row
            required property var modelData
            width:parent.width;height:35;radius:5;color:hit.containsMouse?Theme.hover:shelf.original===modelData.name?Theme.tint:Theme.desk
            RowLayout{
                anchors.fill:parent;anchors.leftMargin:9;anchors.rightMargin:10;spacing:8
                Glyph {symbol:"file-text";size:18;ink:Theme.sub}
                Txt {text:row.modelData.name;elide:Text.ElideMiddle;Layout.fillWidth:true;font.pixelSize:13;strong:shelf.original===text}
                Txt {text:row.modelData.size+" Б";small:true;muted:true}
            }
            MouseArea {id:hit;anchors.fill:parent;cursorShape:Qt.PointingHandCursor;hoverEnabled:true;onClicked:shelf.open(row.modelData.name)}
        }
    }
    Field {id:filename;width:parent.width;placeholderText:"Имя файла, например lab.txt";maximumLength:80;readOnly:shelf.binary}
    Memo {id:content;width:parent.width;readOnly:shelf.binary;mono:true;placeholderText:"Содержимое файла";height:159}
    RowLayout {
        width:parent.width
        Btn {primary:true;symbol:"floppy-disk";enabled:filename.text.trim()!==""&&!shelf.binary;text:"Записать";Layout.fillWidth:true;onClicked:{
            if(sim.configure(shelf.uid,{op:"file",name:filename.text,text:content.text})){
                shelf.original=filename.text.trim()
                app.message("Файл записан на виртуальный диск")
            }
        }}
        Btn {symbol:"trash";danger:true;enabled:!!shelf.original&&filename.text===shelf.original;help:"Удалить выбранный файл";onClicked:{
            if(sim.configure(shelf.uid,{op:"file",name:shelf.original,remove:true}))shelf.open("")
        }}
    }
    Rule {}
    Txt {text:"Часы устройства";strong:true}
    Para {text:{let t=app.heartbeat;return sim.clockText(shelf.uid)}mono:true}
    Column {
        visible:!!app.info.services?.syslog;width:parent.width;spacing:9
        Rule {}
        Txt {text:"Журнал Syslog";strong:true}
        Memo {width:parent.width;readOnly:true;mono:true;height:185;text:{let t=app.heartbeat;return visible?sim.logText(shelf.uid):""}}
    }
}
