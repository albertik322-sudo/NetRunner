import QtQuick

Btn {
    id:bar
    objectName:"mapScale"
    required property var graph
    readonly property int cells:Math.max(2,Math.floor(82/Math.max(1,graph.cellPixels)))
    readonly property real span:cells*graph.cellPixels
    readonly property string caption:graph.grid?"1 клетка = "+graph.cellLabel:"Масштаб"
    readonly property string total:Theme.distanceLabel(cells*graph.cellUnits/Theme.unitsPerMetre)
    readonly property string origin:graph.nodes[graph.rangeOrigin]?.name||"точки доступа"
    compact:true
    width:Math.max(134,Math.ceil(span+totalText.implicitWidth+22))
    active:graph.showDistances&&!!graph.rangeOrigin
    help:caption+". "+(graph.rangeOrigin?(active?"Скрыть":"Показать")+" круги расстояния от "+origin+
         ". Пунктир показывает расстояние по прямой. Для проверки связи выберите «Замер».":"Деления совпадают с шагом сетки.")
    onClicked:if(graph.rangeOrigin)graph.showDistances=!graph.showDistances
    Txt {
        anchors.horizontalCenter:parent.horizontalCenter
        y:bar.down?2:1;height:14
        text:bar.caption;color:bar.fg;small:true;strong:true
    }
    Item {
        x:Math.round((parent.width-width)/2);y:bar.down?17:16
        width:bar.span+6+totalText.implicitWidth;height:13
        Rectangle {y:9;width:bar.span+1;height:1;color:bar.fg}
        Repeater {
            model:bar.cells+1
            delegate:Rectangle {
                required property int index
                x:Math.round(index*bar.graph.cellPixels);y:9-height
                width:1;height:index===0||index===bar.cells?7:4;color:bar.fg
            }
        }
        Txt {id:totalText;x:bar.span+6;height:13;font.pixelSize:11;strong:true;text:bar.total;color:bar.fg}
    }
}
