import QtQuick
import QtQuick.Layouts

Column {
    id:measure
    required property var panel
    readonly property var app:panel.app
    readonly property int uid:panel.uid
    readonly property var state:{
        let t=app.heartbeat
        return visible&&uid?sim.speedInfo(uid):({})
    }
    readonly property bool busy:!!state.active
    readonly property bool udp:transport.currentIndex===1
    property int chart:0
    readonly property bool canInspect:!!state.sender&&!state.udp&&!!state.peakWindow
    readonly property int graph:canInspect?chart:0
    function metric(point){
        return graph===1?Number(point.cwnd||0)/1024:graph===2?Number(point.rtt||0):point.mbps
    }
    function reading(point){return fmt(metric(point),graph===1?1:graph===2?3:2)+(graph===1?" КиБ":graph===2?" мс":" Мбит/с")}
    readonly property var options:{
        let options=[]
        for(let peer of sim.devices)if(peer.iperf&&peer.power&&peer.id!==uid){
            if(peer.ip)options.push({ip:peer.ip,label:peer.name+"  ·  "+peer.ip})
            if(peer.ip6)options.push({ip:peer.ip6,label:peer.name+"  ·  "+peer.ip6})
        }
        return options
    }
    spacing:8
    function fmt(n,precision){return Number(n||0).toFixed(precision).replace(".",",")}
    function init(){
        const previous=!!state.client&&!!state.target
        const suggested=app.study.part==="iperf"&&app.study.pointer?.id===uid?app.study.pointer.extra:""
        server.text=suggested||(previous?state.target:options.length?options[0].ip:"")
        transport.currentIndex=previous&&state.udp?1:0
        reverse.checked=previous&&!!state.reverse
        algorithm.currentIndex=previous&&state.algorithm==="NewReno"?1:0
        chart=0
    }
    Component.onCompleted:init()
    onUidChanged:Qt.callLater(init)
    function start(){
        let args={op:"iperf",action:"start",target:server.text.trim(),udp:udp,reverse:reverse.checked,dscp:[0,46,34,8][priority.currentIndex]}
        if(udp){
            const rate=loadRate.text.trim().replace(",",".")
            if(!/^\d{1,3}(\.\d{1,6})?$/.test(rate)||Number(rate)<.001||Number(rate)>100){
                app.message("Введите нагрузку от 0,001 до 100 Мбит/с.",true);loadRate.forceActiveFocus();return
            }
            args.rate=Math.round(Number(rate)*1000000)
            args.seconds=[1,3,5,10][duration.currentIndex]
        }else{
            args.bytes=[262144,1048576,4194304,16777216][amount.currentIndex]
            args.algorithm=algorithm.currentIndex===1?"reno":"cubic"
        }
        chart=0
        if(sim.configure(uid,args)&&!sim.running)app.message("Продолжите симуляцию, чтобы начать замер.")
    }
    Check {
        objectName:"perfListener"
        width:parent.width
        text:"Принимать замеры на этом узле"
        checked:!!measure.state.enabled
        help:"Включите на одном из двух устройств. На другом укажите его адрес. iPerf3 откроет виртуальный порт 5201."
        onClicked:sim.configure(measure.uid,{op:"iperf",action:"listen",enabled:checked})
    }
    Para {
        small:true;visible:!measure.busy&&!measure.options.length
        text:measure.state.enabled?"Теперь откройте iPerf3 на другом устройстве и выберите этот узел.":"На другом ПК, ноутбуке или сервере откройте iPerf3 и включите приём. Затем измерьте скорость отсюда."
    }
    Column {
        visible:!measure.busy&&(!measure.state.enabled||measure.options.length>0||!!server.text||manual.checked)
        width:parent.width;spacing:7
        RowLayout {
            width:parent.width;spacing:6
            Field {
                id:server;objectName:"perfTarget";Layout.fillWidth:true;Layout.minimumWidth:80
                placeholderText:"IPv4 или IPv6 получателя"
                help:"Адрес устройства с включённым приёмом iPerf3. Можно ввести адрес вручную, в том числе через NAT."
                onAccepted:if(text.trim()&&!measure.busy)measure.start()
            }
            Choice {
                id:pick;objectName:"perfTargets";visible:measure.options.length>0
                Layout.preferredWidth:78;displayText:"Узлы";listWidth:measure.width
                model:measure.options.map(o=>o.label)
                help:"Выбрать адрес устройства, где включён приём."
                onActivated:if(measure.options[currentIndex])server.text=measure.options[currentIndex].ip
            }
        }
        RowLayout {
            width:parent.width;spacing:6
            Choice {
                id:transport;objectName:"perfTransport";model:["TCP","UDP"];Layout.preferredWidth:83
                help:"TCP подстраивает скорость и повторяет потерянные сегменты. UDP поддерживает заданную нагрузку."
            }
            Choice {
                id:amount;visible:!measure.udp;objectName:"perfAmount";Layout.fillWidth:true
                model:["256 КиБ","1 МиБ","4 МиБ","16 МиБ"];currentIndex:1
                help:"Передаваемый объём. Чем он больше, тем дольше очередь, помехи и потери влияют на результат."
            }
            Field {
                id:loadRate;visible:measure.udp;objectName:"perfRate";text:"5"
                Layout.fillWidth:true;Layout.minimumWidth:34
                help:"Нагрузка в Мбит/с. Попробуйте 15 на линии 10 Мбит/с и сравните долю потерь."
            }
            Txt {visible:measure.udp;text:"Мбит/с";small:true;muted:true}
        }
        RowLayout {
            width:parent.width;spacing:6
            Txt {visible:!measure.udp;text:"Метка трафика";small:true;muted:true;Layout.fillWidth:true}
            Choice {
                id:duration;visible:measure.udp;objectName:"perfDuration";Layout.preferredWidth:83
                currentIndex:1;model:["1 с","3 с","5 с","10 с"]
                help:"Продолжительность в секундах симуляции."
            }
            Choice {
                id:priority;objectName:"perfPriority";Layout.fillWidth:measure.udp;Layout.preferredWidth:Math.min(measure.width*.5,162)
                model:["DSCP 0","EF · голос","AF41 · видео","CS1 · фон"]
                help:"Включите приоритет на кабеле или WMM в беспроводной сети. Сравните задержку голосового и фонового трафика при одинаковой нагрузке."
            }
        }
        RowLayout {
            visible:!measure.udp;width:parent.width;spacing:6
            Txt {text:"Алгоритм TCP";small:true;muted:true;Layout.fillWidth:true}
            Choice {
                id:algorithm;objectName:"perfAlgorithm";model:["CUBIC","NewReno"]
                Layout.preferredWidth:Math.min(measure.width*.5,162)
                help:"При быстром восстановлении после потери CUBIC ставит порог около 70 % объёма в пути, NewReno — 50 %. Сравните графики на одной линии."
            }
        }
        Check {
            id:reverse;objectName:"perfReverse";width:parent.width
            text:"В обратную сторону"
            help:"Данные идут от сервера к этому узлу. Полезно, если загрузка и отдача различаются."
        }
        Btn {
            width:parent.width;objectName:"perfStart";text:"Измерить скорость"
            primary:true;symbol:"play";enabled:!!server.text.trim();onClicked:measure.start()
        }
    }
    Btn {
        id:manual;visible:!measure.busy&&measure.state.enabled&&!measure.options.length&&!server.text&&!checked
        checkable:true;width:parent.width;compact:true;outline:true;text:"Указать другой адрес"
    }
    Column {
        width:parent.width;visible:!!measure.state.visible;spacing:6
        Rule {width:parent.width}
        Para {
            small:true;define:false;objectName:"perfPhase"
            text:(measure.state.stage||"")+"  ·  "+(measure.state.transport||"")+"  ·  "+(measure.state.target||"")
        }
        Rectangle {
            visible:measure.busy;height:4;width:parent.width;color:Theme.edge;radius:2
            Rectangle {width:parent.width*(measure.state.progress||0);height:4;color:Theme.accent;radius:2}
        }
        Para {
            visible:!measure.busy&&!measure.state.complete
            color:measure.state.failed?Theme.red:Theme.sub
            text:measure.state.message||""
        }
        Column {
            width:parent.width;spacing:5
            visible:!!measure.state.complete||(measure.busy&&measure.state.span>0)
            RowLayout {
                width:parent.width;spacing:5
                Txt {
                    objectName:"perfResult";text:measure.fmt(measure.state.mbps,2)
                    font.pixelSize:23;strong:true;color:Theme.accent
                }
                Txt {text:"Мбит/с";muted:true;small:true}
                Txt {text:measure.fmt(measure.state.span,2)+" с";Layout.fillWidth:true;horizontalAlignment:Text.AlignRight;muted:true;small:true}
            }
            Para {
                small:true
                text:measure.state.complete?"Средняя скорость у получателя":measure.state.sender?"Передача с этого узла":"Приём на этом узле"
            }
            SectionTabs {
                visible:measure.canInspect&&trace.visible;prefix:"perfChart"
                names:["Скорость","Окно","RTT"];activeIndex:measure.chart
                hints:["Сколько данных передано за интервал","Окно перегрузки cwnd у отправителя в конце каждого интервала","Сглаженное время до подтверждения сегмента"]
                onPicked:i=>measure.chart=i
            }
            Item {
                id:trace;objectName:"perfSamples";width:parent.width;height:53;visible:dataRows.length>1
                readonly property var dataRows:measure.state.samples||[]
                readonly property real peak:Math.max(0.01,...dataRows.map(o=>measure.metric(o)))
                readonly property real targetRate:measure.state.udp?Number(measure.state.rate||0)/1000000:0
                readonly property real ceiling:Math.max(targetRate,peak)
                readonly property real end:dataRows.length?dataRows[dataRows.length-1].time:0
                readonly property color ink:measure.graph===1?Theme.green:measure.graph===2?Theme.amber:Theme.accent
                readonly property int graph:measure.graph
                onGraphChanged:if(visible)curve.requestPaint()
                onDataRowsChanged:if(visible)curve.requestPaint()
                onVisibleChanged:if(visible)curve.requestPaint()
                onInkChanged:if(visible)curve.requestPaint()
                Canvas {
                    id:curve;anchors.fill:parent
                    onPaint:{
                        const ctx=getContext("2d")
                        ctx.reset();ctx.clearRect(0,0,width,height)
                        if(!trace.end)return
                        ctx.beginPath();ctx.moveTo(0,height-2)
                        let x=0
                        for(let row of trace.dataRows){
                            const y=height-2-(height-5)*measure.metric(row)/trace.ceiling
                            ctx.lineTo(x,y)
                            x=width*row.time/trace.end
                            ctx.lineTo(x,y)
                        }
                        ctx.lineTo(width,height-2)
                        ctx.strokeStyle=trace.ink;ctx.lineWidth=1.5;ctx.stroke()
                        ctx.closePath();ctx.globalAlpha=.12;ctx.fillStyle=trace.ink;ctx.fill()
                    }
                }
                Row {
                    width:parent.width;spacing:4;visible:trace.targetRate>0
                    y:parent.height-2-(parent.height-5)*trace.targetRate/trace.ceiling
                    Repeater {
                        model:Math.floor(parent.width/9)
                        Rectangle {width:5;height:1;color:Theme.sub}
                    }
                }
                MouseArea {
                    id:probe;anchors.fill:parent;hoverEnabled:true;acceptedButtons:Qt.NoButton
                    readonly property real time:mouseX/Math.max(1,width)*trace.end
                    readonly property var row:containsMouse?trace.dataRows.find(r=>r.time>=time):null
                    Rectangle {visible:!!probe.row;height:parent.height;width:1;x:probe.mouseX;color:Theme.ink}
                }
            }
            Para {
                small:true;define:false;visible:trace.visible
                text:probe.row?measure.fmt(probe.row.time,3)+" с   ·   "+measure.reading(probe.row):
                    trace.targetRate>0?"Пунктир  ·  задано "+measure.fmt(trace.targetRate,trace.targetRate<1?3:2)+" Мбит/с":
                    measure.graph===1?"cwnd   ·   пик "+measure.fmt(measure.state.peakWindow/1024,1)+" КиБ":
                    measure.graph===2?"Сглаженный RTT   ·   пик "+measure.fmt(trace.peak,3)+" мс":
                    (measure.state.sender?"В очередь":"Приём")+"   ·   пик "+measure.fmt(trace.peak,2)+" Мбит/с"
            }
            Para {
                small:true;visible:!!measure.state.complete;muted:false;objectName:"perfFigures"
                text:measure.state.udp?
                    "Потери "+(measure.state.loss||0)+" из "+(measure.state.packets||0)+"  ·  "+measure.fmt(measure.state.lossPercent,2)+" %\nДжиттер "+measure.fmt(measure.state.jitter,3)+" мс":
                    (measure.state.algorithm||"TCP")+"  ·  Повторов "+(measure.state.retries||0)+"  ·  RTT "+measure.fmt(measure.state.rtt,3)+" мс"+
                    (measure.state.ecn?"\nECN  ·  меток "+(measure.state.marks||0)+"  ·  снижений окна "+(measure.state.reductions||0):"")+
                    (!measure.state.sender&&measure.state.peakWindow?"\nПик окна "+measure.fmt(measure.state.peakWindow/1024,1)+" КиБ. График доступен у отправителя.":"")
            }
            Para {
                visible:!!measure.state.complete;small:true
                text:measure.state.udp?(measure.state.loss?"Снизьте нагрузку и сравните потери. Проверьте очередь на самом медленном участке.":"Получены все датаграммы. Для сравнения увеличьте нагрузку.") :
                    measure.graph===1?"Окно ограничивает объём данных без подтверждения. Снижений при перегрузке и потерях "+(measure.state.cuts||0)+"."+
                        (measure.state.css?" HyStart++ заметил рост задержки ещё до первой потери.":""):
                    measure.graph===2?"При заполнении очереди подтверждения обычно приходят позже. Сравните RTT с изменением окна.":
                    measure.state.retries?"TCP переслал часть данных. Проверьте потери по пути и загрузку очередей.":
                    measure.state.marks?"Очередь предупредила о перегрузке. TCP сократил окно без потери сегментов.":"Измерена скорость полезных данных. Заголовки и подтверждения тоже занимают время."
            }
        }
        Btn {
            width:parent.width;visible:measure.busy;outline:true;objectName:"perfStop";text:"Остановить замер"
            onClicked:sim.configure(measure.uid,{op:"iperf",action:"stop",family:measure.state.family})
        }
        Btn {
            compact:true;visible:!measure.busy;text:"Подробности в терминале";symbol:"terminal-window"
            onClicked:{sim.execute(measure.uid,"iperf3 --status");measure.app.section="cli"}
        }
    }
}
