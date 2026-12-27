import QtQuick
import QtQuick.Layouts
TabStrip {
    id:root
    required property var names
    property var hints:[]
    property string prefix:""
    required property int activeIndex
    signal picked(int index)
    width:parent.width
    spacing:3
    Repeater {
        model:root.names
        delegate:Btn {
            required property int index
            required property string modelData
            text:modelData
            objectName:root.prefix?root.prefix+index:text
            compact:true
            active:root.activeIndex===index
            help:root.hints[index]||""
            Layout.fillWidth:true
            Layout.preferredWidth:implicitWidth
            onClicked:root.picked(index)
        }
    }
}

