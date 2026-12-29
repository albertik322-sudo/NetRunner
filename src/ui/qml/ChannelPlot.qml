pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id:plot
    required property var dataSet
    readonly property var levels:dataSet.levels||[]
    readonly property var offsets:dataSet.offsets||[]
    readonly property int n:levels.length
    readonly property real lowDb:n?Math.floor(Math.min(levels[dataSet.weakest]-1,dataSet.mean-3)):-1
    readonly property real highDb:n?Math.ceil(Math.max(levels[dataSet.strongest]+1,dataSet.mean+3)):1
    readonly property real spread:n?levels[dataSet.strongest]-levels[dataSet.weakest]:0
    spacing:7
    function fmt(value,digits){return Number(value).toFixed(digits).replace(".",",")}
    function dbm(value){return fmt(value,1)+" дБм"}
    Txt {
        visible:!plot.n;Layout.fillWidth:true;small:true;wrapMode:Text.WordWrap
        text:"Для графика переключите точку доступа на расчёт по измерениям в настройках Wi-Fi."
    }
    RowLayout {
        visible:plot.n>0;Layout.fillWidth:true
        Txt {strong:true;small:true;Layout.fillWidth:true;text:"Отклик канала"}
        Txt {muted:true;small:true;text:"Поднесущих "+plot.n+"  ·  "+plot.dataSet.width+" МГц"}
    }
    Rectangle {
        id:chart
        objectName:"tonePlot"
        visible:plot.n>0
        Layout.fillWidth:true;Layout.preferredHeight:135
        radius:5;color:Theme.desk
        activeFocusOnTab:true
        readonly property int count:plot.n
        readonly property int weakest:plot.dataSet.weakest||0
        readonly property int strongest:plot.dataSet.strongest||0
        property int cursor:weakest
        readonly property real axis:width-48
        readonly property real base:height-23
        readonly property real selected:plot.levels[cursor]||0
        readonly property real mhz:(plot.dataSet.center||0)+(plot.offsets[cursor]||0)
        border.width:activeFocus?1:0;border.color:Theme.accent
        Accessible.role:Accessible.Slider
        Accessible.name:"Частота. "+plot.fmt(mhz,3)+" МГц, "+plot.dbm(selected)
        Accessible.description:"Стрелки влево и вправо выбирают соседнюю поднесущую."
        Accessible.onIncreaseAction:step(1)
        Accessible.onDecreaseAction:step(-1)
        function px(i){return 39+axis*(.5+(plot.offsets[i]||0)/(plot.dataSet.width||1))}
        function py(db){return 14+(base-14)*(plot.highDb-db)/(plot.highDb-plot.lowDb)}
        function step(by){cursor=Math.max(0,Math.min(count-1,cursor+by))}
        function nearest(x){
            if(!count)return
            let a=0,b=count-1
            while(a<b){
                const m=(a+b)>>1
                if(px(m)<x)a=m+1
                else b=m
            }
            cursor=a&&x-px(a-1)<px(a)-x?a-1:a
        }
        Keys.onShortcutOverride:event=>{
            if([Qt.Key_Left,Qt.Key_Right,Qt.Key_Home,Qt.Key_End].includes(event.key))event.accepted=true
        }
        Keys.onLeftPressed:step(-1)
        Keys.onRightPressed:step(1)
        Keys.onPressed:event=>{
            if(event.key===Qt.Key_Home)cursor=0
            else if(event.key===Qt.Key_End)cursor=count-1
            else return
            event.accepted=true
        }
        Connections {
            target:plot
            function onDataSetChanged(){chart.cursor=plot.dataSet.weakest||0;curve.requestPaint()}
        }
        Canvas {
            id:curve
            anchors.fill:parent
            readonly property color ink:Theme.accent
            onInkChanged:requestPaint()
            onWidthChanged:requestPaint()
            onHeightChanged:requestPaint()
            onPaint:{
                if(!available||!plot.n||chart.axis<1)return
                const g=getContext("2d")
                g.reset()
                g.strokeStyle=Theme.edge;g.lineWidth=1
                g.beginPath()
                for(let z of [14,chart.base]){
                    g.moveTo(39,z+.5)
                    g.lineTo(width-9,z+.5)
                }
                g.stroke()
                const mean=chart.py(plot.dataSet.mean)
                g.strokeStyle=Theme.sub;g.beginPath()
                for(let x=39;x<width-10;x+=6){g.moveTo(x,mean);g.lineTo(x+3,mean)}
                g.stroke()
                const fill=g.createLinearGradient(0,14,0,chart.base)
                fill.addColorStop(0,Qt.rgba(ink.r,ink.g,ink.b,.3))
                fill.addColorStop(1,Qt.rgba(ink.r,ink.g,ink.b,.015))
                g.lineWidth=1.65;g.strokeStyle=ink;g.lineJoin="round";g.fillStyle=fill
                for(const run of plot.dataSet.lines){
                    g.beginPath()
                    g.moveTo(chart.px(run[0]),chart.py(plot.levels[run[0]]))
                    for(let j=1;j<run.length;++j)g.lineTo(chart.px(run[j]),chart.py(plot.levels[run[j]]))
                    g.stroke()
                    g.lineTo(chart.px(run[run.length-1]),chart.base)
                    g.lineTo(chart.px(run[0]),chart.base)
                    g.closePath()
                    g.fill()
                }
            }
        }
        Repeater {
            model:plot.n?[plot.highDb,plot.lowDb]:[]
            delegate:Txt {
                required property real modelData
                x:2;width:32;y:chart.py(modelData)-height/2
                small:true;mono:true;muted:true;text:modelData;horizontalAlignment:Text.AlignRight
            }
        }
        Txt {x:5;y:chart.base+3;small:true;muted:true;text:"дБм"}
        Txt {x:39;y:chart.base+3;small:true;mono:true;muted:true;text:plot.dataSet.center-plot.dataSet.width/2}
        Txt {
            anchors.right:parent.right;anchors.rightMargin:9;y:chart.base+3;small:true;mono:true;muted:true
            text:(plot.dataSet.center+plot.dataSet.width/2)+" МГц"
        }
        Rectangle {
            x:chart.px(chart.cursor)-.5;y:9;width:1;height:chart.base-9
            color:Theme.accent;opacity:.65
        }
        Rectangle {
            x:chart.px(chart.cursor)-4.5;y:chart.py(chart.selected)-4.5
            width:9;height:9;radius:4.5;color:Theme.paper;border.width:2;border.color:Theme.accent
        }
        MouseArea {
            anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.CrossCursor
            onPressed:event=>{chart.forceActiveFocus();chart.nearest(event.x)}
            onPositionChanged:event=>chart.nearest(event.x)
        }
    }
    RowLayout {
        visible:plot.n>0;Layout.fillWidth:true;spacing:4
        Txt {
            Layout.fillWidth:true;strong:true;small:true;mono:true
            text:plot.fmt(chart.mhz,3)+" МГц  ·  "+plot.dbm(chart.selected)
            color:Theme.accent
        }
        Btn {
            objectName:"toneMin";compact:true;outline:true;text:"Мин."
            help:"Найти частоту с самым слабым откликом"
            onClicked:{chart.cursor=chart.weakest;chart.forceActiveFocus()}
        }
        Btn {
            objectName:"toneMax";compact:true;outline:true;text:"Макс."
            help:"Найти частоту с самым сильным откликом"
            onClicked:{chart.cursor=chart.strongest;chart.forceActiveFocus()}
        }
    }
    Txt {
        visible:plot.n>0;Layout.fillWidth:true;small:true;wrapMode:Text.WordWrap
        text:"Пунктир — среднее в точке ("+plot.dbm(plot.dataSet.mean)+"). "+
            (plot.spread<.1?"Канал почти ровный.":"Перепад "+plot.fmt(plot.spread,1)+" дБ. В провалах копии волны частично гасят друг друга.")
    }
    Txt {
        visible:plot.n>0;Layout.fillWidth:true;small:true;muted:true;wrapMode:Text.WordWrap
        text:"Наведите на кривую или нажмите ← и →. Для сравнения каждой частоте отдана вся мощность. В Wi-Fi она делится между поднесущими."
    }
}
