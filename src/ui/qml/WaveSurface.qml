pragma ComponentBehavior: Bound
import QtQuick

Rectangle {
    id:scope
    objectName:"waveSurface"
    required property var graph
    required property var field
    readonly property var view:field?.view || ({})
    readonly property var radio:field?.radio || ({})
    readonly property var lens:field?.lens || ({})
    readonly property real degrees:Math.PI/180
    readonly property bool narrow:width<580
    property real pitch:36
    property real yaw:-19
    property real mag:1
    property bool hold:!Theme.motion
    property real clock
    readonly property bool closeUp:scope.graph.naturalScale
    readonly property bool ready:!!field?.ready&&view.relief===true&&view.natural===closeUp
    // The diagram uses 10 canvas units per metre and a carrier enlarged x40.
    readonly property real waveCm:(lens.spacing||0)*100/(40*Theme.unitsPerMetre)
    readonly property string lambda:waveCm.toFixed(2).replace(".",",")+" см"
    readonly property string where:scope.graph.focusClient?(scope.graph.nodes[scope.graph.focusClient]?.name||"Клиент"):
        scope.graph.meterTool?"Замер":"В 3 м от точки"
    function pause(){hold=!hold}
    NumberAnimation on clock {
        from:0;to:1;duration:2000000;loops:Animation.Infinite
        running:scope.visible;paused:scope.hold
    }
    Connections {
        target:Theme
        function onMotionChanged(){if(!Theme.motion)scope.hold=true}
    }
    readonly property real ca:Math.cos(yaw*degrees)
    readonly property real sa:Math.sin(yaw*degrees)
    readonly property real cp:Math.cos(pitch*degrees)
    readonly property real sp:Math.sin(pitch*degrees)
    readonly property real wide:view.w||1
    readonly property real deep:view.h||1
    readonly property real startX:view.left||0
    readonly property real startY:view.top||0
    readonly property real scaleXY:Math.min(width/wide,(height-100)/(deep*.74))*.93*mag
    function reset(){pitch=36;yaw=-19;mag=1}
    function project(x,y){
        const dx=(x-(field?.center.x||0)-startX-wide*.5)*scaleXY
        const dy=(y-(field?.center.y||0)-startY-deep*.5)*scaleXY
        return Qt.point(width/2+dx*ca-dy*sa,height*.5+sp*(dx*sa+dy*ca))
    }
    color:Theme.dark?"#080f20":"#f4f9fd"
    clip:true
    ShaderEffect {
        id:relief
        anchors.fill:parent
        visible:scope.ready
        objectName:"projectedWaves"
        mesh:Qt.size(246,246)
        property var lossMap:scope.field?.lossTexture||null
        property vector4d area:Qt.vector4d(scope.view.left||0,scope.view.top||0,scope.view.w||1,scope.view.h||1)
        property vector4d camera:Qt.vector4d(scope.ca,scope.sa,scope.cp,scope.sp)
        property vector4d frame:Qt.vector4d(width*.5,height*.5,scope.scaleXY,Math.min(46.,height*.079,scope.scaleXY*(scope.lens.spacing||45)*(scope.closeUp ? .017 : .66)))
        property vector4d carrier:Qt.vector4d(scope.lens.spacing||40,(scope.lens.frequency||0)*scope.clock,scope.lens.one||0,scope.lens.slope||0)
        property vector4d radio:Qt.vector4d(scope.view.rise||0,scope.radio.dbm??15,
            scope.radio.reflections&&scope.graph.showEchoes?1:0,Theme.dark?1:0)
        property real naturalScale:scope.closeUp?1:0
        vertexShader:"qrc:/art/relief.vert.qsb"
        fragmentShader:"qrc:/art/relief.frag.qsb"
    }
    Canvas {
        id:bounds
        visible:scope.ready
        anchors.fill:parent
        readonly property var parts:scope.graph.barriers.filter(w=>(w.storey||1)===scope.graph.radioStorey)
        readonly property var basis:[scope.startX,scope.startY,scope.yaw,scope.pitch,scope.scaleXY,scope.wide,scope.deep,scope.field?.center,Theme.dark,parts]
        onBasisChanged:requestPaint()
        onPaint:{
            const ctx=getContext("2d")
            ctx.clearRect(0,0,width,height)
            const c=scope.field?.center
            if(!c||!parts.length)return
            ctx.save()
            ctx.beginPath()
            for(let d of [[0,0],[1,0],[1,1],[0,1]]){
                const p=scope.project(c.x+scope.startX+scope.wide*d[0],c.y+scope.startY+scope.deep*d[1])
                if(d[0]||d[1])ctx.lineTo(p.x,p.y)
                else ctx.moveTo(p.x,p.y)
            }
            ctx.closePath();ctx.clip()
            // Schematic markers, not another RF layer.
            const rise=Math.min(24,3*Theme.unitsPerMetre*scope.cp*scope.scaleXY)
            for(let w of parts){
                const a=scope.project(w.x,w.y), b=scope.project(w.x2,w.y2)
                ctx.beginPath()
                ctx.moveTo(a.x,a.y)
                ctx.lineTo(a.x,a.y-rise)
                ctx.lineTo(b.x,b.y-rise)
                ctx.lineTo(b.x,b.y)
                ctx.closePath()
                ctx.fillStyle=Theme.dark?"#4857798f":"#4d47647a"
                ctx.fill()
                ctx.lineWidth=1.1
                ctx.strokeStyle=Theme.dark?"#aacee6":"#4f6788"
                ctx.stroke()
                ctx.beginPath();ctx.moveTo(a.x,a.y-rise);ctx.lineTo(b.x,b.y-rise)
                ctx.strokeStyle=Theme.dark?"#e0f6ff":"#27436c"
                ctx.lineWidth=2;ctx.stroke()
            }
            ctx.restore()
        }
    }
    Repeater {
        model:!scope.ready?[]:[scope.field?.center,scope.graph.focusPoint]
        delegate:Item {
            id:marker
            required property int index
            required property var modelData
            readonly property point pos:scope.project(modelData?.x||0,modelData?.y||0)
            x:pos.x;y:pos.y
            visible:!!modelData&&(index===0||scope.closeUp||scope.graph.focusClient!==0||scope.graph.meterTool)&&
                x>20&&x<scope.width-20&&y>123&&y<scope.height-75&&
                Math.abs(modelData.x-(scope.field?.center.x||0)-scope.startX-scope.wide*.5)<scope.wide*.47&&
                Math.abs(modelData.y-(scope.field?.center.y||0)-scope.startY-scope.deep*.5)<scope.deep*.47
            Rectangle {width:2;height:51;y:-52; x:-1;color:Theme.dark?"#e8ffff":"#083456"}
            Rectangle {width:13;height:13;x:-6.5;y:-6.5;radius:7;color:marker.index?"#fdb943":"#11ecc8";border.color:Theme.navy;border.width:2}
            Rectangle {
                height:25;width:name.width+19;x:-width*.5;y:-76;radius:5
                color:Theme.dark?"#0c182d":"white";border.color:Theme.dark?"#aadef6":"#28517d"
                Txt {id:name;anchors.centerIn:parent;small:true;strong:true;elide:Text.ElideRight
                    width:Math.min(133,implicitWidth)
                    text:marker.index?scope.where:(scope.radio.name||"Точка доступа")}
            }
        }
    }
    MouseArea {
        anchors.fill:parent
        hoverEnabled:true
        acceptedButtons:Qt.AllButtons
        cursorShape:pressed?Qt.ClosedHandCursor:Qt.OpenHandCursor
        property point down
        onPressed:e=>down=Qt.point(e.x,e.y)
        onPositionChanged:function(e){
            if(!pressed)return
            scope.yaw+=(e.x-down.x)*.38
            scope.pitch=Math.max(15,Math.min(85,scope.pitch+(e.y-down.y)*.28))
            down=Qt.point(e.x,e.y)
        }
        onWheel:e=>scope.mag=Math.max(.65,Math.min(3,scope.mag*Math.pow(1.13,(e.angleDelta.y||e.pixelDelta.y)/120)))
        onDoubleClicked:scope.reset()
    }
    Rectangle {
        width:parent.width;height:54;color:scope.color
        Row {
            anchors.left:parent.left;anchors.leftMargin:14;anchors.verticalCenter:parent.verticalCenter;spacing:9
            Glyph {symbol:"stack";ink:Theme.accent;size:20}
            Txt {strong:true;text:"Рельеф поля"}
            Txt {visible:scope.width>526;muted:true;text:(scope.lens.frequency||0)+" МГц"}
            Txt {visible:scope.width>700;muted:true;text:"·   "+(scope.radio.dbm??15)+" дБм"}
        }
        Row {
            anchors.verticalCenter:parent.verticalCenter;anchors.right:parent.right;anchors.rightMargin:12;spacing:4
            Btn {
                compact:true;objectName:"surfaceReflections";symbol:"arrows-merge"
                visible:!!scope.radio.reflections;active:scope.graph.showEchoes
                help:"Показать отражения. На приём и передачу пакетов это не влияет."
                onClicked:scope.graph.showEchoes=!scope.graph.showEchoes
            }
            Btn {compact:true;objectName:"surfacePause";symbol:scope.hold?"play":"pause";help:scope.hold?"Продолжить показ":"Остановить только рельеф";onClicked:scope.pause()}
            Btn {compact:true;objectName:"surfaceReset";symbol:"arrows-clockwise";help:"Начальный ракурс";onClicked:scope.reset()}
            Btn {compact:true;objectName:"surfaceClose";symbol:"x";help:"К схеме  ·  Esc";onClicked:scope.graph.relief=false}
        }
    }
    Txt {
        visible:!scope.ready;anchors.centerIn:parent;muted:true
        text:"Рассчитываем поле…"
    }
    Rectangle {
        width:parent.width;anchors.bottom:parent.bottom;height:scope.narrow?92:77;color:scope.color
        Btn {
            id:detailButton
            anchors.right:parent.right;anchors.rightMargin:14;anchors.verticalCenter:parent.verticalCenter
            objectName:"surfaceScale";compact:scope.narrow;symbol:scope.closeUp?"magnifying-glass-minus":"magnifying-glass-plus"
            text:scope.closeUp?"Общий вид":"Крупный план"
            active:scope.closeUp;outline:true
            help:scope.closeUp?"Вернуться к схеме с увеличенной длиной волны":"Посмотреть 10 длин волн около выбранного места. Чтобы сменить точку, выберите «Замер» на схеме."
            onClicked:{scope.reset();scope.graph.naturalScale=!scope.graph.naturalScale}
        }
        Column {
            anchors.left:parent.left;anchors.leftMargin:16;anchors.right:detailButton.left;anchors.rightMargin:10
            anchors.verticalCenter:parent.verticalCenter;spacing:5
            Txt {
                width:parent.width;wrapMode:Text.WordWrap;small:true;strong:true
                text:scope.closeUp?"Длина волны "+scope.lambda+"  ·  Ширина "+(scope.waveCm*10).toFixed(1).replace(".",",")+" см":
                    "Длина волны "+scope.lambda+"  ·  Шаг увеличен в 40 раз"
            }
            Txt {
                width:parent.width;small:true;muted:true;wrapMode:Text.WordWrap
                text:scope.closeUp?"Высота показывает относительную амплитуду на частоте канала.":
                    scope.narrow?"Высота условна. Вращайте мышью.":"Высота условна. Потяните мышью для поворота, колесо меняет масштаб."
            }
        }
    }
}
