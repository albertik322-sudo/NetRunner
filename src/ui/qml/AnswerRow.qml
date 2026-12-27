import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Rectangle {
    id:row
    required property string modelData
    required property int index
    required property bool chosen
    required property bool correct
    property string prefix:"answer"
    property string termPrefix:"quizTerm-"
    signal picked(int number)
    function focusAnswer(){button.forceActiveFocus(Qt.TabFocusReason)}
    height:Math.max(42,word.implicitHeight+18)
    radius:5
    color:chosen?(row.correct?Theme.success:Theme.tint):overRow.hovered?Theme.hover:Theme.paper
    border.width:button.visualFocus?2:1
    border.color:chosen?(row.correct?Theme.green:Theme.accent):button.visualFocus?Theme.ink:Theme.edge
    RowLayout {
        id:labelRow
        anchors.fill:parent;anchors.leftMargin:12;anchors.rightMargin:10;spacing:9
        Txt {text:["А","Б","В"][row.index];strong:true;color:row.chosen?(row.correct?Theme.green:Theme.accent):Theme.sub;font.pixelSize:13}
        Para {id:word;termLayer:button;termOffsetX:labelRow.x+x;termOffsetY:labelRow.y+y;termPrefix:row.termPrefix;text:row.modelData;muted:false;Layout.fillWidth:true}
        Item {
            Layout.preferredWidth:16;Layout.preferredHeight:16
            Glyph {symbol:row.chosen?(row.correct?"check":"arrow-counter-clockwise"):"";size:16;ink:row.correct?Theme.green:Theme.accent}
        }
    }
    // Place the native hit target above the read-only text. A text
    // editor can capture presses even with selection disabled.
    AbstractButton {
        id:button
        anchors.fill:parent
        objectName:row.prefix+row.index
        readonly property bool marked:row.chosen
        text:row.modelData
        focusPolicy:Qt.StrongFocus
        Accessible.role:Accessible.RadioButton
        Accessible.name:["А","Б","В"][row.index]+". "+row.modelData
        Accessible.checked:row.chosen
        background:null
        contentItem:null
        hoverEnabled:false
        HoverHandler {id:overRow;cursorShape:Qt.PointingHandCursor;blocking:false}
        onClicked:{
            if(Theme.bubble)Theme.bubble.leave(null)
            row.picked(row.index)
        }
        Keys.onReturnPressed:click()
        Keys.onEnterPressed:click()
    }
}
