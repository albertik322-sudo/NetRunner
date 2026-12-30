pragma ComponentBehavior: Bound
import QtQuick

// One sweep owns the timing for both the stars and the drawing. No animation
// clock survives a closed result sheet, even if it is dismissed mid-gesture.
Image {
    id:cat
    objectName:"successCat"
    required property bool trophy
    required property bool lively
    required property real sweep

    width:84;height:84
    source:trophy?"qrc:/art/netcat/actions/trophy.png":"qrc:/art/netcat/success.png"
    sourceSize:trophy?Qt.size(192,192):Qt.size(256,256)
    fillMode:Image.PreserveAspectFit;mipmap:true
    Accessible.ignored:true

    // A little anticipation, then a short lift. Leave room for the lower
    // points of the stars above the ears, including their completion pulse.
    readonly property real beat:visible&&lively&&Theme.motion&&status===Image.Ready?
        Math.max(0,Math.min(1,sweep)):1
    readonly property real reveal:Math.min(1,beat*2)
    readonly property real lift:beat<1?Math.sin(Math.PI*beat):0
    transform:Translate {y:5*(1-cat.reveal)*(1-cat.reveal)-(cat.trophy?5:4)*cat.lift}
    rotation:beat<1?(trophy?-1.8:2.4)*Math.sin(2*Math.PI*beat):0
    scale:1-.14*(1-reveal)*(1-reveal)
    opacity:.6+.4*reveal

    // Two narrow diamonds give each reflection fine, tapered tips.
    component Ray:Item {
        id:ray
        property bool horizontal:false
        anchors.fill:parent
        transform:Scale {
            origin.x:ray.width/2;origin.y:ray.height/2
            xScale:ray.horizontal ? 1 : .14
            yScale:ray.horizontal ? .14 : 1
        }
        Rectangle {
            anchors.centerIn:parent
            width:parent.width*Math.SQRT1_2;height:width
            rotation:45;color:"white";antialiasing:true
        }
    }

    component Glint:Item {
        required property real strength
        required property color tint
        required property real cx
        required property real cy
        x:cx-width/2;y:cy-height/2
        height:width
        visible:strength>0
        scale:strength
        opacity:Math.min(1,2*strength)
        rotation:27-16*strength
        Rectangle {anchors.centerIn:parent;width:parent.width*.8;height:width;radius:width/2;color:parent.tint;opacity:.42}
        Ray {}
        Ray {horizontal:true}
        Rectangle {anchors.centerIn:parent;width:parent.width*.25;height:width;rotation:45;color:"white";antialiasing:true}
    }

    Loader {
        active:cat.beat<1
        anchors.fill:parent
        sourceComponent:Item {
            id:action
            objectName:"awardMotion"
            // Coordinates below are in the two original square illustrations.
            readonly property real px:width/(cat.trophy?192:256)
            readonly property real t:cat.beat
            readonly property real travel:Math.min(1,Math.max(0,(t-.09)/.65))
            Glint {
                width:9;tint:Theme.starOutline
                cx:(cat.trophy?118:162)*action.px;cy:(cat.trophy?60:102)*action.px
                strength:action.t<.38?Math.sin(Math.PI*action.t/.38):0
            }
            Item {
                objectName:"checkStroke"
                visible:!cat.trophy
                opacity:Math.min(1,(1-action.t)*4)
                // Follow the centre of the mint mark, clearing both paws.
                Rectangle {
                    x:77*action.px;y:181*action.px-height/2
                    transformOrigin:Item.Left;rotation:45
                    width:57*action.px*Math.min(1,action.travel/.38)
                    height:2;radius:1;color:"#d6fff1";antialiasing:true
                }
                Rectangle {
                    x:117*action.px;y:221*action.px-height/2
                    transformOrigin:Item.Left;rotation:-44.2
                    width:94*action.px*Math.max(0,(action.travel-.38)/.62)
                    height:2;radius:1;color:"#d6fff1";antialiasing:true
                }
            }
            Item {
                objectName:"cupReflection"
                visible:cat.trophy
                x:94*action.px;y:110*action.px
                width:9;height:35*action.px
                opacity:.52*cat.lift
                transform:Translate {x:23*action.px*action.travel}
                rotation:15
                Rectangle {width:3.5;height:parent.height;radius:1.75;color:"#fff8dc";antialiasing:true}
                Rectangle {x:5;y:1;width:1.4;height:parent.height*.76;radius:.7;color:"#fff8dc";antialiasing:true}
            }
            Glint {
                objectName:"awardSparkle"
                width:cat.trophy?17:14
                tint:cat.trophy?"#ffd14a":Theme.trace
                cx:(cat.trophy?131:184)*action.px;cy:(cat.trophy?110:156)*action.px
                strength:Math.sin(Math.PI*Math.max(0,(action.t-.69)/.31))
            }
        }
    }
}
