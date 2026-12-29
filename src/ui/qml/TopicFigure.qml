import QtQuick

Rectangle {
    id:figure
    required property var info
    required property string entry
    objectName:"illustration"
    property string kind:info.kind
    radius:6;color:Theme.desk
    implicitHeight:visual.height+22
    Loader {
        id:visual;x:14;y:11;width:parent.width-28
        sourceComponent:({scene:delivery,table:comparison,layers:layers,subnet:subnets,radio:waves,spectrum:waves,air:channel,shadow:screenModel,route:routes,cost:costs})[figure.kind]||null
    }
    Component {id:delivery;TopicFlow {info:figure.info}}
    Component {id:comparison;TopicTable {info:figure.info;entry:figure.entry}}
    Component {id:layers;TopicLayers {info:figure.info;entry:figure.entry}}
    Component {id:subnets;TopicSubnet {}}
    Component {id:waves;TopicRadio {entry:figure.entry;spectrum:figure.kind==="spectrum"}}
    Component {id:channel;TopicAir {}}
    Component {id:screenModel;TopicShadow {}}
    Component {id:routes;TopicRoutes {}}
    Component {id:costs;TopicCost {}}
}
