import QtQuick
import QtQuick.Layouts
Column {
    id:root
    property string label:"IPv4"
    property alias value:address.text
    property bool network:false
    property var devices:visible?sim.devices.filter(d=>d.ip):[]
    width:parent.width;spacing:5
    Para {text:root.label;strong:true;small:true}
    RowLayout {
        width:parent.width;spacing:5
        Field {
            id:address;objectName:"endpoint"+root.label
            Layout.fillWidth:true;Layout.minimumWidth:90
            placeholderText:root.network?"Любой адрес":"192.168.1.10"
            help:root.network?"Для одного узла введите IPv4, для сети добавьте префикс, например /24. Допустима wildcard через пробел. Пустое поле совпадает с любым адресом.":"Введите IPv4 вручную или выберите устройство справа."
        }
        Choice {
            visible:count>0
            Layout.preferredWidth:Math.min(128,parent.width*.36)
            model:root.devices.map(d=>d.name)
            displayText:"С узла"
            help:"Подставить адрес устройства с текущей схемы"
            onActivated:if(root.devices[currentIndex])address.text=root.devices[currentIndex].ip
        }
    }
}
