import QtQuick
import QtQuick.Layouts

Column {
    id:areaForm
    required property var pane
    width:parent.width;spacing:8
    // Freeze the selector while editing. A Hello refresh may replace
    // the list of interfaces without changing their area assignments.
    property var choices:[]
    readonly property string areaId:choices[areaChoice.currentIndex]||""
    readonly property var ports:areaForm.pane.lines.filter(l=>String(l.area)===areaId)
    readonly property bool border:ports.length>0&&areaForm.pane.lines.some(l=>String(l.area)==="0")
    function loadArea(){
        const current=(areaForm.pane.process.stubs||{})[areaId]
        stub.checked=current!==undefined
        exitCost.value=String(current??1)
    }
    function applyArea(){
        const next=Object.assign({},areaForm.pane.process.stubs||{})
        if(stub.checked)next[areaId]=Number(exitCost.value.trim())
        else delete next[areaId]
        areaForm.pane.save({scope:"process",stubs:next})
    }
    Component.onCompleted:{
        choices=areaForm.pane.areaIds.slice()
        areaChoice.currentIndex=0
        loadArea()
    }
    RowLayout {
        width:parent.width
        Btn {help:"Вернуться к портам";compact:true;symbol:"arrow-left";onClicked:areaForm.pane.open(2)}
        Choice {
            id:areaChoice;objectName:"o6AreaChoice";Layout.fillWidth:true
            model:areaForm.choices.map(n=>"Область "+n)
            Accessible.name:"Область OSPFv3"
            help:"Настройка действует на всех портах области. Магистральная область 0 всегда обычная."
            onActivated:areaForm.loadArea()
        }
    }
    Check {
        id:stub;objectName:"o6Stub";text:"Тупиковая область";width:parent.width
        help:"В режиме Stub внешние сети используют общий выход ::/0. Включите этот режим на всех маршрутизаторах области, иначе соседство прервётся."
    }
    ConfigField {
        id:exitCost;visible:stub.checked&&areaForm.border;label:"Стоимость выхода"
        hint:"От 1 до 16777214. К стоимости ::/0 сосед добавит свой путь до этого маршрутизатора."
    }
    readonly property bool validCost:/^[0-9]+$/.test(exitCost.value.trim())&&Number(exitCost.value)>=1&&Number(exitCost.value)<16777215
    Para {
        visible:exitCost.visible&&!areaForm.validCost;small:true
        text:"Введите целое число от 1 до 16 777 214.";color:Theme.amber
    }
    Btn {
        objectName:"o6ApplyArea";text:"Применить";primary:true;width:parent.width
        enabled:!!areaForm.areaId&&(!exitCost.visible||areaForm.validCost)
        onClicked:areaForm.applyArea()
    }
    Para {
        small:true
        text:stub.checked?"Для выхода к внешним сетям используется ::/0. Выберите этот режим на всех маршрутизаторах области "+areaForm.areaId+", иначе соседство прервётся.":
            "В обычной области маршрутизаторы получают отдельные объявления о внешних сетях."
    }
    Para {
        small:true
        text:areaForm.ports.length?"Порты   "+areaForm.ports.map(l=>l.port).join(", "):"В этой области пока нет портов."
    }
}
