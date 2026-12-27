import QtQuick
import QtQuick.Layouts

// The two passive backgrounds move without changing button geometry. Mouse
// presses, focus and help targets always stay attached to the original tabs.
Item {
    id:strip
    default property alias buttons:bar.data
    property alias spacing:bar.spacing
    implicitWidth:bar.implicitWidth
    implicitHeight:bar.implicitHeight
    function find(flag){
        let all=bar.children
        for(let i=0;i<all.length;++i){
            const tab=all[i]
            if(tab.visible&&tab.enabled&&tab[flag])return tab
        }
        return null
    }
    readonly property var activeTab:find("active")
    readonly property var over:find("hovered")
    component Backdrop:Rectangle {
        required property var targetTab
        property bool warmed:false
        readonly property bool move:Theme.motion&&warmed&&!!targetTab&&opacity>0.05
        // Keep the last hover position while passing over a narrow gap.
        x:targetTab?targetTab.x:oldX
        width:targetTab?targetTab.width:oldWidth
        property real oldX:0
        property real oldWidth:0
        onXChanged:if(targetTab)oldX=x
        onWidthChanged:if(targetTab)oldWidth=width
        Component.onCompleted:warmed=true
        y:targetTab?targetTab.y:0
        height:targetTab?targetTab.height:strip.height
        opacity:targetTab?1:0
        radius:5
        Behavior on x {enabled:move;NumberAnimation {duration:145;easing.type:Easing.OutCubic}}
        Behavior on width {enabled:move;NumberAnimation {duration:145;easing.type:Easing.OutCubic}}
        Behavior on opacity {enabled:Theme.motion;NumberAnimation {duration:95;easing.type:Easing.OutQuad}}
    }
    Backdrop {objectName:strip.objectName+"Preview";color:Theme.hover;targetTab:strip.over===strip.activeTab?null:strip.over}
    Backdrop {objectName:strip.objectName+"Indicator";color:Theme.tint;targetTab:strip.activeTab}
    RowLayout {id:bar;anchors.fill:parent;spacing:3;property bool animatedTabs:true}
}
