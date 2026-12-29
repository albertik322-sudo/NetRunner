import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Column {
    id:stackFigure
    required property var info
    required property string entry
    readonly property bool osi:info.id==="osi"
    property int chosen:osi&&/^l[1-7]$/.test(entry)?7-Number(entry[1]):Math.max(0,info.rows.findIndex(r=>r[3]?.split(" ").includes(entry)))
    spacing:9
    RowLayout {
        width:parent.width
        Txt {text:stackFigure.info.title;strong:true;Layout.fillWidth:true}
        Txt {text:stackFigure.osi?"Выберите уровень":"Выберите поле";small:true;muted:true}
    }
    RowLayout {
        width:parent.width;spacing:2
        Repeater {
            model:stackFigure.info.rows
            delegate:AbstractButton {
                id:field
                required property var modelData
                required property int index
                objectName:"diagramField"+index
                readonly property bool selected:index===stackFigure.chosen
                // Long layer names use spare space from short neighbours.
                // Keep the text metrics stable when switching selection.
                Layout.fillWidth:true;Layout.preferredHeight:73
                Layout.minimumWidth:Math.ceil(caption.implicitWidth)+12
                Layout.preferredWidth:Math.max(84,Layout.minimumWidth)
                hoverEnabled:true;focusPolicy:Qt.StrongFocus;text:modelData[1]+", "+modelData[0]
                background:Rectangle {
                    radius:4;color:field.selected?Theme.success:field.hovered?Theme.hover:Theme.paper
                    border.color:field.visualFocus?Theme.accent:field.selected?Theme.green:Theme.edge
                }
                contentItem:Column {
                    topPadding:11;spacing:5
                    Txt {text:field.modelData[0];font.pixelSize:16;strong:true;anchors.horizontalCenter:parent.horizontalCenter;color:field.selected?Theme.green:Theme.sub}
                    Txt {
                        id:caption;text:field.modelData[1];anchors.horizontalCenter:parent.horizontalCenter
                        font.pixelSize:12;font.weight:Font.Medium;color:field.selected?Theme.green:Theme.ink
                    }
                }
                HoverHandler {cursorShape:Qt.PointingHandCursor}
                onClicked:{stackFigure.chosen=index;uiAudio.play("select")}
                Keys.onReturnPressed:click()
                Keys.onEnterPressed:click()
            }
        }
    }
    Txt {width:parent.width;wrapMode:Text.Wrap;lineHeight:1.2;font.pixelSize:13;text:stackFigure.info.rows[stackFigure.chosen][2]}
}
