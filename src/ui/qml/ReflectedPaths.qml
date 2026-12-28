import QtQuick
import QtQuick.Layouts
Column {
    id:paths
    required property var board
    readonly property var sample:board.reading||({})
    readonly property var echoes:(sample.echoes||[]).concat(sample.edges||[])
    readonly property var ray:echoes[board.echoIndex]||echoes[0]||({})
    readonly property bool twice:ray.secondId!==undefined
    readonly property color ink:ray.edge?(Theme.dark?"#6ed8ff":"#00628b"):Theme.dark?"#ffbb58":"#a43f11"
    readonly property real interference:{
        const energy=echoes.reduce((sum,r)=>sum+Math.pow(10,r.signal*.1),Math.pow(10,(sample.directLevel||0)*.1))
        return (sample.pointLevel||0)-10*Math.log10(energy)
    }
    spacing:9
    component Value:RowLayout{
        required property string label
        required property string dataText
        width:parent.width
        Para {text:parent.label;muted:true;font.pixelSize:13;Layout.fillWidth:true;Layout.preferredWidth:180}
        Txt {text:parent.dataText;strong:true;mono:true}
    }
    PulseControl {width:parent.width;board:paths.board;visible:!!paths.sample.measured;sample:paths.sample;echoes:paths.echoes}
    Value {label:"Прямой путь";dataText:(paths.sample.metres||0).toFixed(1)+" м"}
    Value {label:"Только прямой сигнал";dataText:(paths.sample.directLevel||0).toFixed(1)+" дБм"}
    Value {label:"Длина волны";dataText:(paths.sample.wavelength||0).toFixed(1)+" см"}
    Value {visible:!!paths.sample.loss;label:"На прямом пути";dataText:"−"+(paths.sample.loss||0).toFixed(1)+" дБ"}
    Column {
        visible:!!paths.sample.measured&&!board.pulseActive;width:parent.width;spacing:4
        Check {
            objectName:"fresnelSwitch";text:"Первая зона Френеля";width:parent.width
            checked:paths.board.showZone;onClicked:paths.board.showZone=checked
            help:"Область вокруг прямого луча, где край преграды может заметно изменить приём. Размер эллипса соответствует масштабу схемы."
        }
        Para {
            visible:paths.board.showZone;small:true
            text:"В середине пути радиус "+((paths.sample.fresnel||0)*100).toFixed(0)+" см. Даже если линия свободна, край экрана внутри голубой области может изменить сигнал."
        }
    }
    Para {visible:!paths.echoes.length;text:paths.sample.reflections?"Заметных отражений нет. Поставьте стену сбоку от линии связи. Обе точки должны быть с одной стороны стены.":"Включите отражения в параметрах передатчика."}
    Column {
        visible:!!paths.echoes.length;width:parent.width;spacing:9
        Choice {
            width:parent.width;objectName:"reflectionChoice"
            model:paths.echoes.map((r,i)=>(i+1)+"   "+(r.edge?"Кромка "+(r.side?"Б":"А"):r.secondId!==undefined?"Два отражения":r.name)+"   ·   "+r.signal.toFixed(1)+" дБм")
            currentIndex:paths.board.echoIndex<paths.echoes.length?paths.board.echoIndex:0
            onActivated:{
                paths.board.echoIndex=currentIndex;paths.board.showEchoes=true
                if(paths.board.pulseActive)paths.board.seekPulse(currentIndex)
            }
        }
        Para {
            text:paths.ray.edge?"Голубая линия показывает дифракцию. Часть волны огибает край металлического листа и попадает в его тень.":
                paths.twice?"Волна отражается дважды. Сначала от стены «"+paths.ray.name+"», затем от стены «"+paths.ray.secondName+"». Из-за более длинного пути она приходит позже.":
                "Янтарная линия показывает путь через отражение. Угол падения и угол отражения одинаковы."
            small:true
        }
        Value {label:paths.ray.edge?"Путь вокруг края":"Путь с отражением";dataText:(paths.ray.metres||0).toFixed(2)+" м"}
        Value {
            visible:!paths.ray.edge;label:paths.twice?"Углы к нормали":"Угол к нормали"
            dataText:(paths.ray.angle||0).toFixed(1)+"°"+(paths.twice?" → "+paths.ray.angle2.toFixed(1)+"°":"")
        }
        Value {label:"Опоздание";dataText:"+"+(paths.ray.delay||0).toFixed(2)+" нс"}
        Value {label:paths.ray.edge?"Потери на кромке":"Потери при отражении";dataText:(paths.ray.edgeDb||paths.ray.reflectionDb||0).toFixed(1)+" дБ"}
        Value {visible:!!paths.ray.wallLoss;label:"Через другие стены";dataText:(paths.ray.wallLoss||0).toFixed(1)+" дБ"}
        Value {label:"Разность фаз";dataText:Math.round(paths.ray.phase||0)+"°"}
        Rule {}
        Txt {text:"Сложение волн";strong:true}
        Para {text:"В этой точке волны "+(paths.interference>.15?"усиливают друг друга":paths.interference<-.15?"частично гасят друг друга":"складываются почти без взаимного усиления или гашения")+". Устройство показывает среднее по небольшой области рядом с приёмником."}
        Value {label:"Точно в точке";dataText:(paths.sample.pointLevel||0).toFixed(1)+" дБм"}
        Value {label:"Средний уровень";dataText:(paths.sample.totalLevel||0).toFixed(1)+" дБм"}
        Value {label:"Разброс задержек";dataText:(paths.sample.spread||0).toFixed(2)+" нс"}
        Btn {
            width:parent.width;compact:true;outline:true;visible:!paths.board.locked
            text:"Закрепить и сравнить";symbol:"push-pin"
            onClicked:paths.board.locked=true
        }
        Column {
            width:parent.width;spacing:6;visible:paths.board.locked
            Txt {text:"Сдвиг влево и вправо";strong:true}
            Para {text:"Проведите курсором по графику. Расчёт с шагом в полсантиметра.";small:true}
            Rectangle {
                id:chart
                objectName:"fadeChart"
                width:parent.width;height:128;color:Theme.desk;radius:5
                readonly property var profile:{
                    let s=paths.sample
                    return visible&&s.id&&paths.board.locked?sim.fadingProfile(paths.board.samplePoint.x,paths.board.samplePoint.y,s.id,paths.board.preview,paths.board.radioStorey):({})
                }
                property int index:50
                Canvas {
                    id:drawing;anchors.fill:parent;anchors.margins:9
                    readonly property var curve:chart.profile
                    readonly property color graphInk:paths.ink
                    readonly property color avg:Theme.green
                    onCurveChanged:requestPaint()
                    onGraphInkChanged:requestPaint()
                    onPaint:{
                        let ctx=getContext("2d");ctx.reset()
                        if(!curve.values?.length)return
                        ctx.strokeStyle=Theme.edge;ctx.lineWidth=1
                        for(let y of [0.5,height/2,height-.5]){
                            ctx.beginPath();ctx.moveTo(0,y);ctx.lineTo(width,y);ctx.stroke()
                        }
                        function trace(samples,ink,thickness){
                            ctx.strokeStyle=ink;ctx.lineWidth=thickness;ctx.beginPath()
                            for(let i=0;i<samples.length;i++){
                                let x=width*i/100,y=height*(curve.high-samples[i])/(curve.high-curve.low)
                                if(i)ctx.lineTo(x,y);else ctx.moveTo(x,y)
                            }
                            ctx.stroke()
                        }
                        trace(curve.values,graphInk,1.9)
                        trace(curve.average,avg,1.7)
                    }
                }
                Rectangle {x:Math.round(9+(parent.width-18)*chart.index/100);width:1;y:8;height:parent.height-16;color:Theme.sub}
                MouseArea {
                    anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.CrossCursor
                    onPositionChanged:e=>chart.index=Math.round(Math.max(0,Math.min(1,(e.x-9)/(width-18)))*100)
                    onExited:chart.index=50
                }
            }
            RowLayout {
                width:parent.width
                Txt {text:"−25 см";small:true;muted:true}
                Txt {text:((chart.index-50)/2).toFixed(1)+" см";small:true;Layout.fillWidth:true;horizontalAlignment:Text.AlignHCenter;strong:true}
                Txt {text:"+25 см";small:true;muted:true}
            }
            Txt {text:"В точке    "+Number(chart.profile.values?.[chart.index]||0).toFixed(1)+" дБм";small:true;color:paths.ink;strong:true}
            Txt {text:"Среднее    "+Number(chart.profile.average?.[chart.index]||0).toFixed(1)+" дБм";small:true;color:Theme.green;strong:true}
        }
    }
    Para {small:true;text:"Расчёт на одном этаже. На пути возможно "+(paths.sample.measured?"до двух отражений или огибание одной кромки.":"одно отражение.")+" Видимые гребни разнесены в 40 раз шире для наглядности."}
}
