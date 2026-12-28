import QtQuick
import QtQuick.Layouts

Column {
    id:panel
    required property var app
    required property var lineData
    readonly property int lineId:lineData.id||0
    readonly property real metres:Number(lineData.length||0)
    readonly property bool fixed:!!lineData.fixed
    readonly property bool overLimit:metres>100
    readonly property var a:app.board.nodes[lineData.a]||({})
    readonly property var b:app.board.nodes[lineData.b]||({})
    readonly property var families:{
        const r=app.revision
        if(!Theme.hosts.includes(a.type)||!Theme.hosts.includes(b.type))return []
        return sim.probeFamilies(a.id,b.id,lineData.pb||"",lineData.pa||"")
    }
    readonly property bool direct:families.length>0
    property bool editing:false
    property bool tuning:false
    readonly property var counters: {
        let t=app.heartbeat
        return visible&&lineId?sim.info(lineId):({})
    }
    function restore(spec){
        rate.currentIndex=[0,10,100,1000].indexOf(spec?.speedMbps||0)
        duplex.currentIndex=spec?.duplex||0
        limit.text=String(spec?.queueLimit||128)
        policy.currentIndex=spec?.queuePolicy||0
        ber.currentIndex=spec?.berExponent?spec.berExponent-3:0
        reach.checked=!!spec?.checkReach
        traffic.restore(spec?.qos)
        transit.restore(spec?.transit)
    }
    onLineIdChanged:{editing=false;tuning=false}
    Component.onCompleted:{
        if(app.study.pointer?.id===lineId&&app.study.pointer?.part==="transit"){
            tuning=true;restore(lineData.physical);transit.expand()
        }
        if(app.study.pointer?.id===lineId&&app.study.pointer?.part==="qos"){
            tuning=true;restore(lineData.physical);traffic.expand()
        }
    }
    spacing:7
    RowLayout {
        width:parent.width
        Txt {text:Theme.distanceLabel(panel.metres);font.pixelSize:20;strong:true;color:panel.overLimit?Theme.amber:Theme.accent}
        Txt {text:(panel.lineData.speed||0)+" Мбит/с";muted:true;Layout.fillWidth:true;small:true}
        Btn {
            objectName:"editCableLength";compact:true;active:panel.editing;symbol:"pencil-simple"
            text:panel.fixed?"Вручную":"По схеме"
            help:"Изменить длину кабеля или вернуть расчёт по схеме"
            onClicked:{
                panel.editing=!panel.editing
                if(panel.editing){
                    distance.text=String(Math.min(100,Math.max(1,Math.round(panel.metres*100)/100))).replace(".",",")
                    distance.forceActiveFocus();distance.selectAll()
                }
            }
        }
    }
    Column {
        visible:panel.editing;width:parent.width;spacing:7
        RowLayout {
            width:parent.width
            Field {
                id:distance;objectName:"editMetres";Layout.fillWidth:true;Layout.preferredWidth:76
                maximumLength:8;help:"Длина кабеля в метрах от 1 до 100. Например, 12,5"
                Keys.onEscapePressed:panel.editing=false
                onAccepted:pin.clicked()
            }
            Txt {text:"м"}
            Btn {id:pin;objectName:"pinLength";text:"Закрепить";compact:true;primary:true
                onClicked:if(sim.setCableLength(panel.lineId,true,Number(distance.text.replace(",","."))))panel.editing=false}
        }
        Btn {width:parent.width;visible:panel.fixed;objectName:"measureLength";outline:true;compact:true;text:"Вернуть длину по схеме"
            onClicked:if(sim.setCableLength(panel.lineId,false))panel.editing=false}
        Para {small:true;text:"Закрепите длину от 1 до 100 м, чтобы менять расположение устройств без изменения задержки."}
    }
    Para {
        id:timeDetail;objectName:"lineDelay";small:true;muted:false
        text:panel.lineData.reverseNs!==undefined?
             "Через провайдера  ·  "+(panel.lineData.physical?.transit?.fiberKm||0)+" км\n"+
             (panel.a.name||"А")+" → "+(panel.b.name||"Б")+"   "+Theme.nsLabel(panel.lineData.propagationNs)+"\n"+
             (panel.b.name||"Б")+" → "+(panel.a.name||"А")+"   "+Theme.nsLabel(panel.lineData.reverseNs)+"\n"+
             "Туда и обратно   "+Theme.nsLabel(panel.lineData.propagationNs+panel.lineData.reverseNs):
             "Сигнал в одну сторону "+Theme.nsLabel(panel.lineData.propagationNs)+
             "  ·  туда и обратно "+Theme.nsLabel(2*panel.lineData.propagationNs)
    }
    Para {
        small:true;visible:panel.overLimit||panel.fixed
        color:panel.overLimit?Theme.amber:Theme.sub
        text:panel.lineData.beyond?"Превышен предел 100 м. Сблизьте устройства, добавьте коммутатор или отключите строгое правило в параметрах линии.":
            panel.overLimit?"Витая пара длиннее 100 м. Связь разрешена, но в реальной сети стоит разделить линию коммутатором или выбрать оптику.":"Длина закреплена и не меняется при переносе устройств."
    }
    Btn {
        visible:panel.direct&&!panel.lineData.cut&&!panel.lineData.beyond
        width:parent.width;objectName:"pingCable";compact:true;outline:true;symbol:"pulse"
        text:"Измерить ping"
        help:"Проверить связь через выбранные порты. Первый запрос может включать поиск MAC по "+(panel.families[0]===6?"NDP.":"ARP.")+(panel.families.length>1?" В результате можно сравнить IPv4 и IPv6.":"")
        onClicked:app.sendProbe(panel.a.id,panel.b.id,false,panel.lineData.pb,0,panel.lineData.pa)
    }
    Btn {
        objectName:"lineModel";compact:true;outline:!panel.tuning;active:panel.tuning;width:parent.width
        symbol:panel.tuning?"caret-up":"caret-down";text:"Параметры линии"
        help:"Скорость и дуплекс портов, задержки провайдера, приоритеты, очереди и ошибки"
        onClicked:{
            panel.tuning=!panel.tuning
            if(panel.tuning) panel.restore(panel.lineData.physical)
        }
    }
    Column {
        visible:panel.tuning;width:parent.width;spacing:7
        RowLayout {
            width:parent.width
            Txt {text:"Скорость";small:true;Layout.fillWidth:true}
            Choice {
                id:rate;objectName:"lineRate";Layout.preferredWidth:154
                model:["Авто","10 Мбит/с","100 Мбит/с","1 Гбит/с"]
                onActivated:if(currentIndex===3)duplex.currentIndex=0
                help:"Предел для обоих направлений. Скорость не может превысить возможности более медленного порта."
            }
        }
        RowLayout {
            width:parent.width
            Txt {text:"Дуплекс";small:true;Layout.fillWidth:true}
            Choice {
                id:duplex;objectName:"lineDuplex";Layout.preferredWidth:154;listWidth:218
                model:["Полный","Полудуплекс","Полу / полный","Полный / полу"]
                help:"В полном дуплексе порты передают одновременно. В полудуплексе они слушают линию и говорят по очереди. Последние два режима нужны для поиска неисправности."
                onActivated:if(currentIndex&&rate.currentIndex===3)rate.currentIndex=2
            }
        }
        Para {
            visible:duplex.currentIndex>0;small:true;color:duplex.currentIndex>1?Theme.amber:Theme.sub
            text:duplex.currentIndex===1?"До 100 Мбит/с. При одновременном старте порты прервут передачу и попробуют ещё раз.":
                (duplex.currentIndex===2?panel.a.name:panel.b.name)+" работает в полудуплексе, "+
                (duplex.currentIndex===2?panel.b.name:panel.a.name)+" в полном. Под нагрузкой возможны потери."
        }
        RowLayout {
            width:parent.width
            Txt {text:"Очередь";small:true;Layout.fillWidth:true}
            Field {
                id:limit;objectName:"lineQueue";Layout.preferredWidth:80;maximumLength:4
                validator:IntValidator {bottom:1;top:2048}
                help:"Сколько кадров может ждать отправки на каждом конце. От 1 до 2048. Если места закончатся, порт отбросит новый кадр."
            }
            Txt {text:"кадров";small:true;muted:true}
        }
        RowLayout {
            width:parent.width
            Txt {text:"При нагрузке";small:true;Layout.fillWidth:true}
            Choice {
                id:policy;objectName:"linePolicy";Layout.preferredWidth:154
                model:["Сброс в конце","RED","RED + ECN"]
                help:"Обычная очередь сбрасывает кадр, когда места кончились. RED иногда делает это раньше. ECN позволяет TCP получить предупреждение о перегрузке и снизить скорость."
            }
        }
        RowLayout {
            width:parent.width
            Txt {text:"Ошибки";small:true;Layout.fillWidth:true}
            Choice {
                id:ber;objectName:"lineBer";Layout.preferredWidth:154
                model:["Нет","1 на 10 тыс. бит","1 на 100 тыс. бит","1 на 1 млн бит","1 на 10 млн бит","1 на 100 млн бит","1 на 1 млрд бит","1 на 10 млрд бит","1 на 100 млрд бит","1 на 1 трлн бит"]
                help:"Вероятность ошибки в каждом бите. Даже один неверный бит может испортить кадр. Порт проверяет контрольную сумму FCS и отбрасывает повреждённый кадр."
            }
        }
        Para {
            small:true;visible:ber.currentIndex>0;color:Theme.amber
            text:{
                if(!visible)return ""
                let risk=100*(1-Math.pow(1-Math.pow(10,-ber.currentIndex-3),1518*8))
                return "Потеря кадра в 1518 байт при такой частоте ошибок " + (risk<0.01?"менее 0,01":("≈ "+risk.toFixed(2).replace(".",","))) + " %"
            }
        }
        Check {
            id:reach;objectName:"checkReach";width:parent.width;text:"Разрывать связь за 100 м"
            help:"Строгое правило для тренировки монтажа. В реальности на 101-м метре связь может сохраниться."
        }
        TransitEditor {id:transit;cable:panel;duplex:duplex.currentIndex}
        TrafficEditor {id:traffic;cable:panel;duplex:duplex.currentIndex}
        RowLayout {
            width:parent.width
            Btn {objectName:"resetLineModel";compact:true;outline:true;text:"Сбросить";help:"Подставить исходные параметры. Для сохранения нажмите «Применить»."
                onClicked:panel.restore({})}
            Btn {
                objectName:"applyLineModel";Layout.fillWidth:true;primary:true;compact:true;text:"Применить"
                enabled:limit.acceptableInput&&rate.currentIndex>=0&&ber.currentIndex>=0
                onClicked:{
                    let spec={op:"physical",speedMbps:[0,10,100,1000][rate.currentIndex],queueLimit:Number(limit.text),
                        berExponent:ber.currentIndex?ber.currentIndex+3:0,checkReach:reach.checked,queuePolicy:policy.currentIndex,duplex:duplex.currentIndex}
                    spec.transit=transit.collect()
                    if(!spec.transit)return
                    spec.qos=traffic.collect()
                    if(!spec.qos)return
                    if(sim.configure(panel.lineId,spec)){
                        panel.tuning=false
                        if(transit.opened)showDelay.start()
                        else if(spec.qos.some(v=>v.priority||v.kbps))showStats.start()
                    }
                }
            }
        }
        Para {
            small:true;visible:policy.currentIndex>0
            text:policy.currentIndex===1?"Если очередь долго растёт, RED начинает отбрасывать кадры до переполнения.":
                "Вместо части потерь порт ставит отметку CE. В журнале проследите, как её подтверждают флаги TCP ECE и CWR."
        }
        Para {
            small:true
            text:"Предел портов "+(panel.lineData.maxMbps||0)+" Мбит/с. Расчётное затухание при 100 МГц до "+
                 Number(panel.lineData.insertionDb||0).toFixed(1).replace(".",",")+" дБ. Ошибки задаются отдельно."
        }
    }
    Timer {id:showDelay;interval:80;onTriggered:panel.app.revealGoal(timeDetail)}
    Timer {id:showStats;interval:80;onTriggered:panel.app.revealGoal(stats)}
    Column {
        id:stats
        visible:!panel.tuning&&!!panel.counters.traffic
        width:parent.width;spacing:7
        Repeater {
            model:panel.counters.traffic?.length||0
            TrafficStats {
                required property int index
                cable:panel;direction:index
                snapshot:panel.counters.traffic?.[index]||({})
            }
        }
    }
    Column {
        visible:!panel.tuning&&!!panel.counters.collisionStats
        width:parent.width;spacing:5
        Para {
            objectName:"duplexNote";small:true;strong:true;color:panel.counters.mismatch?Theme.amber:Theme.ink
            text:panel.counters.mismatch?"Разный дуплекс. При встречной передаче кадры могут потеряться.":"Полудуплекс · CSMA/CD"
        }
        Repeater {
            model:panel.counters.collisionStats?2:0
            Column {
                required property int index
                readonly property var stats:panel.counters.collisionStats?.[index]||({})
                width:parent.width;spacing:2
                RowLayout {
                    width:parent.width
                    Txt {text:(index?panel.b.name:panel.a.name)||"";small:true;strong:true;Layout.fillWidth:true;elide:Text.ElideRight}
                    Txt {text:stats.half?"Полудуплекс":"Полный";small:true;muted:true}
                }
                Para {
                    small:true
                    text:stats.half?"Ожиданий "+(stats.deferrals||0)+"   ·   Коллизий "+(stats.collisions||0)+"   ·   Повторов "+(stats.retries||0):
                        "Ошибок приёма "+(stats.rxErrors||0)
                }
                Para {
                    visible:!!(stats.late||stats.failed);small:true;color:Theme.amber
                    text:"Поздних коллизий "+(stats.late||0)+"   ·   Исчерпано попыток "+(stats.failed||0)
                }
            }
        }
        Para {
            small:true
            text:panel.counters.mismatch?"Откройте «Параметры линии» и выберите полный дуплекс для обеих сторон.":
                "При коллизии порты ждут случайное время перед повтором. Счётчики относятся ко всему времени работы порта."
        }
    }
    Column {
        visible:!!panel.counters.queues
        width:parent.width;spacing:5
        Txt {text:"Очередь на выходе";small:true;strong:true}
        Repeater {
            model:panel.counters.queues?2:0
            Column {
                required property int index
                readonly property var stats:panel.counters.queues?.[index]||({})
                width:parent.width;spacing:3
                RowLayout {
                    width:parent.width
                    Txt {text:(index?panel.b.name:panel.a.name)||stats.port||"";small:true;Layout.fillWidth:true;elide:Text.ElideRight}
                    Txt {text:(stats.waiting||0)+" / "+(panel.counters.physical?.queueLimit||128);small:true;strong:true}
                }
                Rectangle {
                    width:parent.width;height:4;radius:2;color:Theme.edge
                    Rectangle {
                        width:parent.width*Math.min(1,(stats.waiting||0)/(panel.counters.physical?.queueLimit||128))
                        height:parent.height;radius:2;color:Theme.accent
                    }
                }
                Txt {
                    small:true;muted:true
                    text:"Среднее "+Number(stats.mean||0).toFixed(1).replace(".",",")+"   ·   CE "+(stats.marks||0)+"   ·   Сброс RED "+(stats.early||0)
                }
            }
        }
    }
    Para {
        visible:panel.tuning||panel.counters.errors>0||panel.counters.discarded>0
        small:true;color:panel.counters.errors||panel.counters.discarded?Theme.amber:Theme.sub
        text:"На портах с начала работы   ·   Пик очереди "+(panel.counters.peak||0)+
             "   ·   Отброшено "+(panel.counters.discarded||0)+"   ·   Ошибки приёма "+(panel.counters.errors||0)
    }
}
