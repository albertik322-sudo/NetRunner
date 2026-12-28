import QtQuick
import QtQuick.Layouts

Column {
    id:db
    required property var pane
    readonly property var live:pane.details
    readonly property var rows:live.records||[]
    readonly property var types:[0,1,2,3,4,5,7]
    function openPage(index){
        expanded=""
        pane.databasePage=index
        pane.poll()
    }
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
        model:["Все объявления","1   Маршрутизаторы","2   Общие сети","3   Другие области","4   Путь до ASBR","5   Внешние сети","7   Внешние сети NSSA"]
        currentIndex:db.types.indexOf(db.pane.databaseType)
        onActivated:index=>{db.pane.databaseType=db.types[index];db.openPage(0)}
        help:"Выберите тип LSA. Нажмите на запись ниже, чтобы сверить версию и контрольную сумму."
    }
    Choice {
        width:parent.width;objectName:"ospfAreaFilter"
        visible:(db.live.areas?.length||0)>1||!!db.pane.databaseArea
        model:["Все области"].concat((db.live.areas||[]).map(a=>"Область "+a))
        currentIndex:(db.live.areas||[]).indexOf(db.pane.databaseArea)+1
        onActivated:index=>{db.pane.databaseArea=index?db.live.areas[index-1]:"";db.openPage(0)}
        help:"У пограничного маршрутизатора своя база для каждой области. Выберите область, чтобы сравнить её с соседом."
    }
    RowLayout {
        width:parent.width;visible:db.live.pages>1
        Btn {compact:true;symbol:"caret-left";enabled:db.pane.databasePage>0;onClicked:db.openPage(db.pane.databasePage-1);help:"Предыдущая страница"}
        Txt {small:true;Layout.fillWidth:true;horizontalAlignment:Text.AlignHCenter;text:(db.pane.databasePage+1)+" / "+(db.live.pages||1)+"   ·   LSA "+(db.live.matched||0)}
        Btn {compact:true;symbol:"caret-right";enabled:db.pane.databasePage+1<db.live.pages;onClicked:db.openPage(db.pane.databasePage+1);help:"Следующая страница"}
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
            Timer {id:showDetails;interval:45;onTriggered:if(db.expanded===row.key)db.pane.panel.app.revealGoal(row)}
            Rectangle {width:parent.width;height:1;color:Theme.edge}
            RowLayout {
                width:parent.width;spacing:4
                Btn {objectName:"ospfRecord"+row.index;compact:true;alignLeft:true;Layout.fillWidth:true;Layout.preferredWidth:135
                    symbol:db.expanded===row.key?"caret-down":"caret-right"
                    text:(row.entry.number||"")+"   "+(row.entry.type||"")
                    help:"Показать источник, номер версии и контрольную сумму"
                    onClicked:{
                        db.expanded=db.expanded===row.key?"":row.key
                        if(db.expanded)showDetails.restart()
                    }
                }
                Txt {text:(row.entry.age||0)+" с";small:true;muted:true}
            }
            Para {text:"Область "+(row.entry.area||"0")+"   ·   "+(row.entry.source||"")+(row.entry.mine?"   ·   Этот узел":"");small:true}
            Para {text:row.entry.detail||"";small:true;muted:false}
            Para {visible:db.expanded===row.key;small:true;mono:true;define:false
                text:"ID    "+(row.entry.id||"")+"\nSEQ   "+(row.entry.sequence||"")+"    "+(row.entry.checksum||"")}
        }
    }
}
