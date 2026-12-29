import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Column {
    id:sheet
    required property var app
    readonly property string phase:updater.state
    readonly property bool offer:updater.available && (phase==="available"||phase==="ready")
    readonly property bool inFlight:phase==="downloading"
    readonly property bool hasNotes:offer||inFlight||(phase==="checking"&&updater.available)
    readonly property real fraction:updater.size>0?Math.min(1,updater.received/updater.size):0
    function megabytes(n){return (n/1048576).toFixed(1).replace(".",",")+" МБ"}
    spacing:16
    objectName:"updateSheet"
    // Popup handles Escape for keyboard and mouse focus alike.
    RowLayout{
        width:parent.width;spacing:10
            Txt {text:Application.displayName+" "+Qt.application.version;muted:true}
        Glyph {visible:sheet.hasNotes;symbol:"arrow-right";size:17;ink:Theme.sub}
        Txt {visible:sheet.hasNotes;text:updater.version;strong:true;font.pixelSize:16;objectName:"releaseVersion"}
        Item {Layout.fillWidth:true}
        Txt {
            visible:sheet.hasNotes;text:sheet.phase==="ready"?"Проверено":sheet.megabytes(updater.size)
            muted:true;mono:true;small:true;color:sheet.phase==="ready"?Theme.green:Theme.sub
        }
    }
    Flickable {
        id:view;width:parent.width;visible:sheet.hasNotes
        contentWidth:width;contentHeight:list.implicitHeight
        height:Math.min(238,contentHeight)
        boundsBehavior:Flickable.StopAtBounds;clip:true
        ScrollBar.vertical:ScrollBar {}
        Column {
            id:list;width:view.width-10;spacing:11
            Repeater {
                model:sheet.hasNotes?updater.notes:[]
                delegate:RowLayout {
                    required property string modelData
                    required property int index
                    objectName:"changeNote"+index
                    width:list.width;spacing:10
                    Rectangle {
                        implicitWidth:5;implicitHeight:5;radius:3;color:Theme.accent
                        Layout.leftMargin:3;Layout.alignment:Qt.AlignTop;Layout.topMargin:8
                    }
                    Txt {text:modelData;wrapMode:Text.Wrap;lineHeight:1.28;Layout.fillWidth:true}
                }
            }
        }
    }
    Column {
        visible:sheet.inFlight;width:parent.width;spacing:8
        RowLayout{
            width:parent.width
            Txt {text:sheet.megabytes(updater.received)+" из "+sheet.megabytes(updater.size);muted:true;Layout.fillWidth:true}
            Txt {text:Math.floor(100*sheet.fraction)+" %";strong:true;mono:true;objectName:"updateProgress"}
        }
        Rectangle {
            width:parent.width;height:6;radius:3;color:Theme.edge
            Accessible.role:Accessible.ProgressBar;Accessible.name:"Получение обновления"
            Rectangle {width:parent.width*sheet.fraction;height:parent.height;radius:3;color:Theme.green}
        }
    }
    RowLayout {
        width:parent.width;spacing:9;visible:sheet.phase==="error"
        Glyph {symbol:"warning";size:19;ink:Theme.accent}
        Txt {text:updater.failureStage;strong:true;Layout.fillWidth:true;objectName:"updateFailureStage"}
        Txt {text:updater.failureCode;mono:true;small:true;muted:true;objectName:"updateFailureCode"}
    }
    Txt {
        width:parent.width;wrapMode:Text.Wrap;lineHeight:1.26;muted:sheet.hasNotes
        objectName:"updateDetail"
        text:{
            if(sheet.phase==="error")return updater.detail
            if(sheet.phase==="checking")return "Проверяем, появилась ли новая версия…"
            if(sheet.phase==="current")return "У вас последняя версия NetRunner."
            if(sheet.phase==="installing")return "Установка обновления…"
            if(sheet.hasNotes)return (updater.portable?"Обновим переносную копию в этой же папке. ":"")+
                "NetRunner перезапустится после установки. Сохранённые схемы и прогресс останутся на компьютере."
            return "Проверьте, есть ли новая версия для Windows."
        }
    }
    Rule {width:parent.width}
    RowLayout {
        width:parent.width;spacing:10
        Btn {
            visible:sheet.phase==="error"||sheet.phase==="current";symbol:"bug";fg:sheet.phase==="error"?Theme.accent:Theme.sub
            objectName:sheet.phase==="error"?"reportUpdateFailure":"reportUpdateCheck"
            text:"Сообщить о проблеме";help:"Посмотреть, сохранить или отправить диагностику обновления  ·  Ctrl+F12"
            onClicked:sheet.app.reportUpdate(false)
        }
        Item {Layout.fillWidth:true}
        Btn {
            visible:sheet.phase!=="installing"
            text:sheet.offer?"Не сейчас":sheet.inFlight?"Отменить загрузку":sheet.phase==="checking"?"Отмена":"Закрыть"
            objectName:"laterUpdate"
            onClicked:{
                if(sheet.inFlight||sheet.phase==="checking")updater.cancel()
                sheet.app.dismissUpdate()
            }
        }
        Btn {
            primary:true
            visible:sheet.offer||sheet.phase==="error"||sheet.phase==="idle"
            symbol:sheet.offer?"download-simple":"arrows-clockwise";objectName:"applyUpdate"
            text:sheet.phase==="ready"?"Установить":sheet.offer?"Обновить":sheet.phase==="error"?"Повторить":"Проверить"
            onClicked:{
                if(updater.available)updater.download()
                else updater.check()
            }
        }
    }
}

