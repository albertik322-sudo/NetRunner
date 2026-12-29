import QtQuick
import QtQuick.Layouts
Column {
    property alias label:fieldName.text
    property alias value:input.text
    property alias valueFont:input.font
    property alias hint:input.help
    property alias placeholder:input.placeholderText
    property alias readOnly:input.readOnly
    property alias echoMode:input.echoMode
    Layout.preferredWidth:140
    width:parent.width
    spacing:5
    Para {id:fieldName;font.pixelSize:12;strong:true;muted:true}
    Field {
        id:input;objectName:"field"+fieldName.text;width:parent.width
        Accessible.name:fieldName.text||help||placeholderText
    }
}

