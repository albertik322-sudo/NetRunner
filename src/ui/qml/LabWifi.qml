pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Column {
    id:lab
    objectName:"labWifi"
    required property string entry
    readonly property string objective:{
        switch(entry){
        case "hysteresis": return "Переместите ноутбук к AP2, затем верните в центр, сохранив связь с AP2."
        case "sae": return "Подключите ноутбук к точке WPA3-Personal с помощью SAE."
        case "owe": return "Защитите связь гостя с точкой Wi-Fi без пароля."
        case "mimo": return "Добейтесь передачи двух потоков одновременно на один ноутбук."
        default: return ""
        }
    }
    readonly property bool solved:{
        switch(entry){
        case "hysteresis": return walk.ap===2&&walk.step===5
        case "sae": return access.wpa3&&access.match
        case "owe": return access.enhanced&&access.guest
        case "mimo": return streams.count===2
        default: return false
        }
    }
    function reset(){
        travel.stop()
        walk.ap=1
        walk.step=5
        access.wpa3=false
        access.match=false
        access.enhanced=false
        access.guest=false
        streams.tx=1
        streams.rx=1
        streams.rank=1
    }
    onEntryChanged:reset()

    // Show one transfer after a change. Static paths and labels carry the same result.
    property real fraction:0
    function send(){if(visible&&Theme.motion)travel.restart()}
    onVisibleChanged:if(!visible)travel.stop()
    Connections {target:Theme;function onMotionChanged(){if(!Theme.motion)travel.stop()}}
    NumberAnimation {
        id:travel
        target:lab;property:"fraction";from:0;to:1
        duration:620;easing.type:Easing.InOutSine
    }
    component Choice:RowLayout {
        id:choice
        required property string label
        required property string prefix
        required property var options
        required property int current
        signal picked(int value)
        width:parent.width
        Txt {text:choice.label;strong:true;Layout.fillWidth:true}
        SectionTabs {
            prefix:choice.prefix;names:choice.options;activeIndex:choice.current
            Layout.preferredWidth:316
            onPicked:index=>choice.picked(index)
        }
    }

    Column {
        id:walk
        width:parent.width;spacing:7
        visible:lab.entry==="hysteresis"
        // Illustrative dBm samples along one corridor, mirrored for AP2.
        // Wireless.cpp gives the current reachable AP an 8 dB preference.
        readonly property var levels:[-46,-51,-55,-59,-62,-64,-65,-68,-71,-74,-76]
        property int step:5
        property int ap:1
        readonly property int gap:levels[10-step]-levels[step]
        function moveLaptop(next){
            step=next
            const otherGain=ap===1?gap:-gap
            if(otherGain>8){
                ap=3-ap
                lab.send()
            }
        }
        Item {
            id:hall
            width:parent.width;height:139
            readonly property int inset:70
            readonly property point laptop:Qt.point(inset+slide.visualPosition*(width-2*inset),slide.y+slide.height/2)
            Repeater {
                model:2
                delegate:Item {
                    id:station
                    required property int index
                    readonly property bool selected:walk.ap===index+1
                    readonly property point pos:Qt.point(index?hall.width-hall.inset:hall.inset,48)
                    TopicLink {
                        from:station.pos;to:hall.laptop
                        enabledPath:station.selected;showArrow:false
                        present:travel.running;fraction:lab.fraction;photon:true
                    }
                    DeviceMark {kind:"ap";size:48;x:station.pos.x-24;y:station.pos.y-24}
                    Txt {
                        text:"AP"+(station.index+1)+"  −"+Math.abs(walk.levels[station.index?10-walk.step:walk.step])+" дБм"
                        x:station.pos.x-width/2;strong:station.selected
                        color:station.selected?Theme.green:Theme.sub
                    }
                }
            }
            Txt {
                objectName:"wifiBssid"
                text:"School  ·  BSSID …:0"+walk.ap
                x:(hall.width-width)/2;strong:true
            }
            Txt {
                text:walk.gap===0?"Сигналы равны":(walk.gap>0?"AP2":"AP1")+" сильнее на "+Math.abs(walk.gap)+" дБ"
                x:(hall.width-width)/2;y:23;muted:true;font.pixelSize:13
            }
            Slider {
                id:slide
                objectName:"wifiWalk"
                x:hall.inset-26;y:82;width:hall.width-2*x;height:52
                padding:0;from:0;to:10;stepSize:1;value:walk.step
                snapMode:Slider.SnapAlways;live:true
                focusPolicy:Qt.StrongFocus
                Accessible.name:"Положение ноутбука в коридоре"
                Accessible.description:"Двигайтесь стрелками влево и вправо. Пробел вернёт в центр."
                Keys.onSpacePressed:walk.moveLaptop(5)
                onMoved:walk.moveLaptop(Math.round(value))
                background:Item {
                    x:26;width:slide.width-52;height:slide.height
                    Rectangle {y:24;width:parent.width;height:4;radius:2;color:Theme.edge}
                    Repeater {
                        model:11
                        delegate:Rectangle {
                            required property int index
                            width:index===5?4:2;height:index===5?16:9;radius:1
                            x:index*parent.width/10-width/2;y:26-height/2
                            color:index===5?Theme.accent:Theme.sub
                        }
                    }
                }
                handle:Rectangle {
                    x:slide.visualPosition*(slide.width-width);width:52;height:52;radius:9
                    color:slide.pressed?Theme.tint:Theme.paper
                    border.color:slide.visualFocus||slide.pressed?Theme.accent:Theme.edge
                    border.width:slide.visualFocus?2:1
                    DeviceMark {kind:"laptop";size:43;anchors.centerIn:parent}
                }
                HoverHandler {cursorShape:slide.pressed?Qt.ClosedHandCursor:Qt.OpenHandCursor}
            }
        }
        SectionTabs {
            prefix:"wifiWalk";names:["К AP1","В центр","К AP2"]
            activeIndex:walk.step%5===0?walk.step/5:-1
            onPicked:index=>walk.moveLaptop(index*5)
        }
        Txt {
            width:parent.width;wrapMode:Text.Wrap;lineHeight:1.2;font.pixelSize:13
            text:walk.gap===0
                ?"В центре обе точки сети School слышны одинаково. Ноутбук остаётся на AP"+walk.ap+". Последние цифры BSSID показывают, какая точка его обслуживает."
                :Math.abs(walk.gap)<8
                ?"Разница всего "+Math.abs(walk.gap)+" дБ. В этой модели у текущей точки есть запас 8 дБ, чтобы ноутбук не переключался при каждом колебании сигнала."
                :"Разница превысила запас в 8 дБ. Ноутбук выбрал AP"+walk.ap+". Верните его в центр и проследите за последними цифрами BSSID."
        }
    }

    component AirLink:Item {
        id:air
        required property int paths
        required property string status
        required property string leftLabel
        required property string rightLabel
        property bool parallel:false
        property color ink:Theme.green
        width:parent.width;height:98
        readonly property int inset:88
        Repeater {
            model:air.parallel?2:1
            delegate:TopicLink {
                required property int index
                readonly property int lane:air.parallel?(index?58:36):47
                from:Qt.point(air.inset,lane);to:Qt.point(air.width-air.inset,lane)
                enabledPath:index<air.paths;ink:index?Theme.starOutline:air.ink
                present:travel.running;fraction:lab.fraction;pad:30
            }
        }
        DeviceMark {kind:"ap";size:56;x:air.inset-28;y:19}
        DeviceMark {kind:"laptop";size:56;x:air.width-air.inset-28;y:19}
        Txt {text:air.leftLabel;x:air.inset-width/2;y:76;font.pixelSize:13}
        Txt {text:air.rightLabel;x:air.width-air.inset-width/2;y:76;font.pixelSize:13}
        Txt {
            text:air.status;x:(air.width-width)/2;strong:true
            color:air.paths?air.ink:Theme.red
        }
        Glyph {
            visible:!air.paths;symbol:"x";size:22;ink:Theme.red
            x:(air.width-width)/2;y:47-height/2
        }
    }

    Column {
        id:access
        visible:lab.entry==="sae"||lab.entry==="owe"
        width:parent.width;spacing:7
        readonly property bool sae:lab.entry==="sae"
        property bool wpa3:false
        property bool match:false
        property bool enhanced:false
        property bool guest:false
        readonly property bool connected:sae?wpa3&&match:enhanced===guest
        readonly property bool plain:!sae&&!enhanced&&!guest
        AirLink {
            objectName:"wifiAccessLink"
            paths:access.connected?1:0
            ink:access.plain?Theme.amber:Theme.green
            leftLabel:access.sae?"Точка · WPA3":access.enhanced?"Точка · OWE":"Точка · открытая"
            rightLabel:"Ноутбук · "+(access.sae?(access.wpa3?"WPA3":"WPA2"):access.guest?"OWE":"открытая")
            status:access.plain?"Без шифрования Wi-Fi"
                  :access.connected?"Радиосвязь зашифрована"
                  :access.sae&&access.wpa3?"Пароли разные":"Разные режимы Wi-Fi"
        }
        Choice {
            label:access.sae?"Режим ноутбука":"Гостевая точка"
            prefix:access.sae?"wifiSaeMode":"wifiOweAp"
            options:access.sae?["WPA2","WPA3 · SAE"]:["Открытая","Enhanced Open"]
            current:Number(access.sae?access.wpa3:access.enhanced)
            onPicked:value=>{
                if(access.sae)access.wpa3=!!value
                else access.enhanced=!!value
                lab.send()
            }
        }
        Choice {
            label:access.sae?"Пароль ноутбука":"Профиль ноутбука"
            prefix:access.sae?"wifiSaeMatch":"wifiOweClient"
            options:access.sae?["Другой","Как у точки"]:["Открытая","Enhanced Open"]
            current:Number(access.sae?access.match:access.guest)
            onPicked:value=>{
                if(access.sae)access.match=!!value
                else access.guest=!!value
                lab.send()
            }
        }
        Txt {
            width:parent.width;wrapMode:Text.Wrap;lineHeight:1.2;font.pixelSize:13
            text:{
                if(access.sae){
                    if(!access.wpa3)return "Точка принимает только WPA3-Personal. В режиме WPA2 ноутбук не сможет пройти проверку SAE даже с верным паролем."
                    if(!access.match)return "Оба устройства поддерживают SAE, но пароли различаются. Стороны не смогли подтвердить, что знают один и тот же пароль."
                    return "С помощью SAE обе стороны подтвердили знание общего пароля, не передавая его по радио. После согласования ключей данные Wi-Fi защищены."
                }
                if(access.plain)return "Ноутбук подключился без пароля. Обычная открытая сеть не шифрует радиоканал. Для шифрования без пароля есть Enhanced Open (OWE)."
                if(!access.connected)return access.enhanced
                    ?"Точка работает только в режиме OWE. Для подключения ноутбуку нужен профиль Enhanced Open."
                    :"Ноутбук ожидает OWE, а точка предлагает обычную открытую сеть. Подключение с таким профилем невозможно."
                return "Точка и ноутбук согласовали ключ без пароля. OWE шифрует передачу по Wi-Fi, но не подтверждает, кто владеет точкой."
            }
        }
    }

    Column {
        id:streams
        visible:lab.entry==="mimo"
        width:parent.width;spacing:7
        property int tx:1
        property int rx:1
        property int rank:1
        readonly property int count:Math.min(tx,rx,rank)
        AirLink {
            objectName:"wifiMimoLink"
            parallel:true;paths:streams.count
            leftLabel:"Точка · "+paths+" из "+streams.tx
            rightLabel:"Ноутбук · "+paths+" из "+streams.rx
            status:streams.count===2?"Два потока одновременно":"Доступен один поток"
        }
        Choice {
            label:"Возможности точки";prefix:"wifiMimoAp"
            options:["1 поток","2 потока"];current:streams.tx-1
            onPicked:value=>{streams.tx=value+1;lab.send()}
        }
        Choice {
            label:"Возможности ноутбука";prefix:"wifiMimoClient"
            options:["1 поток","2 потока"];current:streams.rx-1
            onPicked:value=>{streams.rx=value+1;lab.send()}
        }
        Choice {
            label:"Сигналы на приёме";prefix:"wifiMimoChannel"
            options:["Сливаются","Различимы"];current:streams.rank-1
            onPicked:value=>{streams.rank=value+1;lab.send()}
        }
        Txt {
            width:parent.width;wrapMode:Text.Wrap;lineHeight:1.2;font.pixelSize:13
            text:streams.tx===1?"Точка отправляет только один поток. Дополнительная антенна ноутбука сама по себе не создаст второй поток данных."
                :streams.rx===1?"Точка может отправить два потока, но ноутбук способен принять только один. Предел зависит от обоих устройств."
                :streams.rank===1?"Обе антенны принимают одинаковую смесь сигналов. Ноутбуку нужно различать две части передачи, чтобы восстановить их по отдельности."
                :"Ноутбук разделяет две части данных, переданные в одно время на одной частоте. Реальная скорость зависит ещё и от помех и качества сигнала."
        }
    }
}
