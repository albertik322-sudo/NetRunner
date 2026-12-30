pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

// Each experiment starts with one known neighbour policy. Changing the
// illustration never edits the network open in the main window.
Column {
    id:lab
    objectName:"labBgp"
    required property string entry
    readonly property string objective:{
        switch(entry){
        case "localpref": return "Измените LOCAL_PREF, чтобы R1 отправил пакет через R3."
        case "med": return "Подберите MED, чтобы R1 выбрал вход через R3 в соседнюю сеть."
        case "bgp_community": return "Добавьте обычную числовую метку и сохраните оба объявления."
        case "bgp_noexport": return "Передайте маршрут внутри своей AS, но не соседней AS."
        case "bgp_noadv": return "Оставьте маршрут у R1, не передавая его даже внутри своей AS."
        case "bgp_max": return "Превысьте лимит в три сети, затем верните только первые три."
        default: return ""
        }
    }
    readonly property bool solved:{
        switch(entry){
        case "localpref":
        case "med": return paths.viaThird
        case "bgp_community": return tags.tag===1&&tags.inside&&tags.outside
        case "bgp_noexport": return tags.inside&&!tags.outside
        case "bgp_noadv": return !tags.inside&&!tags.outside
        case "bgp_max": return limit.offered===4&&limit.filtered&&limit.accepted===3
        default: return false
        }
    }
    onEntryChanged:{
        paths.choice=1
        tags.tag=0
        limit.offered=2
        limit.filtered=false
        limit.down=false
        limit.retried=false
        travel.stop()
    }

    // Animate the result of a click once. Arrows and captions remain visible
    // with motion disabled, including when both announcements are suppressed.
    property real fraction:0
    function showFlow(){
        if(visible&&Theme.motion)travel.restart()
    }
    onVisibleChanged:if(!visible)travel.stop()
    Connections {target:Theme;function onMotionChanged(){if(!Theme.motion)travel.stop()}}
    NumberAnimation {
        id:travel
        target:lab;property:"fraction";from:0;to:1
        duration:paths.visible?980:680;easing.type:Easing.InOutSine
    }
    component Peer:Item {
        required property point pos
        required property string caption
        property string device:"router"
        property bool above:false
        property color ink:Theme.ink
        x:pos.x;y:pos.y
        DeviceMark {kind:parent.device;size:44;x:-22;y:-22}
        Txt {
            text:parent.caption;color:parent.ink;strong:true;font.pixelSize:13
            x:-width/2;y:parent.above?-height-20:20
        }
    }

    Column {
        id:paths
        visible:lab.entry==="localpref"||lab.entry==="med"
        width:parent.width;spacing:5
        readonly property bool med:lab.entry==="med"
        readonly property var options:med?[20,60,90]:[80,120,200]
        property int choice:1
        readonly property int first:med?40:150
        readonly property int second:options[choice]
        readonly property bool viaThird:med?second<first:second>first
        RowLayout {
            width:parent.width
            Txt {
                text:paths.med?"MED в объявлении от R3":"LOCAL_PREF для пути через R3"
                Layout.fillWidth:true;strong:true
            }
            TabStrip {
                Repeater {
                    model:paths.options
                    delegate:Btn {
                        required property int modelData
                        required property int index
                        objectName:(paths.med?"bgpMed":"bgpPref")+modelData
                        text:String(modelData);compact:true;active:paths.choice===index
                        help:(paths.med?"MED":"LOCAL_PREF")+" · R3 · "+modelData
                        onClicked:{paths.choice=index;lab.showFlow()}
                    }
                }
            }
        }
        Item {
            id:routes
            width:parent.width;height:164
            readonly property point start:Qt.point(width*.13,81)
            readonly property point goal:Qt.point(width*.87,81)
            Repeater {
                model:2
                delegate:Item {
                    id:path
                    required property int index
                    readonly property bool chosen:(index===1)===paths.viaThird
                    readonly property point via:Qt.point(routes.width/2,index===0?38:124)
                    TopicLink {
                        from:routes.start;to:path.via;enabledPath:path.chosen
                        present:travel.running;fraction:lab.fraction*2
                    }
                    TopicLink {
                        from:path.via;to:routes.goal;enabledPath:path.chosen
                        present:travel.running;fraction:lab.fraction*2-1
                    }
                    Peer {
                        pos:path.via;above:path.index===0
                        caption:(path.index===0?"R2 · "+paths.first:"R3 · "+paths.second)+(path.chosen?" · выбран":"")
                        ink:path.chosen?Theme.green:Theme.sub
                    }
                }
            }
            Peer {pos:routes.start;caption:"R1 · наша сеть"}
            Peer {pos:routes.goal;device:"server";caption:"203.0.113.8"}
        }
        Para {
            muted:false
            text:paths.med
                 ?"R2 и R3 из одной AS 65010 объявили одну сеть. При прочих равных R1 выбирает меньший MED. Так сосед подсказывает, какой вход ему удобнее."
                 :"R1 сравнивает два пути к одной сети. В нашей AS выше приоритет у пути с большим LOCAL_PREF. Этот выбор остаётся внутри AS."
        }
    }

    // R1 has selected an external route. Neither neighbour shown here
    // supplied it. Both export policies allow it before the tag is applied.
    Column {
        id:tags
        visible:["bgp_community","bgp_noexport","bgp_noadv"].includes(lab.entry)
        width:parent.width;spacing:10
        property int tag:0
        readonly property bool inside:tag!==3
        readonly property bool outside:tag<2
        TabStrip {
            anchors.horizontalCenter:parent.horizontalCenter
            Repeater {
                model:["Без метки","65010:25","NO_EXPORT","NO_ADVERTISE"]
                delegate:Btn {
                    required property int index
                    required property string modelData
                    objectName:"bgpTag"+["None","Ordinary","NoExport","NoAdvertise"][index]
                    text:modelData;compact:true;active:tags.tag===index
                    onClicked:{tags.tag=index;lab.showFlow()}
                }
            }
        }
        Item {
            id:scope
            width:parent.width;height:122
            readonly property point source:Qt.point(width*.48,60)
            Rectangle {
                width:parent.width*.665;height:parent.height;radius:6;color:Theme.paper
                border.color:Theme.edge
            }
            Txt {x:12;y:8;text:"Наша AS 65001";small:true;muted:true}
            Txt {x:parent.width*.7;y:8;text:"Соседняя AS 65020";small:true;muted:true}
            Repeater {
                model:2
                delegate:Item {
                    id:recipient
                    required property int index
                    readonly property bool allowed:index===0?tags.inside:tags.outside
                    readonly property point pos:Qt.point(scope.width*(index===0?.14:.84),60)
                    readonly property real middle:(scope.source.x+pos.x)/2
                    TopicLink {
                        from:scope.source;to:recipient.pos;enabledPath:recipient.allowed
                        present:travel.running;fraction:lab.fraction
                    }
                    Txt {
                        text:recipient.index===0?"iBGP":"eBGP";small:true;muted:true
                        x:recipient.middle-width/2;y:32
                    }
                    Glyph {
                        visible:!recipient.allowed;symbol:"x";ink:Theme.red;size:19
                        x:recipient.middle-width/2;y:recipient.pos.y-height/2
                        scale:travel.running?1+.24*Math.sin(lab.fraction*Math.PI):1
                    }
                    Peer {
                        pos:recipient.pos
                        caption:(recipient.index===0?"R2":"R3")+(recipient.allowed?" · получил":" · нет анонса")
                        ink:recipient.allowed?Theme.green:Theme.sub
                    }
                }
            }
            Peer {pos:scope.source;caption:"R1 · путь есть"}
        }
        Para {
            muted:false
            text:[
                "R1 выбрал маршрут от другого провайдера. Пока правила разрешают объявить его обоим соседям. Выберите метку и проследите за стрелками.",
                "Оба соседа видят маршрут с меткой 65010:25. Здесь для неё нет особого правила. Сама по себе такая метка не меняет приоритет и не ограничивает передачу.",
                "В этом примере нет конфедерации. NO_EXPORT удерживает маршрут внутри AS 65001. R1 может сообщить его R2, а R3 за границей AS объявление не получит.",
                "NO_ADVERTISE запрещает R1 объявлять этот путь любым соседям BGP. Сам R1 по-прежнему может отправлять пакеты по этому маршруту."
            ][tags.tag]
        }
    }

    Column {
        id:limit
        visible:lab.entry==="bgp_max"
        width:parent.width;spacing:9
        property int offered:2
        property bool filtered:false
        property bool down:false
        property bool retried:false
        readonly property int accepted:down?0:filtered?3:offered
        function announce(){
            down=offered>3&&!filtered
            lab.showFlow()
        }
        Item {
            id:exchange
            width:parent.width;height:96
            readonly property point sender:Qt.point(width*.13,37)
            readonly property point receiver:Qt.point(width*.87,37)
            TopicLink {
                from:exchange.sender;to:exchange.receiver;enabledPath:!limit.down
                fraction:lab.fraction;present:travel.running
            }
            Peer {pos:exchange.sender;caption:"R2 · отправитель"}
            Peer {pos:exchange.receiver;caption:"R1 · принято "+limit.accepted+" из 3"}
            Txt {
                anchors.horizontalCenter:parent.horizontalCenter;y:6
                text:limit.down?"Сеанс BGP остановлен":"Сеанс BGP установлен"
                color:limit.down?Theme.red:Theme.green;strong:true
            }
            Glyph {visible:limit.down;symbol:"x";ink:Theme.red;size:19;x:parent.width/2-width/2;y:37-height/2}
            Txt {anchors.horizontalCenter:parent.horizontalCenter;y:52;text:"Лимит R1 · 3 префикса";muted:true;small:true}
        }
        RowLayout {
            width:parent.width;spacing:6
            Repeater {
                model:4
                delegate:Rectangle {
                    required property int index
                    readonly property bool accepted:index<limit.accepted
                    readonly property bool excluded:index===3&&limit.filtered
                    Layout.fillWidth:true;Layout.preferredWidth:1;implicitHeight:49;radius:5
                    color:accepted?Theme.success:Theme.paper;border.color:accepted?Theme.green:Theme.edge
                    Behavior on color {enabled:Theme.motion&&limit.visible;ColorAnimation {duration:155}}
                    Txt {
                        anchors.horizontalCenter:parent.horizontalCenter;y:5
                        text:"10.0."+(parent.index+1)+".0/24";mono:true;small:true
                    }
                    Txt {
                        anchors.horizontalCenter:parent.horizontalCenter;y:25;small:true
                        text:parent.excluded?"Фильтр R2":parent.index>=limit.offered?"Нет анонса":parent.accepted?"У R1":parent.index===3?"Сверх лимита":"Удалён"
                        color:parent.excluded?Theme.amber:parent.accepted?Theme.green:limit.down?Theme.red:Theme.sub
                    }
                }
            }
        }
        Row {
            anchors.horizontalCenter:parent.horizontalCenter;spacing:8
            Btn {
                objectName:"bgpAnnounce";text:"Добавить сеть";compact:true;outline:true
                enabled:limit.offered<4
                onClicked:{limit.offered++;limit.announce()}
            }
            Btn {
                objectName:"bgpFilter";text:"Фильтр 4-й сети на R2";compact:true;outline:true
                enabled:limit.offered===4;active:limit.filtered
                onClicked:{
                    limit.filtered=!limit.filtered
                    limit.retried=false
                    if(!limit.down)limit.announce()
                }
            }
            Btn {
                objectName:"bgpRestart";text:"Восстановить сеанс";compact:true;outline:true;enabled:limit.down
                onClicked:{limit.retried=true;limit.announce()}
            }
        }
        Para {
            muted:false
            text:limit.down
                ?limit.filtered?"Теперь R2 объявит только три сети. Восстановите сеанс, чтобы R1 снова получил маршруты."
                  :limit.retried?"R2 снова объявил четыре сети. Сначала отфильтруйте четвёртую на R2, затем восстановите сеанс."
                  :"Четвёртая сеть превысила лимит. В NetRunner R1 останавливает сеанс и удаляет все пути от R2. Фильтр на R2 уберёт лишнее объявление."
                :limit.filtered?"R2 оставил четвёртую сеть у себя. R1 снова видит три нужных маршрута, и сеанс работает при прежнем лимите."
                  :limit.offered===3?"Три сети из трёх. Сеанс работает, пока число разных префиксов не превысит лимит. Добавьте ещё одну сеть."
                  :"R2 объявил две сети. R1 считает разные адресные блоки, или префиксы. Добавьте третью сеть и посмотрите, останется ли сеанс активным."
        }
    }
}
