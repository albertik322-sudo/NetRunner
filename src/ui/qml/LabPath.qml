pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Column {
    id:lab
    objectName:"labPath"
    required property string entry
    readonly property string objective:{
        switch(entry){
        case "ttl": return "Подберите начальный TTL, чтобы запрос IPv4 прошёл через оба роутера до сервера."
        case "trace": return "Увеличивайте TTL по одному, чтобы узнать адреса R1, R2 и сервера по порядку."
        case "fin": return "Завершите отправку клиента, получите ответ сервера и закройте второе направление."
        case "rst": return "Сравните отказ при подключении к закрытому порту со сбросом активного сеанса."
        default: return ""
        }
    }
    readonly property bool solved:{
        switch(entry){
        case "ttl": return route.ttl===3
        case "trace": return route.found===3
        case "fin": return tcp.lateReply&&tcp.serverDone
        case "rst": return tcp.refused&&tcp.aborted
        default: return false
        }
    }
    function reset(){
        motion.stop()
        route.ttl=0
        route.found=0
        tcp.action=""
        tcp.lateReply=false
        tcp.clientDone=false
        tcp.serverDone=false
        tcp.clientFirst=false
        tcp.refused=false
        tcp.aborted=false
    }
    onEntryChanged:reset()

    // The animation only replays the exchange. Its final state and progress
    // are available immediately, also when the user has motion turned off.
    property real progress:0
    function replay(){
        motion.stop()
        if(visible&&Theme.motion)motion.start()
    }
    onVisibleChanged:if(!visible)motion.stop()
    Connections {
        target:Theme
        function onMotionChanged(){if(!Theme.motion)motion.stop()}
    }
    NumberAnimation {
        id:motion
        target:lab;property:"progress";from:0;to:2
        duration:route.visible?500+route.ttl*300:tcp.action==="abort"?540:980
    }

    Column {
        id:route
        width:parent.width;spacing:7
        visible:lab.entry==="ttl"||lab.entry==="trace"
        readonly property bool trace:lab.entry==="trace"
        property int ttl:0
        property int found:0
        readonly property var hosts:["ПК","R1","R2","Сервер"]
        readonly property var addresses:["","192.0.2.1","198.51.100.1","203.0.113.8"]
        readonly property color replyInk:ttl===3?Theme.green:Theme.amber
        function probe(value){
            ttl=value
            if(trace&&value===found+1)++found
            lab.replay()
        }
        RowLayout {
            width:parent.width
            Txt {text:"Запрос с ПК";strong:true;Layout.fillWidth:true}
            TabStrip {
                Repeater {
                    model:3
                    delegate:Btn {
                        required property int index
                        objectName:"pathTtl"+(index+1)
                        text:"TTL "+(index+1);compact:true;active:route.ttl===index+1
                        help:"Отправить новый запрос с TTL "+(index+1)
                        Layout.preferredWidth:92
                        onClicked:route.probe(index+1)
                    }
                }
            }
        }
        Item {
            id:map
            width:parent.width;height:route.trace?127:103
            function node(i){return 62+i*(width-124)/3}
            Repeater {
                model:3
                delegate:Item {
                    id:hop
                    required property int index
                    readonly property real a:map.node(index)
                    readonly property real b:map.node(index+1)
                    readonly property bool used:index<route.ttl
                    Txt {
                        visible:hop.used;mono:true;small:true
                        text:"TTL "+(route.ttl-hop.index)
                        x:(hop.a+hop.b-width)/2;y:6
                    }
                    TopicLink {
                        from:Qt.point(hop.a,39);to:Qt.point(hop.b,39)
                        enabledPath:hop.used;present:motion.running;pad:26
                        fraction:lab.progress*route.ttl-hop.index
                        ink:Theme.device("pc")
                    }
                    // A distinct ICMP response traverses the reverse path in
                    // this example. The forward packet's TTL is never reused.
                    TopicLink {
                        visible:hop.used
                        from:Qt.point(hop.a,64);to:Qt.point(hop.b,64)
                        backward:true;present:motion.running;pad:26
                        fraction:(lab.progress-1)*route.ttl-(route.ttl-1-hop.index)
                        ink:route.replyInk
                    }
                }
            }
            Repeater {
                model:4
                delegate:Item {
                    id:device
                    required property int index
                    readonly property bool responds:index>0&&index===route.ttl
                    x:map.node(index)
                    DeviceMark {kind:device.index===0?"pc":device.index===3?"server":"router";size:50;x:-25;y:26}
                    Txt {
                        text:route.hosts[device.index];strong:true;x:-width/2;y:79
                        color:device.responds?route.replyInk:Theme.ink
                    }
                    Txt {
                        visible:route.trace&&device.index>0
                        text:device.index<=route.found?route.addresses[device.index]:"…"
                        mono:true;small:true;muted:true;x:-width/2;y:102
                    }
                }
            }
        }
        Txt {
            objectName:"pathAnswer";strong:true
            color:route.ttl?route.replyInk:Theme.sub
            text:!route.ttl?"Отправьте первый запрос к серверу"
                :route.hosts[route.ttl]+"  ·  "+(route.trace?route.addresses[route.ttl]+"  ·  ":"")
                 +(route.ttl===3?"ICMP Echo Reply":"ICMP Time Exceeded")
        }
        Txt {
            width:parent.width;wrapMode:Text.Wrap;lineHeight:1.2;font.pixelSize:13
            text:{
                if(!route.ttl)return route.trace
                    ?"Начните с TTL 1. Каждый раз ПК отправляет новый запрос к серверу. Адрес отправителя ответа покажет следующий узел."
                    :"В этом примере каждый роутер при пересылке отнимает единицу от TTL. Числа над линиями покажут запас на каждом участке."
                const result=route.ttl===3
                    ?"После двух пересылок TTL равен 1. Сервер получил запрос и отправил эхо-ответ."
                    :route.hosts[route.ttl]+" получил пакет с TTL 1. Дальше переслать его нельзя, поэтому роутер сообщил ПК об истечении TTL."
                if(!route.trace)return result
                if(route.found===3)return result+" Вся цепочка адресов собрана. В реальной сети некоторые узлы могут не отвечать."
                return result+" Для следующей строки трассировки отправьте запрос с TTL "+(route.found+1)+"."
            }
        }
    }

    Column {
        id:tcp
        visible:lab.entry==="fin"||lab.entry==="rst"
        width:parent.width;spacing:8
        readonly property bool fin:lab.entry==="fin"
        property string action:""
        property bool clientDone:false
        property bool serverDone:false
        property bool clientFirst:false
        property bool lateReply:false
        property bool refused:false
        property bool aborted:false
        readonly property bool backwardFirst:action==="reply"||action==="serverFin"||action==="abort"
        readonly property bool both:clientDone&&serverDone

        // Complete the corresponding ACK in each step. A FIN in the other
        // direction remains legal even if the server still owes a reply.
        function exchange(what){
            switch(what){
            case "clientFin":
                if(clientDone)return
                clientFirst=!serverDone
                clientDone=true
                break
            case "reply":
                if(serverDone)return
                lateReply=clientDone
                break
            case "serverFin":
                if(serverDone)return
                serverDone=true
                break
            case "closed": refused=true;break
            case "abort": aborted=true;break
            default: return
            }
            action=what
            lab.replay()
        }
        function tcpState(client){
            if(!fin)return action?"CLOSED":""
            if(both)return client===clientFirst?"TIME-WAIT":"CLOSED"
            if(!clientDone&&!serverDone)return "ESTABLISHED"
            return (client?clientDone:serverDone)?"FIN-WAIT-2":"CLOSE-WAIT"
        }

        Item {
            id:pair
            width:parent.width;height:139
            readonly property int inset:78
            Txt {
                x:(pair.width-width)/2;y:7;strong:true
                text:tcp.action==="abort"?"":tcp.action==="closed"?"SYN"
                    :tcp.action==="clientFin"?"FIN + ACK":tcp.action?"ACK":"Клиент → сервер"
            }
            TopicLink {
                visible:tcp.action!=="abort"
                from:Qt.point(pair.inset,42);to:Qt.point(pair.width-pair.inset,42)
                enabledPath:!!tcp.action;present:motion.running;pad:30
                fraction:lab.progress-(tcp.backwardFirst?1:0)
                ink:Theme.device("pc")
            }
            TopicLink {
                from:Qt.point(pair.inset,72);to:Qt.point(pair.width-pair.inset,72)
                enabledPath:!!tcp.action;present:motion.running;backward:true;pad:30
                fraction:tcp.action==="abort"?lab.progress/2:lab.progress-(tcp.backwardFirst?0:1)
                ink:tcp.fin?Theme.green:Theme.red
            }
            Txt {
                x:(pair.width-width)/2;y:87;strong:true
                text:tcp.action==="closed"?"RST + ACK":tcp.action==="abort"?"RST"
                    :tcp.action==="reply"?"Данные + ACK":tcp.action==="serverFin"?"FIN + ACK"
                    :tcp.action?"ACK":"Сервер → клиент"
            }
            Repeater {
                model:2
                delegate:Item {
                    id:endpoint
                    required property int index
                    x:index?pair.width-pair.inset:pair.inset
                    DeviceMark {kind:endpoint.index?"server":"pc";size:56;x:-28;y:29}
                    Txt {text:endpoint.index?"Сервер":"Клиент";strong:true;x:-width/2;y:89}
                    Txt {
                        text:tcp.tcpState(!endpoint.index);x:-width/2;y:112;small:true;mono:true;muted:true
                        objectName:endpoint.index?"pathServerState":"pathClientState"
                    }
                }
            }
        }
        RowLayout {
            visible:tcp.fin;width:parent.width;spacing:6
            Btn {
                objectName:"pathFinClient";text:"FIN клиента";compact:true;outline:true
                help:"Клиент закончил отправку данных"
                Layout.fillWidth:true;enabled:!tcp.clientDone
                onClicked:tcp.exchange("clientFin")
            }
            Btn {
                objectName:"pathReply";text:"Ответить с сервера";compact:true;outline:true
                help:"Передать данные на клиент"
                Layout.fillWidth:true;enabled:!tcp.serverDone
                onClicked:tcp.exchange("reply")
            }
            Btn {
                objectName:"pathFinServer";text:"FIN сервера";compact:true;outline:true
                help:"Сервер закончил отправку данных"
                Layout.fillWidth:true;enabled:!tcp.serverDone
                onClicked:tcp.exchange("serverFin")
            }
        }
        RowLayout {
            visible:!tcp.fin;width:parent.width;spacing:6
            Btn {
                objectName:"pathClosed";text:"Запрос к закрытому порту";compact:true;outline:true
                Layout.fillWidth:true;active:tcp.action==="closed"
                onClicked:tcp.exchange("closed")
            }
            Btn {
                objectName:"pathAbort";text:"Сбросить активный сеанс";compact:true;outline:true
                Layout.fillWidth:true;active:tcp.action==="abort"
                onClicked:tcp.exchange("abort")
            }
        }
        Txt {
            objectName:"pathTcpResult"
            width:parent.width;wrapMode:Text.Wrap;lineHeight:1.2;font.pixelSize:13
            text:{
                if(!tcp.fin){
                    if(tcp.action==="closed")return "Клиент запросил соединение (SYN). Служба на этом порту не запущена. Сервер ответил RST + ACK и отклонил запрос. Сеанс не начался."
                    if(tcp.action==="abort")return "Здесь связь уже была установлена. Сервер прервал её с помощью RST. Клиент принял сброс без ответного ACK. Обмен данными сразу прекратился."
                    return "Это два независимых примера. В первом клиент только пытается подключиться. Во втором соединение уже установлено и сервер его прерывает."
                }
                if(tcp.both)return tcp.lateReply
                    ?"Клиент подтвердил FIN сервера. Оба закончили передачу. Клиент остаётся в TIME-WAIT, чтобы при необходимости подтвердить повторный FIN."
                    :"Оба закончили передачу до нужного ответа. Сбросьте опыт и попробуйте ответить с сервера после FIN клиента."
                if(tcp.serverDone)return "Клиент подтвердил FIN сервера. Клиент ещё может отправлять данные, но сервер уже не сможет ответить данными. Для нового опыта выполните сброс."
                if(tcp.action==="reply")return tcp.lateReply
                    ?"Клиент получил данные и отправил подтверждение ACK. Свой поток он уже закрыл, но принимать ответы по-прежнему может."
                    :"Сервер передал данные, пока оба направления открыты. Попробуйте ответить ещё раз после FIN клиента."
                if(tcp.clientDone)return "Сервер подтвердил FIN клиента сообщением ACK. Клиент закончил отправку данных, но всё ещё может получить ответ от сервера."
                return "Соединение установлено. У каждой стороны есть своё направление передачи. FIN завершает отправку с одной стороны, ACK подтверждает получение."
            }
        }
    }
}
