// Bind the built-in criteria to the learner's devices in the isolated,
// converged network. Teacher-defined rules bypass this adapter completely.
// No generated values are persisted to the diagram or the course history.
namespace {
struct CourseChecks {
    Network& net;
    const int code;
    std::map<int,bool> decisions;
    std::map<int,Ipv4> webTarget;
    CourseChecks(Network& n,int id):net(n),code(id){}

    Host* host(int id)const{auto d=net.get(id);return d?d->host():nullptr;}
    Router* routerAt(int id)const{auto d=net.get(id);return d?d->router():nullptr;}
    Ipv4 ip(int id)const{auto h=host(id);return h?h->ip:Ipv4{};}
    Port* toward(int id,int other)const{
        auto a=net.get(id),b=net.get(other);
        if(!a||!b)return nullptr;
        for(auto& p:a->node->ports){
            if(p->link&&p->link->end[1-p->linkEnd]->owner==b->node.get()&&a->node->carrier(*p))return p.get();
        }
        return nullptr;
    }
    int access(int swId,int pcId)const{
        auto port=toward(swId,pcId);
        auto sw=port?net.get(swId)->sw():nullptr;
        if(!sw||!sw->portCfg.count(port))return 0;
        const auto& c=sw->portCfg.at(port);
        return c.mode==SwitchL2::PortMode::Access&&sw->vlans.count(c.accessVlan)?c.accessVlan:0;
    }
    static bool together(const HostAdapter& a,const HostAdapter& b){
        return a.ip.v&&b.ip.v&&a.ip!=b.ip&&a.prefixLen==b.prefixLen&&a.subnet(b.ip);
    }
    // Host address syntax and network/broadcast exclusions are checked by
    // configureHost on restore. Check collisions, including extra NICs, here.
    bool unique(const HostAdapter& a)const{
        if(!a.ip.v)return false;
        for(auto& [_,d]:net.devices){
            if(auto h=d.host())for(int i=0;i<h->adapterCount();++i)
                if(&h->adapter(i)!=&a&&h->adapter(i).ip==a.ip)return false;
            if(auto r=d.router())for(auto& f:r->ifaces)if(f.ip==a.ip)return false;
        }
        return true;
    }
    bool ready(Host* h)const{return h&&h->powered&&unique(*h);}
    bool separate()const{
        auto a=host(1),b=host(2);
        return a&&b&&a->ip.v&&b->ip.v&&!a->subnet(b->ip)&&!b->subnet(a->ip);
    }
    int gateway(int pc,int routerId,int vlan=0)const{
        auto h=host(pc);auto r=routerAt(routerId);
        if(!ready(h)||!h->gateway.v||!r||!r->powered)return -1;
        for(int i=0;i<int(r->ifaces.size());++i){
            auto& in=r->ifaces[i];
            if(in.ip!=h->gateway||!h->subnet(in.ip)||in.prefixLen!=h->prefixLen||!r->online(i))continue;
            if(vlan&&(in.parent<0||in.vlan!=vlan||r->ports[in.parent].get()!=toward(routerId,3)))continue;
            return i;
        }
        return -1;
    }
    // Check both ends of a lease. An address set by hand, a stale offer or
    // an ACK from the wrong server must never pass the DHCP exercise.
    bool leased(Host* h,const DhcpServer& pool)const{
        if(!ready(h)||!h->dhcpClientOn||!h->dhcpClient.usable()||
           h->dhcpClient.serverId!=pool.serverIp||h->prefixLen!=pool.prefixLen)return false;
        auto it=pool.leases.find(h->nic().mac);
        return it!=pool.leases.end()&&!it->second.offered&&it->second.ip==h->ip&&
               it->second.expiresAt>net.engine.now()&&!pool.reserved(h->ip);
    }
    bool dhcp(Host* h)const{
        if(code==44){
            if(auto r=routerAt(5))for(auto& [_,pool]:r->pools)if(leased(h,pool))return true;
            return false;
        }
        auto server=host(code==29?3:2);
        return server&&server->powered&&server->dhcpServerOn&&leased(h,server->dhcpServer);
    }
    bool safePool(Router* r)const{
        auto printer=host(3),dns=host(6);
        if(!r||!r->powered||!ready(printer)||!ready(dns)||printer->dhcpClientOn||dns->dhcpClientOn)return false;
        for(auto& [_,pool]:r->pools){
            r->refreshPool(pool);
            auto protectedAddress=[&](Ipv4 addr){
                if(addr<pool.poolStart||pool.poolEnd<addr||addr==pool.gateway)return false;
                for(auto& [a,b]:r->exclusions)if(!(addr<a)&&!(b<addr))return true;
                return false;
            };
            if(protectedAddress(printer->ip)&&protectedAddress(dns->ip)&&
               pool.availableCount(net.engine.now(),true)>=8&&leased(host(1),pool)&&leased(host(2),pool))return true;
        }
        return false;
    }
    // Pick a name actually mapping to this server. A DNS transaction is
    // still required below. An unrelated record or a numeric URL won't do.
    QString siteName(int client,int server,QString fallback)const{
        auto h=host(client);auto target=ip(server);
        if(!h||!target.v||!h->resolverAddress().v)return fallback;
        QString alternative;
        for(auto& [_,dev]:net.devices){
            auto dns=dev.host();
            if(!dns||!dns->dnsServerOn||!dns->powered||dns->owns(h->resolverAddress())<0)continue;
            for(const auto& rr:dns->dnsServer.zone){
                if(rr.type!=RT_A||rr.rdata.size()!=4||rd32(rr.rdata.data())!=target.v||Ipv4::parse(rr.name))continue;
                auto name=qs(rr.name);
                if(name==fallback)return name;
                if(alternative.isEmpty())alternative=name;
            }
        }
        return alternative.isEmpty()?fallback:alternative;
    }
    // Locate the NIC on the actual cable, including ports installed in a
    // different order. Do not let two HTTP requests use the same adapter.
    int serverNic(int client)const{
        auto h=host(3),pc=host(client);auto p=toward(3,client);
        if(!h||!h->powered||!ready(pc)||!p)return -1;
        for(int i=0;i<h->adapterCount();++i)if(&h->nic(i)==p&&together(h->adapter(i),*pc)&&unique(h->adapter(i)))return i;
        return -1;
    }
    QString publication()const{
        auto r=routerAt(3);auto srv=host(1);
        if(r&&ready(srv))for(const auto& f:r->nat.forwards)
            if(f.proto==PROTO_TCP&&f.insideLocal==srv->ip&&f.ilPort==80&&f.insideGlobal.v&&f.igPort)
                return ipText(f.insideGlobal)+":"+QString::number(f.igPort);
        return {};
    }
    void bind(List& rules){
        if(!code)return;
        const auto waveChecks=flag(net.lesson,"wavePractice")
            ?surveyWaveLesson(net,1.5,false).value("checks").toList():List{};
        for(int i=0;i<rules.size();++i){
            auto m=rules.at(i).toMap();
            const auto k=str(m,"type"),v=str(m,"value");const int id=num(m,"id");
            auto d=net.get(id);
            if(!d)continue;
            auto h=d->host();auto r=d->router();auto sw=d->sw();
            auto usePort=[&](int peer){
                auto p=toward(id,peer);
                m["port"]=p?qs(p->name):QString{};
                if(!p)decisions[i]=false;
            };
            if(k=="wave"){
                decisions[i]=waveChecks.value(i).toBool();
            }else if(k=="ip"||k=="inSubnet"){
                bool valid=ready(h);
                switch(code){
                case 2:case 25:{
                    auto other=host(3-id);
                    valid=valid&&other&&(!other->ip.v||together(*h,*other));
                    break;
                }
                case 29:case 40:{
                    auto srv=host(code==29?3:2);
                    if(!srv||!srv->dhcpServerOn){valid=false;break;}
                    auto& nic=srv->adapter(srv->dhcpPort);
                    valid=valid&&srv->powered&&!nic.dhcpClientOn&&unique(nic)&&together(*h,nic);
                    break;
                }
                case 30:valid=valid&&h->prefixLen==27;break;
                case 33:valid=valid&&gateway(id,5)>=0&&(!ip(3-id).v||together(*h,*host(3-id)));break;
                default:continue;
                }
                decisions[i]=valid;
            }else if(k=="gateway"){
                decisions[i]=gateway(id,code==30?2:3)>=0;
            }else if(k=="interface"){
                if(code==5){
                    int pc=i+1;
                    decisions[i]=gateway(pc,3)>=0&&(pc==1||separate());
                }else if(code==30){
                    auto pc=host(1);
                    if(!pc||pc->prefixLen!=27||gateway(1,2)<0)decisions[i]=false;
                    else{m["type"]="ping";m["id"]=1;m["value"]=2;}
                }
            }else if(k=="dhcp"){
                decisions[i]=dhcp(h);
            }else if(k=="poolSafe"){
                decisions[i]=safePool(r);
            }else if(k=="dns"||k=="http"){
                int server=code==33?6:code==44?7:2;
                if(code==35){
                    m["value"]=publication();
                    if(str(m,"value").isEmpty())decisions[i]=false;
                }else if(code==36){
                    int nic=serverNic(id);
                    if(nic<0)decisions[i]=false;
                    else m["value"]=ipText(host(3)->adapter(nic).ip);
                }else if(k=="dns"||!address(v).v){
                    auto target=ip(server);
                    if(!target.v||!h||!ready(host(server))||!ready(h))decisions[i]=false;
                    else{
                        auto name=siteName(id,server,v.section(' ',0,0));
                        if(k=="dns")m["value"]=name+" "+ipText(target);
                        else{m["value"]=name;webTarget[i]=target;}
                    }
                }else m["value"]=ipText(ip(server));
            }else if(k=="vlan"){
                int vid=access(3,i+1);
                decisions[i]=vid>1&&(i==0||vid==access(3,1));
            }else if(k=="trunk")usePort(4);
            else if(k=="vlanGateway"){
                int vid=access(3,i);
                decisions[i]=vid>0&&gateway(i,4,vid)>=0&&(i==1||(separate()&&vid!=access(3,1)));
            }else if(k=="dynamic")usePort(3);
            else if(k=="vtp"){
                auto source=net.get(3);auto server=source?source->sw():nullptr;
                int vid=access(3,1);
                decisions[i]=server&&sw&&server->vtpMode=="server"&&sw->vtpMode=="client"&&
                    sw->vtpRevision>0&&sw->vtpDomain==server->vtpDomain&&vid>1&&access(4,2)==vid;
            }else if(k=="lacp"){
                std::map<int,int> active;
                if(sw)for(auto& [p,c]:sw->portCfg)if(c.group&&sw->ieee(c.channelMode)&&sw->selected(p)&&sw->carrier(*p)){
                    auto remote=net.get(7-id);
                    if(remote&&p->link&&p->link->end[1-p->linkEnd]->owner==remote->node.get())++active[c.group];
                }
                decisions[i]=std::any_of(active.begin(),active.end(),[](auto p){return p.second>=2;});
            }else if(k=="secureWifi"){
                auto ap=net.get(code==33?4:3);
                decisions[i]=ap&&ap->type=="ap"&&ap->node->powered&&ap->radio.enabled&&ap->radio.secure&&
                    d->radioClient()&&d->radio.ap==ap->id&&d->radio.secure&&d->radio.state=="Подключено";
            }else if(code==14&&k=="fixed"){
                // The original room is the target, independent of user edits
                // to the note and of grid snapping or screen magnification.
                const auto room=net.lesson.value("starter").toMap().value("notes").toList().value(0).toMap();
                const auto x=d->node->x-num(room,"x"),y=d->node->y-num(room,"y");
                decisions[i]=d->radioClient()&&x>=0&&y>=0&&x<=num(room,"w")&&y<=num(room,"h");
            }else if(code==16&&k=="root"){
                // A priority chosen by the student must decide the election.
                // Any of the three bridges can win, including the default
                // MAC winner if its priority was explicitly made lower.
                SwitchL2* root=nullptr;bool ok=true;
                for(int n:{3,4,5}){
                    auto device=net.get(n);auto member=device?device->sw():nullptr;
                    if(!member||!member->powered||!member->stpEnabled){ok=false;break;}
                    if(!root||member->priorityFor(member->vid)<root->priorityFor(root->vid))root=member;
                }
                if(ok)for(int n:{3,4,5}){
                    auto member=net.get(n)->sw();
                    if(member->rootId!=root->bridgeId()||(member!=root&&member->priorityFor(member->vid)==root->priorityFor(root->vid)))ok=false;
                }
                decisions[i]=ok;
            }else if(k=="band"){
                decisions[i]=d->type=="ap"&&d->node->powered&&d->radio.enabled&&d->radio.band==24;
            }else if(code==15&&k=="clear"){
                // This lesson asks for non-overlapping *configured* channels.
                // A zero background load or a distant AP only quiets the meter.
                const auto peer=net.get(4);
                const auto active=[](const Device* ap){
                    return ap&&ap->type=="ap"&&ap->node->powered&&ap->radio.enabled&&ap->radio.band==24;
                };
                const auto spectrum=[](const Radio& r){return rf::Band{r.band,r.channel,r.width};};
                decisions[i]=active(d)&&active(peer)&&spectrum(d->radio).overlap(spectrum(peer->radio))==0.;
            }else if(k=="file"){
                auto server=host(2);
                bool match=false;
                if(server&&h&&ready(server)&&ready(h)&&server->services.tftpServer)
                    for(auto& [name,data]:server->services.disk.files){
                        auto& files=h->services.disk.files;
                        if(!data.empty()&&files.count(name)&&files.at(name)==data){
                            m["value"]="2 "+qs(name);match=true;break;
                        }
                    }
                if(!match)decisions[i]=false;
            }else if(k=="relay"){
                usePort(1);
                auto srv=host(2);
                if(!srv||!srv->dhcpServerOn||!srv->dhcpServer.serverIp.v||!separate())decisions[i]=false;
                else m["value"]=ipText(srv->dhcpServer.serverIp);
            }else if(k=="accessGuard")usePort(code==40?3:1);
            else if(k=="abr"){
                std::set<uint32_t> areas;
                if(r)for(auto& [key,neighbor]:r->neighbors)if(neighbor.full()&&r->ospfPorts.count(key.first))
                    areas.insert(r->ospfPorts.at(key.first).area);
                decisions[i]=areas.count(0)&&areas.size()>1;
            }else if(k=="hsrp"){
                auto peer=host(i+1);
                decisions[i]=false;
                if(!peer||!peer->gateway.v||!r||!routerAt(3))continue;
                for(auto& [key,g]:r->standby)
                    if(g.vip==peer->gateway&&g.state==hsrp::Standby&&g.active.v&&!g.disagreement.v&&!g.mismatch.v){
                        auto primary=routerAt(3);
                        for(auto& [other,p]:primary->standby)
                            if(other.second==key.second&&p.vip==g.vip&&p.state==hsrp::Active&&
                               primary->ifaces[other.first].standbyVersion==r->ifaces[key.first].standbyVersion&&
                               primary->ifaces[other.first].ip==g.active)decisions[i]=true;
                    }
            }else if(k=="publish"){
                auto url=publication();
                if(url.isEmpty())decisions[i]=false;
                else m["value"]=url.section(':',0,0)+" "+url.section(':',1)+" "+ipText(ip(1))+" 80";
            }else if(k=="adapter"){
                const int reception=serverNic(1),archive=serverNic(2);
                decisions[i]=reception>=0&&archive>=0&&archive!=reception&&separate();
            }else if(k=="bgpPeer"){
                auto provider=routerAt(4);decisions[i]=false;
                if(r&&provider)for(auto& [addr,peer]:r->bgpPeers)
                    if(peer.session.state==bgp::Established&&provider->bgpOwn(addr))decisions[i]=true;
            }else if(k=="bgpRoute"||k=="staticPath"||k=="rip"||k=="ospf"||k=="eigrp"){
                int target=k=="eigrp"?(i==0?1:2):(id==3?2:1);
                Route route;
                const char origin=k=="eigrp"?'D':k=="rip"?'R':k=="ospf"?'O':k=="bgpRoute"?'B':'S';
                decisions[i]=r&&ip(target).v&&r->lookup(ip(target),route)&&!route.connected&&
                             route.origin==origin&&(origin=='S'||route.prefixLen()>0);
            }
            rules[i]=m;
        }
    }
};
}
