import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import "Experiments.js" as Samples
Item {
    id:gallery
    required property var app
    readonly property var matches:Samples.cases.filter(c=>(c.name+" "+c.scope+" "+c.intro).toLowerCase().includes(query.text.trim().toLowerCase()))
    readonly property var current:matches[examples.currentIndex]||null
    readonly property var network:current?sim.previewPreset(current.key):({})
    ColumnLayout {
        width:272;height:gallery.height;spacing:10
        Field {
            id:query;objectName:"galleryQuery";Layout.fillWidth:true;placeholderText:"Найти сеть или протокол"
            help:"Поиск по названию и описанию. Например, квартира или BGP."
            onTextChanged:{examples.currentIndex=gallery.matches.length?0:-1;examples.positionViewAtBeginning()}
            Keys.onPressed:event=>{
                if(event.key===Qt.Key_Up||event.key===Qt.Key_Down){
                    if(event.key===Qt.Key_Up)examples.decrementCurrentIndex();else examples.incrementCurrentIndex()
                    event.accepted=true
                }
            }
            onAccepted:if(gallery.current)gallery.app.loadPreset(gallery.current.key)
        }
        ListView {
            id:examples;objectName:"galleryNetworks"
            Layout.fillWidth:true;Layout.fillHeight:true;clip:true;spacing:3
            model:gallery.matches
            boundsBehavior:Flickable.StopAtBounds
            Component.onCompleted:{
                let i=gallery.matches.findIndex(s=>s.key===sim.presetKey)
                if(i>=0)currentIndex=i
            }
            ScrollBar.vertical:ScrollBar {}
            delegate:Rectangle {
                id:entry
                required property var modelData
                required property int index
                objectName:"gallery-"+modelData.key
                width:examples.width-10;height:57;radius:5
                color:ListView.isCurrentItem?Theme.tint:hovered.hovered?Theme.hover:Theme.paper
                Accessible.role:Accessible.ListItem
                Accessible.name:modelData.name
                Accessible.onPressAction:examples.currentIndex=index
                HoverHandler {id:hovered;cursorShape:Qt.PointingHandCursor}
                TapHandler {
                    onTapped:examples.currentIndex=entry.index
                    onDoubleTapped:gallery.app.loadPreset(entry.modelData.key)
                }
                Glyph {x:11;anchors.verticalCenter:parent.verticalCenter;size:22;symbol:entry.modelData.icon;ink:entry.ListView.isCurrentItem?Theme.accent:Theme.sub}
                Column {
                    x:44;width:parent.width-52;anchors.verticalCenter:parent.verticalCenter;spacing:4
                    Txt {text:entry.modelData.name;strong:true;width:parent.width;elide:Text.ElideRight;font.pixelSize:13}
                    Txt {text:entry.modelData.scope;small:true;muted:true;width:parent.width;elide:Text.ElideRight}
                }
            }
        }
        Btn {compact:true;text:"Курсы с заданиями";symbol:"graduation-cap";onClicked:app.modal="library"}
    }
    Rectangle {x:289;height:gallery.height;width:1;color:Theme.edge}
    ColumnLayout {
        visible:!!gallery.current;x:312;width:gallery.width-x;height:gallery.height;spacing:13
        Txt {text:gallery.network.title||"";font.pixelSize:19;strong:true;Layout.fillWidth:true;Layout.minimumWidth:0;elide:Text.ElideRight}
        Para {text:gallery.current?.intro||"";Layout.fillWidth:true;muted:false;font.pixelSize:14}
        TopologyPreview {topology:gallery.network;Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:145}
        ColumnLayout {
            Layout.fillWidth:true;spacing:7
            Txt {text:"Что можно попробовать";strong:true}
            Repeater {
                model:gallery.current?.steps||[]
                delegate:RowLayout {
                    required property var modelData
                    required property int index
                    Layout.fillWidth:true;spacing:5
                    Txt {text:index+1;small:true;color:Theme.sub;Layout.preferredWidth:18}
                    Txt {text:modelData[0];font.pixelSize:13;Layout.fillWidth:true;elide:Text.ElideRight}
                }
            }
        }
        RowLayout {
            Layout.fillWidth:true;spacing:12
            Para {text:"Откроется ваша копия. Можно менять любые настройки.";small:true;Layout.fillWidth:true}
            Btn {
                text:"Открыть схему";symbol:"arrow-right";primary:true;objectName:"launchPreset"
                enabled:!!gallery.network.title
                onClicked:app.loadPreset(gallery.current.key)
            }
        }
    }
    ColumnLayout {
        x:312;width:gallery.width-x;anchors.verticalCenter:parent.verticalCenter;visible:!gallery.current;spacing:12
        Txt {text:"Такая схема не найдена";strong:true;font.pixelSize:18}
        Para {text:"Попробуйте название устройства, протокол или часть названия.";Layout.fillWidth:true}
        Btn {text:"Показать все схемы";symbol:"arrow-left";onClicked:query.clear()}
    }
}

