import QtQuick
import QtQuick.Layouts
Column {
    id:lab
    objectName:"routeCost"
    property int direct:15
    spacing:5
    RowLayout {
        width:parent.width
        Txt {text:"Стоимость прямого пути";strong:true;Layout.fillWidth:true}
        TabStrip {
            Repeater {
                model:[7,10,15]
                Btn {required property int modelData;compact:true;text:String(modelData);objectName:"cost"+modelData;active:lab.direct===modelData;onClicked:lab.direct=modelData}
            }
        }
    }
    Item {
        id:map
        width:parent.width;height:109
        readonly property point a:Qt.point(42,64)
        readonly property point b:Qt.point(width/2,20)
        readonly property point c:Qt.point(width-42,64)
        TopicLink {from:map.a;to:map.b;enabledPath:lab.direct>=10}
        TopicLink {from:map.b;to:map.c;enabledPath:lab.direct>=10}
        TopicLink {from:map.a;to:map.c;enabledPath:lab.direct<=10}
        Repeater {
            model:[map.a,map.b,map.c]
            delegate:Item {
                required property var modelData
                required property int index
                x:modelData.x;y:modelData.y
                DeviceMark {kind:"router";size:45;x:-22;y:-22}
                Txt {text:"R"+(parent.index+1);x:-width/2;y:19;strong:true;font.pixelSize:12}
            }
        }
        Txt {text:"5";x:width/2+map.width*.26;y:14;strong:true}
        Txt {text:"5";x:map.width*.72;y:14;strong:true}
        Txt {text:lab.direct;x:map.width/2-width/2;y:73;strong:true}
    }
    Txt {
        text:lab.direct===10?"Оба пути стоят 10. Если разрешено несколько равных путей, OSPF может установить оба.":lab.direct>10?"Через R2 стоимость равна 5 + 5 = 10. Это выгоднее прямой связи со стоимостью 15.":"Прямая связь стоит 7, через R2 получилось бы 10. Выбран путь без промежуточного роутера."
        width:parent.width;wrapMode:Text.Wrap;lineHeight:1.2;font.pixelSize:13
    }
}
