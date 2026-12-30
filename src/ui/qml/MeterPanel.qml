pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
Column {
    id:meter
    required property var app
    readonly property bool exam:Theme.examMode||app.exam
    readonly property var graph:app.board
    readonly property var sample:graph.reading
    readonly property bool valid:!!sample.id
    readonly property string radioState:sample.available?"Есть радиосвязь":
        sample.downMargin>=0?"Нет ответа":sample.totalLevel<sample.threshold?"Слабый сигнал":"Помехи"
    spacing:11
    component Metric:RowLayout{
        required property string label
        required property string value
        property color tint:Theme.ink
        width:parent.width
        Txt {text:parent.label;muted:true;Layout.fillWidth:true;elide:Text.ElideRight;font.pixelSize:13}
        Txt {text:parent.value;mono:true;strong:true;color:parent.tint}
    }
    Para {visible:!meter.graph.airPage;text:meter.graph.relief?"Здесь показан замер на схеме на высоте 1,5 м. Щёлкните в 3D для отдельного замера. Esc вернёт к схеме.":meter.graph.locked?"Измеритель закреплён. Щёлкните на схеме для нового замера.":"Ведите курсор по схеме. Щелчок закрепит точку измерения."}
    Choice {
        width:parent.width
        objectName:"meterSource"
        model:["Лучший сигнал"].concat(meter.graph.radios.map(d=>d.name+"  ·  "+d.ssid))
        currentIndex:Math.max(0,meter.graph.radios.findIndex(d=>d.id===meter.graph.meterId)+1)
        onActivated:{
            meter.graph.meterId=currentIndex?meter.graph.radios[currentIndex-1].id:0
            meter.graph.readSignal()
            if(meter.graph.airPage){meter.graph.controller=meter.graph.meterId;meter.graph.openAir()}
        }
    }
    RowLayout{
        visible:meter.graph.multipleStoreys||meter.graph.pathsPage||meter.graph.meterStorey>0
        width:parent.width
        Txt {text:"Этаж замера";muted:true;strong:true;font.pixelSize:12;Layout.fillWidth:true}
        Choice {
            objectName:"meterStorey";Layout.preferredWidth:142
            model:["Авто · "+meter.graph.radioStorey].concat(meter.graph.storeyNames)
            currentIndex:meter.graph.meterStorey
            onActivated:index=>{meter.graph.meterStorey=index;meter.graph.readSignal()}
            help:"Авто следует за выбранным клиентом или точкой доступа. Ручной замер не перемещает устройства и не меняет сеть."
        }
    }
    Para {visible:!meter.valid;text:"Нет сигнала в этой точке. Выберите передатчик из списка для измерения за границей покрытия."}
    Column {
        visible:meter.valid;width:parent.width;spacing:10
        RowLayout{
            width:parent.width
            Txt {font.pixelSize:24;strong:true;text:(meter.sample.signal||0)+" дБм";color:meter.sample.available?Theme.green:Theme.red;Layout.fillWidth:true}
            Txt {objectName:"radioState";text:(graph.tuning?"Прогноз · ":"")+meter.radioState;small:true;strong:true;color:meter.sample.available?Theme.green:Theme.red}
        }
        Para {
            objectName:"clientHint";small:true;visible:!!meter.sample.receiverHint;color:Theme.amber
            text:(meter.exam?"":(meter.sample.receiverHint||"")+" ")+"Измеритель показывает только радиоканал."
        }
        Btn {visible:!graph.airPage&&!Object.keys(graph.preview).length;width:parent.width;objectName:"compareSignal";text:"Сравнить до и после";symbol:"push-pin";compact:true;outline:true;help:"Оставить показания на схеме и посмотреть, что изменится, если передвинуть точку или стену";onClicked:graph.compareSignal()}
        Rectangle{
            visible:!graph.airPage;width:parent.width;height:6;color:Theme.edge;radius:2
            Rectangle{height:parent.height;radius:2;width:Math.max(0,Math.min(1,(104+(meter.sample.signal||-104))/75))*parent.width;color:meter.sample.available?Theme.green:Theme.amber}
            Rectangle{x:(104+(meter.sample.threshold||-82))*parent.width/75;y:-4;width:2;height:14;color:Theme.ink}
        }
        SectionTabs {
            prefix:"meterPage"
            names:["Уровень","Пути  ·  "+((meter.sample.echoes||[]).length+(meter.sample.edges||[]).length+1),"Эфир"]
            hints:["Потери и запас связи","Прямой луч, отражения и огибание кромок","Попробовать другие частоты и мощность"]
            activeIndex:meter.graph.airPage?2:meter.graph.pathsPage?1:0
            onPicked:i=>meter.graph.page(i)
        }
        Para {small:true;text:(meter.sample.name||"")+"  ·  "+(meter.sample.band===60?"6":meter.sample.band===50?"5":"2,4")+" ГГц  ·  канал "+(meter.sample.channel||0)+"  ·  "+(meter.sample.width||20)+" МГц"}
        Btn {
            visible:!graph.airPage&&graph.tuning;width:parent.width;objectName:"backToAir"
            text:"Предпросмотр  ·  К настройкам";symbol:"pulse";compact:true;outline:true;onClicked:graph.openAir()
            help:"В измерителе действуют пробные настройки. Откройте «Эфир», чтобы сохранить их или сбросить."
        }
        AirLab {visible:meter.graph.airPage;width:parent.width;graph:meter.graph}
        ReflectedPaths {visible:meter.graph.pathsPage&&!meter.graph.airPage;width:parent.width;board:meter.graph}
        Column {
            width:parent.width;spacing:9;visible:!meter.graph.pathsPage&&!meter.graph.airPage
        Metric {label:"До передатчика";value:Theme.distanceLabel(meter.sample.metres)}
        Para {
            visible:!!meter.sample.slabs;small:true;objectName:"slabSummary"
            text:"Этаж "+(meter.sample.txStorey||1)+" → "+(meter.sample.rxStorey||1)+
                 ". Перепад высоты "+(meter.sample.rise||0)+" м. Потери в перекрытиях "+
                 (meter.sample.slabLoss||0).toFixed(1).replace(".",",")+" дБ. В расчёте плита из бетона 203 мм, без проёмов."
        }
        Para {
            visible:!meter.exam&&!!meter.sample.measured&&!graph.barriers.length&&!meter.sample.slabs
            small:true
            text:"На пустой схеме сигнал распространяется в свободном пространстве. Добавьте стену через «Преграда» и сравните замеры."
        }
        Metric {label:"Без стен";value:(meter.sample.direct||0)+" дБм"}
        Metric {label:"Потери в преградах";value:(meter.sample.loss||0).toFixed(1)+" дБ";tint:meter.sample.loss?Theme.amber:Theme.ink}
        Metric {visible:!!meter.sample.echoes?.length||!!meter.sample.edges?.length;label:meter.sample.edges?.length?"Вклад обходных путей":"Вклад отражений";value:((meter.sample.delta||0)>0?"+":"")+(meter.sample.delta||0).toFixed(1)+" дБ"}
        Repeater {
            model:meter.sample.hits||[]
            delegate:Btn {
                required property var modelData
                text:modelData.name+"   ·   −"+modelData.loss.toFixed(1).replace(".",",")+" дБ"
                help:"Угол к нормали "+modelData.angle.toFixed(1)+"°. "+(modelData.slab?"Сравнить с уровнем на этаже перед этой плитой.":"Открыть свойства преграды.")
                symbol:"line-segments";compact:true;alignLeft:true;width:parent.width
                onClicked:{
                    if(modelData.slab){
                        graph.meterStorey=-modelData.id+(meter.sample.txStorey>meter.sample.rxStorey?1:0)
                        graph.readSignal()
                    }else{app.cancelTool();app.select(modelData.id)}
                }
            }
        }
        Rule {}
        Metric {label:"Фон приёмника";value:(meter.sample.background||0).toFixed(1)+" дБм"}
        Metric {label:"Помехи";value:meter.sample.hasInterference?meter.sample.interference.toFixed(1)+" дБм":"нет"}
        Metric {visible:!!meter.sample.measured;label:"Запас к клиенту";value:(meter.sample.downMargin||0).toFixed(1)+" дБ";tint:meter.sample.downMargin<0?Theme.red:Theme.green}
        Metric {visible:!!meter.sample.measured;label:"Запас ответа";value:(meter.sample.upMargin||0).toFixed(1)+" дБ";tint:meter.sample.upMargin<0?Theme.red:Theme.green}
        Metric {visible:!meter.sample.measured;label:"Запас до потери связи";value:Math.min(meter.sample.downMargin||0,meter.sample.upMargin||0).toFixed(1)+" дБ";tint:meter.sample.available?Theme.green:Theme.red}
        Metric {visible:!!meter.sample.measured;label:"Ответ на входе точки";value:(meter.sample.reply||0).toFixed(1)+" дБм"}
        Metric {label:"Порог в тихом эфире";value:(meter.sample.threshold||0).toFixed(1)+" дБм"}
        Metric {label:meter.sample.receiver?"Скорость с клиентом":"Физическая скорость";value:(meter.sample.phy||0)+" Мбит/с"}
        Metric {visible:!!meter.sample.wifi6&&meter.sample.mcs>=0;label:meter.sample.band===60?"Wi-Fi 6E":"Wi-Fi 6";value:"MCS "+meter.sample.mcs+" · NSS "+meter.sample.usedStreams}
        Metric {label:"Доступное время эфира";value:(meter.sample.airtime||0)+"%"}
        Metric {label:"С учётом загрузки";value:(meter.sample.mbps||0)+" Мбит/с"}
        Para {visible:!meter.exam;text:meter.sample.downMargin>=0&&meter.sample.upMargin<0?"Точка не слышит ответ. Проверьте мощность клиента, преграды и помехи рядом с точкой.":meter.sample.totalLevel<meter.sample.threshold?"Уровень ниже порога. Сократите расстояние, уменьшите ширину канала или обойдите преграду.":meter.sample.downMargin<0?"Сигнала хватает, но соседний передатчик создаёт сильные помехи. Разнесите каналы.":meter.sample.snr<20?"Малый запас по шуму. Передатчик выберет более низкую скорость.":"Сигнал уверенный. Проверьте сеть и с другой стороны преграды."}
        Repeater{
            model:(meter.sample.neighbors||[]).slice(0,8)
            delegate:Para{
                required property var modelData
                text:modelData.name+"  ·  канал "+modelData.channel+"  ·  "+(modelData.shared?"делит эфир":modelData.overlap?modelData.overlap+"% перекрытия":"соседняя полоса")
                color:modelData.shared?Theme.sub:Theme.amber
            }
        }
        }
        Btn {
            visible:!meter.graph.airPage;width:parent.width;symbol:"sliders-horizontal";outline:true
            objectName:"Настроить "+(meter.sample.name||"")
            text:labelFont.elidedText(objectName,Qt.ElideMiddle,Math.max(0,width-48))
            help:text!==objectName?objectName:""
            Accessible.name:objectName
            onClicked:{
                let id=meter.sample.id;app.cancelTool();app.select(id,"radio")
            }
            FontMetrics {id:labelFont;font.family:Theme.family;font.pixelSize:13;font.weight:Font.Medium}
        }
    }
    Btn {text:"Завершить замер";symbol:"check";width:parent.width;onClicked:app.cancelTool()}
}
