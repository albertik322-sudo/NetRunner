import QtQuick
import QtQuick.Controls
Rectangle {
    id:rail;required property var app
    color:Theme.paper
    Rectangle {width:1;anchors.right:parent.right;height:parent.height;color:Theme.edge}
    Column {
        anchors.top:parent.top;anchors.topMargin:10;anchors.horizontalCenter:parent.horizontalCenter;spacing:rail.height<530?4:5
        Btn {symbol:"list-bullets";width:44;help:"Найти устройство на схеме";onClicked:rail.app.findDevice()}
        Rule {}
        Repeater {
            model:["pc","laptop","server","switch","router","ap"]
            delegate:Rectangle {
                id:entry
                required property string modelData
                width:44;height:app.viewHeight<710?31:app.viewHeight<790?37:44;radius:6
                color:app.tool===modelData?Theme.tint:drag.containsMouse?Theme.hover:"transparent"
                DeviceMark {
                    hoverArea:drag
                    kind:entry.modelData;size:app.viewHeight<710?28:32;anchors.centerIn:parent
                    scale:Theme.motion?(drag.pressed?0.93:drag.containsMouse?1.1:1):1
                    Behavior on scale {enabled:Theme.motion;NumberAnimation {duration:drag.pressed?65:155;easing.type:Easing.OutCubic}}
                }
                ToolTip.visible:drag.containsMouse&&!drag.pressed;ToolTip.delay:320;ToolTip.text:Theme.labels[entry.modelData]
                MouseArea{
                    id:drag;objectName:"palette"+entry.modelData;anchors.fill:parent;hoverEnabled:true;cursorShape:pressed?Qt.ClosedHandCursor:Qt.OpenHandCursor
                    onPressed:app.dragKind=entry.modelData
                    onPositionChanged:function(e){
                        if(!pressed)return
                        app.dragModifiers=e.modifiers
                        app.dragPoint=mapToItem(app.surface,e.x,e.y)
                        if(e.x>width)app.moving=true
                    }
                    onCanceled:{app.moving=false;app.dragKind=""}
                    onReleased:function(e){
                        let p=mapToItem(app.board,e.x,e.y)
                        if(app.moving&&app.board.contains(p))app.put(entry.modelData,app.board.worldX(p.x),app.board.worldY(p.y),e.modifiers)
                        else if(!app.moving){uiAudio.play(entry.modelData);app.changeTool(app.tool===entry.modelData?"select":entry.modelData)}
                        app.moving=false;app.dragKind=""
                    }
                }
            }
        }
        Btn {
            symbol:"dots-three";objectName:"moreEquipment";compact:true;width:44
            help:"Другие устройства, межсетевой экран и датчик"
            onClicked:{if(rail.app.tool==="cable")rail.app.cancelTool();rail.app.showPeripherals()}
        }
        Rule {}
        Btn {symbol:"plugs-connected";active:app.tool==="cable";help:"Подключить кабель";width:44;onClicked:app.changeTool(active?"select":"cable")}
        Btn {symbol:"gear";visible:app.tool==="cable";help:"Параметры кабеля";width:44;onClicked:app.showPalette(true)}
    }
    Column {
        anchors.bottom:parent.bottom;anchors.bottomMargin:8;anchors.horizontalCenter:parent.horizontalCenter;spacing:6
        Btn {helpArt:"new";symbol:"file-plus";help:"Новая схема";width:44;onClicked:app.loadExample(-1)}
        Btn {visible:app.fullPanel||!!sim.lesson.goal;symbol:"calculator";help:"Расчёт подсети";width:44;onClicked:app.openModal("calc")}
        Btn {visible:app.fullPanel&&!app.exam;symbol:"chalkboard-teacher";help:"Редактор заданий";width:44;onClicked:app.openModal("teacher")}
    }
}
