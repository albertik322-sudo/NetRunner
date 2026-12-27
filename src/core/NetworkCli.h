#pragma once
#include <iomanip>
// Included after the CLI parser. The saved configuration uses the same commands as the console.
namespace net {
using Args=const std::vector<std::string>;
using Mode=Cli::Mode;
constexpr int onlyIf=1<<int(Mode::ConfigIf);
constexpr int configs=~((1<<int(Mode::Config))-1);
constexpr int onlyPool=1<<int(Mode::Dhcp);
constexpr int onlyOspf=1<<int(Mode::Ospf);
constexpr int onlyRip=1<<int(Mode::Rip);
constexpr int onlyEigrp=1<<int(Mode::Eigrp);
constexpr const char* invalid="% Проверьте параметры команды. Введите ? для справки.\n";
inline int integer(const std::string& str,int lo,int hi){
    int n=0;auto end=str.data()+str.size();
    auto r=std::from_chars(str.data(),end,n);
    return r.ec==std::errc{}&&r.ptr==end&&n>=lo&&n<=hi?n:-1;
}
inline std::string lower(std::string s){
    for(auto& c:s)c=char(std::tolower((unsigned char)c));
    return s;
}
inline int portIndex(Node& node,std::string name){
    name=lower(name);
    if(startsWith(name,"gigabitethernet")) name="gi"+name.substr(15);
    if(startsWith(name,"fastethernet")) name="fa"+name.substr(12);
    for(int i=0;i<int(node.ports.size());++i) if(lower(node.ports[i]->name)==name)return i;
    return -1;
}
inline std::string vlanList(const std::set<uint16_t>& ids){
    std::string result;
    for(auto it=ids.begin();it!=ids.end();){
        int a=*it,b=a;
        while(++it!=ids.end() && *it==b+1)++b;
        result+=(result.empty()?"":std::string(","))+std::to_string(a);
        if(b>a)result+="-"+std::to_string(b);
    }
    return result.empty()?"all":result;
}
inline bool parseVlans(const std::string& s,std::set<uint16_t>& set){
    std::set<uint16_t> result;
    if(s=="all"){set.clear();return true;}
    if(s.empty()||s.back()==',')return false;
    std::istringstream input(s);std::string part;
    while(std::getline(input,part,',')){
        auto j=part.find('-');int a=integer(part.substr(0,j),1,4094);
        int b=j==std::string::npos?a:integer(part.substr(j+1),1,4094);
        if(a<0||b<a)return false;
        for(int i=a;i<=b;++i)result.insert(i);
    }
    set=std::move(result);return true;
}
inline void addCommon(Cli& c,Node& node){
    c.hostname=node.hostname;
    c.add({"show","running-config"},"текущая конфигурация",[](Args&,Cli& cl){return cl.running();});
    c.add({"interface","<порт>"},"выбрать порт по точному имени",[&node](Args& a,Cli& cli)->std::string{
        int i=portIndex(node,a[1]);
        if(i<0)if(auto r=dynamic_cast<Router*>(&node)){
            auto dot=a[1].find('.');
            int parent=portIndex(node,a[1].substr(0,dot));
            if(dot!=std::string::npos&&parent>=0&&integer(a[1].substr(dot+1),1,4094)>0&&node.ports.size()<128)
                i=r->addSub(parent,node.ports[parent]->name+a[1].substr(dot));
        }
        if(i<0)return "% Проверьте имя порта в show interfaces status\n";
        cli.range.clear();cli.configIfIndex=i;cli.mode=Mode::ConfigIf;return {};
    },false,configs);
    c.add({"shutdown"},"отключить порт, no shutdown включает",[&node](Args& a,Cli& cli)->std::string{
        auto indexes=cli.range.empty()?std::vector<int>{cli.configIfIndex}:cli.range;
        bool up=a.front()=="no";
        for(auto i:indexes){
            if(i<0||i>=int(node.ports.size()))return invalid;
            auto p=node.ports[i].get();
            if(p->up==up)continue;
            p->up=up;
            if(p->link){
                ++p->link->epoch[0];++p->link->epoch[1];
                auto peer=p->link->end[1-p->linkEnd];
                if(peer)if(auto sw=dynamic_cast<SwitchL2*>(peer->owner))sw->linksChanged();
            }
        }
        auto p=node.ports.at(cli.configIfIndex).get();
        if(auto sw=dynamic_cast<SwitchL2*>(&node))sw->linksChanged();
        if(auto r=dynamic_cast<Router*>(&node)){
            r->refreshRoutingLinks();
            r->services.syslog(r->services.collector,"Interface "+p->name+(up?" up":" administratively down"));
        }
        return {};
    },true,onlyIf);
    c.add({"show","interfaces","status"},"состояние портов",[&node](Args&,Cli&){
        std::string text="Порт       Линия     RX / TX\n";
        for(auto& p:node.ports){
            bool up=node.carrier(*p);
            if(auto r=dynamic_cast<Router*>(&node))up=r->online(r->ifIndexOf(*p));
            text+=p->name+"    "+(!p->up?"shutdown":up?"up":"down")+"    "+std::to_string(p->rxFrames)+" / "+std::to_string(p->txFrames)+"\n";
        }return text;
    });
}
inline std::string switchConfig(SwitchL2& s){
    std::ostringstream o;o<<"hostname "<<s.hostname<<"\n";
    for(auto& [id,v]:s.vlans)if(id!=1||v.name!="default")o<<"vlan "<<id<<"\n name "<<v.name<<"\n exit\n";
    if(s.snooping)o<<"ip dhcp snooping\n";
    if(!s.snoopVlans.empty())o<<"ip dhcp snooping vlan "<<vlanList(s.snoopVlans)<<"\n";
    if(!s.inspectVlans.empty())o<<"ip arp inspection vlan "<<vlanList(s.inspectVlans)<<"\n";
    for(auto& [_,b]:s.bindings)if(!b.expires)o<<"ip source binding "<<b.mac.str()<<" vlan "<<b.vlan<<" "<<b.ip.str()<<" interface "<<b.port->name<<"\n";
    if(s.rapid)o<<"spanning-tree mode rapid-pvst\n";
    o<<"spanning-tree priority "<<s.bridgePriority<<"\n";
    for(auto& pp:s.ports){
        auto p=pp.get();auto& c=s.portCfg[p];
        o<<"interface "<<p->name<<"\n switchport access vlan "<<c.accessVlan<<"\n";
        if(c.voice)o<<" switchport voice vlan "<<c.voice<<"\n";
        if(c.nativeVlan!=1)o<<" switchport trunk native vlan "<<c.nativeVlan<<"\n";
        if(!c.trunkAllowed.empty())o<<" switchport trunk allowed vlan "<<vlanList(c.trunkAllowed)<<"\n";
        o<<" switchport mode "<<(c.dynamic.empty()?(c.mode==SwitchL2::PortMode::Trunk?"trunk":"access"):"dynamic "+c.dynamic)<<"\n";
        if(c.nonegotiate)o<<" switchport nonegotiate\n";
        if(c.group)o<<" channel-group "<<c.group<<" mode "<<c.channelMode<<"\n";
        if(c.dhcpTrusted)o<<" ip dhcp snooping trust\n";
        if(c.arpTrusted)o<<" ip arp inspection trust\n";
        if(c.sourceGuard)o<<" ip verify source\n";
        if(c.stormPps)o<<" storm-control broadcast level pps "<<c.stormPps<<"\n";
        if(c.portfast)o<<" spanning-tree portfast\n";
        if(c.guard)o<<" spanning-tree bpduguard enable\n";
        if(c.secure){
            o<<" switchport port-security\n switchport port-security maximum "<<c.maximum<<"\n switchport port-security violation "<<c.violation<<"\n";
            if(c.sticky){
                o<<" switchport port-security mac-address sticky\n";
                for(auto& mac:c.learned)o<<" switchport port-security mac-address sticky "<<mac.str()<<"\n";
            }
        }
        o<<(p->up?" no shutdown":" shutdown")<<"\n exit\n";
    }
    for(auto& [_,cfg]:s.portCfg)if(!s.vlans.count(cfg.accessVlan))o<<"no vlan "<<cfg.accessVlan<<"\n";
    if(!s.vtpDomain.empty())o<<"vtp domain "<<s.vtpDomain<<"\n";
    if(s.vtpMode!="transparent")o<<"vtp mode "<<s.vtpMode<<"\n";
    return o.str()+"end\n";
}
inline void setupSwitchCli(Cli& cli,SwitchL2& sw){
    setupSwitchCli<SwitchL2>(cli,sw);
    cli.running=[&sw](){return switchConfig(sw);};addCommon(cli,sw);
    cli.add({"show","vlan","brief"},"список VLAN и портов",[&sw](Args&,Cli&){return sw.vlanStr();});
    cli.add({"show","vlan"},"виртуальные сети",[&sw](Args&,Cli&){return sw.vlanStr();});
    cli.add({"show","spanning-tree"},"корневой мост и состояние STP",[&sw](Args&,Cli&){return sw.stpStr();});
    cli.add({"show","interfaces","trunk"},"транковые порты",[&sw](Args&,Cli&){
        std::string s="Порт  Native VLAN  Разрешены\n";
        for(auto& pp:sw.ports){auto& c=sw.portCfg[pp.get()];if(c.mode==SwitchL2::PortMode::Trunk)
            s+=pp->name+"  "+std::to_string(c.nativeVlan)+"  "+vlanList(c.trunkAllowed)+"\n";}
        return s;
    });
    cli.add({"show","port-security"},"лимиты и нарушения MAC",[&sw](Args&,Cli&){
        std::string s="Порт  MAC / лимит    Нарушения\n";
        for(auto& pp:sw.ports){auto& c=sw.portCfg[pp.get()];if(c.secure)
            s+=pp->name+"  "+std::to_string(c.learned.size())+" / "+std::to_string(c.maximum)+"    "+std::to_string(c.violations)+"\n";}
        return s;
    });
    cli.add({"vlan","<1-4094>"},"создать или выбрать VLAN",[&sw](Args& a,Cli& c)->std::string{
        if(sw.vtpMode=="client")return "% В режиме VTP client измените базу VLAN на сервере.\n";
        int id=integer(a.back(),1,4094);if(id<0)return invalid;
        if(a[0]=="no"){if(id==1)return invalid;if(sw.vlans.erase(id))sw.vlanChanged();return {};}
        if(!sw.vlans.count(id))sw.vlanCreate(id);
        c.vlan=id;c.mode=Mode::Vlan;return {};
    },true,configs);
    cli.add({"name","<имя>"},"имя VLAN",[&sw](Args& a,Cli& c)->std::string{
        if(a.back().size()>96||sw.vtpMode=="client")return invalid;
        sw.vlanCreate(c.vlan,a.back());return {};
    },false,1<<int(Mode::Vlan));
    cli.add({"spanning-tree","priority","<0-61440>"},"приоритет моста с шагом 4096",[&sw](Args& a,Cli&)->std::string{
        int n=integer(a.back(),0,61440);if(n<0||n%4096)return invalid;
        sw.bridgePriority=n;sw.recompute();return {};
    },false,configs);
    cli.add({"spanning-tree","mode","<pvst|rapid-pvst>"},"обычная или ускоренная сходимость общего дерева",[&sw](Args& a,Cli&)->std::string{
        if(a.back()!="pvst"&&a.back()!="rapid-pvst")return invalid;
        sw.rapid=a.back()=="rapid-pvst";return {};
    },false,configs);
#include "SwitchCommands.inc"
#include "InspectionCommands.inc"
    cli.add({"switchport","mode","<access|trunk>"},"режим порта",port,false,onlyIf);
    for(auto kind:{"access","voice"})cli.add({"switchport",kind,"vlan","<номер>"},"назначить VLAN",port,false,onlyIf);
    cli.add({"switchport","trunk","native","vlan","<номер>"},"сеть без тега",port,false,onlyIf);
    cli.add({"switchport","trunk","allowed","vlan","<список>"},"разрешённые VLAN, например 10,20-30",port,false,onlyIf);
    cli.add({"spanning-tree","portfast"},"сразу пересылать кадры",port,true,onlyIf);
    cli.add({"spanning-tree","bpduguard","enable"},"отключить при получении BPDU",port,true,onlyIf);
    cli.add({"switchport","port-security"},"ограничить MAC",port,true,onlyIf);
    cli.add({"switchport","port-security","maximum","<число>"},"лимит MAC",port,false,onlyIf);
    cli.add({"switchport","port-security","violation","<режим>"},"protect, restrict или shutdown",port,false,onlyIf);
    cli.add({"switchport","port-security","mac-address","sticky"},"запоминать MAC",port,false,onlyIf);
    cli.add({"switchport","port-security","mac-address","sticky","<mac>"},"разрешить MAC",port,false,onlyIf);
}

#include "AccessRules.inc"
inline std::string routerConfig(Router& r){
    std::ostringstream o;o<<"hostname "<<r.hostname<<"\n";
    for(auto& name:r.labels.instances)o<<"vrf definition "<<name<<"\n";
    if(r.ldpId.v)o<<"mpls ldp router-id "<<r.ldpId.str()<<"\n";
    if(r.services.clock.master)o<<"ntp master "<<int(r.services.clock.master)<<"\n";
    if(r.services.clock.peer.v)o<<"ntp server "<<r.services.clock.peer.str()<<"\n";
    if(r.services.collector.v)o<<"logging host "<<r.services.collector.str()<<"\n";
    for(auto& acl:r.acls)if(!acl.name.empty())
        o<<"ip access-list "<<(acl.extended?"extended ":"standard ")<<acl.name<<"\n"<<aclText(acl)<<" exit\n";
    for(auto& [a,b]:r.exclusions)o<<"ip dhcp excluded-address "<<a.str()<<" "<<b.str()<<"\n";
    for(auto& [name,p]:r.pools){
        o<<"ip dhcp pool "<<name<<"\n";
        if(p.poolStart.v)o<<" network "<<Ipv4(p.poolStart.v&p.mask.v).str()<<" "<<p.mask.str()<<"\n";
        if(p.gateway.v)o<<" default-router "<<p.gateway.str()<<"\n";
        if(p.dns.v)o<<" dns-server "<<p.dns.str()<<"\n";
        if(p.leaseTime!=86400*SEC){
            auto minutes=p.leaseTime/(60*SEC);
            o<<" lease "<<minutes/1440<<" "<<(minutes/60)%24<<" "<<minutes%60<<"\n";
        }
        o<<" exit\n";
    }
    for(int i=0;i<int(r.ifaces.size());++i){
        auto& in=r.ifaces[i];o<<"interface "<<r.ports[i]->name<<"\n";
        if(!in.vrf.empty())o<<" ip vrf forwarding "<<in.vrf<<"\n";
        if(in.mpls)o<<(in.ldp?" mpls ip\n":" mpls static\n");
        if(in.vlan)o<<" encapsulation dot1q "<<in.vlan<<"\n";
        if(in.ip.v)o<<" ip address "<<in.ip.str()<<" "<<in.mask.str()<<"\n";
        if(in.helper.v)o<<" ip helper-address "<<in.helper.str()<<"\n";
        for(const auto& [key,g]:r.standby)if(i==key.first){
            auto line=" standby "+std::to_string(key.second)+" ";
            if(g.vip.v)o<<line<<"ip "<<g.vip.str()<<"\n";
            if(g.priority!=100)o<<line<<"priority "<<g.priority<<"\n";
            if(g.hello!=3||g.hold!=10)o<<line<<"timers "<<g.hello<<" "<<g.hold<<"\n";
            if(g.preempt)o<<line<<"preempt\n";
            if(g.track>=0)o<<line<<"track "<<r.ports.at(g.track)->name<<" "<<g.decrement<<"\n";
        }
        if(in.bandwidth)o<<" bandwidth "<<in.bandwidth<<"\n";
        if(in.delay)o<<" delay "<<in.delay<<"\n";
        if(in.cost!=1)o<<" ip ospf cost "<<in.cost<<"\n";
        if(in.priority!=1)o<<" ip ospf priority "<<in.priority<<"\n";
        if(in.ospfMode)o<<" ip ospf network "<<Router::ospfLinkMode(in.ospfMode)<<"\n";
        if(in.deadInterval>40)o<<" ip ospf dead-interval "<<in.deadInterval<<"\n";
        if(in.helloInterval!=10)o<<" ip ospf hello-interval "<<in.helloInterval<<"\n";
        if(in.deadInterval<40)o<<" ip ospf dead-interval "<<in.deadInterval<<"\n";
        if(in.retransmit!=5)o<<" ip ospf retransmit-interval "<<in.retransmit<<"\n";
        if(r.natInside.count(i))o<<" ip nat inside\n";
        if(r.natOutside.count(i))o<<" ip nat outside\n";
        for(bool incoming:{true,false}){
            auto it=r.aclBind.find({i,incoming});
            if(it!=r.aclBind.end())o<<" ip access-group "<<r.acls.at(it->second).name<<(incoming?" in":" out")<<"\n";
        }
        o<<(r.ports[i]->up?" no shutdown":" shutdown")<<"\n exit\n";
    }
    for(auto& [key,v]:r.labels.routes){
        if(v.labels.empty())o<<"ip route vrf "<<v.vrf<<" "<<v.prefix.network.str()<<" "<<Ipv4(maskBits(v.prefix.length)).str()<<" "<<v.next.str()<<"\n";
        else o<<"mpls push "<<r.vrfName(v.vrf)<<" "<<v.prefix.network.str()<<" "<<v.prefix.length<<" "<<v.next.str()<<" "<<mpls::list(v.labels)<<"\n";
    }
    for(auto& [key,v]:r.labels.labels){
        o<<"mpls label "<<v.input;
        if(v.action==mpls::Binding::Deliver)o<<" deliver "<<r.vrfName(v.vrf);
        else if(v.action==mpls::Binding::Pop)o<<" pop "<<v.next.str();
        else o<<" swap "<<v.output<<" "<<v.next.str();
        o<<"\n";
    }
    for(auto& [local,global]:r.nat.staticNat)o<<"ip nat inside source static "<<Ipv4(local).str()<<" "<<global.str()<<"\n";
    for(auto& rule:r.nat.forwards)
        o<<"ip nat inside source static "<<(rule.proto==PROTO_TCP?"tcp ":"udp ")<<rule.insideLocal.str()<<" "<<rule.ilPort<<" "<<rule.insideGlobal.str()<<" "<<rule.igPort<<"\n";
    for(auto& [name,p]:r.nat.pools)o<<"ip nat pool "<<name<<" "<<p.first.str()<<" "<<p.last.str()<<" netmask "<<p.mask.str()<<"\n";
    if(!r.nat.pool.empty())o<<"ip nat inside source list "<<r.natList<<" pool "<<r.nat.pool<<(r.nat.patEnabled?" overload":"")<<"\n";
    if(r.natPort>=0)o<<"ip nat inside source list "<<r.natList<<" interface "<<r.ports[r.natPort]->name<<" overload\n";
    for(auto& rt:r.staticRoutes){
        o<<"ip route "<<rt.net.str()<<" "<<rt.mask.str()<<" "<<rt.nextHop.str();
        if(rt.distance!=1)o<<" "<<rt.distance;
        o<<"\n";
    }
    if(r.eigrpAs){
        o<<"router eigrp "<<r.eigrpAs<<"\n no auto-summary\n";
        for(auto& n:r.eigrpNetworks)o<<" network "<<n.base.str()<<" "<<n.wild.str()<<"\n";
        for(int i:r.passiveEigrp)o<<" passive-interface "<<r.ports.at(i)->name<<"\n";
        o<<" exit\n";
    }
    if(r.rip){
        o<<"router rip\n version 2\n no auto-summary\n";
        for(auto& n:r.ripNetworks)o<<" network "<<n.base.str()<<"\n";
        for(int i:r.passiveRip)o<<" passive-interface "<<r.ports[i]->name<<"\n";
        o<<" exit\n";
    }
    if(r.ospfId){
        o<<"router ospf "<<r.ospfId<<"\n";
        if(r.routerId.v)o<<" router-id "<<r.routerId.str()<<"\n";
        for(auto area:r.stubAreas)o<<" area "<<area<<" stub\n";
        for(auto& [key,visible]:r.ospfRanges)
            o<<" area "<<key.first<<" range "<<Ipv4(key.second.first).str()<<" "<<Ipv4(key.second.second).str()<<(visible?"":" not-advertise")<<"\n";
        if(r.ospfPaths!=4)o<<" maximum-paths "<<r.ospfPaths<<"\n";
        if(r.ospfMetric!=20||r.ospfMetricType!=2)o<<" default-metric "<<r.ospfMetric<<" metric-type "<<r.ospfMetricType<<"\n";
        if(r.ospfStatic)o<<" redistribute static subnets\n";
        if(r.ospfConnected)o<<" redistribute connected subnets\n";
        if(r.ospfDefault)o<<" default-information originate"<<(r.ospfDefault==2?" always":"")<<"\n";
        for(auto& n:r.ospfNetworks)o<<" network "<<n.base.str()<<" "<<n.wild.str()<<" area "<<n.area<<"\n";
        for(int i:r.passiveOspf)o<<" passive-interface "<<r.ports[i]->name<<"\n";
        o<<" exit\n";
    }
    for(auto& [id,t]:r.tunnels){
        auto& p=t.cfg;
        o<<"tunnel "<<id<<" "<<vpn::type(p.kind)<<" "<<p.source.str()<<" "<<p.endpoint.str()<<" "<<p.local.str()<<" "<<p.remote.str()<<" "<<p.pair
         <<" ports "<<p.listen<<" "<<p.port<<" keepalive "<<p.keepalive<<" mtu "<<p.mtu<<" padding "<<p.padding<<" flags "<<int(p.clamp)<<" "<<int(p.enabled);
        if(p.publicIp.v)o<<" public-ip "<<p.publicIp.str();
        o<<"\n";
    }
    for(auto& [name,list]:r.bgpFilters)for(auto& [seq,rule]:list)
        o<<"ip prefix-list "<<name<<" seq "<<seq<<" "<<rule.text()<<"\n";
    if(r.bgpAs){
        o<<"router bgp "<<r.bgpAs<<"\n";
        if(r.bgpRouterId.v)o<<" bgp router-id "<<r.bgpRouterId.str()<<"\n";
        if(r.bgpClusterId.v)o<<" bgp cluster-id "<<r.bgpClusterId.str()<<"\n";
        if(r.bgpKeep!=30||r.bgpHold!=90)o<<" timers bgp "<<r.bgpKeep<<" "<<r.bgpHold<<"\n";
        for(auto& [addr,p]:r.bgpPeers){
            o<<" neighbor "<<addr.str()<<" remote-as "<<p.asn<<"\n";
            if(p.client)o<<" neighbor "<<addr.str()<<" route-reflector-client\n";
            if(p.maxPrefixes!=4096)o<<" neighbor "<<addr.str()<<" maximum-prefix "<<p.maxPrefixes<<"\n";
            if(!p.inbound.empty())o<<" neighbor "<<addr.str()<<" prefix-list "<<p.inbound<<" in\n";
            if(!p.outbound.empty())o<<" neighbor "<<addr.str()<<" prefix-list "<<p.outbound<<" out\n";
            if(p.tag)o<<" neighbor "<<addr.str()<<" set-community "<<bgp::communityText(*p.tag)<<"\n";
            if(p.nextHopSelf)o<<" neighbor "<<addr.str()<<" next-hop-self\n";
            if(p.preference)o<<" neighbor "<<addr.str()<<" local-preference "<<p.preference<<"\n";
            if(p.med)o<<" neighbor "<<addr.str()<<" med "<<p.med<<"\n";
        }
        for(auto& prefix:r.bgpNetworks)o<<" network "<<Ipv4(prefix.first).str()<<" mask "<<Ipv4(prefix.second).str()<<"\n";
        o<<" exit\n";
    }
    return o.str()+"end\n";
}
inline int maskLength(Ipv4 mask){
    for(int i=0;i<=32;++i)if(maskBits(i)==mask.v)return i;
    return -1;
}
inline void setupRouterCli(Cli& c,Router& r){
    setupBaseRouterCli(c,r);c.running=[&r](){return routerConfig(r);};addCommon(c,r);
    c.extra=[&r](Args& a,Cli& cli)->std::optional<std::string>{
        if(!cli.config())return {};
        if(a.front()=="access-list"&&a.size()>=3){
            int type=aclKind(a[1]);
            if(type!=0&&type!=1)return invalid;
            int id=integer(a[1],1,2699);
            int k=r.findAcl(a[1]);
            if(k<0){
                Acl acl;acl.name=a[1];acl.number=id;acl.extended=type==1;
                if(!parseRule(acl,a,2))return invalid;
                if(r.storeAcl(std::move(acl))<0)return invalid;
            }else if(!parseRule(r.acls[k],a,2))return invalid;
            return "";
        }
        if(cli.mode==Mode::Acl&&a.front()=="no"&&a.size()==2&&integer(a[1],1,Acl::maxSequence)>0){
            int k=r.findAcl(cli.context);
            if(k<0)return invalid;
            auto& list=r.acls[k];int i=list.findSequence(integer(a[1],1,Acl::maxSequence));
            if(i<0)return invalid;
            list.entries.erase(list.entries.begin()+i);
            return "";
        }
        if(cli.mode==Mode::Acl && (a.front()=="permit"||a.front()=="deny"||a.front()=="remark"||integer(a[0],1,Acl::maxSequence)>0)){
            int k=r.findAcl(cli.context);
            if(k<0||!parseRule(r.acls[k],a,0))return invalid;
            return "";
        }
        if((a.size()==3&&a[0]=="no"&&lower(a[1])=="access-list")||
           (a.size()==5&&a[0]=="no"&&lower(a[1])=="ip"&&lower(a[2])=="access-list"&&
            (lower(a[3])=="extended"||lower(a[3])=="standard"))){
            int k=r.findAcl(a.back());
            if(k<0||(a.size()==5&&r.acls[k].extended!=(lower(a[3])=="extended")))return invalid;
            r.removeAcl(k);
            if(cli.context==a.back())cli.mode=Mode::Config;
            return "";
        }
        if(cli.mode==Mode::ConfigIf&&a.size()==3&&a[0]=="no"&&a[1]=="ip"&&a[2]=="address"){
            r.setIp(cli.configIfIndex,Ipv4(),0);r.restartRouting();return "";
        }
        return {};
    };
    #include "StandbyCommands.inc"
    #include "BgpCommands.inc"
    #include "TunnelCommands.inc"
    #include "LabelCommands.inc"
    c.add({"ip","route","<сеть>","<маска>","<next-hop>","<AD>"},"плавающий маршрут с дистанцией 1–254",[&r](Args& a,Cli&)->std::string{
        auto net=Ipv4::parse(a[2]),mask=Ipv4::parse(a[3]),hop=Ipv4::parse(a[4]);
        int d=integer(a[5],1,254);
        if(!net||!mask||!hop||d<1||maskLength(*mask)<0||(net->v&~mask->v)||hop->isZero())return invalid;
        r.addStaticRoute(*net,maskLength(*mask),*hop,d);return {};
    },false,configs);
    c.add({"encapsulation","dot1q","<VLAN>"},"тег VLAN на подынтерфейсе",[&r](Args& a,Cli& cl)->std::string{
        int v=integer(a.back(),1,4094);auto& in=r.ifaces[cl.configIfIndex];
        if(v<0||in.parent<0)return "% Выберите подынтерфейс, например interface Gi0/0.10\n";
        for(auto& other:r.ifaces)if(&other!=&in&&other.parent==in.parent&&other.vlan==v)return "% Этот VLAN уже назначен\n";
        in.vlan=v;r.restartRouting();return {};
    },false,onlyIf);
    c.add({"ip","access-list","<standard|extended>","<имя>"},"именованный список доступа",[&r](Args& a,Cli& cl)->std::string{
        int type=aclKind(a[3]);
        bool extended=lower(a[2])=="extended";
        if((!extended&&lower(a[2])!="standard")||type<0||(type!=2&&type!=int(extended)))return invalid;
        int k=r.findAcl(a[3]);
        if(k<0){
            Acl acl;acl.name=a[3];acl.extended=extended;
            if(type!=2)acl.number=integer(a[3],1,2699);
            if(r.storeAcl(std::move(acl))<0)return invalid;
        }else if(r.acls[k].extended!=extended)return invalid;
        cl.context=a[3];cl.mode=Mode::Acl;return {};
    },false,configs);
    c.add({"ip","access-group","<ACL>","<in|out>"},"применить ACL к порту",[&r](Args& a,Cli& cl)->std::string{
        if(a.back()!="in"&&a.back()!="out")return invalid;
        auto key=std::make_pair(cl.configIfIndex,a.back()=="in");
        if(a[0]=="no"){
            auto found=r.aclBind.find(key);
            if(found==r.aclBind.end()||found->second!=r.findAcl(a[3]))return "% На порту выбран другой ACL.\n";
            r.aclBind.erase(found);return {};
        }
        int k=r.findAcl(a[2]);if(k<0)return "% Сначала создайте ACL\n";
        r.aclBind[key]=k;return {};
    },true,onlyIf);
    auto printLists=[&r](Args& a,Cli&)->std::string{
        if(a.back()!="access-lists"){
            int k=r.findAcl(a.back());return k<0?std::string(invalid):printAcl(r.acls[k]);
        }
        std::string s;for(auto& acl:r.acls)if(!acl.name.empty())s+=printAcl(acl);return s;
    };
    c.add({"show","access-lists"},"правила фильтрации и число совпадений",printLists);
    c.add({"show","access-lists","<ACL>"},"правила выбранного списка",printLists);
    c.add({"show","ip","access-lists"},"правила фильтрации и число совпадений",printLists);
    c.add({"show","ip","access-lists","<ACL>"},"правила выбранного списка",printLists);
    auto clearLists=[&r](Args& a,Cli&)->std::string{
        if(a.size()==4){
            int k=r.findAcl(a.back());if(k<0)return invalid;
            r.acls[k].clearCounters();
        }else for(auto& acl:r.acls)acl.clearCounters();
        return "";
    };
    c.add({"clear","access-list","counters"},"обнулить счётчики ACL",clearLists,false,1<<int(Mode::PrivExec));
    c.add({"clear","access-list","counters","<ACL>"},"обнулить счётчики списка",clearLists,false,1<<int(Mode::PrivExec));
    c.add({"ip","access-list","resequence","<ACL>","<начало>","<шаг>"},"перенумеровать правила", [&r](Args& a,Cli&)->std::string{
        int k=r.findAcl(a[3]);
        if(k<0||!r.acls[k].resequence(integer(a[4],1,Acl::maxSequence),integer(a[5],1,Acl::maxSequence)))return invalid;
        return "";
    },false,configs);
    for(auto side:{"inside","outside"})c.add({"ip","nat",side},"направление NAT",[&r](Args& a,Cli& cl)->std::string{
        if(a.front()!="no"&&!r.ifaces[cl.configIfIndex].vrf.empty())return "% Для NAT нужен интерфейс в общей таблице.\n";
        auto& ports=a.back()=="inside"?r.natInside:r.natOutside;
        if(a.front()=="no")ports.erase(cl.configIfIndex);
        else{r.natInside.erase(cl.configIfIndex);r.natOutside.erase(cl.configIfIndex);ports.insert(cl.configIfIndex);}
        return {};
    },true,onlyIf);
    #include "TranslationCommands.inc"
    #include "DhcpCommands.inc"
    #include "EigrpCommands.inc"
    c.add({"router","rip"},"запустить RIPv2",[&r](Args& a,Cli& cl)->std::string{
        r.rip=a.front()!="no";cl.mode=r.rip?Mode::Rip:Mode::Config;
        if(!r.rip){r.ripNetworks.clear();r.passiveRip.clear();}
        r.updateIgp('R');return {};
    },true,configs);
    c.add({"version","2"},"использовать RIPv2",[](Args&,Cli&){return std::string{};},false,onlyRip);
    c.add({"auto-summary"},"используйте no auto-summary",[](Args& a,Cli&)->std::string{return a[0]=="no"?"":"% Автосуммаризация не поддерживается\n";},true,onlyRip|onlyEigrp);
    c.add({"router","ospf","<номер>"},"процесс OSPFv2",[&r](Args& a,Cli& cl)->std::string{
        int id=integer(a.back(),1,65535);if(id<1)return invalid;
        r.ospfId=a[0]=="no"?0:id;cl.mode=r.ospfId?Mode::Ospf:Mode::Config;
        if(!r.ospfId)r.clearOspfConfig();
        r.updateIgp('O');return {};
    },true,configs);
    c.add({"router-id","<IPv4>"},"идентификатор OSPF",[&r](Args& a,Cli&)->std::string{
        auto id=Ipv4::parse(a.back());if(!id||!id->v||id->octet(0)>=224)return invalid;
        r.routerId=*id;r.updateIgp('O');return {};
    },false,onlyOspf);
    auto network=[&r](Args& a,Cli& cl)->std::string{
        int off=a.front()=="no";auto addr=Ipv4::parse(a[off+1]);if(!addr)return invalid;
        bool ospf=cl.mode==Mode::Ospf,enhanced=cl.mode==Mode::Eigrp;
        Router::Network n;n.base=*addr;
        if(ospf){
            if(a.size()!=size_t(off+5))return invalid;
            auto wc=Ipv4::parse(a[off+2]);auto area=Router::parseArea(a.back());
            if(!wc||!area)return invalid;
            n.wild=*wc;n.area=*area;
        }else if(enhanced&&a.size()==size_t(off+3)){
            auto wc=Ipv4::parse(a[off+2]);if(!wc)return invalid;
            n.wild=*wc;
        }else{
            int first=addr->octet(0);n.wild=Ipv4(~maskBits(first<128?8:first<192?16:24));
        }
        auto& nets=ospf?r.ospfNetworks:enhanced?r.eigrpNetworks:r.ripNetworks;
        nets.erase(std::remove_if(nets.begin(),nets.end(),[&](auto& old){return old.base==n.base&&old.wild==n.wild;}),nets.end());
        if(!off)nets.push_back(n);
        r.updateIgp(ospf?'O':enhanced?'D':'R');return {};
    };
    c.add({"network","<сеть>"},"классовая сеть RIP или EIGRP",network,true,onlyRip|onlyEigrp);
    c.add({"network","<сеть>","<маска>"},"сеть DHCP или шаблон EIGRP",[network,dhcpNetwork](Args& a,Cli& cl){
        return cl.mode==Mode::Dhcp?dhcpNetwork(a,cl):network(a,cl);
    },true,onlyEigrp|onlyPool);
    c.add({"network","<сеть>","<wildcard>","area","<номер>"},"указать область OSPF",network,true,onlyOspf);
    c.add({"passive-interface","<порт>"},"не слать обновления на порт",[&r](Args& a,Cli& cl)->std::string{
        int i=portIndex(r,a.back());if(i<0)return invalid;
        auto& set=cl.mode==Mode::Ospf?r.passiveOspf:cl.mode==Mode::Eigrp?r.passiveEigrp:r.passiveRip;
        if(a.front()=="no")set.erase(i);else set.insert(i);
        r.updateIgp(cl.mode==Mode::Ospf?'O':cl.mode==Mode::Eigrp?'D':'R');return {};
    },true,onlyOspf|onlyRip|onlyEigrp);
    #include "OspfCommands.inc"
    c.add({"ntp","server","<IPv4>"},"синхронизировать часы с сервером",[&r](Args& a,Cli&)->std::string{
        auto ip=Ipv4::parse(a.back());if(!ip||!ip->v||ip->octet(0)>=224||!r.eng)return invalid;
        r.wireServices();r.services.configureTime(0,a.front()=="no"?Ipv4():*ip);return {};
    },true,configs);
    auto master=[&r](Args& a,Cli&)->std::string{
        int stratum=a.front()=="no"?0:a.size()==2?8:integer(a.back(),1,15);if(stratum<0||!r.eng)return invalid;
        r.wireServices();r.services.configureTime(uint8_t(stratum),{});return {};
    };
    c.add({"ntp","master"},"сделать часы роутера эталоном",master,true,configs);
    c.add({"ntp","master","<stratum>"},"уровень от 1 до 15",master,true,configs);
    c.add({"logging","host","<IPv4>"},"отправлять сообщения Syslog",[&r](Args& a,Cli&)->std::string{
        auto ip=Ipv4::parse(a.back());if(!ip||!ip->v||ip->octet(0)>=224)return invalid;
        r.wireServices();r.services.collector=a.front()=="no"?Ipv4():*ip;return {};
    },true,configs);
    c.add({"show","ntp","status"},"состояние часов и отклонение",[&r](Args&,Cli&){return r.services.clock.status(r.eng?r.eng->now():0);});
    c.add({"show","clock"},"виртуальные часы",[&r](Args&,Cli&){return r.services.clock.display(r.eng?r.eng->now():0)+" UTC\n";});
    c.add({"copy","running-config","tftp","<IPv4>","<имя>"},"отправить конфигурацию на сервер TFTP",[&r](Args& a,Cli& cl)->std::string{
        auto ip=Ipv4::parse(a[3]);if(!ip||!ip->v||!r.eng)return invalid;
        r.wireServices();
        if(!r.services.disk.write(a.back(),cl.running()))return "% Проверьте имя и объём файла.\n";
        return r.services.transfer(*ip,a.back(),true);
    },false,1<<int(Mode::PrivExec));
    c.add({"show","ip","protocols"},"активные протоколы маршрутизации",[&r](Args&,Cli&){
        std::string s;if(r.eigrpAs)s+="EIGRP, AS "+std::to_string(r.eigrpAs)+", дистанция 90\n";if(r.rip)s+="RIPv2, дистанция 120\n";if(r.ospfId)s+="OSPF "+std::to_string(r.ospfId)+", ID "+Ipv4(r.rid()).str()+", дистанция 110\n";if(r.bgpAs)s+="BGP, AS "+std::to_string(r.bgpAs)+", ID "+r.bgpRid().str()+", дистанция 20 (eBGP) или 200 (iBGP)\n";return s;
    });
}
} // namespace net
