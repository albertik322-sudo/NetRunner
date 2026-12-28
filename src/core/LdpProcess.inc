// Basic discovery and ordered label distribution over the simulator's TCP.
// Router owns the forwarding plane. This process only publishes bindings.
Service::Service(Router& router,StreamHub& sockets):r(router),hub(sockets),clock(sockets.clock){
    r.ldpHello=[this](int i,const Ipv4Hdr& h,const uint8_t* b,size_t n){receive(i,h,b,n);};
    r.ldpChanged=[this]{sync();};
    r.ldpNeighbors=[this]{return show();};
    sync();
}
Service::~Service(){
    // Network teardown may already have released its cables. Never emit a reset then.
    auto output=std::move(hub.tcp.output);hub.tcp.output={};
    stop();hub.tcp.output=std::move(output);r.ldpHello={};r.ldpChanged={};r.ldpNeighbors={};
}
bool Service::active(int i)const{
    if(i<0||i>=int(r.ifaces.size())||!r.powered||!r.online(i))return false;
    auto& f=r.ifaces[i];
    return f.ldp&&f.mpls&&f.vrf.empty()&&mpls::hostIp(f.ip);
}
Ipv4 Service::identifier()const{
    if(r.ldpId.v)return r.ldpId;
    return Ipv4(r.autoRouterId());
}
void Service::stop(){
    clock.cancel(this);enabled=dirty=scheduled=false;
    for(auto& [key,p]:peers)reset(p);
    peers.clear();local.clear();hub.stop(646);
    r.labels.learned.clear();r.labels.dynamic.clear();r.labels.php.clear();r.labels.vpnRoutes.clear();urgent=true;self={};
}
void Service::sync(){
    bool up=false;
    for(int i=0;i<int(r.ifaces.size());++i)up|=active(i);
    auto id=identifier();
    if(enabled&&(!up||id!=self||advertisedHold!=r.ldpSessionHold)){
        // A change of negotiated parameters requires a fresh Initialization.
        for(auto& [key,peer]:peers)if(peer.ready)reset(peer,10);
        stop();r.bgpChanged();
    }
    advertisedHold=r.ldpSessionHold;
    if(!up||!id.v)return;
    if(!enabled){
        if(!hub.listen(646,[this](Stream& s,Stream::Event e){event(s,e);}))return;
        enabled=true;self=id;
    }
    urgent=true;
    for(auto it=peers.begin();it!=peers.end();){
        auto& p=it->second;
        auto stream=p.socket.lock();
        if(!active(p.index)||r.direct(p.address)!=p.index||(stream&&stream->local!=r.ifaces[p.index].ip)){
            reset(p,10);it=peers.erase(it);
        }else ++it;
    }
    schedule(MS);
}
void Service::reset(Peer& p,uint32_t fault,const Message* context){
    if(auto s=p.socket.lock()){
        bool notified=false;
        if(fault&&s->ready&&!s->finished){
            Message note;note.type=Notification;note.status=0x80000000U|fault;
            if(context){note.relatedId=context->id;note.relatedType=uint16_t(context->type);}
            notified=send(p,note);lastStatus=note.status;statusPeer=p.address;++warnings;
        }
        s->close(!notified);
    }
    p.socket.reset();p.ready=p.sentInit=p.accepted=false;
    p.offered.clear();p.advertised.clear();p.aliases.clear();p.previous.clear();
    p.retry=clock.now()+SEC;p.keep=advertisedHold;p.maxPdu=4096;p.awaitingRelease.clear();
}
void Service::schedule(Ns delay){
    if(!enabled)return;
    // Keep a single periodic timer and coalesce immediate updates from
    // multiple advertisements delivered by one TCP segment.
    if(delay>=SEC){
        if(scheduled)return;
        scheduled=true;
        clock.scheduleFor(this,delay,[this](){scheduled=false;tick();});
    }else if(!dirty){
        dirty=true;
        clock.scheduleFor(this,delay,[this](){dirty=false;tick();});
    }
}
void Service::hello(int i){
    Message msg;msg.router=self;msg.peer=r.ifaces[i].ip;msg.id=sequence++;msg.hold=r.ldpHelloHold;
    auto target=Ipv4(0xe0000002U);
    r.sendLocalFrame(i,target,PROTO_UDP,Router::udpPacket(msg.peer,target,646,646,msg.encode()),Mac{{1,0,0x5e,0,0,2}},1,{},0xc0);
}
void Service::receive(int i,const Ipv4Hdr& h,const uint8_t* b,size_t n){
    if(!enabled||!active(i)||h.ttl!=1||!mpls::hostIp(h.src)||r.isOwnAddress(h.src)||r.direct(h.src)!=i)return;
    auto udp=UdpHdr::parse(b,n);
    if(!udp||udp->dport!=646||udp->len!=n||(rd16(b+6)&&udpChecksum(h.src,h.dst,b,n)))return;
    std::vector<Message> messages;
    if(!Message::decode(b+8,n-8,messages)||messages.size()!=1)return;
    auto& m=messages[0];
    if(m.type!=Hello||m.router==self||(m.peer.v&&m.peer!=h.src))return;
    if(!peers.count(h.src)&&peers.size()>=128)return;
    auto& p=peers[h.src];
    if(p.address.v&&(p.rid!=m.router||p.index!=i))reset(p);
    bool newPeer=!p.address.v||p.rid!=m.router||p.index!=i;
    p.address=h.src;p.index=i;p.rid=m.router;
    p.helloHold=std::min(r.ldpHelloHold,m.hold);
    p.expires=clock.now()+p.helloHold*SEC;
    if(newPeer)p.keep=advertisedHold;
    r.decision="LDP · Hello от "+p.rid.str()+" на "+r.ports[i]->name+".";
    // The local router may have started before its neighbour.
    if(newPeer)hello(i);
    solicit(p);
}
void Service::solicit(Peer& p){
    if(!active(p.index)||!(p.address<r.ifaces[p.index].ip)||!p.socket.expired()||p.retry>clock.now())return;
    p.retry=clock.now()+SEC;
    auto socket=hub.connect(p.address,646,[this](Stream& s,Stream::Event e){event(s,e);},30*SEC);
    if(socket){p.socket=socket;p.received=clock.now();}
}
bool Service::send(Peer& p,Message m){
    auto s=p.socket.lock();
    if(!s||s->finished||!s->ready)return false;
    if((m.type==Address||m.type==WithdrawAddress)&&m.addresses.size()>(p.maxPdu-20u)/4u){
        const auto limit=(p.maxPdu-20u)/4u;
        if(!limit)return false;
        for(size_t pos=0;pos<m.addresses.size();pos+=limit){
            Message part;part.type=m.type;
            auto last=std::min(pos+limit,m.addresses.size());
            part.addresses.assign(m.addresses.begin()+pos,m.addresses.begin()+last);
            if(!send(p,part))return false;
        }
        return true;
    }
    m.router=self;m.id=sequence++;
    auto data=m.encode();
    if(data.empty()||data.size()>size_t(p.maxPdu)+4||!s->write(std::string(data.begin(),data.end())))return false;
    p.lastSent=clock.now();
    return true;
}
bool Service::consume(Peer& p,const Message& msg){
    if(msg.router!=p.rid)return false;
    p.received=clock.now();
    if(msg.type==Notification){
        lastStatus=msg.status;statusPeer=p.address;++warnings;
        if(msg.status&0x80000000U){
            if(auto socket=p.socket.lock())socket->close();
            return false;
        }
        return true;
    }
    if(msg.status){
        Message warn;warn.type=Notification;warn.status=msg.status;
        warn.relatedId=msg.id;warn.relatedType=uint16_t(msg.type);return send(p,warn);
    }
    if(msg.type==Init){
        if(p.accepted||msg.peer!=self||msg.hold<3)return false;
        p.accepted=true;p.keep=std::min(advertisedHold,msg.hold);p.maxPdu=std::min<uint16_t>(4096,msg.maxPdu);
        if(auto socket=p.socket.lock())socket->timeout=(Ns(p.keep)+2)*SEC;
        if(!p.sentInit){
            Message init;init.type=Init;init.hold=p.keep;init.peer=p.rid;init.maxPdu=p.maxPdu;
            if(!send(p,init))return false;
            p.sentInit=true;
        }
        Message keep;keep.type=Keepalive;return send(p,keep);
    }
    if(!p.accepted)return false;
    if(msg.type==Keepalive){
        if(!p.ready){p.ready=true;schedule(MS);}
        return true;
    }
    if(!p.ready)return false;
    switch(msg.type){
    case Address:
        for(auto& ip:msg.addresses)if(mpls::hostIp(ip)&&p.aliases.size()<128)p.aliases.insert(ip);
        break;
    case WithdrawAddress:
        for(auto& ip:msg.addresses)p.aliases.erase(ip);
        break;
    case Mapping:
        if(!p.offered.count(msg.prefix)&&p.offered.size()>=4096)return false;
        p.offered[msg.prefix]=msg.label;
        break;
    case Withdraw:{
        auto offered=p.offered.find(msg.prefix);
        if(offered!=p.offered.end()&&(!msg.labelPresent||offered->second==msg.label))p.offered.erase(offered);
        Message ack;ack.type=Release;ack.prefix=msg.prefix;
        ack.labelPresent=msg.labelPresent;ack.label=msg.label;
        if(!send(p,ack))return false;
        break;
    }
    case Release:{
        for(auto it=p.awaitingRelease.begin();it!=p.awaitingRelease.end();){
            if(it->first==msg.prefix&&(!msg.labelPresent||msg.label==it->second)){
                it=p.awaitingRelease.erase(it);++released;
            }else ++it;
        }
        break;
    }
    default:return false;
    }
    schedule(MS);return true;
}
void Service::event(Stream& s,Stream::Event e){
    auto it=peers.find(s.peer);
    if(!enabled||it==peers.end()){s.close(true);return;}
    auto& p=it->second;
    if(!active(p.index)||s.local!=r.ifaces[p.index].ip||s.client!=(s.peer<s.local)){
        s.close(true);return;
    }
    auto current=p.socket.lock();
    if(e==Stream::Ready&&!s.client&&!current){current=s.shared_from_this();p.socket=current;}
    if(!current||current.get()!=&s){s.close(true);return;}
    auto fail=[this,&p](uint32_t fault=0,const Message* message=nullptr){reset(p,fault,message);schedule(MS);};
    if(e==Stream::Ready){
        hub.tcp.mark(s.id,48);
        p.received=clock.now();
        if(s.client){
            Message init;init.type=Init;init.hold=advertisedHold;init.peer=p.rid;
            if(!send(p,init)){fail();return;}
            p.sentInit=true;
        }
    }else if(e==Stream::Data){
        size_t used=0;
        while(used<s.input.size()){
            auto b=reinterpret_cast<const uint8_t*>(s.input.data()+used);auto n=s.input.size()-used;
            int len=Message::pduSize(b,n);
            if(len<0||len>int(p.maxPdu)+4){fail(n>=2&&rd16(b)!=1?2:3);return;}
            if(!len||n<size_t(len))break;
            std::vector<Message> messages;
            if(!Message::decode(b,len,messages,true)){fail(8);return;}
            p.received=clock.now();
            for(const auto& msg:messages){
                if(msg.router!=p.rid){fail(1,&msg);return;}
                if(msg.type==Init&&msg.peer!=self){fail(0x10,&msg);return;}
                if(!consume(p,msg)){fail(msg.type==Notification?0:10,&msg);return;}
            }
            used+=len;
        }
        s.input.erase(0,used);
    }else fail();
}
void Service::tick(){
    if(!enabled)return;
    auto now=clock.now();
    Ns interval=Ns(r.ldpHelloInterval)*SEC;
    for(auto& [key,p]:peers)interval=std::min(interval,Ns(std::max(1,p.helloHold/3))*SEC);
    if(urgent||now>=lastHello+interval){
        urgent=false;lastHello=now;
        for(int i=0;i<int(r.ifaces.size());++i)if(active(i))hello(i);
    }
    for(auto it=peers.begin();it!=peers.end();){
        auto& p=it->second;
        if(!active(p.index)||p.expires<=now||r.direct(p.address)!=p.index){
            reset(p,p.expires<=now?9:10);it=peers.erase(it);continue;
        }
        auto stream=p.socket.lock();
        if((stream&&stream->finished)||(!stream&&p.ready))reset(p);
        else if(stream&&now>=p.received+SEC*p.keep)reset(p,0x14);
        if(p.ready&&now>=p.lastSent+SEC*p.keep/3){
            Message m;m.type=Keepalive;if(!send(p,m))reset(p);
        }
        solicit(p);++it;
    }
    update();schedule(SEC);
}
void Service::update(){
    // One best path per exact FEC. A more-specific route sharing the same
    // network address must not hide a covering FEC from label distribution.
    std::map<Prefix,net::Route> rib;
    std::vector<Ipv4> addresses;
    for(int i=0;i<int(r.ifaces.size());++i){
        auto& f=r.ifaces[i];
        if(!r.online(i)||!f.vrf.empty()||!mpls::hostIp(f.ip))continue;
        if(addresses.size()<128)addresses.push_back(f.ip);
        Prefix network{Ipv4(f.ip.v&f.mask.v),f.prefixLen};
        rib[network]={network.network,f.mask,{},i,true,0};
    }
    for(auto routes:{&r.staticRoutes,&r.learned})for(auto& route:*routes){
        if(!mpls::hostIp(route.nextHop)||r.direct(route.nextHop)<0)continue;
        Prefix prefix{route.net,route.prefixLen()};
        if(!prefix.valid())continue;
        auto found=rib.find(prefix);
        if(found==rib.end()||std::tie(route.distance,route.metric)<std::tie(found->second.distance,found->second.metric))rib[prefix]=route;
    }
    std::map<Prefix,mpls::Route> learned;
    std::map<uint32_t,mpls::Binding> incoming;
    std::map<Prefix,Ipv4> downstream,php;
    std::map<Prefix,uint32_t> nextLocal;
    std::set<uint32_t> occupied;
    for(auto& [key,v]:allocation)occupied.insert(v);
    for(auto& [prefix,route]:rib){
        if(nextLocal.size()>=4096)break;
        if(route.connected){nextLocal[prefix]=mpls::implicitNull;continue;}
        int out=r.direct(route.nextHop);
        if(!active(out))continue;
        auto peer=peers.find(route.nextHop);
        // Never install a mapping sent by a router on a different link.
        if(peer==peers.end()||peer->second.index!=out||!peer->second.ready)continue;
        auto& p=peer->second;
        auto offered=p.offered.find(prefix);if(offered==p.offered.end())continue;
        auto value=offered->second;
        auto& label=allocation[prefix];
        if(!label||r.labels.reserved(label)){
            while(r.labels.reserved(cursor)||occupied.count(cursor)){
                if(++cursor>mpls::limit)cursor=16000;
            }
            label=cursor;occupied.insert(cursor);
            if(++cursor>mpls::limit)cursor=16000;
        }
        nextLocal[prefix]=label;downstream[prefix]=p.address;
        bool pop=value==mpls::implicitNull;
        mpls::Binding b;b.input=label;b.next=route.nextHop;
        b.action=pop?mpls::Binding::Pop:mpls::Binding::Swap;
        b.output=pop?0:value;
        auto old=r.labels.dynamic.find(label);
        if(old!=r.labels.dynamic.end()&&old->second.next==b.next&&old->second.action==b.action&&old->second.output==b.output)
            b.hits=old->second.hits;
        incoming[label]=b;
        if(pop)php[prefix]=route.nextHop;
        else{
            auto& imposed=learned[prefix];imposed={"",prefix,route.nextHop,{value}};
            auto prev=r.labels.learned.find(prefix);
            if(prev!=r.labels.learned.end()&&prev->second.next==imposed.next&&prev->second.labels==imposed.labels)
                imposed.hits=prev->second.hits;
        }
    }
    for(auto it=allocation.begin();it!=allocation.end();){
        if(!nextLocal.count(it->first))it=allocation.erase(it);else ++it;
    }
    bool vpnChange=false;
    if(r.bgpAs&&!r.vpnPolicies.empty()){
        vpnChange=php!=r.labels.php||learned.size()!=r.labels.learned.size();
        if(!vpnChange)for(auto& [k,v]:learned){
            auto it=r.labels.learned.find(k);
            if(it==r.labels.learned.end()||v.next!=it->second.next||v.labels!=it->second.labels){vpnChange=true;break;}
        }
    }
    local=std::move(nextLocal);r.labels.learned=std::move(learned);r.labels.dynamic=std::move(incoming);
    r.labels.php=std::move(php);
    if(vpnChange)r.bgpChanged();
    for(auto& [key,p]:peers){
        if(!p.ready)continue;
        if(addresses!=p.previous){
            Message remove;remove.type=WithdrawAddress;
            for(auto& ip:p.previous)if(std::find(addresses.begin(),addresses.end(),ip)==addresses.end())remove.addresses.push_back(ip);
            if(!remove.addresses.empty()&&!send(p,remove)){reset(p);continue;}
            Message add;add.type=Address;add.addresses=addresses;
            if(!addresses.empty()&&!send(p,add)){reset(p);continue;}
            p.previous=addresses;
        }
        auto canOffer=[&](Prefix prefix){auto i=downstream.find(prefix);return i==downstream.end()||i->second!=key;};
        bool valid=true;
        for(auto it=p.advertised.begin();it!=p.advertised.end();){
            if(!local.count(it->first)||!canOffer(it->first)||local.at(it->first)!=it->second){
                Message m;m.type=Withdraw;m.prefix=it->first;
                m.labelPresent=true;m.label=it->second;
                if(p.awaitingRelease.size()>=4096||!send(p,m)){valid=false;break;}
                p.awaitingRelease.emplace(m.prefix,m.label);++withdrawn;
                it=p.advertised.erase(it);
            }else ++it;
        }
        if(!valid){reset(p);continue;}
        for(auto& [prefix,label]:local)if(canOffer(prefix)&&!p.advertised.count(prefix)&&!p.awaitingRelease.count({prefix,label})){
            Message m;m.type=Mapping;m.prefix=prefix;m.label=label;
            if(!send(p,m)){reset(p);break;}
            p.advertised[prefix]=label;
        }
    }
}
std::string Service::show()const{
    if(!enabled||peers.empty())return "Нет активных соседей LDP.\n";
    std::string text="LDP ID "+self.str()+":0\n";
    for(auto& [key,p]:peers){
        text+=p.rid.str()+":0   "+key.str()+"   "+r.ports[p.index]->name+"   ";
        text+=p.ready?"Operational":p.accepted?"Initialized":"Discovery";
        text+="   FEC "+std::to_string(p.offered.size())+"   Hello hold "+std::to_string(p.helloHold)+
            " s   KeepAlive "+std::to_string(p.keep)+" s   Release "+std::to_string(p.awaitingRelease.size())+"\n";
    }
    return text;
}
