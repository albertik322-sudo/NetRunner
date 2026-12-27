import QtQuick
import QtQuick.Layouts

Column {
    id:lab
    objectName:"channelDemo"
    property int mode:0
    property int power:7
    readonly property var sample:topics.onAir(power,mode)
    spacing:11
    SectionTabs {
        prefix:"compareChannels"
        names:["Каналы 6 и 8","Общий канал 6","2,4 и 5 ГГц"]
        hints:["Полосы частично совпадают","Точки передают по очереди","Перекрытия нет"]
        activeIndex:lab.mode
        onPicked:i=>lab.mode=i
    }
    RowLayout {
        width:parent.width;spacing:16
        AirScope {
            id:panel
            sample:lab.sample;compact:true
            Layout.fillWidth:true;Layout.preferredWidth:252;Layout.minimumWidth:229
        }
        Rule {Layout.preferredWidth:1;Layout.fillHeight:true}
        Column {
            Layout.fillWidth:true;Layout.preferredWidth:208;Layout.minimumWidth:166
            spacing:4
            RfPower {
                prefix:"airDemo";width:parent.width
                label:"Сосед";dbm:lab.power;ink:panel.foreignInk
                onAdjusted:value=>lab.power=value
            }
            Txt {font.pixelSize:12;muted:true;text:"Свободно "+lab.sample.airtime+"% времени"}
        }
    }
    Para {
        small:true;muted:false
        text:lab.sample.shared?"Точки слышат друг друга и ждут очереди. Сосед занял ещё 55% времени, но его передача не попадёт поверх нашей.":
            lab.mode===2?"Точки в разных диапазонах. Меняйте мощность соседа. Помех от него нет, тепловой шум остался прежним.":
            !lab.sample.available?"Приём сорвался. Уменьшите мощность соседа или выберите разные диапазоны. Сравните, как меняется разброс символов QPSK.":
            "Увеличьте мощность соседа. Точки на диаграмме расходятся, хотя уровень полезного сигнала не меняется. Щёлкните по диаграмме для пояснения."
    }
    Para {
        small:true;visible:panel.details
        text:"Четыре кружка соответствуют четырём символам QPSK. Цветные точки показывают пример приёма при таком SINR. Красные точки попали в соседнюю четверть."
    }
}
