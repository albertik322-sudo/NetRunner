pragma ComponentBehavior: Bound
import QtQuick

// Mounted on one LED for the lifetime of a single successful plug action.
// Local +X follows the wire. The far end faces back towards the near one.
Item {
    id:latch
    required property var network
    required property int side
    required property int link
    required property real room
    objectName:"cableLatch"+link+"-"+side
    anchors.centerIn:parent
    rotation:side?180:0
    visible:Theme.motion
    property real slide:1
    property real click:0
    property real release:0
    opacity:1-release

    // A ribbed strain relief and two jaws meet the existing status LED.
    // The light itself stays exposed so a blocked port keeps its colour.
    Item {
        x:7+(latch.room>36?13:5)*latch.slide
        visible:latch.room>=21
        Rectangle {
            y:-3.5;width:13;height:7;radius:2
            color:Theme.dark?"#122737":"#e7f2f3";border.color:Theme.accent
            Rectangle {x:7;y:2;width:1;height:3;color:Theme.accent}
            Rectangle {x:10;y:2;width:1;height:3;color:Theme.accent}
        }
        Repeater {
            model:2
            Rectangle {
                required property int index
                x:-1;y:(index?1:-1)*(3.5+3*latch.slide)-1;width:7;height:2
                radius:1;color:Theme.accent
            }
        }
    }
    Rectangle {
        anchors.centerIn:parent;width:14+14*latch.click;height:width;radius:width/2
        color:"transparent";border.width:1.6;border.color:Theme.accent
        opacity:Math.max(0,1-latch.slide)*Math.max(0,1-latch.click)
    }
    SequentialAnimation {
        running:true
        NumberAnimation {target:latch;property:"slide";to:0;duration:128;easing.type:Easing.InCubic}
        ParallelAnimation {
            NumberAnimation {target:latch;property:"click";to:1;duration:225;easing.type:Easing.OutQuad}
            SequentialAnimation {
                NumberAnimation {target:latch;property:"slide";to:.16;duration:50;easing.type:Easing.OutQuad}
                NumberAnimation {target:latch;property:"slide";to:0;duration:75;easing.type:Easing.InOutSine}
                NumberAnimation {target:latch;property:"release";to:1;duration:174;easing.type:Easing.InSine}
            }
        }
        ScriptAction {script:latch.destroy()}
    }
    Connections {target:latch.network;function onReset(){latch.destroy()}}
}
