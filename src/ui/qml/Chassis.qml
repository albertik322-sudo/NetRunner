import QtQuick

// Fixed mounting points and lamps live in Equipment. Each visible node creates
// just one front panel. Shapes remain sharp when the topology is zoomed in.
Loader {
    id:shell
    required property var tile
    readonly property string type:tile.kind
    readonly property bool on:!!tile.item.power
    readonly property bool detailed:tile.graph.zoom>=.70
    readonly property color trim:Theme.dark?"#839aa9":"#253e4e"
    readonly property color led:!on?"#778693":tile.passing?"#fff1c1":"#7beac2"
    sourceComponent:type==="router"||tile.sw?network:tile.server?storage:type==="pc"?display:hardware

    component Vent:Row {
        property int count:5
        spacing:2;visible:shell.detailed
        Repeater {model:parent.count;Rectangle {color:"#132e3c";width:1.6;height:6;radius:.7}}
    }
    Component {
        id:network
        Rectangle {
            property bool sw:shell.tile.sw
            color:sw?"#21595b":"#294b68";radius:4
            border.width:1.3;border.color:shell.trim
            Rectangle {x:2;y:2;width:parent.width-4;height:6;radius:2;color:"#2bffffff"}
            Rectangle {x:3;y:parent.height-5;width:parent.width-6;height:3;radius:1;color:"#500b1e2c"}
            Rectangle {x:7;y:10;width:5;height:2.6;radius:.8;color:shell.led}
            Glyph {
                x:parent.sw?5:Math.round((parent.width-size)*.5)
                y:parent.sw?15:9;size:parent.sw?23:29
                symbol:Theme.icons[shell.type]||"";ink:"#f4fbff"
            }
            Vent {anchors.right:parent.right;anchors.rightMargin:8;y:13;count:3;visible:shell.detailed&&!parent.sw}
            Vent {x:7;y:39;count:5;visible:shell.detailed&&parent.sw}
        }
    }
    Component {
        id:storage
        Rectangle {
            color:"#354c61";radius:4;border.color:shell.trim;border.width:1.5
            Rectangle {x:3;y:2;width:parent.width-6;height:5;color:"#617989";radius:1}
            Column {
                x:5;y:10;width:parent.width-10;spacing:2
                Repeater {
                    model:3
                    Rectangle {
                        required property int index
                        height:9;width:parent.width;radius:1.5
                        color:"#1b3143";border.color:"#698596";border.width:.8
                        Rectangle {x:4;y:3;width:parent.width*.52;height:2;radius:1;color:"#9bafc0"}
                        Rectangle {x:parent.width-9;y:3;width:4;height:3;color:index===0?shell.led:index===1?"#789bb4":"#435f75";radius:.8}
                    }
                }
            }
            Vent {x:7;y:43;count:7}
            Rectangle {x:6;y:parent.height-5;width:parent.width-12;height:2;color:"#172a3a";radius:1}
        }
    }
    Component {
        id:hardware
        Item {
            id:body
            readonly property bool access:shell.type==="ap"
            readonly property bool firewall:shell.type==="firewall"
            readonly property bool notebook:shell.type==="laptop"
            readonly property bool sensor:shell.type==="iot"
            readonly property var panel:shell.tile.item.equipment
            readonly property bool active:shell.on&&panel?.enabled!==false
            readonly property var point:({
                "laptop":[54,36],"camera":[38,24],"printer":[60,29.3],
                "phone":[56,9.3],"ap":[14,29],"firewall":[10.5,14.8],"iot":[53,38]
            })[shell.type]||[0,0]
            readonly property real originX:access||firewall?0:(width-70)/2
            Image {
                objectName:"hardware"+shell.tile.uid
                anchors.fill:parent
                cache:true;smooth:true;mipmap:true
                source:width>=58&&height>=53&&body.point[0]?
                    "image://hardware/"+shell.type+"/"+Math.round(width)+"/"+Math.round(height)+
                    (Theme.dark?"/d":"/l")+(shell.on?"/on":"/off")+(shell.detailed?"/fine":"/small"):""
            }
            Glyph {
                visible:body.firewall||body.access||(body.notebook&&shell.on)
                symbol:body.firewall?"shield-check":body.access?(shell.tile.item.wireless===false?"wifi-slash":"wifi-high"):shell.tile.radio?"wifi-high":"terminal"
                size:body.firewall?27:body.access?25:22
                ink:body.firewall?"#fff7ef":body.access?(shell.on?"#185672":"#73838c"):Theme.dark?"#dceefa":"#45647b"
                anchors.horizontalCenter:parent.horizontalCenter
                y:body.firewall?8:body.access?18:9
            }
            Rectangle {
                visible:body.point[0]!==0
                x:body.originX+body.point[0]-width/2;y:body.point[1]-height/2
                width:body.firewall?6.6:body.sensor||shell.type==="printer"?3.8:body.notebook?4:4.5
                height:body.firewall?2.8:body.notebook||shell.type==="phone"?1.8:3.8
                radius:height/2
                color:!body.active?"#596c77":body.sensor?(body.panel?.lamp?"#ffdb78":"#617e89"):
                      body.access?"#118699":shell.type==="camera"?"#106d64":shell.led
            }
            Loader {
                active:body.sensor&&shell.on
                x:body.originX+15;y:15;width:40;height:15
                sourceComponent:Component {
                    Item {
                        Txt {
                            objectName:"temperature"+shell.tile.uid
                            anchors.centerIn:parent
                            text:body.active?(((body.panel?.temperature??220)/10).toFixed(1)+"°"):"– –"
                            mono:true;strong:true;font.pixelSize:11;color:"#153e3d"
                        }
                    }
                }
            }
        }
    }
    Component {
        id:display
        Item {
            Rectangle {
                x:Math.round((parent.width-width)/2);y:1
                width:63;height:44;radius:4.2
                color:"#233c50";border.color:shell.trim;border.width:1.2
                Rectangle {
                    anchors.fill:parent;anchors.margins:4;anchors.bottomMargin:6;radius:1.5
                    color:!shell.on?"#182a36":Theme.dark?"#315a74":"#d4e5ef"
                    Glyph {visible:shell.on;anchors.centerIn:parent;symbol:shell.tile.radio?"wifi-high":"terminal";size:23;ink:Theme.dark?"#dceefa":"#45647b"}
                    Rectangle {x:parent.width-4;y:parent.height+1.8;width:4;height:2;color:shell.led;radius:.6}
                }
            }
            Rectangle {visible:!shell.tile.multiple;x:parent.width-21;y:43;width:19;height:13;color:"#2b4659";bottomLeftRadius:3;bottomRightRadius:3}
            Rectangle {
                x:parent.width*.5-5;y:44;width:10;height:9
                color:Theme.dark?"#91a7b5":"#476276"
            }
            Rectangle {
                anchors.horizontalCenter:parent.horizontalCenter;y:51
                width:31;height:4;radius:1.6
                color:Theme.dark?"#94a9b5":"#587387"
            }
        }
    }

}

