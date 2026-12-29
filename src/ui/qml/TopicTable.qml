import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

Column {
    id:grid
    required property var info
    required property string entry
    property int chosen:Math.max(0,info.rows.findIndex(r=>r[4]?.split(" ").includes(entry)))
    spacing:3
    RowLayout {
        width:parent.width
        Txt {text:grid.info.title;strong:true;Layout.fillWidth:true;elide:Text.ElideRight}
        Txt {text:"Выберите строку";small:true;muted:true}
    }
    Row {
        width:parent.width;topPadding:4;bottomPadding:1
        Repeater {
            model:grid.info.headers
            Txt {
                required property string modelData
                required property int index
                text:modelData;font.pixelSize:12;muted:true;leftPadding:9
                width:parent.width*[.29,.29,.42][index];elide:Text.ElideRight
            }
        }
    }
    Repeater {
        model:grid.info.rows
        delegate:AbstractButton {
            id:row
            required property var modelData
            required property int index
            objectName:"comparison"+index
            readonly property bool selected:grid.chosen===index
            text:modelData.slice(0,3).join(", ");Accessible.name:text;Accessible.selected:selected
            width:parent.width;height:Math.max(30,cells.implicitHeight+8)
            hoverEnabled:true;focusPolicy:Qt.StrongFocus
            background:Rectangle {
                color:row.selected?Theme.success:row.hovered?Theme.hover:Theme.paper;radius:3
                border.width:row.visualFocus?2:0;border.color:Theme.accent
            }
            contentItem:Item {
                Row {
                    id:cells;width:parent.width;anchors.verticalCenter:parent.verticalCenter
                    Repeater {
                        model:row.modelData.slice(0,3)
                        Txt {
                            required property string modelData
                            required property int index
                            text:modelData;strong:index===0;wrapMode:Text.Wrap;color:row.selected?Theme.green:Theme.ink
                            font.pixelSize:13;leftPadding:9;rightPadding:4;width:parent.width*[.29,.29,.42][index]
                        }
                    }
                }
            }
            HoverHandler {cursorShape:Qt.PointingHandCursor}
            onClicked:{grid.chosen=index;uiAudio.play("select")}
            Keys.onReturnPressed:click()
            Keys.onEnterPressed:click()
        }
    }
    Txt {width:parent.width;wrapMode:Text.Wrap;text:grid.info.rows[grid.chosen][3];font.pixelSize:13;lineHeight:1.2;topPadding:5}
}
