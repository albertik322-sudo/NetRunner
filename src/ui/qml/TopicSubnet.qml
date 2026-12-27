import QtQuick
import QtQuick.Layouts

Column {
    id:lab
    objectName:"subnetDemo"
    property int prefix:25
    readonly property int count:Math.pow(2,prefix-24)
    readonly property int first:Math.floor(100*count/256)
    readonly property int second:Math.floor(170*count/256)
    readonly property var summary:sim.calculate("192.168.10.100",String(prefix))
    spacing:8
    RowLayout {
        width:parent.width
        Txt {text:"Как ПК с адресом .100 найдёт .170";strong:true;Layout.fillWidth:true;font.pixelSize:14}
        TabStrip {
            Repeater {
                model:[24,25,26,27,28]
                delegate:Btn {required property int modelData;compact:true;text:"/"+modelData;active:lab.prefix===modelData;objectName:"prefix"+modelData;onClicked:lab.prefix=modelData}
            }
        }
    }
    Item {
        width:parent.width;height:75
        Repeater {
            model:lab.count
            Rectangle {
                required property int index
                width:parent.width/lab.count-2;height:25;y:25;x:index*parent.width/lab.count
                color:index===lab.first?Theme.green:index===lab.second?Theme.device("pc"):Theme.edge
                radius:3
                Txt {
                    anchors.centerIn:parent;font.pixelSize:12;mono:true
                    color:index===lab.first||index===lab.second?(Theme.dark?Theme.desk:"white"):Theme.ink
                    text:"."+(index*256/lab.count)+(lab.count>4?"":" – ."+((index+1)*256/lab.count-1))
                }
            }
        }
        Repeater {
            model:[100,170]
            delegate:Item {
                required property int index
                required property int modelData
                x:(modelData+.5)*parent.width/256
                Rectangle {width:2;height:11;y:index?46:17;color:index&&lab.first!==lab.second?Theme.device("pc"):Theme.green}
                Txt {text:"."+modelData;y:index?56:0;x:1-width/2;font.pixelSize:13;mono:true;strong:true}
            }
        }
    }
    RowLayout {
        width:parent.width;spacing:7
        Txt {text:lab.summary.network||"";mono:true;strong:true;font.pixelSize:14;Layout.fillWidth:true}
        Txt {text:lab.summary.mask||"";mono:true;font.pixelSize:14;Layout.fillWidth:true}
        Txt {text:"Для узлов  "+(lab.summary.hosts||"");font.pixelSize:13;muted:true}
    }
    Txt {
        text:(lab.count>4?"Подписаны начала подсетей. ":"")+(lab.first===lab.second?"Оба адреса в одной подсети. ПК ищет MAC соседа.":"Адреса в разных подсетях. Для отправки через шлюз ПК ищет MAC шлюза.")
        width:parent.width;wrapMode:Text.Wrap;lineHeight:1.2;font.pixelSize:13
    }
}
