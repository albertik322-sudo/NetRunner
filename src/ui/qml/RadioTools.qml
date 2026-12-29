import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Rectangle {
    id:tools
    required property var graph
    readonly property bool narrow:graph.width<(graph.canProject?784:730)
    readonly property bool tiny:graph.width<600
    readonly property bool wall:graph.wallTool
    readonly property bool meter:graph.meterTool
    width:actions.width+12;height:42;radius:5;color:Theme.paper;border.color:Theme.edge
    Row {
        id:actions;anchors.centerIn:parent;spacing:3
        Btn {helpArt:"wifi";visible:!tools.wall;text:tools.tiny?"":"Волны";symbol:"broadcast";objectName:"fieldWaves";active:!tools.graph.heatMap&&!tools.graph.airPage&&!tools.graph.pulseActive;compact:true;help:"Гребни волн замедлены и раздвинуты в 40 раз. Расстояния сверяйте по линейке. Чтобы увидеть, когда придёт отражение, выберите «Замер» → «Пути» → «Показать импульс».";onClicked:{tools.graph.pulseActive=false;tools.graph.airPage=false;tools.graph.heatMap=false}}
        Btn {
            visible:!tools.wall;objectName:"fieldPlan";symbol:"map-pin-line";compact:true
            text:tools.graph.width>=700?"План":""
            active:tools.graph.planMode
            help:active?"Выйти из плана и вернуть прежний масштаб и положение схемы":
                "План помещения. Вписать стены и устройства в окно и уменьшить значки. Размер клетки указан на линейке."
            onClicked:tools.graph.togglePlan()
        }
        Btn {
            visible:tools.graph.canProject;objectName:"fieldRelief";symbol:"stack";compact:true
            text:tools.graph.width>724?"Рельеф":tools.graph.width>452?"3D":""
            help:"Открыть помещение в 3D. Увидите все точки доступа, стены, прямые и отражённые волны. Нажмите на пол, чтобы измерить сигнал."
            onClicked:tools.graph.relief=true
        }
        Btn {helpArt:"heatmap";visible:!tools.wall;text:tools.tiny?"":"Уровень";symbol:"cell-signal-full";objectName:"fieldHeat";active:graph.heatMap;compact:true;help:"Карта запаса связи с учётом помех и ответа клиента";onClicked:{graph.airPage=false;graph.heatMap=true}}
        Btn {helpArt:"interference";visible:!tools.wall;text:graph.width<410?"":"Эфир";symbol:"pulse";objectName:"openAir";active:graph.airPage;compact:true;help:"Проверить мощность, помехи и ответ клиента на разных каналах";onClicked:graph.airPage?graph.page(0):graph.openAir()}
        Btn {visible:!tools.wall&&!graph.heatMap&&graph.width>365;text:tools.narrow?"":"Отражения";symbol:"arrows-merge";active:graph.showEchoes;compact:true;objectName:"echoToggle";help:"Показать отражённые фронты янтарным цветом. На расчёт эта кнопка не влияет.";onClicked:graph.showEchoes=!graph.showEchoes}
        Rectangle {visible:!tools.wall;width:1;height:22;color:Theme.edge;y:4}
        Btn {helpArt:"walls";visible:!tools.wall;text:graph.width<660?"":"Преграда";symbol:"line-segments";compact:true;objectName:"startWall";onClicked:graph.startWall(graph.materialIndex);help:"Нарисовать стену, перегородку или стекло"}
        Btn {helpArt:"meter";visible:!tools.wall;text:tools.narrow&&graph.width<530?"":"Замер";symbol:"gauge";active:tools.meter;compact:true;objectName:"startMeter";onClicked:tools.meter?graph.app.cancelTool():graph.startMeter();help:"Посмотреть сигнал и помехи в любой точке схемы"}
        Txt {visible:tools.wall;anchors.verticalCenter:parent.verticalCenter;leftPadding:7;text:tools.narrow?"Стена":"Протяните преграду мышью";font.pixelSize:13;strong:true}
        Choice {
            visible:tools.wall;model:graph.partitions.map(m=>m.specimen?m.title:m.title+"  ·  "+m.db24+" / "+m.db5+" / "+m.db6+" дБ")
            currentIndex:graph.materialIndex;onActivated:graph.materialIndex=currentIndex;width:Math.max(146,Math.min(224,graph.width-149));height:30
        }
        Btn {visible:tools.meter;symbol:"push-pin";compact:true;active:graph.locked;help:graph.locked?"Открепить замер":"Закрепить измеритель";onClicked:graph.locked=!graph.locked}
        Btn {symbol:"x";compact:true;help:tools.meter||tools.wall?"Завершить инструмент  ·  Esc":"Скрыть покрытие";onClicked:{
            if(tools.meter||tools.wall){graph.app.cancelTool();return}
            graph.showCoverage=false;graph.suppressCoverage=true
        }}
    }
}
