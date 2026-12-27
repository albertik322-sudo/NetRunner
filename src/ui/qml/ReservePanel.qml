import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

Column {
    id:test
    required property var app
    readonly property var hosts:app.board.points.filter(d=>Theme.hosts.includes(d.type)&&d.power)
    readonly property var line:app.info
    readonly property var report:app.reserve
    readonly property var stats:report.stats||[]
    readonly property var readings:report.readings||[]
    readonly property var sample:readings[app.probeIndex]||({})
    readonly property bool complete:stats.length===3
    readonly property var times:[5,15,45,90,180]
    readonly property var names:["До обрыва","При обрыве","После возврата"]
    property bool tuning:false
    spacing:11
    function label(d){return d.name+(d.ip?"    ·    "+d.ip:"")}
    function namesFor(ids,start){
        let s=[app.board.nodes[start]?.name||""],n=start
        for(let id of ids||[]){
            let wire=app.board.byWire[id]
            if(!wire)continue
            n=n===wire.a?wire.b:wire.a
            s.push(app.board.nodes[n]?.name||"")
        }
        return s.join("  →  ")
    }
    function run(){
        if(source.currentIndex<0||target.currentIndex<0)return
        app.reserve=({});tuning=false;app.returnRoute=false
        sim.experiment(app.selected,hosts[source.currentIndex].id,hosts[target.currentIndex].id,times[time.currentIndex])
    }
    RowLayout{
        width:parent.width
        Txt {
            text:(app.board.nodes[test.line.a]?.name||"")+"  ↔  "+(app.board.nodes[test.line.b]?.name||"")
            strong:true;Layout.fillWidth:true;elide:Text.ElideRight;font.pixelSize:15
        }
        Btn {symbol:"sliders-horizontal";compact:true;visible:test.complete;active:test.tuning;help:"Выбрать узлы и время отключения";onClicked:test.tuning=!test.tuning}
    }
    Para {visible:!test.complete;text:"На копии сети отключим линию и вернём её. Пакеты ping каждые 0,5 с покажут, когда связь пропадёт и восстановится."}
    Column{
        width:parent.width;spacing:7;visible:!test.complete||test.tuning;enabled:!sim.analyzing
        Txt {text:"Отправитель";small:true;strong:true;muted:true}
        Choice {id:source;objectName:"faultSource";width:parent.width;model:test.hosts.map(test.label);currentIndex:Math.max(0,test.hosts.findIndex(d=>d.id===app.sourceProbe))}
        Txt {text:"Получатель";small:true;strong:true;muted:true}
        Choice {id:target;objectName:"faultTarget";width:parent.width;model:test.hosts.map(test.label)
            currentIndex:{
                let i=test.hosts.findIndex(d=>d.id===app.targetProbe)
                if(i<0)i=test.hosts.findIndex(d=>d.type==="server"&&d.id!==test.hosts[source.currentIndex]?.id)
                return i<0?test.hosts.length-1:i
            }
        }
        Txt {text:"Длительность обрыва";small:true;strong:true;muted:true}
        Choice {id:time;width:parent.width;model:test.times.map(t=>t+" с");currentIndex:2}
        Btn {
            width:parent.width;text:sim.analyzing?"Идёт проверка…":"Проверить резерв";primary:true;symbol:"pulse";objectName:"runFault"
            enabled:!sim.analyzing&&test.hosts.length>1&&source.currentIndex!==target.currentIndex
            onClicked:test.run()
        }
        Para {visible:test.hosts.length<2||source.currentIndex===target.currentIndex;text:"Нужны два разных включённых конечных узла."}
    }
    Btn {text:"Остановить расчёт";symbol:"x";visible:sim.analyzing;onClicked:sim.cancelExperiment()}
    Para {visible:!!test.report.error;text:test.report.error||"";color:Theme.amber}
    Column{
        width:parent.width;visible:test.complete&&!test.tuning;spacing:11
        Para {text:(app.board.nodes[test.report.from]?.name||"")+"  →  "+(app.board.nodes[test.report.to]?.name||"")+"   ·   обрыв "+(test.report.seconds||0)+" с"}
        Para {text:test.report.summary||"";color:test.report.initial<0||!test.report.used?Theme.amber:test.report.alternate<0?Theme.red:Theme.green;strong:true}
        Rule {}
        RowLayout{
            width:parent.width
            Txt {text:"Ответы на ping";strong:true;Layout.fillWidth:true}
            Txt {text:"Потери  "+(test.report.lost||0)+" из "+test.readings.length;small:true;muted:true}
        }
        Rectangle{
            id:chart;objectName:"lossPlot";width:parent.width;height:55;radius:3;color:Theme.desk
            activeFocusOnTab:true
            border.width:activeFocus?1:0;border.color:Theme.accent
            readonly property int count:test.readings.length
            readonly property real stride:(width-12)/Math.max(count,1)
            function jump(i){app.probeIndex=Math.max(0,Math.min(count-1,i))}
            Keys.onLeftPressed:jump(app.probeIndex-1)
            Keys.onRightPressed:jump(app.probeIndex+1)
            Canvas {
                anchors.fill:parent
                property var values:test.readings
                property bool dark:Theme.dark
                onValuesChanged:requestPaint()
                onDarkChanged:requestPaint()
                onWidthChanged:requestPaint()
                onVisibleChanged:if(visible)requestPaint()
                onPaint:{
                    let ctx=getContext("2d");ctx.reset()
                    let high=Math.max(.001,...values.map(s=>s.rtt||0))
                    for(let i=0;i<values.length;i++){
                        let row=values[i],x=6+i*chart.stride,h=row.ok?15+22*row.rtt/high:41
                        ctx.fillStyle=row.ok?Theme.green:Theme.red
                        ctx.fillRect(x,height-7-h,Math.max(1,chart.stride-.7),h)
                        if(i&&values[i-1].phase!==row.phase){
                            ctx.fillStyle=Theme.ink;ctx.fillRect(x-1,2,1.5,height-4)
                        }
                    }
                }
            }
            Rectangle {x:Math.min(chart.width-5,6+(app.probeIndex+.5)*chart.stride-1);width:2;height:parent.height;color:Theme.ink}
            MouseArea {
                anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.CrossCursor
                onPressed:e=>{chart.forceActiveFocus();chart.jump(Math.floor((e.x-6)/chart.stride))}
                onPositionChanged:e=>{if(pressed)chart.jump(Math.floor((e.x-6)/chart.stride))}
                ToolTip.visible:containsMouse&&!pressed;ToolTip.delay:550
                ToolTip.text:"Выберите пробу или ведите по графику с нажатой кнопкой мыши. Красным отмечены потери."
            }
        }
        RowLayout{
            width:parent.width;spacing:4
            Repeater {
                model:test.stats
                delegate:Rectangle {
                    id:stage
                    required property int index
                    required property var modelData
                    Layout.fillWidth:true;Layout.preferredWidth:1;height:52;radius:4
                    color:region.containsMouse?Theme.hover:index===test.sample.phase?Theme.tint:Theme.desk
                    border.color:index===test.sample.phase?Theme.accent:"transparent"
                    Txt {text:["До","Обрыв","После"][stage.index];font.pixelSize:12;anchors.horizontalCenter:parent.horizontalCenter;y:5;muted:true}
                    Txt {text:stage.modelData.received+" / "+stage.modelData.sent;strong:true;mono:true;anchors.horizontalCenter:parent.horizontalCenter;y:24;font.pixelSize:13}
                    MouseArea {id:region;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                        onClicked:{
                            let n=test.readings.findIndex(r=>r.phase===stage.index&&r.ok)
                            chart.jump(n<0?test.readings.findIndex(r=>r.phase===stage.index):n)
                        }
                    }
                }
            }
        }
        RowLayout {
            width:parent.width;spacing:3
            Btn {symbol:"caret-left";compact:true;enabled:app.probeIndex>0;onClicked:chart.jump(app.probeIndex-1);help:"Предыдущая проба"}
            ColumnLayout{
                Layout.fillWidth:true;spacing:1
                Txt {text:(test.sample.time>=0?"+":"")+(test.sample.time||0).toFixed(1).replace(".",",")+" с от обрыва";Layout.alignment:Qt.AlignHCenter;small:true;muted:true}
                Txt {text:test.sample.ok?"RTT  "+test.sample.rtt.toFixed(3).replace(".",",")+" мс":"Нет ответа";Layout.alignment:Qt.AlignHCenter;strong:true;color:test.sample.ok?Theme.green:Theme.red}
            }
            Btn {symbol:"caret-right";compact:true;enabled:app.probeIndex+1<chart.count;onClicked:chart.jump(app.probeIndex+1);help:"Следующая проба"}
        }
        Para {visible:!!test.sample.reason;text:test.sample.reason||""}
        Row{
            spacing:4
            Btn {text:"Запрос";active:!app.returnRoute;compact:true;onClicked:app.returnRoute=false}
            Btn {text:"Ответ";enabled:!!test.report.paths?.[test.sample.returnPath]?.length;active:app.returnRoute;compact:true;onClicked:app.returnRoute=true}
        }
        Para {text:test.namesFor(app.reservePath,app.returnRoute?test.report.to:test.report.from);muted:false;strong:true}
        Para {text:"Выберите момент на графике. Время и путь относятся к копии сети.";small:true}
    }
    Btn {width:parent.width;text:"Вернуться к линии";symbol:"arrow-left";onClicked:app.select(app.selected)}
}
