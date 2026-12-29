pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id:sheet
    objectName:"roomRoutes"
    required property var surface
    required property real limit
    readonly property var sample:surface.reading
    readonly property var paths:sample.arrivals||[]
    readonly property var ray:surface.focusedRay
    property int page:0
    readonly property bool dark:Theme.dark
    // Keep the receiver live beside the panel while surveying the room.
    // On a narrow viewport an outside tap dismisses the overlay.
    closePolicy:surface.width>=740?Popup.CloseOnEscape:Popup.CloseOnEscape|Popup.CloseOnPressOutside
    function colorFor(path){
        if(!path||path.key===0)return dark?"#76f0ff":"#00627a"
        if(path.key>=9)return Theme.green
        if(path.via.some(v=>v.slab))return dark?"#efaaf7":"#913779"
        return Theme.amber
    }
    function choose(index){
        page=index
        if(page===2){
            surface.pathKey=0
            surface.fresnel=true
        }else surface.releaseRay()
        scroll.contentY=0
    }
    function inspect(key,keyboard=false){
        surface.focusRay(key===surface.pathKey?-1:key)
        if(keyboard&&surface.pathKey===-1)return
        scroll.contentY=0
        if(keyboard)Qt.callLater(function(){
            if(!sheet.visible||!sheet.ray||sheet.page!==0)return
            const target=stops.itemAt(0)||endPoint
            target.forceActiveFocus(Qt.TabFocusReason)
            sheet.reveal(target)
        })
    }
    function reveal(control){
        const top=control.mapToItem(body,0,0).y
        if(top<scroll.contentY)scroll.contentY=top
        else if(top+control.height>scroll.contentY+scroll.height)
            scroll.contentY=Math.max(0,top+control.height-scroll.height)
    }
    onAboutToShow:{
        page=surface.fresnel?2:0
        scroll.contentY=0
    }
    x:Math.max(4,surface.width-width-8)
    width:Math.max(1,Math.min(362,surface.width-8))
    height:Math.min(header.implicitHeight+body.implicitHeight+36,Math.max(1,limit-62))
    y:Math.max(4,limit-height-6)
    padding:12;focus:true
    background:Rectangle {radius:7;color:Theme.paper;border.color:Theme.edge}
    contentItem:ColumnLayout {
        spacing:8
        ColumnLayout {
            id:header
            spacing:6;Layout.fillWidth:true
            RowLayout {
                spacing:6
                Txt {strong:true;Layout.fillWidth:true;text:"Пути сигнала";elide:Text.ElideRight}
                Btn {
                    objectName:"hideRoomPaths";text:"Скрыть лучи";compact:true
                    onClicked:{sheet.surface.showPaths=false;sheet.close()}
                }
                Btn {objectName:"closeRoomPaths";compact:true;symbol:"x";onClicked:sheet.close();help:"Закрыть панель и оставить лучи на схеме"}
            }
            RowLayout {
                Rectangle {implicitWidth:8;implicitHeight:8;radius:4;color:sheet.sample.ink||Theme.accent}
                Txt {
                    strong:true;small:true;Layout.fillWidth:true;elide:Text.ElideRight
                    text:(sheet.sample.name||"")+"  ·  "+(sheet.sample.frequency||0)+" МГц  ·  "+sheet.surface.format(sheet.surface.heightM,1)+" м"
                }
                Txt {
                    text:sheet.page===1&&sheet.sample.pointLevel!==undefined?
                        "в точке "+sheet.surface.level(sheet.sample.pointLevel):sheet.surface.level(sheet.sample.level)
                    mono:true;strong:true
                }
            }
            SectionTabs {
                prefix:"routePage";Layout.fillWidth:true
                names:["Лучи","Канал","Зона Френеля"]
                hints:["Порядок и время прихода сигнала","Как отражения влияют на разные частоты","Объём вокруг прямого пути в масштабе комнаты"]
                activeIndex:sheet.page
                onPicked:i=>sheet.choose(i)
            }
        }
        Flickable {
            id:scroll
            Layout.fillWidth:true;Layout.fillHeight:true
            Layout.minimumHeight:1
            contentHeight:body.implicitHeight;contentWidth:width
            boundsBehavior:Flickable.StopAtBounds;clip:true
            ScrollBar.vertical:ScrollBar {
                policy:scroll.contentHeight>scroll.height+1?ScrollBar.AlwaysOn:ScrollBar.AlwaysOff
            }
            ColumnLayout {
                id:body
                width:Math.max(1,scroll.width-7);spacing:7
                ColumnLayout {
                    visible:sheet.page===0;Layout.fillWidth:true;spacing:6
                    ArrivalPlot {
                        Layout.fillWidth:true;Layout.preferredHeight:91
                        routes:sheet
                    }
                    RowLayout {
                        Layout.fillWidth:true;visible:!!sheet.ray
                        Txt {
                            strong:true;small:true;Layout.fillWidth:true;elide:Text.ElideRight
                            color:sheet.colorFor(sheet.ray)
                            text:sheet.ray?.name||""
                        }
                        Btn {
                            objectName:"allRoomRays";compact:true;outline:true;text:"Все лучи"
                            help:"Вернуть общий вид";onClicked:sheet.surface.releaseRay()
                        }
                    }
                    Txt {
                        visible:!!sheet.ray
                        Layout.fillWidth:true;small:true;muted:true;wrapMode:Text.WordWrap
                        text:sheet.surface.format(sheet.ray?.distance,2)+" м  ·  "+sheet.surface.format(sheet.ray?.time,2)+" нс от отправки  ·  "+sheet.surface.level(sheet.ray?.dbm)
                    }
                    RowLayout {
                        visible:!!sheet.ray;spacing:4
                        Repeater {
                            id:stops
                            model:sheet.ray?.via||[]
                            delegate:Btn {
                                required property int index
                                required property var modelData
                                Layout.fillWidth:true;compact:true;outline:true;objectName:"viaStop"+index
                                text:sheet.ray?.key>=9?"Край":"Отскок "+(index+1)
                                onClicked:sheet.surface.stopAt(modelData.distance)
                                help:modelData.name+"  ·  "+sheet.surface.format(modelData.time,2)+" нс от отправки. Остановить импульс здесь."
                            }
                        }
                        Btn {
                            id:endPoint
                            objectName:"rayEnd";compact:true;primary:true;Layout.fillWidth:true
                            text:"Приём";onClicked:if(sheet.ray)sheet.surface.stopAt(sheet.ray.distance)
                            help:"Остановить импульс в момент прихода этого луча к приёмнику"
                        }
                    }
                    Txt {
                        Layout.fillWidth:true;small:true;muted:true;wrapMode:Text.WordWrap
                        text:sheet.ray?"Нажмите на этап, чтобы остановить импульс.":"Выберите луч на графике или в списке. Задержка отсчитана от прямого сигнала."
                    }
                    Repeater {
                        model:sheet.visible&&sheet.page===0?sheet.paths:[]
                        delegate:AbstractButton {
                            id:entry
                            required property int index
                            required property var modelData
                            objectName:"pickPath"+index
                            readonly property bool active:sheet.surface.pathKey===modelData.key
                            readonly property string delay:modelData.key===0?"0 нс":"+"+sheet.surface.format(modelData.delay,1)+" нс"
                            hoverEnabled:true
                            focusPolicy:Qt.StrongFocus
                            onVisualFocusChanged:if(visualFocus)sheet.reveal(entry)
                            onClicked:sheet.inspect(modelData.key,visualFocus)
                            Accessible.name:modelData.name+" "+delay+" "+sheet.surface.level(modelData.dbm)
                            onHoveredChanged:Theme.explainHover(entry,modelData.name+"  ·  "+sheet.surface.format(modelData.distance,2)+" м. Нажмите, чтобы выделить этот путь.")
                            Layout.fillWidth:true;implicitHeight:31
                            background:Rectangle {
                                radius:4;color:entry.active?Theme.tint:entry.hovered?Theme.hover:Theme.paper
                                border.width:entry.visualFocus?2:0;border.color:Theme.accent
                            }
                            contentItem:RowLayout {
                                spacing:5
                                Rectangle {implicitWidth:3;implicitHeight:entry.active?22:14;radius:1.5;color:sheet.colorFor(entry.modelData)}
                                Txt {
                                    Layout.fillWidth:true;Layout.minimumWidth:25
                                    strong:entry.active;small:true;elide:Text.ElideRight
                                    text:entry.modelData.name
                                }
                                Txt {small:true;mono:true;muted:true;text:entry.delay}
                                Txt {
                                    small:true;mono:true;strong:true;Layout.preferredWidth:76
                                    horizontalAlignment:Text.AlignRight;text:sheet.surface.level(entry.modelData.dbm)
                                }
                            }
                        }
                    }
                    Txt {
                        visible:!sheet.sample.echoes
                        small:true;muted:true;Layout.fillWidth:true;wrapMode:Text.WordWrap
                        text:sheet.sample.reflects?"До выбранной точки нет отражённых лучей.":"Отражения отключены в настройках точки доступа."
                    }
                    Txt {
                        Layout.fillWidth:true;small:true;muted:true;wrapMode:Text.WordWrap
                        text:"Прямой путь "+sheet.surface.format(sheet.sample.distance,1)+" м. Потери в преградах "+sheet.surface.format(sheet.sample.loss,1)+" дБ."
                    }
                    Repeater {
                        model:sheet.visible&&sheet.page===0?sheet.sample.crossings||[]:[]
                        delegate:Txt {
                            required property var modelData
                            small:true;Layout.fillWidth:true;wrapMode:Text.WordWrap
                            text:modelData.name+"   ·   "+sheet.surface.format(modelData.angle,0)+"°   ·   −"+sheet.surface.format(modelData.loss,1)+" дБ"
                        }
                    }
                    Txt {
                        Layout.fillWidth:true;wrapMode:Text.WordWrap;small:true;muted:true
                        text:"В общем виде видны до трёх сильнейших отражений и один путь вокруг края. Уровень вверху учитывает все рассчитанные пути."
                    }
                }
                Loader {
                    Layout.fillWidth:true;active:sheet.visible&&sheet.page===1
                    visible:active
                    sourceComponent:ChannelPlot {
                        dataSet:sheet.sample.id?sheet.surface.response():({})
                    }
                }
                Txt {
                    visible:sheet.page===1&&!!sheet.sample.id;small:true;muted:true
                    Layout.fillWidth:true;wrapMode:Text.WordWrap
                    text:"Внизу комнаты показан сглаженный уровень рядом с приёмником. Здесь — расчёт в самой точке."
                }
                ColumnLayout {
                    visible:sheet.page===2;Layout.fillWidth:true;spacing:9
                    Loader {
                        Layout.fillWidth:true
                        active:sheet.visible&&sheet.page===2&&!!sheet.sample.fresnelRadius
                        visible:active
                        sourceComponent:FresnelPlot {sample:sheet.sample}
                    }
                    Txt {
                        small:true;Layout.fillWidth:true;wrapMode:Text.WordWrap
                        text:sheet.sample.fresnelRadius?"Вокруг прямого луча нужен просвет. Зелёная оболочка в комнате показывает первую зону Френеля в её настоящем масштабе.":"Переместите замер подальше от антенны."
                    }
                    Txt {
                        visible:!!sheet.sample.fresnelRadius
                        Layout.fillWidth:true;strong:true;small:true;wrapMode:Text.WordWrap
                        text:sheet.sample.obstructions?.length?"Янтарные точки — преграды внутри зоны":"Стены не пересекают зону"
                        color:sheet.sample.obstructions?.length?Theme.amber:Theme.green
                    }
                    Repeater {
                        model:sheet.visible&&sheet.page===2?sheet.sample.obstructions||[]:[]
                        delegate:Txt {
                            required property var modelData
                            small:true;Layout.fillWidth:true;wrapMode:Text.WordWrap
                            text:modelData.name+(sheet.surface.floors.length>1?" · эт. "+modelData.storey:"")+(modelData.crossed?"  ·  на прямом пути":"  ·  задевает только зону")
                        }
                    }
                    Txt {
                        small:true;muted:true;Layout.fillWidth:true;wrapMode:Text.WordWrap
                        text:"Нажмите на другое место в комнате. Чем длиннее путь и ниже частота, тем шире зона в середине."
                    }
                    Txt {
                        small:true;muted:true;Layout.fillWidth:true;wrapMode:Text.WordWrap
                        text:"На разрезе расстояние до луча показано вверх. Учитываем среднюю плоскость стен без толщины, пола и потолка. Пересечение само по себе не добавляет потерь."
                    }
                }
                Rule {visible:sheet.page===0&&sheet.surface.choices.length>1;Layout.fillWidth:true;implicitHeight:1}
                Repeater {
                    model:sheet.visible&&sheet.page===0&&sheet.surface.choices.length>1?sheet.surface.choices:[]
                    delegate:RowLayout {
                        id:source
                        required property var modelData
                        Rectangle {implicitWidth:8;implicitHeight:8;radius:4;color:source.modelData.ink}
                        Txt {Layout.fillWidth:true;small:true;elide:Text.ElideRight;text:source.modelData.name+" · "+source.modelData.frequency+" МГц"}
                        Txt {small:true;mono:true;text:sheet.surface.level(source.modelData.level)}
                    }
                }
            }
        }
    }
}
