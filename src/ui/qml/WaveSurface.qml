pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import NetRunner.Room 1.0

Rectangle {
    id:scope
    objectName:"waveSurface"
    required property var graph
    // Do not retain an item from the 2D Repeater. It may be destroyed
    // while switching between multiple radios and a single micro patch.
    readonly property alias field:detailField
    RadioField {id:detailField;graph:scope.graph;radio:scope.graph.sources[0]||({})}
    readonly property var view:field?.view || ({})
    readonly property var radio:field?.radio || ({})
    readonly property var lens:field?.lens || ({})
    readonly property real degrees:Math.PI/180
    readonly property bool narrow:width<595
    readonly property bool small:width<465
    readonly property bool closeUp:graph.naturalScale
    readonly property bool ready:closeUp?!!field?.ready&&view.relief===true&&view.natural===true:
        !room.graphicsError&&room.radios.length>0&&room.loaded===room.radios.length
    readonly property real waveCm:29979.2458/Math.max(1,closeUp?(lens.frequency||1):(room.reading.frequency||1))
    readonly property string lambda:format(waveCm,2)+" см"
    readonly property int floorNumber:floorOverride||graph.radioStorey
    property int floorOverride:0
    property int selected:graph.meterTool?graph.meterId:0
    property real pitch:41
    property real yaw:-22
    property real mag:1
    property point pan:Qt.point(0,0)
    property bool hold:!Theme.motion
    property real clock
    property bool section:false
    property bool pulse:false
    property real pulseStart:0
    property real pulseOffset:0
    // The last return may arrive well after the direct front has left
    // the plan. Keep a paused cursor stable even if the new AP is closer.
    readonly property real range:Math.max(room.pulseRange,pulse&&hold?pulseOffset+.000001:0)
    onHoldChanged:{
        if(!pulse||!hold)return
        const at=travel
        pulseStart=clock;pulseOffset=at
    }
    readonly property real pulseSpeed:range/Math.max(6,Math.min(16,range/5.99584916))
    // Subtract before compensating for wrap. At an exact seek, adding 1
    // first can round to just below a whole cycle and jump by 2000 seconds.
    readonly property real elapsed:clock>=pulseStart?clock-pulseStart:clock+(1-pulseStart)
    readonly property real travel:pulse?(elapsed*2000*pulseSpeed+pulseOffset)%range:-1
    function sendPulse(){
        pulse=!pulse
        pulseStart=clock;pulseOffset=0
        if(pulse&&!Theme.motion){pulseOffset=range*.3;hold=true}
    }
    function seek(distance){
        hold=true
        pulseStart=clock;pulseOffset=Math.max(0,Math.min(range-.000001,distance))
    }
    property bool showPaths:graph.meterTool
    property int pathKey:-1
    property bool fresnel:false
    readonly property var focusedRay:showPaths&&pathKey>=0?
        (reading.arrivals||[]).find(ray=>ray.key===pathKey):null
    function observe(action){
        if(!closeUp&&reading.id>0&&sim.lesson.wavePractice===true)
            sim.observeWave(action,reading.id,place.x,place.y,heightM,floorNumber,horizontalEchoes)
    }
    function releaseRay(){
        pathKey=-1
        fresnel=false
    }
    function focusRay(key){
        fresnel=false
        if(key>0&&key<9&&!graph.showEchoes)graph.showEchoes=true
        pathKey=key
    }
    function stopAt(metres){
        if(!pulse)pulse=true
        hold=true
        pulseStart=clock
        pulseOffset=Math.max(0,metres)
        observe("pulse")
    }
    function response(){return room.spectrum()}
    function retarget(){
        // The Fresnel cross-section follows the receiver between samples.
        // A numbered reflection, on the other hand, may no longer exist.
        if(fresnel&&showPaths)return
        releaseRay()
    }
    onSelectedChanged:retarget()
    onShowPathsChanged:if(!showPaths){releaseRay();routes.close()}
    onPlaceChanged:retarget()
    onHeightMChanged:retarget()
    onHorizontalEchoesChanged:retarget()
    onCloseUpChanged:if(closeUp)routes.close()
    property bool horizontalEchoes:false
    property bool solid:false
    property bool pinned:false
    property point sample:Qt.point(0,0)
    property real heightM:1.5
    property string probeName:""
    readonly property point place:{
        if(pinned)return sample
        const p=graph.focusPoint,b=room.bounds
        if(floorNumber===graph.radioStorey||!b.width||
           (p.x>=b.x&&p.x<=b.x+b.width&&p.y>=b.y&&p.y<=b.y+b.height))return p
        return Qt.point(b.x+b.width*.5,b.y+b.height*.5)
    }
    readonly property var reading:room.reading
    readonly property var choices:room.radios
    readonly property bool crowded:!selected&&choices.length>8
    readonly property var floors:{
        const levels=new Set([graph.radioStorey])
        for(let n of graph.points)levels.add(n.storey||1)
        for(let w of graph.barriers)levels.add(w.storey||1)
        return Array.from(levels).sort((a,b)=>a-b)
    }
    readonly property var devices:{
        const controls=graph.radioMap()
        return graph.points.map(d=>{
            const v=controls[d.id]?Object.assign({},d,controls[d.id]):d
            return {id:v.id,type:v.type,name:v.name,x:v.x,y:v.y,power:!!v.power,storey:v.storey||1,
                wireless:!!v.wireless,band:v.band,channel:v.channel,rfWidth:v.rfWidth,dbm:v.dbm,
                measured:!!v.measured,reflections:!!v.reflections,streams:v.streams,load:v.load,wifi6:v.wifi6}
        })
    }
    function format(value,digits){return Number(value||0).toFixed(digits).replace(".",",")}
    function level(db){return format(db,1)+"\u00a0дБм"}
    function pause(){hold=!hold}
    function demonstrate(id,mode){
        if(closeUp)detail()
        selected=id
        section=mode==="section"
        showPaths=false
        if(pulse)sendPulse()
        if(mode==="pulse")sendPulse()
    }
    onReadyChanged:if(ready&&pulse&&!hold){pulseStart=clock;pulseOffset=0}
    function reset(){pitch=41;yaw=-22;mag=1;pan=Qt.point(0,0)}
    function highlight(id){selected=selected===id?0:id}
    function moveFloor(level){
        floorOverride=level
        pinned=false;probeName="";showPaths=false
        reset()
    }
    function position(p,name){
        sample=p;probeName=name||"";pinned=true;showPaths=true
    }
    function detail(){
        if(!closeUp){
            graph.patchPoint=place
            graph.patchStorey=floorNumber
            graph.patchHeight=heightM
            graph.patchBounces=horizontalEchoes
            graph.patchSource=reading.id||radio.id||0
        }
        graph.naturalScale=!closeUp
        reset()
    }
    color:Theme.desk
    clip:true
    NumberAnimation on clock {
        from:0;to:1;duration:2000000;loops:Animation.Infinite
        running:scope.visible;paused:scope.hold
    }
    Connections {
        target:Theme
        function onMotionChanged(){if(!Theme.motion)scope.hold=true}
    }
    Rectangle {
        id:top
        anchors.left:parent.left;anchors.right:parent.right
        height:50;color:Theme.paper
        Rectangle {width:parent.width;height:1;anchors.bottom:parent.bottom;color:Theme.edge}
        RowLayout {
            anchors.fill:parent;anchors.leftMargin:scope.small?5:12;anchors.rightMargin:anchors.leftMargin
            spacing:scope.small?2:6
            Glyph {visible:scope.width>715||scope.closeUp;symbol:"stack";ink:Theme.accent;size:20}
            Txt {
                strong:true;text:scope.closeUp?"Крупный план":"Помещение · 3D"
                visible:scope.width>715||scope.closeUp
                elide:Text.ElideRight;Layout.maximumWidth:Math.max(48,scope.width-210)
            }
            Choice {
                id:apSelect
                objectName:"surfaceSource"
                visible:!scope.closeUp
                Layout.preferredHeight:31
                Layout.preferredWidth:Math.min(186,Math.max(84,scope.width-340))
                Layout.minimumWidth:48
                listWidth:Math.min(260,scope.width-15)
                model:[scope.choices.length>1?"Все точки ("+scope.choices.length+")":"Все точки"].concat(
                    scope.choices.map(e=>e.name+" · "+e.frequency+" МГц"+(scope.floors.length>1?" · эт. "+e.storey:"")))
                currentIndex:scope.choices.findIndex(e=>e.id===scope.selected)+1
                displayText:scope.selected&&currentIndex>0?currentText:scope.choices.length===1?
                    scope.choices[0].name+" · "+scope.choices[0].frequency+" МГц":scope.small?"Все AP":currentText
                onActivated:i=>scope.selected=i>0?scope.choices[i-1].id:0
                help:"В общей сцене у каждой точки свой цвет. Выберите одну, чтобы отдельно увидеть её волны и пути сигнала."
            }
            Choice {
                visible:!scope.closeUp&&scope.floors.length>1&&!scope.narrow
                objectName:"surfaceFloor"
                model:scope.floors.map(f=>f+" этаж")
                currentIndex:scope.floors.indexOf(scope.floorNumber)
                Layout.preferredWidth:90;Layout.preferredHeight:31
                onActivated:i=>scope.moveFloor(scope.floors[i])
                help:"Показать оборудование и стены этажа. Сигнал с других этажей проходит через перекрытия."
            }
            Txt {
                visible:scope.closeUp&&scope.width>470
                muted:true;text:(scope.radio.name||"")+" · "+(scope.lens.frequency||0)+" МГц"
                elide:Text.ElideRight; Layout.fillWidth:true
            }
            Item {Layout.fillWidth:true}
            Btn {
                objectName:"surfacePulse";compact:true;symbol:"pulse";active:scope.pulse
                visible:!scope.closeUp
                text:scope.width>=834?"Импульс":""
                help:"Выпустить короткий импульс от каждой видимой точки. Пауза и ползунок помогут рассмотреть отскок. Время в наносекундах."
                onClicked:{scope.sendPulse();if(scope.pulse)scope.observe("pulse")}
            }
            Btn {
                objectName:"surfaceSlice";compact:true;symbol:"stack";active:scope.section
                visible:!scope.closeUp;text:scope.narrow?"":"Срез"
                help:"Показать только один горизонтальный срез на высоте приёмника. Передвиньте ползунок внизу, чтобы изменить высоту."
                onClicked:scope.section=!scope.section
            }
            Btn {
                compact:true;objectName:"surfaceReflections";symbol:"arrows-merge"
                visible:scope.closeUp?!!scope.radio.reflections:scope.choices.some(e=>e.reflects)
                active:scope.graph.showEchoes
                help:"Янтарным показаны отражения. Скрытие отражённых волн меняет только рисунок и пути лучей."
                onClicked:{
                    if(scope.pathKey>0&&scope.pathKey<9)scope.releaseRay()
                    scope.graph.showEchoes=!scope.graph.showEchoes
                }
            }
            Btn {
                id:settings
                objectName:"surfaceOptions";symbol:"sliders-horizontal";compact:true
                visible:!scope.closeUp;active:options.opened;help:"Высота, этаж, стены и отражения от пола и потолка"
                onClicked:{routes.close();options.open()}
            }
            Btn {compact:true;objectName:"surfacePause";symbol:scope.hold?"play":"pause";help:scope.hold?"Продолжить показ":"Остановить только рельеф";onClicked:scope.pause()}
            Btn {compact:true;objectName:"surfaceReset";symbol:"arrows-clockwise";help:"Начальный ракурс";onClicked:scope.reset()}
            Btn {compact:true;objectName:"surfaceClose";symbol:"x";help:"К схеме  ·  Esc";onClicked:scope.graph.relief=false}
        }
    }
    Item {
        id:stage
        anchors.top:top.bottom;anchors.bottom:footer.top;anchors.left:parent.left;anchors.right:parent.right
        anchors.rightMargin:routes.visible&&scope.width>=740?routes.width+14:0
        clip:true
        RoomView {
            id:room
            objectName:"roomView"
            anchors.fill:parent
            sampleCount:4
            visible:!scope.closeUp
            layout:({devices:scope.devices,walls:scope.graph.barriers,storey:scope.floorNumber,bounces:scope.horizontalEchoes})
            presentation:({selected:scope.selected,dark:Theme.dark,section:scope.section,paths:scope.showPaths,
                            echoes:scope.graph.showEchoes,solid:scope.solid,
                            pathKey:scope.pathKey,fresnel:scope.fresnel})
            orbit:Qt.vector3d(scope.yaw,scope.pitch,scope.mag)
            pan:scope.pan
            probe:Qt.vector3d(scope.place.x,scope.place.y,scope.heightM)
            seconds:scope.clock*2000
            pulseMetres:scope.travel
            onLayoutChanged:{
                // A changed wall or AP can reorder the strongest reflections.
                scope.retarget()
                if(scope.selected&&!radios.some(a=>a.id===scope.selected))scope.selected=0
            }
        }
        Loader {
            anchors.fill:parent
            active:scope.closeUp&&scope.ready&&!!scope.field?.lossTexture
            sourceComponent:ShaderEffect {
            objectName:"projectedWaves"
            mesh:Qt.size(246,246)
            property var lossMap:scope.field?.lossTexture||null
            property vector4d area:Qt.vector4d(scope.view.left||0,scope.view.top||0,scope.view.w||1,scope.view.h||1)
            property vector4d camera:Qt.vector4d(Math.cos(scope.yaw*scope.degrees),Math.sin(scope.yaw*scope.degrees),
                Math.cos(scope.pitch*scope.degrees),Math.sin(scope.pitch*scope.degrees))
            readonly property real fit:Math.min(width/(scope.view.w||1),height/((scope.view.h||1)*.84))*.91*scope.mag
            property vector4d frame:Qt.vector4d(width*.5+scope.pan.x,height*.5+scope.pan.y,fit,
                Math.min(46.,height*.09,fit*(scope.lens.spacing||45)*.017))
            property vector4d carrier:Qt.vector4d(scope.lens.spacing||40,(scope.lens.frequency||0)*scope.clock,scope.lens.one||0,scope.lens.slope||0)
            property vector4d radio:Qt.vector4d(scope.view.rise||0,scope.radio.dbm??15,
                scope.radio.reflections&&scope.graph.showEchoes?1:0,Theme.dark?1:0)
            property real naturalScale:1
            vertexShader:"qrc:/art/relief.vert.qsb"
            fragmentShader:"qrc:/art/relief.frag.qsb"
            }
        }
        MouseArea {
            id:interaction
            objectName:"roomOrbit"
            anchors.fill:parent
            hoverEnabled:true
            acceptedButtons:Qt.AllButtons
            preventStealing:true
            cursorShape:pressed?Qt.ClosedHandCursor:hoverTarget.id?Qt.PointingHandCursor:Qt.OpenHandCursor
            property point down
            property point origin
            property bool moved:false
            property var hoverTarget:({})
            onPressed:e=>{origin=down=Qt.point(e.x,e.y);moved=false;hoverTarget=({})}
            onExited:hoverTarget=({})
            onPositionChanged:function(e){
                if(!pressed){
                    hoverTarget=scope.closeUp?({}):room.hit(Qt.point(e.x,e.y))
                    return
                }
                if(!moved&&Math.hypot(e.x-origin.x,e.y-origin.y)<3)return
                moved=true
                const dx=e.x-down.x,dy=e.y-down.y
                if((e.buttons&(Qt.RightButton|Qt.MiddleButton))||(e.modifiers&Qt.ShiftModifier))
                    scope.pan=Qt.point(scope.pan.x+dx,scope.pan.y+dy)
                else{
                    scope.yaw+=dx*.38
                    scope.pitch=Math.max(15,Math.min(87,scope.pitch+dy*.28))
                }
                down=Qt.point(e.x,e.y)
            }
            onClicked:function(e){
                if(moved||scope.closeUp||e.button!==Qt.LeftButton)return
                const here=Qt.point(e.x,e.y),node=room.hit(here)
                if(node.radio){scope.highlight(node.id);return}
                if(node.id){scope.position(node.at,node.name);return}
                const p=room.onFloor(here),b=room.bounds
                if(p.x>=b.x&&p.x<=b.x+b.width&&p.y>=b.y&&p.y<=b.y+b.height)scope.position(p,"")
            }
            onWheel:function(e){
                const m=Math.max(.48,Math.min(9,scope.mag*Math.pow(1.13,(e.angleDelta.y||e.pixelDelta.y)/120)))
                const ratio=m/scope.mag
                scope.pan=Qt.point((e.x-width*.5)*(1-ratio)+scope.pan.x*ratio,(e.y-height*.5)*(1-ratio)+scope.pan.y*ratio)
                scope.mag=m
                e.accepted=true
            }
            onDoubleClicked:e=>{scope.reset();e.accepted=true}
        }
        Repeater {
            model:!scope.closeUp&&room.markers.length<=14?room.markers:[]
            delegate:Rectangle {
                id:tag
                required property var modelData
                objectName:"sourceLabel"+modelData.id
                property bool primary:scope.selected===modelData.id
                x:Math.round(modelData.at.x-width*.5)
                y:Math.round(modelData.at.y-height-5)
                height:22;width:label.implicitWidth+27
                radius:5;color:Theme.paper
                border.color:primary?modelData.ink:Theme.edge
                opacity:scope.selected&&!primary ? .56 : 1
                Rectangle {x:7;y:7;width:8;height:8;radius:4;color:tag.modelData.ink}
                Txt {
                    id:label;small:true;strong:true;x:19;height:parent.height
                    readonly property real freq:scope.choices.find(e=>e.id===tag.modelData.id)?.frequency||0
                    text:tag.modelData.name.slice(0,14)+(scope.narrow||scope.choices.length>5?"":freq>5900?"  ·  6 ГГц":freq>4000?"  ·  5 ГГц":"  ·  2,4 ГГц")
                }
                MouseArea {anchors.fill:parent;cursorShape:Qt.PointingHandCursor;onClicked:scope.highlight(tag.modelData.id)}
            }
        }
        Rectangle {
            visible:!scope.closeUp&&scope.showPaths&&!!scope.reading.id
            width:12;height:12;radius:6;color:Theme.paper;border.width:3;border.color:Theme.action
            x:room.pin.x-width/2;y:room.pin.y-height/2
        }
        Loader {
            anchors.fill:parent
            active:!scope.closeUp&&scope.pulse&&!!scope.focusedRay&&!scope.fresnel
            sourceComponent:Item {
                id:beacon
                objectName:"travellingPulse"
                readonly property var knots:room.track
                readonly property real t:scope.travel
                readonly property int leg:{
                    for(let i=1;i<knots.length;++i)if(t<=knots[i].metres+.0001)return i
                    return 0
                }
                readonly property var a:knots[leg-1]
                readonly property var b:knots[leg]
                readonly property real blend:leg?Math.max(0,Math.min(1,(t-a.metres)/Math.max(.000001,b.metres-a.metres))):0
                readonly property bool stopped:leg>0&&scope.hold&&Math.abs(t-b.metres)<.0001
                readonly property point pos:leg?Qt.point(a.at.x+(b.at.x-a.at.x)*blend,a.at.y+(b.at.y-a.at.y)*blend):Qt.point(-50,-50)
                visible:leg>0&&pos.x>=0&&pos.x<=width&&pos.y>=0&&pos.y<=height
                Rectangle {
                    x:beacon.pos.x-width/2;y:beacon.pos.y-height/2
                    width:beacon.stopped?22:14;height:width;radius:width/2
                    color:"#4214273b";border.color:Theme.dark?"#faffcf":"#143049";border.width:1
                    Rectangle {
                        anchors.centerIn:parent;width:9;height:9;radius:4.5
                        color:"#ffffff";border.width:2;border.color:routes.colorFor(scope.focusedRay)
                    }
                }
                Rectangle {
                    visible:beacon.stopped&&!interaction.pressed&&!interaction.hoverTarget.id
                    radius:4;color:"#ed14273b"
                    width:Math.min(beacon.width-8,arrival.implicitWidth+16);height:24
                    x:Math.max(4,Math.min(beacon.width-width-4,beacon.pos.x-width/2))
                    y:beacon.pos.y<height+21?beacon.pos.y+15:beacon.pos.y-height-15
                    Txt {
                        id:arrival
                        anchors.centerIn:parent;small:true;strong:true;color:"white"
                        width:parent.width-12;horizontalAlignment:Text.AlignHCenter;elide:Text.ElideRight
                        text:beacon.stopped?beacon.b.name+"  ·  "+scope.format(beacon.t/.299792458,2)+" нс":""
                    }
                }
            }
        }
        Rectangle {
            visible:!scope.closeUp&&!interaction.pressed&&!!interaction.hoverTarget.id
            x:Math.max(4,Math.min(parent.width-width-4,interaction.mouseX+12))
            y:Math.max(4,Math.min(parent.height-height-4,interaction.mouseY-44))
            radius:5;height:30;width:Math.min(parent.width-8,tip.implicitWidth+18)
            color:"#ee142b40"
            Txt {
                id:tip;anchors.fill:parent;anchors.margins:5;horizontalAlignment:Text.AlignHCenter;color:"white";small:true
                elide:Text.ElideRight
                text:(interaction.hoverTarget.name||"")+"  ·  "+(interaction.hoverTarget.radio?
                    scope.selected===interaction.hoverTarget.id?"Вернуть все точки":"Выделить точку":"Измерить сигнал")
            }
        }
        Column {
            anchors.left:parent.left;anchors.leftMargin:15;anchors.bottom:parent.bottom;anchors.bottomMargin:12;spacing:4
            visible:!scope.closeUp&&room.pixelsPerMetre>0
            readonly property real unit:Math.pow(10,Math.floor(Math.log10(104/Math.max(.0001,room.pixelsPerMetre))))
            readonly property real distance:unit*room.pixelsPerMetre<16?unit*5:unit*room.pixelsPerMetre<41?unit*2:unit
            Txt {
                small:true;strong:true;text:parent.distance<1?Math.round(parent.distance*100)+" см":parent.distance+" м"
                style:Text.Outline;styleColor:Theme.desk
            }
            Item {
                width:parent.distance*room.pixelsPerMetre;height:6
                Rectangle {width:parent.width;height:1;anchors.bottom:parent.bottom;color:Theme.sub}
                Rectangle {height:6;width:1;color:Theme.sub}
                Rectangle {height:6;width:1;anchors.right:parent.right;color:Theme.sub}
            }
        }
        Rectangle {
            visible:!scope.ready||room.failed>0
            x:Math.max(4,(parent.width-width)/2);y:10
            width:Math.min(parent.width-8,waiting.implicitWidth+22);height:30;radius:6
            color:Theme.paper;border.color:Theme.edge
            Txt {
                id:waiting;small:true;anchors.centerIn:parent
                text:room.graphicsError?"3D недоступно на этом видеоадаптере":room.failed?
                    "Не удалось рассчитать часть поля":scope.closeUp?"Рассчитываем крупный план…":
                    "Рассчитываем поле  ·  "+room.loaded+" / "+room.radios.length
            }
        }
    }
    Rectangle {
        id:footer
        anchors.left:parent.left;anchors.right:parent.right;anchors.bottom:parent.bottom
        height:scope.closeUp?73:(scope.section||scope.pulse?110:74)
        color:Theme.paper
        Rectangle {width:parent.width;height:1;color:Theme.edge}
        ColumnLayout {
            anchors.fill:parent;anchors.leftMargin:12;anchors.rightMargin:12;anchors.topMargin:6;anchors.bottomMargin:7
            spacing:2
            RowLayout {
                visible:scope.pulse&&!scope.closeUp
                spacing:9
                Btn {
                    objectName:"pulseRestart";compact:true;symbol:"arrows-clockwise";help:"Начать отсчёт заново"
                    onClicked:{scope.pulseStart=scope.clock;scope.pulseOffset=0;scope.hold=false}
                }
                Txt {text:"Импульс";visible:!scope.narrow;small:true;strong:true}
                Slider {
                    id:timeLine;objectName:"surfaceTimeline";Layout.fillWidth:true
                    from:0;to:scope.range;value:Math.max(0,scope.travel);implicitHeight:29
                    Accessible.name:"Пройденное расстояние в метрах"
                    onMoved:scope.seek(value)
                    background:Rectangle {
                        x:timeLine.leftPadding;y:timeLine.height*.5-2;width:timeLine.availableWidth;height:4;radius:2;color:Theme.edge
                        Rectangle {width:parent.width*timeLine.visualPosition;height:4;radius:2;color:Theme.accent}
                    }
                    handle:Rectangle {
                        x:timeLine.leftPadding+timeLine.visualPosition*(timeLine.availableWidth-width);y:(timeLine.height-height)/2
                        width:16;height:16;radius:8;color:Theme.paper;border.width:timeLine.pressed?5:3;border.color:Theme.accent
                    }
                }
                Txt {
                    text:scope.format(scope.travel/.299792458,1)+" нс   ·   "+scope.format(scope.travel,1)+" м"
                    mono:true;small:true;strong:true;horizontalAlignment:Text.AlignRight;Layout.preferredWidth:scope.small?149:178
                }
            }
            RowLayout {
                visible:scope.section&&!scope.closeUp&&!scope.pulse
                spacing:10
                Txt {text:"Высота";small:true;strong:true}
                HeightSlide {Layout.fillWidth:true}
                Txt {text:scope.format(scope.heightM,1)+" м";mono:true;small:true;strong:true}
            }
            RowLayout {
                spacing:8
                ColumnLayout {
                    spacing:4;Layout.fillWidth:true;Layout.minimumWidth:30;Layout.preferredWidth:390
                    RowLayout {
                        spacing:6;Layout.fillWidth:true
                        Rectangle {
                            visible:!scope.closeUp
                            implicitWidth:9;implicitHeight:9;radius:5;color:scope.reading.ink||Theme.accent
                        }
                        Txt {
                            id:readingLabel
                            strong:true;small:scope.narrow
                            Layout.fillWidth:true;Layout.preferredWidth:1;elide:Text.ElideRight
                            readonly property string measurement:scope.showPaths&&!scope.closeUp?
                                "   "+scope.level(scope.reading.level)+(scope.small?"":"   ·   "+scope.format(scope.reading.distance,1)+" м"):""
                            text:scope.closeUp?"Длина волны "+scope.lambda+"  ·  10 длин волн":
                                scope.showPaths?readingFont.elidedText(scope.reading.name||"Точка",Qt.ElideMiddle,
                                    Math.max(0,width-readingFont.advanceWidth(measurement)-2))+measurement:
                                scope.pulse?"Импульс   ·   Время замедлено":
                                scope.section?"Срез на высоте "+scope.format(scope.heightM,1)+" м":
                                scope.crowded?"Общий вид   ·   Шаг волн ×40":
                                scope.narrow?"Объём · волны ×40":"Объёмное поле   ·   Шаг волн увеличен в 40 раз"
                            FontMetrics {id:readingFont;font:readingLabel.font}
                        }
                    }
                    Txt {
                        Layout.fillWidth:true;elide:Text.ElideRight;small:true;muted:true
                        text:scope.closeUp?"Высота показывает относительную амплитуду на частоте канала.":
                            scope.fresnel?"Первая зона Френеля   ·   Радиус "+scope.format(scope.reading.fresnelRadius,2)+" м":
                            scope.focusedRay?scope.focusedRay.name+"   ·   "+scope.format(scope.focusedRay.time,1)+" нс   ·   "+scope.level(scope.focusedRay.dbm):
                            scope.showPaths?(scope.probeName?scope.probeName+"   ·   ":"")+
                                "Стен на пути "+(scope.reading.hits||0)+"   ·   Отражений "+(scope.reading.echoes||0)+
                                (scope.width>=740?"   ·   Замер на "+scope.format(scope.heightM,1)+" м":""):
                            scope.crowded?"Выберите одну точку, чтобы увидеть её поле подробнее.":
                            scope.pulse?(scope.narrow?"Янтарные дуги — отражения":"Янтарные дуги — отражения. Передвиньте ползунок, чтобы остановить фронт."):
                            scope.width<780?"Нажмите на пол для замера":"Нажмите на пол для замера. Поворот мышью, масштаб колесом."
                    }
                }
                Btn {
                    visible:!scope.closeUp&&scope.showPaths&&scope.pathKey>=0&&!routes.visible
                    objectName:"clearRoomPath";compact:true;symbol:"x";text:scope.narrow?"":"Все лучи"
                    help:"Вернуться ко всем путям сигнала";onClicked:scope.releaseRay()
                }
                Btn {
                    objectName:"surfacePaths";visible:!scope.closeUp;symbol:"path";compact:scope.narrow
                    text:scope.narrow?"":"Пути";active:scope.showPaths
                    help:"Показать прямой луч, отражения и огибание кромки до выбранной точки. Раскрыть мощность и задержку каждого пути."
                    onClicked:{
                        scope.showPaths=true
                        routes.open()
                        if(scope.reading.echoes)scope.observe("paths")
                    }
                }
                Btn {
                    objectName:"surfaceScale";compact:scope.narrow;symbol:scope.closeUp?"magnifying-glass-minus":"magnifying-glass-plus"
                    text:scope.small?(scope.closeUp?"3D":""):(scope.closeUp?"Общий вид":"Крупный план")
                    active:scope.closeUp;outline:true;enabled:scope.closeUp||!!scope.reading.id
                    help:scope.closeUp?"Вернуться в помещение":"Рассмотреть 10 настоящих длин волн в месте замера. При нескольких точках используется самая сильная или выбранная вручную."
                    onClicked:scope.detail()
                }
            }
        }
    }
    component HeightSlide: Slider {
        id:heightControl
        objectName:"surfaceHeight"
        from:.1;to:2.9;stepSize:.1;snapMode:Slider.SnapAlways;value:scope.heightM
        live:true;implicitHeight:29
        Accessible.name:"Высота замера над полом, м"
        onMoved:{
            scope.heightM=Math.round(value*10)/10
            if(scope.section&&!scope.pulse)scope.observe("slice")
        }
        background:Rectangle {
            x:heightControl.leftPadding;y:heightControl.height*.5-2;width:heightControl.availableWidth;height:4;radius:2;color:Theme.edge
            Rectangle {width:parent.width*heightControl.visualPosition;height:4;radius:2;color:Theme.accent}
            Rectangle {x:Math.round(parent.width/2);y:-2;width:1;height:8;color:Theme.sub}
        }
        handle:Rectangle {
            x:heightControl.leftPadding+heightControl.visualPosition*(heightControl.availableWidth-width);y:(heightControl.height-height)/2
            width:16;height:16;radius:8;color:Theme.paper;border.width:heightControl.pressed?5:3;border.color:Theme.accent
        }
    }
    Popup {
        id:options;objectName:"roomSettings"
        x:Math.max(4,parent.width-width-10);y:top.height+4
        width:Math.min(328,scope.width-8);height:Math.min(settingsBody.implicitHeight+26,scope.height-y-4)
        padding:12;focus:true
        background:Rectangle {radius:7;color:Theme.paper;border.color:Theme.edge}
        contentItem:Flickable {
            contentHeight:settingsBody.implicitHeight;clip:true;boundsBehavior:Flickable.StopAtBounds
            ColumnLayout {
                id:settingsBody
                width:parent.width;spacing:9
                RowLayout {
                    Txt {strong:true;text:"Параметры 3D";Layout.fillWidth:true}
                    Btn {compact:true;symbol:"x";onClicked:options.close();help:"Закрыть"}
                }
                Choice {
                    visible:scope.floors.length>1&&scope.narrow;Layout.fillWidth:true
                    model:scope.floors.map(f=>f+" этаж");currentIndex:scope.floors.indexOf(scope.floorNumber)
                    onActivated:i=>scope.moveFloor(scope.floors[i])
                }
                RowLayout {
                    Txt {small:true;text:"Высота замера";Layout.fillWidth:true}
                    Txt {mono:true;strong:true;small:true;text:scope.format(scope.heightM,1)+" м"}
                }
                HeightSlide {Layout.fillWidth:true}
                Btn {
                    Layout.fillWidth:true;alignLeft:true;objectName:"roomSolid"
                    text:"Непрозрачные стены";symbol:"wall";active:scope.solid
                    onClicked:scope.solid=!scope.solid
                    help:"Меняет вид стен. На расчёт прохождения сигнала прозрачность не влияет."
                }
                Btn {
                    Layout.fillWidth:true;alignLeft:true;objectName:"roomBounces"
                    text:"Отражения от пола и потолка";symbol:"stack";active:scope.horizontalEchoes
                    onClicked:scope.horizontalEchoes=!scope.horizontalEchoes
                    help:"Учесть отражения от плит, в том числе пути с двумя отскоками. Этот расчёт действует внутри 3D-сцены."
                }
                Txt {
                    small:true;muted:true;Layout.fillWidth:true;wrapMode:Text.WordWrap
                    text:"Высота этажа 3 м. Антенны на высоте 1,5 м. Дополнительный расчёт предполагает бетонную плиту 203 мм. Работа сети не меняется."
                }
                Rectangle {Layout.fillWidth:true;implicitHeight:1;color:Theme.edge}
                Txt {
                    small:true;muted:true;Layout.fillWidth:true;wrapMode:Text.WordWrap
                    text:"Вращайте левой кнопкой. Перемещайте правой. Для приближения прокрутите колесо. Двойной щелчок вернёт исходный ракурс."
                }
            }
        }
    }
    SignalRoutes {
        id:routes
        surface:scope
        limit:footer.y
    }
}
