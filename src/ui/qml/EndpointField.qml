import QtQuick
Item {
    id:root
    property string label:"IPv4"
    property alias value:address.text
    property bool network:false
    property var devices:visible?sim.devices.filter(d=>d.ip):[]
    // Keep an IPv4 and its wildcard together on narrow ACL forms.
    readonly property bool pickerAbove:network&&picker.visible&&width<390
    readonly property real headerHeight:Math.max(caption.implicitHeight,pickerAbove?picker.height:0)
    width:parent.width;implicitHeight:address.y+address.implicitHeight
    Para {
        id:caption;y:(root.headerHeight-implicitHeight)/2
        width:Math.max(1,root.width-(root.pickerAbove?picker.width+5:0))
        text:root.label;strong:true;small:true
    }
    Field {
        id:address;objectName:"endpoint"+root.label;Accessible.name:root.label
        y:root.headerHeight+5
        width:Math.max(1,root.width-(picker.visible&&!root.pickerAbove?picker.width+5:0))
        placeholderText:root.network?"Любой адрес":"192.168.1.10"
        help:root.network?"Для одного узла введите IPv4, для сети добавьте префикс, например /24. Допустима wildcard через пробел. Пустое поле совпадает с любым адресом.":picker.visible?"Введите IPv4 вручную или выберите устройство справа.":"Введите IPv4 вручную."
    }
    Choice {
        id:picker;visible:count>0
        anchors.right:parent.right
        y:root.pickerAbove?(root.headerHeight-height)/2:address.y
        width:Math.max(86,Math.min(128,root.width*.36));height:root.pickerAbove?30:36
        model:root.devices.map(d=>d.name)
        displayText:"С узла"
        Accessible.name:root.label+" · выбрать устройство"
        help:"Подставить адрес устройства с текущей схемы"
        onActivated:if(root.devices[currentIndex])address.text=root.devices[currentIndex].ip
    }
}
