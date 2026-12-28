import QtQuick
import QtQuick.Layouts
Column {
    id:root
    required property var app
    property var dataMap:app.info
    property int uid:app.selected
    property var live:{if(kind==="bgp")return dataMap;let update=app.heartbeat;return sim.info(uid)}
    spacing:12
    property var modes:["NAT  ·  адреса и порты","HSRP  ·  резервный шлюз","BGP  ·  обмен маршрутами","VPN  ·  туннели площадок","OSPF  ·  области и соседи","RIPv2  ·  число переходов","EIGRP  ·  выбор пути","ACL  ·  правила IPv4","DHCP  ·  выдача адресов","Межсетевой экран  ·  зоны","MPLS и VRF  ·  метки","OSPFv3  ·  сети IPv6","ACL  ·  правила IPv6"]
    readonly property string kind:app.protocolNames[mode.currentIndex]||"nat"
    function initialMode(){
        let preferred=({10:"rip",11:"ospf",12:"nat",20:"acl",22:"ospf",23:"ospf",34:"hsrp",35:"nat",37:"bgp",38:"tunnel",39:"tunnel",43:"eigrp",44:"dhcp"})[sim.lesson.code]
        if(preferred)return preferred
        let d=root.dataMap
        if(d.type==="firewall")return "firewall"
        if(d.ports?.some(p=>p.mpls||p.vrf))return "mpls"
        if(d.ipv6?.ospf?.process&&!d.igp&&!d.bgp?.asn)return "ospf6"
        return d.standby?.length?"hsrp":d.tunnels?.profiles?.length?"tunnel":d.bgp?.asn?"bgp":d.igp||"nat"
    }
    Choice {id:mode;objectName:"protocolSelector";width:parent.width;model:root.modes;visible:model.length>1;currentIndex:Math.max(0,app.protocolNames.indexOf(app.protocolPage||root.initialMode()));onActivated:app.protocolPage=app.protocolNames[currentIndex]}
    function reportStep(){
        const pane=protocolContent.item
        if(!pane)return 0
        if(kind==="tunnel")return pane.chosen+1
        return pane.page!==undefined?Number(pane.page)+1:0
    }
    Loader {
        id:protocolContent
        width:parent.width
        sourceComponent:mode.currentIndex===0?nat:mode.currentIndex===1?hsrp:mode.currentIndex===2?bgp:mode.currentIndex===3?tunnel:root.kind==="acl"?access:root.kind==="dhcp"?dhcp:root.kind==="firewall"?filter:root.kind==="mpls"?provider:root.kind==="ospf6"?ospf6:root.kind==="acl6"?access6:interior
    }
    function apply(kind,v){
        v.kind=kind
        v.op="protocol"
        if(sim.configure(uid,v)){app.message((v.remove||v.action==="remove"||v.action==="stop")?"Настройка удалена":"Настройки применены");return true}
        return false
    }
    Component {id:access6;Access6Pane {panel:root}}
    Component {id:ospf6;Ospf6Pane {panel:root}}
    Component {id:provider;ProviderPane {panel:root}}
    Component {id:filter;FirewallPane {panel:root}}
    Component {id:dhcp;DhcpPane {panel:root}}
    Component {id:access;AccessPane {panel:root}}
    Component {id:interior;InteriorPane {panel:root}}
    Component {id:bgp;BgpPane {panel:root}}
    Component {id:tunnel;TunnelPane {panel:root}}
    Component {id:nat;NatPane {panel:root}}
    Component {id:hsrp; StandbyPane {panel:root}}
}
