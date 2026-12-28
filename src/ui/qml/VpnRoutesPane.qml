import QtQuick
import QtQuick.Layouts

Column {
    id:pane
    required property var provider
    readonly property var live:provider.live||({})
    readonly property var entries:live.vpn||[]
    spacing:9
    RowLayout {
        width:parent.width
        Txt {text:"VPNv4";strong:true;Layout.fillWidth:true}
        Btn {
            compact:true;outline:true;text:"iBGP   "+(pane.live.vpnActive||0)+" / "+(pane.live.vpnPeers||0)
            help:"Сколько соседей согласовало VPNv4. Открыть BGP и выбрать «Обмен VPNv4» в политике соседа."
            onClicked:pane.provider.app.protocolPage="bgp"
        }
    }
    Para {
        small:true;visible:!pane.live.vpnActive
        text:pane.live.vpnPeers?"Проверьте доступность адресов Loopback и включите VPNv4 у обоих соседей.":
            "Для обмена между филиалами настройте iBGP на краях сети. В политике каждого соседа включите «Обмен VPNv4»."
    }
    Para {
        visible:!(pane.live.domains||[]).length;small:true
        text:pane.entries.length?"На отражателе маршруты можно передавать дальше без локальных VRF.":"На вкладке «Порты» заведите по одной VRF на клиента и назначьте ей порты."
    }
    Repeater {
        model:pane.live.domains||[]
        delegate:RowLayout {
            id:row
            required property string modelData
            readonly property var policy:(pane.live.policies||[]).find(p=>p.name===modelData)
            spacing:5;width:parent.width
            Column {
                Layout.fillWidth:true;spacing:2
                Txt {width:parent.width;strong:true;elide:Text.ElideRight;text:row.modelData}
                Txt {width:parent.width;small:true;muted:true;elide:Text.ElideRight;text:row.policy?"RD "+row.policy.rd:"Не участвует в обмене"}
            }
            Btn {
                compact:true;outline:true;text:"RD и RT";objectName:"vpnSetup-"+row.modelData
                help:"Задать уникальный RD и выбрать, какими маршрутами обменивается "+row.modelData
                onClicked:pane.provider.open(9,{name:row.modelData})
            }
        }
    }
    Rule {}
    Txt {text:"Маршруты   "+(pane.live.vpnTotal||0);strong:true}
    Para {
        visible:!pane.entries.length;small:true
        text:"Здесь появятся подключённые сети и доступные статические маршруты клиента. Для отправки задайте RT экспорта."
    }
    Repeater {
        model:Math.min(pane.provider.limit,pane.entries.length)
        delegate:Column {
            id:path
            required property int index
            readonly property var entry:pane.entries[index]||({})
            width:parent.width;spacing:4
            RowLayout {
                width:parent.width
                Txt {text:path.entry.network||"";strong:true;Layout.fillWidth:true;elide:Text.ElideRight}
                Txt {text:"Метка "+(path.entry.label||"");small:true;muted:true}
            }
            Para {small:true;text:"RD "+path.entry.rd+"   ·   RT "+(path.entry.targets||"—")+(path.entry.hop?"\nЧерез "+path.entry.hop:"")}
            Para {small:true;color:path.entry.active?Theme.green:Theme.amber;text:path.entry.reason||""}
            Rule {}
        }
    }
    Btn {compact:true;text:"Ещё маршруты";visible:pane.provider.limit<pane.entries.length;onClicked:pane.provider.limit+=20}
    Para {small:true;visible:pane.live.vpnTotal>pane.entries.length;text:"Полный список в терминале по команде show ip bgp vpnv4 all."}
}
