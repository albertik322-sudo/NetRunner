import QtQuick
import QtQuick.Layouts
Column {
    id:editor
    required property var app
    readonly property var spec:app.info
    readonly property var samples:reference.checked?sim.specimens:sim.materials
    readonly property var preset:samples[choose.currentIndex]||({})
    spacing:11
    function fill(){
        a.text=String(preset.db24??0);b.text=String(preset.db5??0);c.text=String(preset.db6??0)
        rough.text=String(preset.rough??0)
    }
    function initial(){
        return Math.max(0,samples.findIndex(s=>s.material===spec.material&&
            (!reference.checked||s.specimen===(spec.specimen||1))))
    }
    Para {text:"Длина  "+(Math.hypot(spec.x-spec.x2,spec.y-spec.y2)/10).toFixed(1)+" м";muted:false;strong:true}
    Para {text:"За середину можно переместить стену. За край — изменить длину и угол."}
    Choice {
        id:storey;width:parent.width;objectName:"wallStorey"
        model:editor.app.board.storeyNames;currentIndex:(editor.spec.storey||1)-1
        help:"Стена действует только на своём этаже. При переходе на другой этаж луч пересекает бетонную плиту."
    }
    Check {
        id:reference;objectName:"referenceWall";width:parent.width
        text:"Учитывать образец и угол";checked:!!editor.spec.specimen
        help:"Для образцов потери зависят от частоты канала и угла падения. Снимите флажок для ручной настройки."
        onClicked:{choose.currentIndex=editor.initial();editor.fill()}
    }
    Choice {
        id:choose;width:parent.width;objectName:"wallMaterial"
        model:editor.samples.map(m=>m.title);currentIndex:editor.initial()
        onActivated:editor.fill()
    }
    Column {
        visible:reference.checked;width:parent.width;spacing:7
        RowLayout{
            width:parent.width
            Txt {text:"МГц";muted:true;small:true;Layout.fillWidth:true}
            Txt {text:"Проход";muted:true;small:true;Layout.preferredWidth:77;horizontalAlignment:Text.AlignRight}
            Txt {text:"Отражение";muted:true;small:true;Layout.preferredWidth:88;horizontalAlignment:Text.AlignRight}
        }
        Rule {}
        Repeater {
            model:editor.preset.reference||[]
            delegate:RowLayout {
                required property var modelData
                width:parent.width
                Txt {text:modelData.frequency;mono:true;Layout.fillWidth:true}
                Txt {text:modelData.loss.toFixed(1).replace(".",",")+" дБ";mono:true;Layout.preferredWidth:77;color:Theme.device("ap");horizontalAlignment:Text.AlignRight}
                Txt {text:Math.abs(modelData.reflection).toFixed(1).replace(".",",")+" дБ";mono:true;Layout.preferredWidth:88;color:Theme.amber;horizontalAlignment:Text.AlignRight}
            }
        }
        Rule {}
        Para {small:true;text:"Потери при прямом падении на гладкую поверхность. Чем больше число, тем слабее этот луч."}
        Para {
            small:true
            text:editor.preset.material==="metal"?"Сплошной металл. Потери на проход ограничены 80 дБ. Отражение рассчитано по проводимости.":
                editor.preset.material==="concrete"?"Бетон первой смеси NIST. Для 2,4 ГГц взята оценка между 2 и 3 ГГц. Отражение рассчитано по МСЭ.":
                "Образец из опыта Magis Networks. Между частотами используется интерполяция. Выше 7 ГГц берётся последняя точка графика."
        }
    }
    RowLayout{
        visible:!reference.checked;width:parent.width;spacing:12
        ColumnLayout {
            Layout.fillWidth:true
            Txt {text:"2,4 ГГц  ·  дБ";small:true;muted:true}
            Field {id:a;text:String(editor.spec.db24||0);Layout.fillWidth:true;Layout.preferredWidth:92}
        }
        ColumnLayout {
            Layout.fillWidth:true
            Txt {text:"5 ГГц  ·  дБ";small:true;muted:true}
            Field {id:b;text:String(editor.spec.db5||0);Layout.fillWidth:true;Layout.preferredWidth:92}
        }
        ColumnLayout {
            Layout.fillWidth:true
            Txt {text:"6 ГГц  ·  дБ";small:true;muted:true}
            Field {id:c;text:String(editor.spec.db6||0);Layout.fillWidth:true;Layout.preferredWidth:92}
        }
    }
    RowLayout{
        width:parent.width
        Para {text:"Неровность, мм";strong:true;small:true;Layout.fillWidth:true}
        Field {id:rough;objectName:"wallRough";text:String(editor.spec.rough??0);Layout.preferredWidth:80;help:"Среднеквадратичная высота неровностей. Чем она больше, тем слабее зеркальное отражение."}
    }
    Para {visible:!reference.checked;small:true;text:"В ручном режиме потери задаются для одного пересечения стены. Для своей комнаты подставьте результаты замеров."}
    Btn {primary:true;objectName:"wallApply";symbol:"check";text:"Применить";width:parent.width;onClicked:{
        let wall=Object.assign({},editor.spec,{material:editor.preset.material,specimen:editor.preset.specimen||0,db24:a.text,db5:b.text,db6:c.text,rough:Number(rough.text.replace(",","."))})
        wall.storey=storey.currentIndex+1
        if(sim.wall(wall)>0)app.message("Потери сигнала пересчитаны")
    }}
    Rule {}
    Btn {text:"Измерить сигнал";symbol:"gauge";outline:true;width:parent.width;enabled:app.board.radios.length>0;onClicked:app.board.startMeter()}
    Btn {text:"Добавить преграду";symbol:"line-segments";outline:true;width:parent.width;onClicked:app.board.startWall(choose.currentIndex)}
    Btn {text:"Удалить преграду";symbol:"trash";danger:true;sound:"";onClicked:app.remove()}
}
