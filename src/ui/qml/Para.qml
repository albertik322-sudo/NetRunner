import QtQuick

// Plain text and UTF-16 offsets also work with pasted CLI output, Russian
// inflections and surrogate pairs. Only matched fragments get a hover area.
TextEdit {
    id:copy
    property string termPrefix:"term-"
    // A button can own the term hit areas while its text stays below the
    // click target. Handles are hover-only. The button receives every press.
    property Item termLayer:copy
    property real termOffsetX:0
    property real termOffsetY:0
    property bool mono:false
    property bool small:false
    property bool strong:false
    property bool muted:true
    property real lineHeight:1.24
    property bool define:true
    property var followTerm:null
    readonly property bool annotated:define && Theme.definitions && !Theme.examMode && visible && width>0
    readonly property var ranges:annotated ? lexicon.spans(text) : []
    property var fragments:[]
    width:parent ? parent.width : 0
    color:muted ? Theme.sub : Theme.ink
    readOnly:true
    selectByMouse:false
    activeFocusOnPress:false
    focusPolicy:Qt.NoFocus
    cursorVisible:false
    wrapMode:TextEdit.Wrap
    textFormat:TextEdit.PlainText
    font.family:mono ? Theme.mono : Theme.family
    font.pixelSize:small ? 12 : 13
    font.weight:strong ? Font.DemiBold : Font.Normal
    selectionColor:Theme.action
    selectedTextColor:"white"
    renderType:TextEdit.QtRendering
    Accessible.role:Accessible.StaticText
    FontMetrics {id:metrics;font:copy.font}
    function format(){
        if(!visible||!fragments||!ranges||!textDocument)return
        // A ListView can detach a delegate's context before its final
        // callLater runs, even while the text item still has a parent.
        if(typeof paragraphs==="undefined")return
        if(!length){if(fragments.length)fragments=[];return}
        paragraphs.spacing(textDocument,lineHeight)
        if(!ranges?.length){if(fragments?.length)fragments=[];return}
        let result=[]
        for (let word of ranges) {
            // The recycled dictionary delegate can still expose its old string
            // while Qt has released the document. Re-evaluate on length change.
            if(word.start<0||word.end>length||word.end>text.length)continue
            let from=word.start
            while(from<word.end) {
                let first=positionToRectangle(from),to=word.end
                let last=positionToRectangle(to)
                if(first.y!==last.y) {
                    let i=from+1
                    while(i<to&&positionToRectangle(i).y===first.y)i++
                    to=i
                    while(to>from+1&&text[to-1].trim()==="")to--
                    last=positionToRectangle(to)
                    if(last.y!==first.y){
                        let prev=positionToRectangle(to-1)
                        last=Qt.rect(prev.x+metrics.advanceWidth(text[to-1]),prev.y,1,prev.height)
                    }
                }
                if(last.x>first.x)result.push({x:first.x,y:first.y,w:last.x-first.x,h:first.height,i:word.index})
                from=to
                while(from<word.end&&!text[from].trim())from++
            }
        }
        fragments=result
    }
    onTextChanged:Qt.callLater(format)
    onLengthChanged:Qt.callLater(format)
    onRangesChanged:Qt.callLater(format)
    onWidthChanged:Qt.callLater(format)
    onFontChanged:Qt.callLater(format)
    onLineHeightChanged:Qt.callLater(format)
    onVisibleChanged:if(visible)Qt.callLater(format)
    Component.onCompleted:Qt.callLater(format)
    Repeater {
        parent:copy.termLayer
        model:copy.fragments
        delegate:Item {
            id:area
            required property var modelData
            readonly property int termIndex:modelData.i
            objectName:copy.termPrefix+lexicon.entries[termIndex].key
            x:modelData.x+copy.termOffsetX;y:modelData.y+copy.termOffsetY;width:modelData.w;height:modelData.h
            Image {
                anchors.bottom:parent.bottom
                anchors.bottomMargin:Math.max(1,Math.floor(metrics.descent)-2)
                width:parent.width;height:1;opacity:hover.hovered?1:0.65
                source:"image://symbols/dotted/"+String(hover.hovered ? Theme.accent : copy.color).slice(-6)
                fillMode:Image.TileHorizontally
                smooth:false
            }
            HoverHandler {
                id:hover
                cursorShape:copy.followTerm?Qt.PointingHandCursor:Qt.WhatsThisCursor
                onHoveredChanged:{
                    let card=Theme.bubble
                    if(!card)return
                    if(hovered)card.ask(area)
                    else card.leave(area)
                }
            }
            TapHandler {
                enabled:!!copy.followTerm
                onTapped:if(copy.followTerm)copy.followTerm(lexicon.entries[area.termIndex].key)
            }
            onVisibleChanged:if(!visible&&Theme.bubble)Theme.bubble.leave(area)
            Component.onDestruction:if(Theme.bubble)Theme.bubble.leave(area)
        }
    }
}
