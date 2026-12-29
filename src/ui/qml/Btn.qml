import QtQuick
import QtQuick.Controls
AbstractButton {
    id: b
    objectName: text || help
    property string symbol: ""
    property string help: ""
    property string helpArt: ""
    property string sound:"tap"
    onClicked:{incident.control(b,"button");if(sound)uiAudio.play(sound)}
    property bool primary: false
    property bool active: false
    property bool danger: false
    property bool inverse: false
    property bool outline: false
    property bool alignLeft: false
    property bool compact: false
    readonly property bool inStrip: !!parent?.animatedTabs
    property int glyphSize: compact ? 17 : 19
    property color fg: primary ? "white" : danger ? Theme.red : inverse ? "#edf4fa" : active ? Theme.accent : Theme.ink
    property color iconInk: fg
    implicitWidth: Math.max(implicitHeight,row.implicitWidth + (compact ? 14 : 22))
    implicitHeight: compact ? 30 : 36
    opacity: enabled ? 1 : 0.43
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: text || help
    Accessible.description:help
    onHoveredChanged:Theme.explainHover(b,help)
    onPressed:if(Theme.tip)Theme.tip.leave(b)
    background: Rectangle {
        radius: 5
        color: b.primary ? (b.down ? "#00494e" : b.hovered ? "#005e61" : Theme.action)
             : b.inverse ? (b.down || b.active ? "#435362" : b.hovered ? "#314250" : "transparent")
             : b.down ? Theme.edge : b.inStrip ? "transparent" : b.active ? Theme.tint : b.hovered ? Theme.hover : "transparent"
        Behavior on color {enabled:Theme.motion&&b.visible&&!b.inStrip;ColorAnimation {duration:b.down?42:95;easing.type:Easing.OutCubic}}
        border.width: b.visualFocus ? 2 : b.outline ? 1 : 0
        border.color: b.visualFocus ? (b.inverse ? "white" : Theme.accent) : (b.inverse ? "#596771" : Theme.edge)
    }
    contentItem: Item {
        Row {
            id: row
            anchors.verticalCenter: parent.verticalCenter
            x: b.alignLeft ? 10 : Math.round((parent.width-width)/2)
            spacing: 7
            anchors.verticalCenterOffset:b.down?1:0
            Behavior on anchors.verticalCenterOffset {enabled:Theme.motion;NumberAnimation {duration:b.down?45:105;easing.type:Easing.OutCubic}}
            Glyph {
                symbol:b.symbol;size:b.glyphSize;ink:b.iconInk;anchors.verticalCenter:parent.verticalCenter
                // The header has a dark background in both themes. Keep
                // explicit status colours on selected or unavailable actions.
                readonly property bool twoTone:(b.inverse||b.hovered||b.visualFocus)&&
                    b.symbol!=="x"&&!b.symbol.startsWith("corners-")&&!b.symbol.startsWith("caret-")
                treatment:!b.enabled||b.active||b.primary||b.danger||b.iconInk!==b.fg?""
                          :(b.inverse||Theme.dark?"dark":"light")+(twoTone?"-duo":"")
                scale:Theme.motion?(b.down?0.92:b.hovered?1.09:1):1
                Behavior on scale {enabled:Theme.motion;NumberAnimation {duration:b.down?55:125;easing.type:Easing.OutCubic}}
            }
            Txt {
                text: b.text; visible: !!text; color: b.fg
                font.pixelSize: b.compact ? 12 : 13
                font.weight: b.primary || b.active ? Font.DemiBold : Font.Medium
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
    HoverHandler {cursorShape: Qt.PointingHandCursor}
}
