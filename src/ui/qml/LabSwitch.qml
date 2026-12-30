pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Column {
    id:lab
    objectName:"labSwitch"
    required property string entry
    readonly property string objective:{
        switch(entry){
        case "multicast": return "Сделайте так, чтобы трансляцию группы 239.192.1.1 смотрел только ПК2."
        case "voice": return "По одному кабелю передайте данные ПК в VLAN 10, а голос в VLAN 20."
        case "pagp": return "Согласуйте по PAgP один общий канал из двух линий."
        case "shutdown": return "Восстановите связь между R1 и SW1. Кабель уже подключён."
        default: return ""
        }
    }
    readonly property bool solved:{
        switch(entry){
        case "multicast": return !group.first&&group.second
        case "voice": return voice.dataVlan===10&&voice.callVlan===20
        case "pagp": return bundle.members===2
        case "shutdown": return ports.linkUp
        default: return false
        }
    }
    onEntryChanged:{
        travel.stop()
        group.first=true;group.second=false
        voice.dataTagged=true;voice.callTagged=false;voice.speaking=false
        bundle.leftStarts=false;bundle.rightStarts=false
        ports.routerUp=false;ports.switchUp=true
    }

    property real fraction:0
    function showFlow(){
        if(visible&&Theme.motion)travel.restart()
    }
    onVisibleChanged:if(!visible)travel.stop()
    Connections {target:Theme;function onMotionChanged(){if(!Theme.motion)travel.stop()}}
    NumberAnimation {
        id:travel
        target:lab;property:"fraction";from:0;to:1
        duration:ports.visible?660:1060;easing.type:Easing.InOutSine
    }

    component Station:Item {
        required property point pos
        required property string kind
        required property string name
        x:pos.x;y:pos.y
        DeviceMark {kind:parent.kind;size:46;x:-23;y:-23}
        Txt {text:parent.name;x:-width/2;y:21;strong:true;font.pixelSize:13}
    }
    component Setting:RowLayout {
        id:option
        required property string label
        required property string firstId
        required property string secondId
        required property string firstText
        required property string secondText
        required property bool second
        required property string status
        required property bool ok
        signal choose(bool value)
        width:parent.width;spacing:8
        Txt {text:option.label;Layout.preferredWidth:138;strong:true}
        TabStrip {
            Btn {
                compact:true;objectName:option.firstId;text:option.firstText;active:!option.second
                Accessible.name:option.label+" · "+text
                onClicked:option.choose(false)
            }
            Btn {
                compact:true;objectName:option.secondId;text:option.secondText;active:option.second
                Accessible.name:option.label+" · "+text
                onClicked:option.choose(true)
            }
        }
        Txt {
            Layout.fillWidth:true;horizontalAlignment:Text.AlignRight
            text:option.status;color:option.ok?Theme.green:Theme.amber;strong:true;font.pixelSize:13
        }
    }

    // Both egress ports forward within the same VLAN. Only membership at
    // the receiver changes, so neither branch of this L2 diagram disappears.
    Column {
        id:group
        visible:lab.entry==="multicast";width:parent.width;spacing:7
        property bool first:true
        property bool second:false
        Item {
            id:cast
            width:parent.width;height:148
            readonly property point sender:Qt.point(width*.09,69)
            readonly property point sw:Qt.point(width*.39,69)
            TopicLink {
                from:cast.sender;to:cast.sw;ink:Theme.device("pc")
                present:travel.running;fraction:lab.fraction*2
            }
            Txt {text:"239.192.1.1";mono:true;small:true;x:parent.width*.24-width/2;y:39}
            Station {pos:cast.sender;kind:"server";name:"Сервер"}
            Station {pos:cast.sw;kind:"switch";name:"SW1"}
            Repeater {
                model:2
                delegate:Item {
                    id:viewer
                    required property int index
                    readonly property bool joined:index===0?group.first:group.second
                    readonly property point pos:Qt.point(cast.width*.67,index===0?27:106)
                    TopicLink {
                        from:cast.sw;to:viewer.pos;ink:Theme.device("pc")
                        present:travel.running;fraction:lab.fraction*2-1
                    }
                    Station {pos:viewer.pos;kind:"pc";name:"ПК"+(viewer.index+1)}
                    Column {
                        x:cast.width*.86-width/2;y:viewer.pos.y-20;spacing:4
                        Btn {
                            objectName:"switchJoin"+(viewer.index+1)
                            text:viewer.joined?"Отписаться":"Подписаться"
                            compact:true;outline:true
                            Accessible.name:"ПК"+(viewer.index+1)+" · "+text
                            onClicked:{
                                if(viewer.index===0)group.first=!group.first
                                else group.second=!group.second
                                lab.showFlow()
                            }
                        }
                        Txt {
                            anchors.horizontalCenter:parent.horizontalCenter
                            text:viewer.joined?"Идёт показ":"Нет показа"
                            color:viewer.joined?Theme.green:Theme.sub;strong:true;small:true
                        }
                    }
                }
            }
        }
        Para {
            muted:false
            text:"Сервер отправляет один пакет на адрес группы. Здесь SW1 не отслеживает подписки (IGMP snooping выключен), поэтому кадр идёт на оба порта VLAN. Приложение получает поток только на ПК, который вступил в группу."
        }
    }

    // The phone forwards the PC's frame unchanged. The shared link carries
    // an untagged frame or an 802.1Q frame with VID 20, as selected below.
    Column {
        id:voice
        visible:lab.entry==="voice";width:parent.width;spacing:8
        property bool dataTagged:true
        property bool callTagged:false
        property bool speaking:false
        readonly property int dataVlan:dataTagged?20:10
        readonly property int callVlan:callTagged?20:10
        Item {
            id:desk
            width:parent.width;height:86
            readonly property point pc:Qt.point(width*.09,39)
            readonly property point phone:Qt.point(width*.43,39)
            readonly property point sw:Qt.point(width*.90,39)
            TopicLink {
                from:desk.pc;to:desk.phone;ink:Theme.device("pc");enabledPath:!voice.speaking
                present:travel.running;fraction:lab.fraction*2
            }
            TopicLink {
                from:desk.phone;to:desk.sw;ink:voice.speaking?Theme.accent:Theme.device("pc")
                present:travel.running;fraction:voice.speaking?lab.fraction:lab.fraction*2-1
            }
            Station {pos:desk.pc;kind:"pc";name:"ПК"}
            Station {pos:desk.phone;kind:"phone";name:"IP-телефон"}
            Station {pos:desk.sw;kind:"switch";name:"SW1 · Fa0/1"}
            Txt {
                x:parent.width*.665-width/2;y:8;small:true;strong:true
                text:(voice.speaking?"Голос":"Данные ПК")+((voice.speaking?voice.callTagged:voice.dataTagged)?" · тег 20":" · без тега")
            }
        }
        Setting {
            label:"Данные ПК";firstText:"Без тега";secondText:"Тег 20"
            firstId:"switchDataPlain";secondId:"switchDataTag";second:voice.dataTagged
            status:"VLAN "+voice.dataVlan;ok:voice.dataVlan===10
            onChoose:value=>{voice.dataTagged=value;voice.speaking=false;lab.showFlow()}
        }
        Setting {
            label:"Голос";firstText:"Без тега";secondText:"Тег 20"
            firstId:"switchVoicePlain";secondId:"switchVoiceTag";second:voice.callTagged
            status:"VLAN "+voice.callVlan;ok:voice.callVlan===20
            onChoose:value=>{voice.callTagged=value;voice.speaking=true;lab.showFlow()}
        }
        Para {
            muted:false
            text:(voice.dataVlan===voice.callVlan?"Оба потока попали в одну VLAN. ":voice.dataTagged?"Голос и данные поменялись местами. ":"Потоки разделены. ")+
                 "Телефон пропускает кадры ПК без изменений. На общем порту SW1 относит кадры без тега к VLAN 10, а с тегом 20 к голосовой VLAN 20."
        }
    }

    Column {
        id:bundle
        visible:lab.entry==="pagp";width:parent.width;spacing:8
        property bool leftStarts:false
        property bool rightStarts:false
        readonly property int members:leftStarts||rightStarts?2:0
        Item {
            id:pair
            width:parent.width;height:110
            Repeater {
                model:2
                delegate:TopicLink {
                    required property int index
                    from:Qt.point(pair.width*.11,index===0?40:65)
                    to:Qt.point(pair.width*.89,from.y)
                    enabledPath:bundle.members===2;present:travel.running
                    // Negotiation PDUs run on both ports, not duplicate data.
                    backward:(bundle.leftStarts&&bundle.rightStarts?index===1:bundle.rightStarts)!==(lab.fraction>=.5&&travel.running)
                    fraction:lab.fraction<.5?lab.fraction*2:lab.fraction*2-1
                }
            }
            Station {pos:Qt.point(pair.width*.11,52);kind:"switch";name:"SW1"}
            Station {pos:Qt.point(pair.width*.89,52);kind:"switch";name:"SW2"}
            Txt {
                anchors.horizontalCenter:parent.horizontalCenter;y:5;strong:true
                text:bundle.members?"Po1 · один общий канал":"Общий канал не создан"
                color:bundle.members?Theme.green:Theme.amber
            }
            Txt {
                anchors.horizontalCenter:parent.horizontalCenter;y:82;muted:true;small:true
                text:"Линий в группе · "+bundle.members+" из 2"
            }
        }
        Setting {
            label:"SW1 · PAgP";firstText:"auto";secondText:"desirable"
            firstId:"switchPAgp1Auto";secondId:"switchPAgp1Desirable";second:bundle.leftStarts
            ok:bundle.members===2;status:second?"Начинает обмен":ok?"Отвечает":"Ждёт соседа"
            onChoose:value=>{bundle.leftStarts=value;lab.showFlow()}
        }
        Setting {
            label:"SW2 · PAgP";firstText:"auto";secondText:"desirable"
            firstId:"switchPAgp2Auto";secondId:"switchPAgp2Desirable";second:bundle.rightStarts
            ok:bundle.members===2;status:second?"Начинает обмен":ok?"Отвечает":"Ждёт соседа"
            onChoose:value=>{bundle.rightStarts=value;lab.showFlow()}
        }
        Para {
            muted:false
            text:(bundle.members?"Обе линии вошли в один канал. ":"Оба коммутатора ждут, поэтому обмен не начинается. ")+
                 "Здесь скорости и VLAN совпадают. В режиме auto порт только отвечает. Достаточно, чтобы хотя бы одна сторона начала согласование в режиме desirable."
        }
    }

    Column {
        id:ports
        visible:lab.entry==="shutdown";width:parent.width;spacing:8
        property bool routerUp:false
        property bool switchUp:true
        readonly property bool linkUp:routerUp&&switchUp
        Item {
            id:cable
            width:parent.width;height:93
            readonly property point router:Qt.point(width*.14,42)
            readonly property point sw:Qt.point(width*.86,42)
            TopicLink {
                from:cable.router;to:cable.sw;enabledPath:ports.linkUp
                present:travel.running;fraction:lab.fraction
            }
            Station {pos:cable.router;kind:"router";name:"R1 · 192.0.2.1/24"}
            Station {pos:cable.sw;kind:"switch";name:"SW1"}
            Repeater {
                model:2
                delegate:Rectangle {
                    required property int index
                    x:index===0?cable.router.x+24:cable.sw.x-34;y:37
                    width:10;height:10;radius:5
                    color:ports.linkUp?Theme.green:(index===0?ports.routerUp:ports.switchUp)?Theme.amber:Theme.red
                    Behavior on color {enabled:Theme.motion&&ports.visible;ColorAnimation {duration:160}}
                }
            }
            Txt {anchors.horizontalCenter:parent.horizontalCenter;y:10;text:"Кабель подключён";muted:true;small:true}
            Txt {
                anchors.horizontalCenter:parent.horizontalCenter;y:58;strong:true
                text:ports.linkUp?"Связь есть":"Связи нет";color:ports.linkUp?Theme.green:Theme.red
            }
        }
        Setting {
            label:"R1 · Gi0/0";firstText:"shutdown";secondText:"no shutdown"
            firstId:"switchPort1Off";secondId:"switchPort1On";second:ports.routerUp
            status:!second?"Отключён":ports.linkUp?"Работает":"Нет сигнала";ok:ports.linkUp
            onChoose:value=>{ports.routerUp=value;lab.showFlow()}
        }
        Setting {
            label:"SW1 · Gi0/1";firstText:"shutdown";secondText:"no shutdown"
            firstId:"switchPort2Off";secondId:"switchPort2On";second:ports.switchUp
            status:!second?"Отключён":ports.linkUp?"Работает":"Нет сигнала";ok:ports.linkUp
            onChoose:value=>{ports.switchUp=value;lab.showFlow()}
        }
        Para {
            muted:false
            text:ports.linkUp?"Оба порта включены и кабель исправен. Адрес R1 сохранился. Команда shutdown временно отключает порт, а no shutdown снимает этот запрет."
                :(!ports.routerUp&&!ports.switchUp?"Выключены оба порта. ":ports.routerUp?"Выключен порт SW1. ":"Выключен порт R1. ")+
                 "Команда shutdown запрещает работу порта. Чтобы появилась связь, снимите запрет командой no shutdown на каждом отключённом порту."
        }
    }
}
