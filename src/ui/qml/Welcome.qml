import QtQuick
import QtQuick.Layouts
RowLayout {
    id:intro
    required property var app
    readonly property var lesson:app.continueLesson
    readonly property int done:app.track.filter(d=>app.progress[d.id]?.complete).length
    readonly property bool began:done>0||!!app.progress[lesson?.id]?.draft
    spacing:27
    Rectangle{
        id:preview
        Layout.fillHeight:true;Layout.preferredWidth:312
        color:Theme.navy;radius:6
        Row{
            id:identity
            x:14;y:4;spacing:9
            Image {
                objectName:"welcomeNetCat";source:"qrc:/art/netcat/main.png"
                width:114;height:114;sourceSize:Qt.size(512,512)
                fillMode:Image.PreserveAspectFit;mipmap:true;Accessible.ignored:true
            }
            Column {
                anchors.verticalCenter:parent.verticalCenter;spacing:2
                Wordmark {objectName:"welcomeWordmark";pixels:22}
                Txt {objectName:"welcomeAuthor";text:"Разработчик  ·  raskek";color:Theme.trace;small:true}
            }
        }
        Item {
            id:map
            visible:app.demo
            anchors.left:parent.left;anchors.right:parent.right
            anchors.top:identity.bottom;anchors.bottom:divider.top
            readonly property var nodes:app.board.nodes
            readonly property var hop:app.currentHop
            function point(id){
                let d=nodes[id]
                if(!d)return Qt.point(0,0)
                return Qt.point(40+(width-80)*d.x/732,28+(height-78)*d.y/250)
            }
            Repeater {
                model:map.visible?app.board.wires:[]
                delegate:Rectangle {
                    required property var modelData
                    property point a:map.point(modelData.a)
                    property point b:map.point(modelData.b)
                    property bool active:map.hop.wire===modelData.id
                    x:a.x;y:a.y-height/2
                    transformOrigin:Item.Left
                    width:Math.hypot(b.x-a.x,b.y-a.y)
                    rotation:Math.atan2(b.y-a.y,b.x-a.x)*180/Math.PI
                    height:active?3:2
                    color:active?Theme.beacon:"#69929b"
                }
            }
            Repeater{
                model:map.visible?app.board.points:[]
                delegate:Item{
                    required property var modelData
                    property point pt:map.point(modelData.id)
                    property bool active:modelData.id===map.hop.a||modelData.id===map.hop.b
                    x:pt.x;y:pt.y
                    Rectangle{
                        x:-26;y:-22;width:52;height:44;radius:5
                        color:parent.active?"#263f47":"#192b46"
                        border.color:parent.active?Theme.beacon:"transparent"
                        DeviceMark {kind:modelData.type;size:44;anchors.centerIn:parent}
                    }
                    Txt {text:modelData.name;color:"#e9f5fc";x:-width/2;y:24;font.pixelSize:12;strong:true}
                }
            }
            Rectangle {
                id:signal
                visible:!!map.hop.a&&!!map.hop.b
                property point from:map.point(map.hop.a)
                property point to:map.point(map.hop.b)
                property real phase:.5
                width:11;height:11;radius:6;color:Theme.beacon;border.width:2;border.color:Theme.navy
                x:from.x+(to.x-from.x)*phase-width/2;y:from.y+(to.y-from.y)*phase-height/2
                NumberAnimation {id:pulse;target:signal;property:"phase";from:.15;to:.85;duration:245}
                Connections {target:map;function onHopChanged(){if(Theme.motion)pulse.restart()}}
            }
        }
        Column {
            visible:!intro.app.demo;x:21;width:parent.width-42;spacing:12
            y:Math.round((identity.y+identity.height+divider.y-height)/2)
            Glyph {symbol:"pulse";ink:"#6de0c8";size:42}
            Txt {
                text:sim.title;strong:true;color:"white";font.pixelSize:17;width:parent.width
                wrapMode:Text.Wrap;maximumLineCount:2;elide:Text.ElideRight;Accessible.name:text
            }
            Para {text:"Текущая схема останется открытой, пока вы не выберете другую.";color:"#d5e7ee"}
        }
        Rectangle {id:divider;x:20;width:parent.width-40;height:1;color:"#45616e";y:parent.height-78}
        Column{
            x:21;anchors.bottom:parent.bottom;anchors.bottomMargin:19;spacing:5
            Txt {text:app.demo?"Сеть учебного центра":"Текущая схема";color:"#ddf2f5";strong:true;font.pixelSize:14}
            Txt {text:app.demo&&map.hop.a?(map.hop.proto+"   "+(map.nodes[map.hop.a]?.name||"")+" → "+(map.nodes[map.hop.b]?.name||"")):sim.devices.length+" устройств   ·   "+sim.links.length+" линий";color:Theme.trace;mono:true;small:true}
        }
    }
    ColumnLayout {
        Layout.fillWidth:true;Layout.fillHeight:true;spacing:11
        Txt {text:intro.began?"Продолжить обучение":"Как устроена сеть";font.weight:Font.Bold;font.pixelSize:23;Layout.fillWidth:true}
        Para {Layout.fillWidth:true;font.pixelSize:15;muted:false;text:"NetRunner моделирует компьютерные сети. Соединяйте устройства, настраивайте Wi-Fi и следите за тем, как пакеты доходят до цели. Все опыты проходят внутри симулятора."}
        Item {Layout.fillHeight:true}
        Btn {
            objectName:"beginStudy";primary:true;symbol:"graduation-cap";alignLeft:true;height:41
            text:!intro.lesson?"Посмотреть результаты":intro.began?"Продолжить курс":"Пройти первый урок"
            Layout.fillWidth:true;Layout.preferredHeight:42
            onClicked:if(intro.lesson)app.resume(intro.lesson.id);else app.modal="library"
        }
        Txt {text:intro.lesson?intro.lesson.name+"   ·   "+app.levels[intro.lesson.level]:"Все задания курса пройдены";muted:true;Layout.fillWidth:true;elide:Text.ElideRight;font.pixelSize:13}
        Rule {Layout.fillWidth:true}
        Btn {symbol:"flow-arrow";Layout.fillWidth:true;outline:true;alignLeft:true;text:app.demo?"Проследить путь пакета по шагам":"Открыть сеть учебного центра";onClicked:{if(app.demo){app.closeModal();app.testPing()}else app.loadExample(0)}}
        RowLayout{
            Layout.fillWidth:true;spacing:10
            Btn {symbol:"file-plus";outline:true;Layout.fillWidth:true;text:"Пустая схема";onClicked:app.loadExample(-1)}
            Btn {symbol:"graph";outline:true;Layout.fillWidth:true;text:"Готовые сети";objectName:"startGallery";onClicked:app.modal="gallery";help:"Посмотреть примеры и выбрать свою сеть для экспериментов"}
        }
        Item {Layout.fillHeight:true}
        RowLayout{
            Layout.fillWidth:true
            Check {text:"Показывать при запуске";checked:app.showWelcome;onClicked:app.allowWelcome(checked)}
            Item{Layout.fillWidth:true}
            Btn {compact:true;text:"К схеме";symbol:"arrow-right";onClicked:app.closeModal()}
        }
    }
}
