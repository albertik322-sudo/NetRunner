pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Column {
    id:lab
    objectName:"labCable"
    required property string entry
    readonly property string objective:({
        twisted:"Отодвиньте коммутатор. Найдите длину витой пары, при которой сигнал летит 400 нс.",
        fiber:"Разнесите узлы так, чтобы свет в волокне прошёл путь за 1 мс в одну сторону.",
        fa:"Оставьте один порт на 1 Гбит/с, второй ограничьте до 100 Мбит/с. Какую скорость согласуют порты?",
        gi:"Поднимите скорость соединения до 1 Гбит/с, изменяя возможности портов.",
        bandwidth:"Уложите передачу 688 бит в 1 мкс. Обратите внимание, изменится ли время в пути.",
        latency:"Доставьте кадр меньше чем за 7 мкс. Меняйте длину линии и число кадров перед ним."
    })[entry]||""
    readonly property bool fiber:entry==="fiber"
    readonly property bool ports:entry==="fa"||entry==="gi"||entry==="bandwidth"
    readonly property bool latency:entry==="latency"
    readonly property var lengths:fiber?[51,102,204,408]:[10,40,80,100]
    property int step:latency?2:0
    property int queued:latency?2:0
    property int leftPort:entry==="fa"||entry==="gi"||fiber?1000:100
    property int rightPort:entry==="fa"||fiber?1000:100
    readonly property int distance:lengths[step]
    readonly property var timing:topics.wireExample(leftPort,rightPort,fiber?0:distance,fiber?distance:0,queued)
    readonly property bool solved:{
        switch(entry){
        case "twisted": return timing.delayNs===400
        case "fiber": return timing.delayNs===1000000
        case "fa": return leftPort!==rightPort&&timing.rate===100
        case "gi": return timing.rate===1000
        case "bandwidth": return timing.serialNs<1000
        case "latency": return timing.totalNs<7000
        default:return false
        }
    }
    function replay(){
        flight.stop()
        if(visible&&Theme.motion)flight.start()
    }
    spacing:9
    RowLayout {
        width:parent.width
        Txt {strong:true;text:lab.fiber?"Оптоволокно":"Витая пара"}
        Txt {muted:true;text:lab.timing.rate+" Мбит/с  ·  86 байт на линии";Layout.fillWidth:true}
        Btn {
            objectName:"wirePlay";symbol:"envelope-simple";compact:true;text:"Передать";outline:true
            help:"Повторить движение кадра в замедленном виде";onClicked:lab.replay()
        }
    }
    Item {
        id:line
        width:parent.width;height:59
        readonly property real first:28
        readonly property real near:width*.40
        readonly property real far:width-28
        readonly property real last:lab.ports?far:near+(far-near)*lab.step/(lab.lengths.length-1)
        TopicLink {
            id:cable
            from:Qt.point(line.first,29);to:Qt.point(station.x+station.width/2,29)
            ink:lab.fiber?Theme.green:Theme.accent;pad:27;present:flight.running||!Theme.motion
            NumberAnimation {
                id:flight;target:cable;property:"fraction";from:0;to:1
                duration:lab.fiber?360+lab.distance*2:300+lab.timing.totalNs/33
                onStopped:cable.fraction=0.5
            }
        }
        DeviceMark {kind:lab.fiber?"router":"pc";size:44;x:line.first-width/2;y:29-height/2}
        Item {
            id:station
            objectName:"wireStation"
            width:52;height:56;x:line.last-width/2;y:1
            Behavior on x {enabled:Theme.motion&&!grabber.pressed;NumberAnimation {duration:105;easing.type:Easing.OutCubic}}
            Rectangle {anchors.fill:parent;color:grabber.containsMouse?Theme.tint:"transparent";radius:6}
            DeviceMark {anchors.centerIn:parent;size:43;kind:lab.fiber?"router":"switch"}
            MouseArea {
                id:grabber
                enabled:!lab.ports;hoverEnabled:true;anchors.fill:parent
                cursorShape:pressed?Qt.ClosedHandCursor:Qt.OpenHandCursor
                preventStealing:true
                onPositionChanged:function(mouse){
                    if(!pressed)return
                    const x=mapToItem(line,mouse.x,mouse.y).x
                    const last=lab.lengths.length-1
                    lab.step=Math.max(0,Math.min(last,Math.round(last*(x-line.near)/(line.far-line.near))))
                }
                onReleased:lab.replay()
            }
        }
        Repeater {
            model:lab.ports?0:lab.lengths.length
            delegate:Rectangle {
                required property int index
                x:line.near+index*(line.far-line.near)/(lab.lengths.length-1)-3;y:54
                width:6;height:3;radius:1.5;color:index===lab.step?Theme.accent:Theme.edge
            }
        }
    }
    RowLayout {
        visible:!lab.ports;width:parent.width;spacing:5
        Repeater {
            model:lab.lengths
            delegate:Btn {
                required property int index
                required property int modelData
                objectName:"wireDistance"+modelData
                compact:true;outline:!active;active:index===lab.step;text:modelData+(lab.fiber?" км":" м")
                Layout.fillWidth:true;Layout.preferredWidth:1
                onClicked:{lab.step=index;lab.replay()}
            }
        }
        Btn {
            visible:lab.latency;objectName:"wireQueue";compact:true;outline:true
            text:lab.queued?"В очереди ещё 2":"Очередь пуста"
            help:lab.queued?"Отправить без очереди":"Поставить два таких же кадра в очередь"
            onClicked:{lab.queued=lab.queued?0:2;lab.replay()}
        }
    }
    RowLayout {
        visible:lab.ports;width:parent.width;spacing:6
        Repeater {
            model:2
            delegate:RowLayout {
                id:portGroup
                required property int index
                readonly property bool first:index===0
                Layout.fillWidth:true;Layout.preferredWidth:1;spacing:6
                Item {visible:!portGroup.first;Layout.fillWidth:true}
                Txt {text:portGroup.first?"ПК":"Коммутатор";strong:true;small:true}
                Repeater {
                    model:[100,1000]
                    delegate:Btn {
                        required property int modelData
                        objectName:"wire"+(portGroup.first?"A":"B")+modelData
                        text:String(modelData);compact:true;outline:!active
                        active:(portGroup.first?lab.leftPort:lab.rightPort)===modelData
                        help:"Предел порта, Мбит/с";Accessible.name:(portGroup.first?"ПК, ":"Коммутатор, ")+text+" Мбит/с"
                        onClicked:{
                            if(portGroup.first)lab.leftPort=modelData
                            else lab.rightPort=modelData
                            lab.replay()
                        }
                    }
                }
                Item {visible:portGroup.first;Layout.fillWidth:true}
            }
        }
    }
    Rule {}
    RowLayout {
        width:parent.width;spacing:4
        Repeater {
            model:["Очередь","Передача","В пути","Итого"]
            delegate:Column {
                id:timeCell
                required property string modelData
                required property int index
                Layout.fillWidth:true;Layout.preferredWidth:index===3?1.35:1;spacing:3
                Txt {muted:true;small:true;text:timeCell.modelData}
                Txt {
                    objectName:"wireTime"+timeCell.index
                    text:Theme.nsLabel([lab.timing.waitNs,lab.timing.serialNs,lab.timing.delayNs,lab.timing.totalNs][timeCell.index])
                    mono:true;strong:true;color:timeCell.index===3?Theme.accent:Theme.ink
                }
            }
        }
    }
    Txt {
        width:parent.width;wrapMode:Text.Wrap;lineHeight:1.16
        text:lab.fiber?"Модель берёт 204 000 км/с в стекле. Здесь учтено только прохождение по линии и передача кадра, без промежуточных устройств.":
            lab.latency?"На 100 Мбит/с каждый кадр впереди добавляет 7,84 мкс с паузой между кадрами. Метр кабеля добавляет всего 5 нс.":
            lab.ports?"Укажите предел каждого порта в Мбит/с. Скорость линии определяет более медленный порт. Расстояние между устройствами остаётся тем же, 10 м.":
            "В этой модели метр меди добавляет 5 нс в одну сторону. Перетащите коммутатор или выберите длину кнопкой. Время передачи самих битов остаётся прежним."
    }
    Connections {
        target:Theme
        function onMotionChanged(){if(!Theme.motion)flight.stop()}
    }
}
