import QtQuick
import QtQuick.Layouts

Column {
    id:rules
    required property var pane
    readonly property var cfg:pane.setup
    spacing:9
    function fill(){
        limit.value=String(cfg.paths||4)
        scaleFactor.value=String(cfg.variance||1)
        role.currentIndex=cfg.role||0
        minimum.checked=!!cfg.minimum
        minutes.value=String(cfg.activeMinutes??3)
    }
    function save(){
        if(pane.panel.apply("eigrp",{action:"policy",paths:limit.value,variance:scaleFactor.value,
               role:role.currentIndex,minimum:minimum.checked,activeMinutes:minutes.value})){
            pane.page=2
            pane.poll()
        }
    }
    Component.onCompleted:fill()
    RowLayout {
        width:parent.width
        Btn {compact:true;text:"Назад";symbol:"caret-left";onClicked:rules.pane.page=0}
        Txt {text:"EIGRP    AS "+(rules.cfg.process||"");strong:true;Layout.fillWidth:true;horizontalAlignment:Text.AlignRight}
    }
    Para {strong:true;muted:false;text:"Выбор путей"}
    RowLayout {
        width:parent.width;spacing:9
        ConfigField {id:limit;Layout.fillWidth:true;label:"Макс. путей";hint:"Сколько путей держать в таблице для одной сети. От 1 до 16."}
        ConfigField {id:scaleFactor;Layout.fillWidth:true;label:"Variance";hint:"Множитель от 1 до 128. При 1 трафик делится только между равными путями."}
    }
    Para {small:true;text:Number(limit.value)===1?"Работает один путь с самой низкой метрикой.":
        Number(scaleFactor.value)>1?"Если лучший путь стоит 100, второй должен стоить меньше "+(100*Number(scaleFactor.value))+". При этом RD соседа должна быть ниже FD.":
        "При равной стоимости между путями делятся пары адресов. Одна пара идёт по одному пути."}
    Check {id:minimum;objectName:"eiMin";width:parent.width;text:"Дорогие пути в резерве"
        help:"Трафик идёт только по лучшим путям. Более дорогие допустимые пути останутся в таблице."}
    Rectangle {width:parent.width;height:1;color:Theme.edge}
    Para {strong:true;muted:false;text:"Роль маршрутизатора"}
    Choice {id:role;objectName:"eiStub";width:parent.width
        model:["Обычный","Филиал · stub","Только приём"]
        help:"Весь процесс EIGRP на этом устройстве. После смены роли соседства установятся заново."}
    Para {small:true;text:role.currentIndex===0?"Может передавать выученные пути другим соседям.":
        role.currentIndex===1?"Объявляет только свои подключённые сети. Соседи не ищут через филиал обходные пути.":
        "Принимает пути, но ничего не объявляет. Позаботьтесь об обратном маршруте."}
    ConfigField {id:minutes;label:"Ожидание DUAL, мин";hint:"Через половину срока маршрутизатор проверит, продолжается ли поиск. Обычно 3 минуты. Ноль отключает проверку SIA."}
    Para {visible:minutes.value==="0";small:true;color:Theme.amber;text:"При потере ответа поиск может остаться незавершённым."}
    Btn {primary:true;objectName:"eiPolicyApply";symbol:"check";text:"Применить и открыть DUAL";width:parent.width;onClicked:rules.save()}
}
