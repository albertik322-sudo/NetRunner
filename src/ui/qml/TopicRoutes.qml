import QtQuick
import QtQuick.Layouts
Column {
    id:lab
    objectName:"routeDemo"
    property int choice:0
    readonly property var targets:["10.8.2.7","10.9.4.3","192.0.2.10"]
    readonly property var rows:[["10.8.2.0/24","R3","Склад"],["10.0.0.0/8","R2","Офисы"],["0.0.0.0/0","R1","Выход наружу"]]
    // Sorted most-specific first. Compute the matching networks through
    // the same IPv4 parser and bit mask used by the calculator.
    readonly property var matched:rows.map(r=>sim.calculate(targets[choice],r[0].split("/")[1]).network===r[0])
    readonly property int winner:matched.indexOf(true)
    spacing:5
    RowLayout {
        width:parent.width
        Txt {text:"Куда идёт пакет?";strong:true;Layout.fillWidth:true}
        TabStrip {
            Repeater {
                model:lab.targets
                Btn {required property int index;required property string modelData;compact:true;active:lab.choice===index;objectName:"routeGoal"+index;text:modelData;onClicked:lab.choice=index}
            }
        }
    }
    Repeater {
        model:lab.rows
        delegate:Rectangle {
            id:entry
            required property int index
            required property var modelData
            width:parent.width;height:32;radius:4
            readonly property bool best:lab.winner===index
            color:best?Theme.success:Theme.paper
            RowLayout {
                anchors.fill:parent;anchors.leftMargin:12;anchors.rightMargin:12;spacing:10
                Txt {text:entry.modelData[0];mono:true;Layout.preferredWidth:142;strong:entry.best}
                Txt {text:entry.modelData[1]+"   "+entry.modelData[2];Layout.fillWidth:true;font.pixelSize:13}
                Glyph {symbol:entry.best?"arrow-right":"";ink:Theme.green;size:16}
                Txt {text:entry.best?"Выбран":lab.matched[entry.index]?"Совпадает":"Не подходит";font.pixelSize:13;color:entry.best?Theme.green:Theme.sub}
            }
        }
    }
    Txt {width:parent.width;wrapMode:Text.Wrap;font.pixelSize:13;lineHeight:1.2;topPadding:3;text:lab.winner===2?"Точных совпадений нет. Пакет пойдёт по маршруту по умолчанию.":"Подходят несколько записей. Самый длинный совпавший префикс у маршрута через "+lab.rows[lab.winner][1]+"."}
}
