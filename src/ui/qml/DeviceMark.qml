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
    property MouseArea hoverArea:null
    property bool scrolling:false
    property int turn:0
    active:visible&&!!kind&&Theme.palette.includes(kind)
    width:size;height:size
    sourceComponent:Component {
        Item {
            Equipment {
                id:face
                anchors.centerIn:parent
                scale:Math.min(preview.size/width,preview.size/height)
                graph:({overview:true,zoom:1,portStates:{},linkIds:{},active:{wire:0}})
                item:({type:preview.kind,power:preview.powered,wireless:preview.radio,equipment:preview.hardware})
                selected:false;over:false;warning:false;passing:false;hoveredPort:""
                // The existing row owns hover, clicks and dragging. Create only
                // the one preview under the pointer, after a short dwell.
                Loader {
                    enabled:false
                    active:!!preview.hoverArea?.containsMouse&&preview.visible&&preview.powered
                           &&!preview.scrolling&&Theme.motion
                    sourceComponent:Component {
                        Item {
                            id:visit
                            readonly property bool down:!!preview.hoverArea?.pressed
                            onDownChanged:if(down)visible=false
                            Component.onCompleted:if(down)visible=false
                            Component {id:glow;DeviceArrival {graph:null;tile:face;nodeKey:0;kind:preview.kind}}
                            Timer {
                                interval:105;running:true
                                onTriggered:{
                                    if(!visit.visible||visit.down)return
                                    if(glow.createObject(visit,{variant:preview.turn}))
                                        preview.turn=(preview.turn+1)%3
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
