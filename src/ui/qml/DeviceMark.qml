import QtQuick

// Reuse the same chassis in the palette, inspector, previews and drag image.
// The equipment has no pointer handlers of its own.
Loader {
    id:preview
    required property string kind
    property int size:32
    property bool powered:true
    property var hardware:({})
    property bool radio:kind==="laptop"||kind==="ap"
    active:visible&&!!kind&&Theme.palette.includes(kind)
    width:size;height:size
    sourceComponent:Component {
        Item {
            Equipment {
                anchors.centerIn:parent
                scale:Math.min(preview.size/width,preview.size/height)
                graph:({overview:true,zoom:1,portStates:{},linkIds:{},active:{wire:0}})
                item:({type:preview.kind,power:preview.powered,wireless:preview.radio,equipment:preview.hardware})
                selected:false;over:false;warning:false;passing:false;hoveredPort:""
            }
        }
    }
}
