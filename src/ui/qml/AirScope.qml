import QtQuick
import QtQuick.Layouts

Column {
    id:scope
    required property var sample
    readonly property color signalInk:Theme.device("ap")
    readonly property color foreignInk:Theme.dark?"#ff8b9b":"#b5264e"
    readonly property bool noisy:!!sample.hasInterference
    property bool details:false
    property bool compact:false
    spacing:6
    function power(value){return Number(value||0).toFixed(1).replace("-", "−").replace(".",",")+" дБм"}
    component Readout:RowLayout {
        required property string label
        required property string amount
        required property color ink
        width:parent.width;spacing:5
        Rectangle {width:6;height:6;radius:3;color:parent.ink}
        Txt {text:parent.label;elide:Text.ElideRight;font.pixelSize:12;Layout.fillWidth:true;muted:true}
        Txt {text:parent.amount;strong:true;mono:true;font.pixelSize:13;color:parent.ink}
    }
    RowLayout {
        width:parent.width;spacing:11
        Rectangle {
            id:screen
            Layout.preferredWidth:scope.width>324?98:84;Layout.minimumWidth:78
            Layout.preferredHeight:width
            color:Theme.desk;radius:4;border.color:Theme.edge
            Accessible.name:"Наглядный пример QPSK. Рассеяние растёт при ухудшении SINR."
            readonly property bool hovered:screenHit.containsMouse
            readonly property bool pressed:screenHit.pressed
            onHoveredChanged:Theme.explainHover(screen,"Как читать диаграмму. Уверенный сигнал собирается вокруг четырёх точек. При сильных помехах становится трудно их различить.")
            Canvas {
                id:cloud
                objectName:"signalScope"
                anchors.fill:parent;anchors.margins:4
                property real snr:scope.sample.sinr??0
                property bool dark:Theme.dark
                onSnrChanged:requestPaint()
                onDarkChanged:requestPaint()
                onVisibleChanged:if(visible)requestPaint()
                onWidthChanged:requestPaint()
                onPaint:{
                    const ctx=getContext("2d")
                    ctx.reset()
                    const x0=width/2,y0=height/2,r=Math.min(x0,y0)*.62
                    ctx.strokeStyle=Theme.edge;ctx.lineWidth=1;ctx.beginPath()
                    ctx.moveTo(.5+x0,0);ctx.lineTo(.5+x0,height)
                    ctx.moveTo(0,.5+y0);ctx.lineTo(width,.5+y0);ctx.stroke()
                    // Illustrative unit-power QPSK constellation. Under an AWGN
                    // approximation the squared RMS error is 1/SINR. Use fixed
                    // polar quantiles so dragging a slider moves the same dots.
                    const ratio=Math.pow(10,-snr/20)
                    const stretch=1/Math.sqrt(1+ratio*ratio),n=76
                    for(let j=0;j<4;j++){
                        const signX=j%2?1:-1,signY=j<2?1:-1
                        for(let i=0;i<n;i++){
                            const angle=i*2.39996323+j*1.516
                            const rho=ratio*Math.sqrt(-Math.log(1-(i+.5)/n))
                            const x=signX*Math.SQRT1_2+rho*Math.cos(angle)
                            const y=signY*Math.SQRT1_2+rho*Math.sin(angle)
                            let px=x0+r*x*stretch,py=y0+r*y*stretch
                            if(px<1||px>width-1||py<1||py>height-1)continue
                            ctx.fillStyle=x*signX<0||y*signY<0?scope.foreignInk:scope.signalInk
                            ctx.globalAlpha=.72;ctx.fillRect(px-1,py-1,2.1,2.1)
                        }
                        ctx.globalAlpha=1.;ctx.strokeStyle=Theme.ink
                        let dx=signX*r*Math.SQRT1_2*stretch,dy=signY*r*Math.SQRT1_2*stretch
                        ctx.beginPath();ctx.arc(x0+dx,y0+dy,4.2,0,Math.PI*2);ctx.stroke()
                    }
                }
            }
            MouseArea {
                id:screenHit;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                onClicked:{scope.details=!scope.details;uiAudio.play("select")}
            }
        }
        Column {
            Layout.fillWidth:true;spacing:5
            Readout {label:"Сигнал";amount:scope.power(scope.sample.totalLevel);ink:scope.signalInk}
            Readout {label:"Помехи";amount:scope.noisy?scope.power(scope.sample.interference):"нет";ink:scope.noisy?scope.foreignInk:Theme.sub}
            Readout {label:"Фон";amount:scope.power(scope.sample.background);ink:Theme.sub}
            Readout {label:"SINR";amount:Number(scope.sample.sinr??0).toFixed(1).replace(".",",")+" дБ";ink:scope.sample.downMargin>=0?Theme.green:Theme.red}
        }
    }
    Para {
        objectName:"scopeCaption";visible:scope.details&&!scope.compact;small:true
        text:"На примере QPSK показаны четыре возможных символа. Кружки задают цель, точки показывают результат при текущем SINR. Красные точки попали в чужую четверть. Помехи здесь заменены равноценным шумом. Это учебная иллюстрация."
    }
}
