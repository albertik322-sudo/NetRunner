import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Column {
    id:guide;required property var app
    property bool live:app.demo||app.stream||app.showingFlow
    property var hop:app.currentHop
    property var probe:app.probeResult
    property string pair:(app.probeFrom.name||"")+"  →  "+(app.probeTo.name||"")
    // A busy trunk can have a permanent animation queue. RTT and success
    // are determined only by the reply received in the simulated stack.
    readonly property bool completed:!!probe.received
    readonly property bool six:probe.family===6
    readonly property bool busy:six&&!!probe.running
    readonly property bool available:app.probeFamilies.includes(app.probeFamily)||!app.probeFamily&&app.canProbe
    property bool lost:!!probe.sent&&!probe.received&&!probe.running
    property bool havePath:app.hasProbe||app.canProbe&&sample
    property bool sample:sim.devices.length===7&&sim.info(1).ip==="192.168.10.11"&&sim.info(6).ip==="192.168.20.10"
    property bool detailed:app.fullPanel||app.simulation
    spacing:12
    RowLayout{
        width:parent.width
        Rectangle {width:8;height:8;radius:4;color:sim.running?Theme.green:Theme.amber}
        Txt {text:sim.running?(app.stream?"Контроль связи":"Пакеты в сети"):"На паузе";color:sim.running?Theme.green:Theme.amber;strong:true;font.pixelSize:13;Layout.fillWidth:true}
        Btn {visible:guide.havePath&&!app.simulation;enabled:app.stream||guide.available&&!guide.busy;symbol:app.stream?"pause":"play";compact:true;text:app.stream?"Остановить":"Повторять";outline:true;onClicked:app.toggleProbe(app.sourceProbe,app.targetProbe)}
    }
    RowLayout{
        visible:guide.havePath;width:parent.width
        Txt {text:guide.pair;strong:true;elide:Text.ElideRight;Layout.fillWidth:true}
        Btn {compact:true;symbol:"cursor-click";help:"Выбрать другую пару узлов на схеме";onClicked:app.startProbeTool()}
    }
    RowLayout{
        visible:guide.havePath&&(app.probeFamilies.length>1||guide.six)
        width:parent.width;spacing:5
        Btn {objectName:"probeV4";visible:app.probeFamilies.includes(4);compact:true;text:"IPv4";active:!guide.six
            help:"Повторить измерение через IPv4 на тех же портах";onClicked:app.repeatProbe(app.simulation,4)}
        Btn {objectName:"probeV6";visible:app.probeFamilies.includes(6);compact:true;text:"IPv6";active:guide.six;enabled:!guide.busy
            help:"Измерить ping через IPv6 на тех же портах";onClicked:app.repeatProbe(app.simulation,6)}
        Item {Layout.fillWidth:true}
        Btn {objectName:"probeDetail6";visible:guide.six;compact:true;outline:true;text:"Трассировка";symbol:"arrow-up-right"
            help:"Открыть IPv6 на исходящем порту. Здесь можно изменить размер пакета и проследить маршрут."
            onClicked:app.openProbe6()}
    }
    Para {
        objectName:"probeTime"
        visible:guide.havePath
        text:(app.stream?"Ping каждые 6 с. ":"")+(guide.completed?"Ответ за "+Theme.nsLabel(guide.probe.rttNs)+".":guide.lost?guide.probe.reason||"Время ожидания истекло. Проверьте адреса и доступность портов.":app.hasProbe?"Ждём эхо-ответ.":"Выберите действие.")
        color:guide.lost?Theme.red:guide.completed?Theme.green:Theme.sub
    }
    Para {
        objectName:"probeDiscovery"
        visible:guide.havePath&&guide.completed&&(!!guide.probe.pathTiming?.lookupNs||!!guide.probe.arpNs||!!guide.probe.ndNs||!!guide.probe.previousRttNs)
        text:{
            if(!visible)return ""
            const q=guide.probe,t=q.pathTiming
            const protocol=t?.arpNs&&t.ndNs?"ARP и NDP":t?.ndNs?"NDP":t?.arpNs?"ARP":guide.six?"NDP":"ARP"
            const lookup=t?t.lookupNs:q.ndNs||q.arpNs
            let note=""
            if(lookup){
                const where=!t?" на отправителе":t.lookups>1?" по пути":""
                note="На поиск MAC через "+protocol+where+" ушло "+Theme.nsLabel(lookup)+". "
            }
            if(q.previousRttNs){
                const delta=q.rttNs-q.previousRttNs
                note+=!delta?"Столько же, сколько в прошлый раз.":"На "+Theme.nsLabel(Math.abs(delta))+(delta>0?" дольше, чем в прошлый раз.":" быстрее, чем в прошлый раз.")
            }else if(lookup&&t)note+="Повторите ping, пока адреса в памяти."
            return note
        }
        small:true
    }
    ProbeTiming {id:timing;app:guide.app;probe:guide.probe}
    Btn {width:parent.width;outline:true;visible:guide.lost;symbol:"stethoscope";text:"Проверить сеть";onClicked:app.diagnose()}
    Rectangle {
        visible:!timing.expanded;width:parent.width;implicitHeight:route.height+26;radius:6;color:Theme.desk
        Column {
            id:route;x:13;y:13;width:parent.width-26;spacing:9
            RowLayout {
                width:parent.width
                Txt {text:guide.hop.proto||(guide.six?"ICMPv6":"ICMP");strong:true;color:Theme.protocol(text);font.pixelSize:15}
                Txt {text:guide.hop.serial?"Кадр "+guide.hop.serial:"";muted:true;small:true;Layout.fillWidth:true;horizontalAlignment:Text.AlignRight}
            }
            Para {text:guide.hop.serial?guide.hop.from+"  →  "+guide.hop.to:guide.pair;strong:true;muted:false}
            Para {text:guide.hop.summary||((guide.probe.sourceIp||(guide.six?app.probeFrom.ip6:app.probeFrom.ip)||"")+" → "+(guide.probe.ip||app.probeTo.ip||""));mono:true;font.pixelSize:13}
            Rule {}
            Para {visible:guide.hop.metres!==undefined;small:true;strong:true;color:Theme.accent
                text:visible?Theme.distanceLabel(guide.hop.metres)+(guide.hop.radio?"  ·  Сигнал в эфире ":guide.hop.transitNs?"  ·  С провайдером ":"  ·  Сигнал в кабеле ")+Theme.nsLabel(guide.hop.propagationNs):""}
            Para {text:guide.hop.decision||"Выберите пакет на линии, чтобы увидеть его заголовки."}
            Btn {visible:!!guide.hop.serial;width:parent.width;text:"Разобрать по слоям";symbol:"stack";compact:true;outline:true;onClicked:app.showPacket(guide.hop.serial)}
        }
    }
    Btn {objectName:"probeSteps";enabled:app.simulation||guide.available&&!guide.busy;width:parent.width;primary:true;symbol:app.simulation?"pulse":"steps";text:app.simulation?"Продолжить в реальном времени":"Разобрать ping по шагам";visible:guide.havePath;height:39;onClicked:app.simulation?app.beginSimulation(false):app.repeatProbe(true)}
    Btn {objectName:"probeAgain";enabled:guide.available&&!guide.busy;visible:guide.havePath&&(!app.stream||app.simulation);width:parent.width;symbol:"envelope-simple";text:"Отправить ещё один ping";outline:true;onClicked:app.repeatProbe(app.simulation)}
    RowLayout {
        width:parent.width;visible:app.simulation
        Btn {Layout.fillWidth:true;symbol:sim.running?"pause":"play";text:sim.running?"Пауза":"Пуск";outline:true;onClicked:sim.play(!sim.running,sim.speed)}
        Btn {Layout.fillWidth:true;symbol:"skip-forward";text:"Шаг";help:"До следующего кадра  ·  F8";outline:true;onClicked:app.singleStep()}
    }
    Btn {visible:guide.sample&&!app.simulation&&app.sourceProbe===1&&app.targetProbe===6;help:"Запросить веб-страницу с Сервера6 и увидеть работу DNS и TCP.";width:parent.width;symbol:"globe";text:"Открыть lab.local на ПК1";outline:true;onClicked:{app.stream=false;app.select(1,"web");sim.browse(1,"lab.local");if(!sim.running)sim.play(true,1)}}
    Rule {}
    RowLayout {
        width:parent.width
        Txt {text:"Последние переходы";visible:guide.detailed;strong:true;Layout.fillWidth:true}
        Btn {visible:!guide.detailed;text:"Показать переходы";symbol:"caret-right";compact:true;onClicked:guide.detailed=true;Layout.fillWidth:true;alignLeft:true;help:"Увидеть последние перемещения пакетов между устройствами"}
        Btn {visible:guide.detailed;symbol:"caret-down";compact:true;help:"Свернуть переходы";onClicked:guide.detailed=false}
        Btn {visible:guide.detailed;symbol:"list-bullets";help:"Журнал кадров";compact:true;onClicked:app.beginSimulation(true)}
    }
    Column {
        width:parent.width;spacing:2;visible:guide.detailed
        Repeater {
            model:app.trace.slice(0,app.viewHeight<790?3:4)
            delegate:Rectangle {
                id:line
                required property var modelData
                required property int index
                width:parent.width;height:32;radius:4;color:hit.containsMouse?Theme.hover:line.index===0?Theme.desk:"transparent"
                RowLayout {
                    anchors.fill:parent;anchors.leftMargin:6;anchors.rightMargin:5;spacing:6
                    Txt {text:line.modelData.proto;small:true;strong:true;color:Theme.protocol(text);Layout.preferredWidth:50}
                    Txt {text:line.modelData.from.split(" · ")[0]+" → "+line.modelData.to.split(" · ")[0];small:true;elide:Text.ElideRight;Layout.fillWidth:true}
                    Glyph {symbol:"caret-right";size:13;ink:Theme.sub}
                }
                MouseArea {id:hit;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:app.showPacket(line.modelData.serial)}
            }
        }
        Para {visible:!app.trace.length;text:"Здесь появится путь каждого пакета. Время передачи в журнале указано без замедления анимации."}
    }
    Btn {visible:app.fullPanel;alignLeft:true;symbol:"graduation-cap";width:parent.width;text:"Выбрать лабораторную";iconInk:Theme.accent;onClicked:app.openModal("library")}
}
