import QtQuick

// A line on a small topology. Render labels and equipment outside the line
// so their text stays horizontal regardless of travel direction.
Item {
    id:line
    required property point from
    required property point to
    property color ink:Theme.green
    property bool enabledPath:true
    property bool showArrow:true
    property bool backward:false
    property bool present:false
    property real fraction:0.5
    property int pad:24
    property bool photon:false
    readonly property real angle:Math.atan2(to.y-from.y,to.x-from.x)*180/Math.PI
    x:from.x;y:from.y
    width:Math.hypot(to.x-from.x,to.y-from.y);height:0
    transformOrigin:Item.Left;rotation:angle
    Rectangle {
        x:line.pad;y:-1;width:Math.max(0,line.width-line.pad*2);height:line.enabledPath?2:1.5
        color:line.enabledPath?line.ink:Theme.edge
    }
    Glyph {
        visible:line.showArrow&&line.enabledPath
        symbol:"caret-right";ink:line.ink;size:16
        rotation:line.backward?180:0
        x:line.backward?line.pad-4:line.width-line.pad-width+4;y:-height/2
    }
    Rectangle {
        visible:line.present&&line.enabledPath&&line.fraction>=0&&line.fraction<=1
        color:line.ink
        width:line.photon?10:24;height:line.photon?7:19;radius:line.photon?4:5
        readonly property real margin:line.photon?0:Math.min(line.width*.48,line.pad+17)
        x:margin+(line.backward?1-line.fraction:line.fraction)*(line.width-margin*2)-width/2;y:-height/2
        rotation:line.photon?0:-line.angle
        Glyph {visible:!line.photon;symbol:"envelope-simple";ink:Theme.dark?Theme.desk:"white";size:16;anchors.centerIn:parent}
    }
}
