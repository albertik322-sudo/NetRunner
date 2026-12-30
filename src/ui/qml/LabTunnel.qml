pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Column {
    id:lab
    objectName:"labTunnel"
    required property string entry
    readonly property string objective:({
        amnezia:"Добавьте 32 байта к оболочке AWG 2. Подберите самый большой пакет, который поместится в 1500 байт.",
        aesgcm:"Отправьте две посылки. Одну доставьте с целой пломбой, другую с повреждением. Что примет получатель?",
        dpd:"Первый запрос остался без ответа. Убедитесь, что после повтора сосед снова на связи."
    })[entry]||""
    readonly property bool solved:entry==="amnezia"?extra===32&&packet===budget:
        entry==="aesgcm"?accepted&&dropped:step===3
    property int packet:1440
    property int extra:0
    readonly property int budget:topics.tunnelPayload(extra)
    property bool accepted:false
    property bool dropped:false
    property int lastPacket:0
    property int step:0
    property real fraction:0
    function send(){
        motion.stop()
        if(visible&&Theme.motion)motion.start()
    }
    NumberAnimation {
        id:motion;target:lab;property:"fraction";from:0;to:1;duration:570
        easing.type:Easing.InOutSine
    }
    Connections {
        target:Theme
        function onMotionChanged(){if(!Theme.motion)motion.stop()}
    }
    Column {
        visible:lab.entry==="amnezia";width:parent.width;spacing:10
        RowLayout {
            width:parent.width
            Txt {text:"Внешний MTU   1500 байт";strong:true;Layout.fillWidth:true}
            Txt {
                objectName:"payloadResult";mono:true;strong:true
                color:lab.packet>lab.budget?Theme.red:Theme.green
                text:lab.packet>lab.budget?"Лишних байт   "+(lab.packet-lab.budget):"Запас   "+(lab.budget-lab.packet)+" Б"
            }
        }
        Rectangle {
            id:meter
            width:parent.width;height:42;radius:5;color:Theme.paper;border.color:Theme.edge
            readonly property real scaleFactor:(width-4)/1632
            Rectangle {
                x:2;y:3;height:parent.height-6;radius:3
                width:meter.scaleFactor*(1500-lab.budget);color:Theme.amber
                Behavior on width {enabled:Theme.motion;NumberAnimation {duration:125}}
            }
            Rectangle {
                x:2+meter.scaleFactor*(1500-lab.budget);y:3;height:parent.height-6;radius:3
                width:meter.scaleFactor*lab.packet-2;color:Theme.tint
                Behavior on width {enabled:Theme.motion;NumberAnimation {duration:125}}
                Behavior on x {enabled:Theme.motion;NumberAnimation {duration:125}}
                Txt {anchors.centerIn:parent;strong:true;mono:true;text:"Пакет   "+lab.packet+" Б"}
            }
            Rectangle {
                x:2+meter.scaleFactor*1500;y:3;height:parent.height-6;color:Theme.red
                width:meter.scaleFactor*Math.max(0,lab.packet-lab.budget)
            }
            Rectangle {x:1+meter.scaleFactor*1500;y:-2;width:2;height:parent.height+4;color:Theme.ink}
        }
        Repeater {
            model:[[0,32,64],[1376,1408,1440]]
            delegate:RowLayout {
                id:adjust
                required property int index
                required property var modelData
                readonly property bool shell:index===0
                width:lab.width;spacing:6
                Txt {text:adjust.shell?"Оболочка   60 Б +":"Внутренний пакет";strong:true;Layout.fillWidth:true}
                Repeater {
                    model:adjust.modelData
                    delegate:Btn {
                        required property int modelData
                        objectName:(adjust.shell?"tunnelExtra":"tunnelPacket")+modelData
                        text:modelData+" Б";active:(adjust.shell?lab.extra:lab.packet)===modelData
                        implicitWidth:82;compact:true;outline:!active
                        onClicked:{
                            if(adjust.shell)lab.extra=modelData
                            else lab.packet=modelData
                        }
                    }
                }
            }
        }
        Rule {}
        Txt {
            width:parent.width;mono:true;strong:true
            text:"1500 − 60 − "+lab.extra+" = "+lab.budget+" Б для пакета"
        }
        Txt {
            width:parent.width;wrapMode:Text.Wrap;lineHeight:1.15
            text:"За чёрту выходить нельзя. Чем толще упаковка, тем меньше места внутри. Это учебная модель размера пакета AWG 2 в NetRunner."
        }
    }
    Column {
        id:pair
        width:parent.width;visible:lab.entry!=="amnezia";spacing:10
        readonly property bool seal:lab.entry==="aesgcm"
        readonly property bool reply:!seal&&lab.step===3
        readonly property bool silent:!seal&&lab.step===4
        readonly property bool damaged:seal&&lab.lastPacket===2
        readonly property color ink:silent||damaged?Theme.red:reply||(seal&&lab.lastPacket===1)?Theme.green:Theme.accent
        RowLayout {
            width:parent.width
            Txt {text:pair.seal?"ESP  ·  AES-256-GCM":"IKEv2  ·  Проверка связи";strong:true;Layout.fillWidth:true}
            Txt {
                mono:true;small:true;muted:true
                text:pair.seal?"Ключ 256 бит  ·  Метка 16 Б":"INFORMATIONAL"
            }
        }
        Item {
            width:parent.width;height:72
            TopicLink {
                from:Qt.point(37,34);to:Qt.point(parent.width-37,34);pad:30
                ink:pair.ink;present:motion.running;fraction:lab.fraction
                backward:pair.reply;enabledPath:!pair.silent
            }
            DeviceMark {x:13;y:10;kind:"router";size:48}
            DeviceMark {x:parent.width-width-13;y:10;kind:"router";size:48;powered:!pair.silent}
            Glyph {
                visible:!motion.running
                size:25;ink:pair.ink;x:(parent.width-width)/2;y:0
                symbol:pair.seal?(pair.damaged?"x":lab.lastPacket?"check-circle":"lock"):
                    pair.reply?"check-circle":pair.silent?"x":"clock-countdown"
            }
            Txt {
                width:parent.width-136;x:68;y:44;strong:true;color:pair.ink;horizontalAlignment:Text.AlignHCenter
                objectName:"tunnelState"
                text:pair.seal?["Обе посылки готовы","Метка верна. Пакет принят","Метка не совпала. Пакет отброшен"][lab.lastPacket]:
                    ["В туннеле давно тихо","Ответ пока не пришёл","Запрос отправлен ещё раз","Ответ получен. Связь есть","Попытки исчерпаны. Связь потеряна"][lab.step]
            }
        }
        RowLayout {
            width:parent.width;visible:pair.seal;spacing:9
            Btn {
                objectName:"sealOriginal";Layout.fillWidth:true;text:"Целая посылка";outline:true
                symbol:lab.accepted?"check":"package";active:lab.lastPacket===1
                onClicked:{lab.lastPacket=1;lab.accepted=true;lab.send()}
            }
            Btn {
                objectName:"sealDamaged";Layout.fillWidth:true;text:"Повреждённая";outline:true
                symbol:lab.dropped?"check":"package";active:lab.lastPacket===2
                onClicked:{lab.lastPacket=2;lab.dropped=true;lab.send()}
            }
        }
        RowLayout {
            width:parent.width;visible:!pair.seal;spacing:8
            Btn {
                objectName:"peerCheck";Layout.fillWidth:true;primary:true
                text:["Проверить связь","Повторить запрос","Получить ответ","Ещё один опыт","Ещё один опыт"][lab.step]
                onClicked:{
                    if(lab.step>=3){motion.stop();lab.step=0;return}
                    ++lab.step;lab.send()
                }
            }
            Btn {
                objectName:"peerTimeout";text:"Пропустить все ответы";outline:true
                enabled:lab.step===1||lab.step===2
                onClicked:{motion.stop();lab.step=4}
            }
        }
        Rule {}
        Txt {
            width:parent.width;wrapMode:Text.Wrap;lineHeight:1.16
            text:pair.seal?
                "Метка в профиле IPsec похожа на пломбу. Получатель проверяет её, прежде чем передать данные приложению. Рисунок показывает правило приёма без шифрования.":
                lab.step===4?"Паузы между повторами растут. Если ответа так и нет, узел прекращает сеанс. Здесь весь цикл ожидания уместился в один шаг.":
                "При долгой тишине узел отправляет защищённый запрос без пользовательских данных. Один потерянный ответ ещё не означает обрыв. После паузы можно повторить проверку."
        }
    }
}
