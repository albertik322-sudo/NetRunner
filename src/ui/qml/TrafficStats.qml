import QtQuick
import QtQuick.Layouts

Column {
    id:root
    required property var cable
    required property var snapshot
    required property int direction
    readonly property var rows:snapshot?.bands||[]
    readonly property real limit:cable.counters.physical?.queueLimit||128
    readonly property bool priority:!!snapshot?.priority
    readonly property string a:(direction?cable.b.name:cable.a.name)||""
    readonly property string b:(direction?cable.a.name:cable.b.name)||""
    property bool details:false
    function delay(n){
        if(!n)return "0"
        let unit=n>=1000000?1000000:n>=1000?1000:1
        return Number((n/unit).toFixed(2)).toString().replace(".",",")+(unit===1?" нс":unit===1000?" мкс":" мс")
    }
    width:parent.width;spacing:6
    visible:rows.length>0
    objectName:"wireBands"+direction
    Rule {}
    RowLayout {
        width:parent.width
        Txt {text:root.a+"  →  "+root.b;Layout.fillWidth:true;strong:true;elide:Text.ElideRight}
        Txt {text:String((root.snapshot?.effective||0)/1000).replace(".",",")+" Мбит/с";color:Theme.accent;small:true;strong:true}
    }
    RowLayout {
        width:parent.width
        Txt {text:root.priority?"Класс":"Очередь";small:true;muted:true;Layout.fillWidth:true}
        Txt {text:"Передано";small:true;muted:true;Layout.preferredWidth:69;horizontalAlignment:Text.AlignRight}
        Txt {text:"Макс. пауза";small:true;muted:true;Layout.preferredWidth:92;horizontalAlignment:Text.AlignRight}
    }
    Repeater {
        model:root.rows.length
        delegate:Column {
            required property int index
            readonly property var stats:root.rows[index]||({})
            width:parent.width;spacing:3
            visible:root.priority||index===2
            RowLayout {
                width:parent.width
                Txt {text:root.priority?["Голос","Видео","Данные","Фон"][index]:"Общая";small:true;strong:!!stats.waiting;Layout.fillWidth:true}
                Txt {text:stats.frames||0;mono:true;small:true;Layout.preferredWidth:69;horizontalAlignment:Text.AlignRight}
                Txt {text:stats.frames?root.delay(stats.maxNs):"—";small:true;strong:!!stats.waiting;Layout.preferredWidth:92;horizontalAlignment:Text.AlignRight}
            }
            Rectangle {
                height:3;width:parent.width;radius:2;color:Theme.edge
                Rectangle {
                    height:parent.height;radius:2;color:Theme.accent
                    width:parent.width*Math.min(1,(stats.waiting||0)/root.limit)
                }
            }
            Para {
                visible:root.details;small:true;color:stats.lost?Theme.amber:Theme.sub
                text:"Ждут "+(stats.waiting||0)+"   ·   Сброс "+(stats.lost||0)+"   ·   CE "+(stats.marks||0)+"   ·   В среднем "+root.delay(stats.meanNs)
            }
        }
    }
    Para {
        small:true;visible:!!(root.rows[0]?.policed||root.snapshot?.oversize);color:Theme.amber
        text:root.snapshot?.oversize?"Кадров больше запаса на всплеск — "+(root.snapshot?.oversize||0)+". Увеличьте запас в точной настройке.":
            "Превышена доля голоса. При перегрузке отброшено "+(root.rows[0]?.policed||0)+" кадров."
    }
    Btn {
        compact:true;text:root.details?"Свернуть":"Ожидание и потери";symbol:root.details?"caret-up":"caret-down"
        objectName:"wireDetails"+root.direction
        help:"Полоски показывают, сколько кадров сейчас ждут. Пауза — время до начала передачи. Счётчики относятся к этому направлению с момента настройки."
        onClicked:root.details=!root.details
    }
    Para {visible:root.details;small:true;text:"Ждут "+(root.snapshot?.waiting||0)+" из "+root.limit+". Из-за лимита скорости задержано "+(root.snapshot?.deferred||0)+" кадров."}
    Para {visible:root.priority&&root.details;small:true;text:"В очереди видео также идёт сигнализация и обмен маршрутами. Метка DSCP в пакете определяет класс."}
}
