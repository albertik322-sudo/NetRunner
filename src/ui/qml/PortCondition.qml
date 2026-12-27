import QtQuick
import QtQuick.Layouts
Column {
    id:root
    required property string label
    width:parent.width;spacing:5
    property alias op:condition.currentIndex
    property alias first:low.text
    property alias last:high.text
    function fill(rule,key){
        op=Number(rule[key+"Op"]||0)
        first=op?String(rule[key]??""):""
        last=op===4?String(rule[key+"End"]??""):""
    }
    Para {text:root.label;strong:true;small:true}
    RowLayout {
        width:parent.width;spacing:5
        Choice {id:condition;model:["Любой","Равен","Больше","Меньше","От и до","Не равен"];Layout.preferredWidth:106;Layout.fillWidth:!currentIndex}
        Field {id:low;visible:root.op>0;Layout.fillWidth:true;Layout.preferredWidth:64;placeholderText:"80";help:"От 0 до 65535"}
        Field {id:high;visible:root.op===4;Layout.fillWidth:true;Layout.preferredWidth:64;placeholderText:"443";help:"Конец диапазона включительно"}
    }
}
