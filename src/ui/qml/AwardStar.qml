import QtQuick

Item {
    id:mark
    property int size:18
    property real part:1
    implicitWidth:size
    implicitHeight:size

    // Clip only the earned area. Keep the entire stroke above it so that
    // a partial and a completed star have exactly the same outline.
    Item {
        visible:mark.part>0
        width:mark.size*mark.part;height:mark.size
        clip:mark.part<1
        Glyph {symbol:"award-face";size:mark.size;ink:Theme.starFill}
    }
    Glyph {
        symbol:"award-rim";size:mark.size;ink:Theme.starOutline
        opacity:mark.part>0?1:.8
    }
}
