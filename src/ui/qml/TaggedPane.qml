import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    required property var panel
    readonly property var ports:panel.dataMap.ports||[]
    readonly property var physical:ports.filter(p=>!p.sub&&!p.loopback&&!p.gre)
    readonly property var target:physical[base.currentIndex]||({})
    readonly property var entries:ports.filter(p=>p.parent===target.name)
    readonly property string desired:panel.app.study.part==="dot1q"?String(panel.app.study.pointer.extra||""):""
    readonly property bool updating:entries.some(p=>p.name===target.name+"."+suffix.value)
    property bool advanced:false
    spacing:10
    function fill(item){
        tag.value=String(item.vlan||desired||"")
        suffix.value=item.name?item.name.split(".")[1]:tag.value
        ip.value=item.ip||""
        prefix.value=String(item.prefix||24)
        enabledPort.checked=item.up!==false
        advanced=suffix.value!==tag.value
    }
    function choose(){fill(entries.find(p=>String(p.vlan)===desired)||{})}
    function apply(){
        let settings={op:"dot1q",port:target.name,ip:ip.value,prefix:prefix.value,
            vlan:tag.value,suffix:advanced?suffix.value:tag.value,up:enabledPort.checked,bringUp:!target.up&&physicalUp.checked}
        if(sim.configure(panel.uid,settings)){
            panel.app.message("Настройки "+target.name+"."+settings.suffix+" сохранены")
            choose()
        }
    }
    Component.onCompleted:choose()
    RowLayout{
        width:parent.width
        Txt {text:"Подынтерфейсы 802.1Q";strong:true;Layout.fillWidth:true}
        Btn {compact:true;symbol:"caret-left";help:"Вернуться к портам";onClicked:panel.app.select(panel.uid,"config",pane.target.name)}
    }
    Para {text:"По одному кабелю могут идти разные VLAN. Для каждой укажите тег из транка и адрес своего шлюза."}
    Para {text:"Физический порт";strong:true;small:true}
    Choice {
        id:base;width:parent.width;objectName:"taggedBase"
        model:pane.physical.map(p=>p.name+"    "+(p.peer||"Свободен"))
        currentIndex:Math.max(0,pane.physical.findIndex(p=>p.name===panel.app.desiredPort))
        onActivated:{panel.app.desiredPort=pane.target.name;pane.choose()}
    }
    Check {id:physicalUp;visible:!pane.target.up;width:parent.width;text:"Включить "+(pane.target.name||"")+" при сохранении";checked:true}
    RowLayout {
        width:parent.width;spacing:9
        ConfigField {id:tag;label:"Тег VLAN";placeholder:"10";Layout.preferredWidth:89;onValueChanged:if(!pane.advanced)suffix.value=value}
        Txt {text:(pane.target.name||"")+"."+(suffix.value||"…");mono:true;Layout.fillWidth:true;elide:Text.ElideMiddle;Layout.alignment:Qt.AlignBottom;bottomPadding:9}
        Btn {symbol:"pencil-simple";active:pane.advanced;help:"Выбрать другой номер подынтерфейса";Layout.alignment:Qt.AlignBottom;onClicked:{pane.advanced=!pane.advanced;if(!pane.advanced)suffix.value=tag.value}}
    }
    ConfigField {id:suffix;visible:pane.advanced;label:"Номер подынтерфейса";hint:"Тег определяет VLAN в кадре. Номер помогает найти интерфейс в конфигурации."}
    RowLayout{
        width:parent.width;spacing:9
        ConfigField {id:ip;label:"IPv4 шлюза";placeholder:"10.1.0.1";Layout.fillWidth:true}
        ConfigField {id:prefix;label:"Префикс";value:"24";Layout.preferredWidth:77}
    }
    Check {id:enabledPort;text:"Включить подынтерфейс";checked:true}
    Btn {primary:true;objectName:"saveSub";text:pane.updating?"Сохранить изменения":"Добавить подынтерфейс";symbol:pane.updating?"check":"plus";width:parent.width;onClicked:pane.apply()}
    Rule {}
    RowLayout{
        width:parent.width
        Txt {text:"На порту   "+pane.entries.length;muted:true;Layout.fillWidth:true}
        Btn {compact:true;visible:pane.updating;text:"Ещё один";symbol:"plus";onClicked:{pane.fill({});tag.value="";suffix.value=""}}
    }
    Repeater {
        model:pane.entries
        delegate:RowLayout {
            required property var modelData
            width:parent.width
            Column {
                Layout.fillWidth:true;spacing:3
                Txt {width:parent.width;wrapMode:Text.Wrap;text:modelData.name+"   ·   VLAN "+modelData.vlan;strong:true}
                Txt {width:parent.width;wrapMode:Text.Wrap;text:(modelData.ip?modelData.ip+"/"+modelData.prefix:"Без адреса")+"   ·   "+Theme.port(modelData.state);small:true;muted:true}
            }
            Btn {symbol:"pencil-simple";compact:true;help:"Изменить "+modelData.name;onClicked:{pane.fill(modelData);panel.app.revealInspector()}}
        }
    }
}
