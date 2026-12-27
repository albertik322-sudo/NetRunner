import QtQuick
import QtQuick.Layouts
Column {
    id:plot
    required property var values
    property int cursor:-1
    readonly property int index:cursor<0?values.length-1:Math.min(cursor,values.length-1)
    readonly property var point:values[index]||({})
    readonly property bool hasRate:index>0&&!!point.ok&&!!values[index-1].ok
    readonly property real peak:Math.max(100,...values.map(v=>Math.max(v.in,v.out)))
    readonly property real duration:values.length>1?values[values.length-1].time-values[0].time:0
    readonly property color down:Theme.green
    readonly property color up:Theme.dark?"#93b7ff":"#265bb3"
    spacing:6
    function format(rate){
        if(rate>1e6)return (rate/1e6).toFixed(2)+" Мбит/с"
        if(rate>1e3)return (rate/1e3).toFixed(1)+" кбит/с"
        return Math.round(rate)+" бит/с"
    }
    function pos(i){return duration>0?(values[i].time-values[0].time)/duration:1}
    RowLayout {
        width:parent.width
        Txt {text:plot.format(plot.peak);muted:true;small:true;Layout.fillWidth:true}
        Txt {text:plot.cursor<0?"Последние "+Math.round(plot.duration)+" с":"Время "+Number(plot.point.time||0).toFixed(1)+" с";muted:true;small:true}
    }
    Rectangle {
        width:parent.width;height:112;color:Theme.desk;radius:4
        Canvas {
            id:graph;anchors.fill:parent;anchors.margins:7
            property string signature:plot.values.length?plot.values.length+":"+plot.values[plot.values.length-1].time:""
            property bool dark:Theme.dark
            onSignatureChanged:requestPaint()
            onDarkChanged:requestPaint()
            onPaint:{
                let c=getContext("2d");c.reset()
                c.strokeStyle=Theme.edge;c.lineWidth=1
                for(let j=0;j<=4;j++){
                    let y=Math.round(j*(height-2)/4)+.5
                    c.beginPath();c.moveTo(0,y);c.lineTo(width,y);c.stroke()
                }
                let v=plot.values
                if(!v.length)return
                for(let i=0;i<v.length;i++){
                    if(v[i].ok)continue
                    let x=width*plot.pos(i)
                    c.fillStyle=Theme.tint
                    c.fillRect(i>0?(x+width*plot.pos(i-1))/2:0,0,i+1<v.length&&i>0?width*(plot.pos(i+1)-plot.pos(i-1))/2:width/Math.max(2,v.length),height)
                    c.strokeStyle=Theme.red;c.beginPath();c.moveTo(x,0);c.lineTo(x,9);c.stroke()
                }
                let trace=(field,ink,w)=>{
                    c.lineWidth=w;c.strokeStyle=ink;c.fillStyle=ink;c.beginPath()
                    let breakHere=true
                    for(let i=1;i<v.length;i++){
                        if(!v[i].ok||!v[i-1].ok){breakHere=true;continue}
                        let x=Math.max(2,Math.min(width-2,plot.pos(i)*width)),y=height-3-v[i][field]/plot.peak*(height-6)
                        if(breakHere)c.moveTo(x,y);else c.lineTo(x,y)
                        c.fillRect(x-1,y-1,2.4,2.4);breakHere=false
                    }
                    c.stroke()
                }
                trace("in",plot.down,3)
                trace("out",plot.up,1.4)
            }
        }
        Rectangle {visible:plot.cursor>=0&&plot.index>=0;anchors.top:parent.top;anchors.bottom:parent.bottom;width:1;x:7+(plot.index<0?0:graph.width*plot.pos(plot.index));color:Theme.sub}
        HoverHandler {
            onPointChanged:if(hovered&&plot.values.length){
                let x=(point.position.x-7)/graph.width
                let pick=0
                for(let i=1;i<plot.values.length;i++)if(Math.abs(plot.pos(i)-x)<Math.abs(plot.pos(pick)-x))pick=i
                plot.cursor=pick
            }
            onHoveredChanged:if(!hovered)plot.cursor=-1
        }
    }
    RowLayout {
        width:parent.width
        Para {Layout.fillWidth:true;text:"Приём    "+(plot.hasRate?plot.format(plot.point.in):"—");color:plot.down;small:true;strong:true}
        Para {Layout.fillWidth:true;text:"Передача    "+(plot.hasRate?plot.format(plot.point.out):"—");color:plot.up;small:true;strong:true}
    }
    Para {visible:!plot.hasRate;text:plot.point.ok?"Для расчёта скорости нужны два ответа подряд.":"В этой точке нет измерения.";small:true}
}
