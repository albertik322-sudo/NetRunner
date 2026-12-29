import QtQuick

// A terminal prompt with a single cursor blink. No idle animation.
Row {
    id:brand
    property int pixels:21
    readonly property string text:Application.displayName
    Accessible.role:Accessible.StaticText
    Accessible.name:text
    function confirmWrite(){if(visible&&Theme.motion)blink.restart()}
    Txt {
        objectName:"logoPrompt"
        text:brand.text.charAt(0);color:Theme.trace;mono:true;strong:true
        font.pixelSize:brand.pixels;anchors.baseline:name.baseline;Accessible.ignored:true
    }
    Txt {
        id:cursor
        text:brand.text.charAt(1);color:"#ff579e";mono:true;strong:true
        font.pixelSize:brand.pixels;anchors.baseline:name.baseline;Accessible.ignored:true
    }
    Txt {
        id:name;objectName:"logoType"
        text:brand.text.slice(2);color:"white"
        font.family:Theme.logoFamily;font.pixelSize:brand.pixels;font.weight:Font.ExtraBold
        Accessible.ignored:true
        // Nine-degree lean about the centre. The terminal prompt stays upright.
        readonly property real shear:Math.tan(Math.PI/20)
        transform:Matrix4x4 {
            matrix:Qt.matrix4x4(1,-name.shear,0,name.height*name.shear/2,
                                0,1,0,0,
                                0,0,1,0,
                                0,0,0,1)
        }
    }
    HoverHandler {blocking:false;onHoveredChanged:if(hovered)brand.confirmWrite()}
    SequentialAnimation {
        id:blink
        NumberAnimation {target:cursor;property:"opacity";to:.15;duration:73}
        PauseAnimation {duration:60}
        NumberAnimation {target:cursor;property:"opacity";to:1;duration:145;easing.type:Easing.OutCubic}
    }
}
