import QtQuick
import QtQuick.Layouts
Image {
    property string symbol: ""
    property color ink: Theme.ink
    property string treatment:enabled&&ink===Theme.ink?(Theme.dark?"dark":"light"):""
    property int size: 19
    width: size; height: size
    Layout.preferredWidth: size; Layout.preferredHeight: size
    sourceSize: Qt.size(size*2,size*2)
    source: symbol ? "image://symbols/"+symbol+"/"+String(ink).slice(-6)+(treatment?"/"+treatment:"") : ""
    fillMode: Image.PreserveAspectFit
    smooth: true
    mipmap: true
    visible: !!symbol
}
