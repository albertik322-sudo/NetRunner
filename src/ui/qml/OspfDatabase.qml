import QtQuick
import QtQuick.Layouts

Column {
    id:db
    required property var pane
    readonly property var live:pane.details
    readonly property var rows:(live.records||[]).filter(r=>type.currentIndex<=0||r.number===type.currentIndex)
    property string expanded:""
    property bool counters:false
    spacing:9
    RowLayout {
        width:parent.width
        Btn {compact:true;text:"Назад";symbol:"caret-left";onClicked:db.pane.page=0}
        Txt {strong:true;text:"LSDB    "+(db.live.total||0);Layout.fillWidth:true;horizontalAlignment:Text.AlignRight}
    }
    Para {small:true;text:"LSA описывают сеть. Сверьте номер версии одного объявления у соседей одной области. После обмена номера должны совпасть."}
    Btn {compact:true;objectName:"ospfCounters";symbol:db.counters?"caret-down":"caret-right";text:"Пакеты и расчёты SPF";onClicked:db.counters=!db.counters}
    Column {
        visible:db.counters;width:parent.width;spacing:4
        Repeater {
            model:["Hello","Database Description","LS Request","LS Update","LS Ack"]
            delegate:RowLayout {
                required property int index
                required property string modelData
                width:parent.width
                Txt {text:modelData;small:true;Layout.fillWidth:true}
                Txt {text:String(db.live.sent?.[index]||0);mono:true;small:true}
            }
        }
        Para {small:true;text:"Получено  "+(db.live.received||0)+"    ·    Повторов  "+(db.live.retries||0)+"\nРасчётов SPF  "+(db.live.spf||0)+"    ·    Последний  "+(db.live.lastSpf||0).toFixed(2)+" с"}
    }
    Choice {
        id:type;width:parent.width;objectName:"ospfFilter"
        model:["Все объявления","1   Маршрутизаторы","2   Общие сети","3   Другие области","4   Путь до ASBR","5   Внешние сети"]
        help:"Выберите тип LSA. Нажмите на запись ниже, чтобы сверить версию и контрольную сумму."
    }
    Para {visible:!db.rows.length;small:true;text:"Таких записей пока нет. Проверьте соседей и выбранную область."}
    Repeater {
        model:db.rows.length
        delegate:Column {
            id:row
            required property int index
            readonly property var entry:db.rows[index]||({})
            readonly property string key:[entry.area,entry.number,entry.id,entry.source].join("/")
            width:parent.width;spacing:3
            Rectangle {width:parent.width;height:1;color:Theme.edge}
            RowLayout {
                width:parent.width;spacing:4
                Btn {objectName:"ospfRecord"+row.index;compact:true;alignLeft:true;Layout.fillWidth:true;Layout.preferredWidth:135
                    symbol:db.expanded===row.key?"caret-down":"caret-right"
                    text:(row.entry.number||"")+"   "+(row.entry.type||"")
                    help:"Показать источник, номер версии и контрольную сумму"
                    onClicked:db.expanded=db.expanded===row.key?"":row.key}
                Txt {text:(row.entry.age||0)+" с";small:true;muted:true}
            }
            Para {text:"Область "+(row.entry.area||"0")+"   ·   "+(row.entry.source||"")+(row.entry.mine?"   ·   Этот узел":"");small:true}
            Para {text:row.entry.detail||"";small:true;muted:false}
            Para {visible:db.expanded===row.key;small:true;mono:true;define:false
                text:"ID    "+(row.entry.id||"")+"\nSEQ   "+(row.entry.sequence||"")+"    "+(row.entry.checksum||"")}
        }
    }
    Para {visible:db.live.total>96;small:true;text:"Здесь первые 96 записей. Весь список откроет команда show ip ospf database."}
}
