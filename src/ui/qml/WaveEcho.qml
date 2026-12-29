pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "StudySteps.js" as Steps

// The software renderer has no volume view. Show the real channel impulse
// response at the laptop with the same observation contract as the 3D tool.
Popup {
    id:sheet
    required property var network
    objectName:"echoChart"
    parent:Overlay.overlay;anchors.centerIn:parent
    width:Math.min(556,(parent?.width||580)-24)
    padding:18;modal:true;focus:true
    closePolicy:Popup.CloseOnEscape
    background:Rectangle {color:Theme.paper;radius:8;border.color:Theme.edge}
    Overlay.modal:Rectangle {color:"#730b1521"}
    property bool details:false
    property bool bounces:false
    property real sweep:1
    readonly property var seen:network.lesson.inspected||[]
    readonly property real cutHeight:Math.round(heightSlider.value*10)/10
    readonly property var reading:visible?network.waveSurvey(cutHeight,bounces).meters?.[0]||{}:({})
    readonly property var paths:{
        if(!reading.id)return []
        const direct={id:0,metres:reading.metres,level:reading.direct,delay:0}
        const echoes=reading.echoes.slice().sort((a,b)=>a.delay-b.delay)
        // Floor/ceiling paths can be shorter than the first wall bounce.
        // Keep a wall path on screen so the learner can identify the echo.
        const earliest=echoes.slice(0,4)
        const wall=echoes.find(e=>(e.id>0||e.second>0)&&e.delay>0)
        if(wall&&!earliest.includes(wall))earliest[3]=wall
        return [direct].concat(earliest)
    }
    readonly property real endTime:Math.max(1,(reading.arrival||0)+(paths[paths.length-1]?.delay||0))
    function label(id){
        if(!id)return "Прямой луч"
        if(id===-2)return "Пол"
        if(id===-3)return "Потолок"
        const wall=network.walls.find(w=>w.id===id)
        return wall?.material==="metal"?"Металл":"Стена "+id
    }
    function pathName(ray){
        return label(ray.id)+(ray.second&&ray.second!==-1?" → "+label(ray.second):"")
    }
    function record(action){
        if(reading.id)network.observeWave(action,reading.id,reading.x,reading.y,cutHeight,reading.storey,bounces)
    }
    NumberAnimation {id:pulse;target:sheet;property:"sweep";from:0;to:1;duration:1800}
    contentItem:ColumnLayout {
        spacing:10
        RowLayout {
            Txt {text:"Разбор эха";font.pixelSize:18;strong:true;Layout.fillWidth:true}
            Txt {
                strong:true;small:true;color:Theme.accent
                text:sheet.seen.length===4?"Теперь проверьте ping":"Наблюдения   "+sheet.seen.length+" из 4"
            }
            Btn {symbol:"x";text:"Закрыть";compact:true;onClicked:sheet.close()}
        }
        Para {
            Layout.fillWidth:true
            text:!sheet.reading.id?"Включите точку доступа и ноутбук, чтобы измерить сигнал.":
                !sheet.reading.reflections?"Включите отражения в настройках Wi-Fi точки AP3, чтобы увидеть эхо.":
                sheet.details&&sheet.reading.strongest<=-300?"Эхо от стены отсутствует. Проверьте положение AP3 и стен, затем снова откройте «Пути».":
                "AP3 → Ноутбук1. Длина линии показывает время в пути. Включите «Импульс», затем откройте «Пути» и сравните задержки."
        }
        RowLayout {
            spacing:6
            Btn {
                objectName:"echoPulse";symbol:"pulse";text:"Импульс";primary:true
                enabled:!!sheet.reading.id
                onClicked:{
                    sheet.record("pulse")
                    if(Theme.motion)pulse.restart()
                }
            }
            Btn {
                objectName:"echoPaths";symbol:"path";text:"Пути";active:sheet.details
                enabled:!!sheet.reading.id
                onClicked:{
                    sheet.details=!sheet.details
                    if(sheet.details)sheet.record("paths")
                }
            }
            Item {Layout.fillWidth:true}
            Btn {
                compact:true;text:"Пол и потолок";active:sheet.bounces;outline:true
                help:"Добавить отражения от горизонтальных поверхностей."
                onClicked:sheet.bounces=!sheet.bounces
            }
        }
        Rectangle {
            Layout.fillWidth:true;implicitHeight:159;radius:5;color:Theme.desk
            Column {
                anchors.fill:parent;anchors.margins:10;spacing:5
                Row {
                    width:parent.width
                    Txt {width:112;small:true;muted:true;text:sheet.details?"Путь":"Приход"}
                    Txt {width:parent.width-284;small:true;muted:true;text:"Время в пути"}
                    Txt {width:86;small:true;muted:true;text:sheet.details?"Задержка":"Время";horizontalAlignment:Text.AlignRight}
                    Txt {width:86;small:true;muted:true;text:"Уровень";horizontalAlignment:Text.AlignRight}
                }
                Repeater {
                    model:sheet.paths
                    delegate:Row {
                        id:trace
                        required property var modelData
                        required property int index
                        readonly property real arrival:sheet.reading.arrival+modelData.delay
                        readonly property color ink:index?Theme.amber:Theme.accent
                        width:parent.width;height:18
                        Txt {
                            width:112;elide:Text.ElideRight;strong:true;small:true;color:trace.ink
                            text:sheet.details?sheet.pathName(trace.modelData):trace.index?"Эхо "+trace.index:"Прямой луч"
                            ToolTip.visible:hover.hovered&&truncated
                            ToolTip.text:text
                            HoverHandler {id:hover}
                        }
                        Item {
                            width:parent.width-284;height:18
                            Rectangle {width:parent.width;height:1;y:8;color:Theme.edge}
                            Rectangle {
                                color:trace.ink;height:3;radius:1.5;y:7
                                width:(parent.width-5)*Math.min(sheet.sweep,trace.arrival/sheet.endTime)
                                Rectangle {x:parent.width-3;y:-2;width:7;height:7;radius:4;color:trace.ink}
                            }
                        }
                        Txt {
                            width:86;mono:true;small:true;horizontalAlignment:Text.AlignRight
                            text:sheet.details?(trace.index?"+":"")+Steps.waveMetric(trace.modelData.delay)+" нс":Steps.waveMetric(trace.arrival)+" нс"
                        }
                        Txt {
                            width:86;mono:true;small:true;horizontalAlignment:Text.AlignRight
                            text:Steps.waveMetric(trace.modelData.level)+" дБм"
                        }
                    }
                }
            }
        }
        Txt {small:true;muted:true;text:sheet.details?"Задержка отсчитывается от прихода прямого луча.":"Прямой луч и до четырёх отражений. Время замедлено."}
        RowLayout {
            Txt {strong:true;text:"Срез   "+Steps.waveMetric(sheet.cutHeight)+" м"}
            Slider {
                id:heightSlider;objectName:"echoHeight";Layout.fillWidth:true
                Accessible.name:"Высота замера в метрах"
                from:0.1;to:2.9;stepSize:0.1;snapMode:Slider.SnapAlways;value:1.5
                onMoved:sheet.record("slice")
            }
            Txt {strong:true;color:Theme.accent;text:Steps.waveMetric(sheet.reading.level)+" дБм";Layout.preferredWidth:81}
        }
        Para {
            Layout.fillWidth:true;small:true
            text:"Включите «Пол и потолок». Сравните срезы до 0,8 м и от 2 м, например 0,5 и 2 м. Выше приём может оказаться слабее из-за сложения волн."
        }
    }
}
