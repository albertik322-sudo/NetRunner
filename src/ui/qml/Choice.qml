pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
ComboBox {
    id: c
    property string help:""
    property real listWidth:width
    onActivated:{incident.control(c,"choice");uiAudio.play("select")}
    hoverEnabled:true
    Accessible.description:help
    onHoveredChanged:{
        const value=selection.truncated?displayText:""
        Theme.explainHover(c,down?"":value&&help&&value!==help?value+"\n"+help:value||help)
    }
    onDownChanged:if(down&&Theme.tip)Theme.tip.leave(c)
    implicitWidth: 146; implicitHeight: 36
    leftPadding: 10;rightPadding: 29
    font.family: Theme.family; font.pixelSize: 13
    indicator: Glyph {symbol: "caret-down";size: 16;x:c.width-24;y:Math.round((c.height-height)/2)}
    contentItem: Txt {id:selection;text:c.displayText;font:c.font;elide:Text.ElideRight}
    FontMetrics {id:metrics;font:c.font}
    background: Rectangle {radius: 5;border.color: c.visualFocus ? Theme.accent : Theme.edge;color: c.hovered ? Theme.hover : Theme.desk}
    delegate: ItemDelegate {
        id:option
        required property int index
        width:c.popup.availableWidth
        leftPadding:10;rightPadding:12
        height:Math.max(34,Math.ceil(optionLabel.implicitHeight)+12)
        contentItem: Txt {id:optionLabel;text:c.textAt(option.index);font.pixelSize:13;wrapMode:Text.Wrap}
        background: Rectangle {color:option.hovered||c.highlightedIndex===option.index?Theme.hover:Theme.paper}
    }
    popup: Popup {
        property real measuredWidth:0
        // Measure once when opening. Very large node lists stay virtualised.
        onAboutToShow:{
            let widest=0
            for(let i=0;i<Math.min(c.count,96);++i)
                widest=Math.max(widest,metrics.advanceWidth(c.textAt(i)))
            if(c.count>96)widest=Math.max(widest,380,metrics.advanceWidth(c.currentText))
            measuredWidth=Math.min(620,Math.ceil(widest)+34)
        }
        x:c.width-width;y:c.height+3;width:Math.max(c.listWidth,measuredWidth);padding:3
        implicitHeight: Math.min(contentItem.implicitHeight+6,270)
        margins: 8
        contentItem: ListView {clip: true;implicitHeight: contentHeight; model: c.popup.visible ? c.delegateModel : null;currentIndex: c.highlightedIndex;ScrollIndicator.vertical: ScrollIndicator {}}
        background: Rectangle {color:Theme.paper;radius:5;border.color:Theme.edge}
    }
}
