import QtQuick
import QtQuick.Controls
ComboBox {
    id: c
    property string help:""
    property real listWidth:width
    onActivated:{incident.control(c,"choice");uiAudio.play("select")}
    hoverEnabled:true
    Accessible.description:help
    onHoveredChanged:Theme.explainHover(c,!down?help:"")
    onDownChanged:if(down&&Theme.tip)Theme.tip.leave(c)
    implicitWidth: 146; implicitHeight: 36
    leftPadding: 10;rightPadding: 29
    font.family: Theme.family; font.pixelSize: 13
    indicator: Glyph {symbol: "caret-down";size: 16;x:c.width-24;y:Math.round((c.height-height)/2)}
    contentItem: Txt {text: c.displayText;font.pixelSize: 13;elide: Text.ElideRight}
    background: Rectangle {radius: 5;border.color: c.visualFocus ? Theme.accent : Theme.edge;color: c.hovered ? Theme.hover : Theme.desk}
    delegate: ItemDelegate {
        width: c.listWidth-6; height: 34
        contentItem: Txt {text:c.textAt(index);font.pixelSize: 13;elide: Text.ElideRight}
        background: Rectangle {color: parent.hovered || c.highlightedIndex===index ? Theme.hover : Theme.paper}
    }
    popup: Popup {
        x: c.width-c.listWidth; y: c.height+3; width: c.listWidth; padding: 3
        implicitHeight: Math.min(contentItem.implicitHeight+6,270)
        margins: 8
        contentItem: ListView {clip: true;implicitHeight: contentHeight; model: c.popup.visible ? c.delegateModel : null;currentIndex: c.highlightedIndex;ScrollIndicator.vertical: ScrollIndicator {}}
        background: Rectangle {color:Theme.paper;radius:5;border.color:Theme.edge}
    }
}
