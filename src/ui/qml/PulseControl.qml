pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The diagram is an ideal set of arrivals, not a reconstruction of a
// receiver's sampled waveform. Close peaks may be inseparable in hardware.
Column {
    id:scope
    required property var board
    required property var sample
    required property var echoes
    spacing:7
    readonly property bool active:board.pulseActive&&visible
    readonly property real direct:sample.metres||0
    readonly property real c:0.299792458 // metres per ns
    readonly property var arrivals:{
        if(!active)return []
        const list=[{ray:-1,metres:direct,signal:sample.directLevel??-130,edge:false}]
        for(let i=0;i<echoes.length;++i){
            const r=echoes[i]
            if(r.edge||board.showEchoes)list.push({ray:i,metres:r.metres,signal:r.signal,edge:!!r.edge})
        }
        list.sort((a,b)=>a.metres-b.metres||a.ray-b.ray)
        return list
    }
    readonly property real extent:Math.max(.3,(arrivals[arrivals.length-1]?.metres||direct)*1.09)
    readonly property int passed:active?arrivals.filter(p=>p.metres<=board.pulseMetres+1e-7).length:0
    readonly property var last:arrivals[passed-1]
    property bool autoplay:false
    function time(m){return (m/c).toFixed(2).replace(".",",")+" нс"}
    function label(p){
        return p.ray<0?"Прямой луч":(p.edge?"Кромка ":"Отражение ")+(p.ray+1)
    }
    function tint(p){
        if(p.ray<0)return Theme.accent
        return p.edge?(Theme.dark?"#6ed8ff":"#00628b"):Theme.amber
    }
    function seek(m){
        autoplay=false
        travel.stop()
        board.pulseMetres=Math.max(0,Math.min(m,extent))
    }
    function play(){
        if(!active)return
        if(board.pulseMetres>=extent-.00001)seek(0)
        autoplay=true
        if(board.radioReady)start()
    }
    function start(){
        if(!active||!autoplay||!board.radioReady||travel.running)return
        autoplay=false
        travel.from=board.pulseMetres
        travel.to=extent
        travel.duration=Math.max(60,Math.round((1.-travel.from/extent)*Math.max(1800,Math.min(8000,extent*120))))
        travel.start()
    }
    function select(p){
        if(!p)return
        seek(p.metres)
        if(p.ray>=0)board.echoIndex=p.ray
    }
    onActiveChanged:if(!active){
        autoplay=false
        travel.stop()
        if(board.pulseActive)board.pulseActive=false
    }
    onExtentChanged:if(active&&(travel.running||board.pulseMetres>extent))seek(board.pulseMetres)
    Connections {
        target:scope.board
        function onRadioReadyChanged(){if(scope.board.radioReady)scope.start()}
        function onSeekPulse(rayIndex){if(scope.active)scope.select(scope.arrivals.find(p=>p.ray===rayIndex))}
    }
    Connections {
        target:Theme
        function onMotionChanged(){if(scope.active&&!Theme.motion)scope.seek(scope.board.pulseMetres)}
    }
    NumberAnimation {
        id:travel
        target:scope.board;property:"pulseMetres"
        paused:running&&!scope.board.radioReady
    }
    Btn {
        width:parent.width;objectName:"pulseMode";symbol:scope.active?"arrow-left":"pulse"
        text:scope.active?"Вернуться к волнам":"Показать импульс"
        compact:true;outline:true;active:scope.active
        help:"Замедлите один импульс и сравните время прихода прямого луча, отражений и волн от кромок. Работа сети не изменится."
        onClicked:{
            if(scope.active){scope.board.pulseActive=false;return}
            scope.board.locked=true
            scope.board.showEchoes=true
            scope.board.heatMap=false
            scope.board.pulseMetres=0
            scope.board.pulseActive=true
            if(Theme.motion)Qt.callLater(scope.play)
            else scope.seek(scope.direct)
        }
    }
    Column {
        width:parent.width;spacing:6;visible:scope.active
        RowLayout{
            width:parent.width
            Txt {text:"Время от отправки";muted:true;small:true;Layout.fillWidth:true}
            Txt {objectName:"pulseTime";text:scope.time(scope.board.pulseMetres);strong:true;mono:true}
        }
        Slider {
            id:scrub
            objectName:"pulseScrub"
            width:parent.width;height:68;leftPadding:2;rightPadding:2
            from:0;to:scope.extent;stepSize:scope.extent/500;live:true
            value:scope.board.pulseMetres
            focusPolicy:Qt.StrongFocus
            Accessible.name:"Время от отправки импульса"
            Accessible.description:"Стрелки перемещают фронт волны. Высота отметки показывает уровень сигнала."
            hoverEnabled:true
            onHoveredChanged:Theme.explainHover(scrub,"Каждая линия — отдельный путь от передатчика. Чем выше линия, тем сильнее сигнал на приёмнике. Перемещайте ползунок или переходите по лучам кнопками со стрелками.")
            onPressedChanged:if(pressed)scope.seek(scope.board.pulseMetres)
            onMoved:scope.seek(value)
            background:Rectangle{
                x:scrub.leftPadding+scrub.handle.width/2
                width:scrub.availableWidth-scrub.handle.width
                height:scrub.height-9;radius:4
                color:Theme.desk
                border.width:1;border.color:scrub.visualFocus?Theme.accent:Theme.edge
                Repeater{
                    model:[.25,.5,.75]
                    Rectangle {required property real modelData;x:Math.round((parent.width-1)*modelData);y:1;width:1;height:parent.height-2;color:Theme.edge}
                }
                Repeater {
                    model:scope.arrivals
                    Rectangle {
                        required property var modelData
                        x:Math.round((parent.width-3)*modelData.metres/scope.extent)
                        width:3;radius:1.5
                        height:Math.max(3,Math.min(49,4+(modelData.signal+110)*.57))
                        anchors.bottom:parent.bottom;anchors.bottomMargin:2
                        color:scope.tint(modelData)
                        opacity:scope.board.pulseMetres+1e-7>=modelData.metres?1:.4
                    }
                }
            }
            handle:Item{
                width:14;height:scrub.height
                x:scrub.leftPadding+(scrub.availableWidth-width)*scrub.visualPosition
                Rectangle{x:6;width:2;y:1;height:parent.height-10;color:Theme.ink}
                Rectangle{anchors.bottom:parent.bottom;width:14;height:10;radius:4;color:Theme.ink}
            }
        }
        RowLayout{
            spacing:6;width:parent.width
            Btn{
                objectName:"pulseFromStart";symbol:"arrow-counter-clockwise";compact:true;outline:true
                help:"К моменту отправки";onClicked:scope.seek(0)
            }
            Btn{
                objectName:"pulsePlay";Layout.fillWidth:true
                compact:true;primary:true
                text:travel.running||scope.autoplay?"Пауза":scope.board.pulseMetres>=scope.extent?"Повторить":"Пуск"
                symbol:travel.running||scope.autoplay?"pause":"play"
                onClicked:travel.running||scope.autoplay?scope.seek(scope.board.pulseMetres):scope.play()
                help:"Замедленный показ. Скорость воспроизведения подстроена под длину пути."
            }
            Btn{
                objectName:"pulsePrev";symbol:"caret-left";compact:true;outline:true
                enabled:scope.arrivals.some(p=>p.metres<scope.board.pulseMetres-1e-7)
                help:"К предыдущему приходу сигнала"
                onClicked:scope.select(scope.arrivals.filter(p=>p.metres<scope.board.pulseMetres-1e-7).pop())
            }
            Btn{
                objectName:"pulseNext";symbol:"caret-right";compact:true;outline:true
                enabled:scope.passed<scope.arrivals.length
                help:"К следующему приходу сигнала"
                onClicked:scope.select(scope.arrivals[scope.passed])
            }
        }
        RowLayout {
            width:parent.width
            Txt {
                objectName:"pulseArrival";strong:true;Layout.fillWidth:true;elide:Text.ElideRight
                text:scope.last?scope.label(scope.last):"Сигнал в пути"
                color:scope.last?scope.tint(scope.last):Theme.sub
            }
            Txt {
                mono:true;small:true
                text:scope.last?scope.last.signal.toFixed(1).replace(".",",")+" дБм":scope.time(scope.direct)
            }
        }
        Para {
            small:true
            text:scope.last&&scope.last.ray>=0?
                 "Эта копия пришла на "+scope.time(scope.last.metres-scope.direct)+" позже прямого луча. Более длинный путь занимает больше времени.":
                 "Линии показывают расчётное время прихода лучей. Чем выше линия, тем сильнее сигнал. Наносекунда — миллиардная доля секунды."
        }
    }
}
