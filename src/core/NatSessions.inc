// Timeouts are evaluated on virtual time. A policy edit first expires old
// conversations at their original deadlines, then recomputes the rest.
enum Filter { Independent, Address, Endpoint };
Filter filtering=Independent;
bool preservePort=false,parity=false,paired=true;
bool refused=false;
unsigned maxEntries=8192;
uint64_t expired=0,ended=0,rejected=0,created=0,orphaned=0;
void orphanClose(){++orphaned;refused=true;}
Ns timeoutBasic=86400*SEC,timeoutSyn=240*SEC,timeoutFin=240*SEC;
Ns nextExpiry=0;
using Service=std::pair<uint8_t,uint16_t>;
std::map<Service,Ns> serviceTimeouts;
struct Timer { const char* name;Ns value,initial; };
std::vector<Timer> timers()const{
    return {{"timeout",timeoutBasic,86400*SEC},{"tcp-timeout",timeoutTcp,86400*SEC},
            {"syn-timeout",timeoutSyn,240*SEC},{"finrst-timeout",timeoutFin,240*SEC},
            {"udp-timeout",timeoutUdp,300*SEC},{"icmp-timeout",timeoutIcmp,60*SEC}};
}
bool setTimer(const std::string& field,int seconds){
    if(seconds<0||seconds>604800)return false;
    auto sec=Ns(seconds)*SEC;
    if(field=="timeout")timeoutBasic=sec?sec:86400*SEC;
    else if(field=="tcp-timeout")timeoutTcp=sec?sec:86400*SEC;
    else if(field=="syn-timeout")timeoutSyn=sec?sec:240*SEC;
    else if(field=="finrst-timeout")timeoutFin=sec?sec:240*SEC;
    else if(field=="udp-timeout")timeoutUdp=sec?sec:300*SEC;
    else if(field=="icmp-timeout")timeoutIcmp=sec?sec:60*SEC;
    else return false;
    nextExpiry=0;return true;
}
bool setService(int proto,int port,int seconds){
    if((proto!=PROTO_TCP&&proto!=PROTO_UDP)||port<=0||port>65535||seconds<0||seconds>604800)return false;
    Service k{uint8_t(proto),uint16_t(port)};
    if(!seconds)serviceTimeouts.erase(k);
    else{
        if(serviceTimeouts.size()>=256&&!serviceTimeouts.count(k))return false;
        serviceTimeouts[k]=Ns(seconds)*SEC;
    }
    nextExpiry=0;return true;
}
size_t flowCount()const{
    size_t n=0;for(auto& t:table)n+=t.peers.size();return n;
}
Ns duration(uint8_t proto,uint16_t service,NatTranslation::TcpLife phase)const{
    if(proto==PROTO_ICMP)return timeoutIcmp;
    if(!proto)return timeoutBasic;
    auto it=serviceTimeouts.find({proto,service});
    auto ordinary=it!=serviceTimeouts.end()?it->second:proto==PROTO_UDP?timeoutUdp:timeoutTcp;
    if(phase==NatTranslation::Opening)return std::min(timeoutSyn,ordinary);
    if(phase==NatTranslation::Closing)return std::min(timeoutFin,ordinary);
    return ordinary;
}
Ns deadline(const NatTranslation& t,uint16_t service,const NatTranslation::Flow& f)const{
    return f.active+duration(t.proto,service,f.state);
}
Ns lastDeadline(const NatTranslation& t)const{
    if(t.peers.empty())return t.lastUsed+duration(t.proto,0,t.tcpLife);
    Ns last=0;
    for(const auto& [peer,f]:t.peers)last=std::max(last,deadline(t,peer.second,f));
    return last;
}
void wake(Ns due){if(!nextExpiry||due<nextExpiry)nextExpiry=due;}
void age(Ns now){
    if(nextExpiry&&nextExpiry>now)return;
    nextExpiry=0;
    table.erase(std::remove_if(table.begin(),table.end(),[&](auto& t){
        if(t.isStatic)return false;
        if(!t.peers.empty()){
            Ns last=0;
            for(auto i=t.peers.begin();i!=t.peers.end();){
                auto end=deadline(t,i->first.second,i->second);
                if(end<=now){i=t.peers.erase(i);++ended;continue;}
                wake(end);last=std::max(last,i->second.active);++i;
            }
            if(t.peers.empty()){++expired;return true;}
            t.lastUsed=last;t.summarize();
        }else{
            auto end=lastDeadline(t);
            if(end<=now){++expired;return true;}
            wake(end);
        }
        return false;
    }),table.end());
}
static const char* filterName(Filter f){
    return f==Address?"address-dependent":f==Endpoint?"address-port-dependent":"endpoint-independent";
}
bool admits(const NatTranslation& t,Ipv4 host,uint16_t port)const{
    if(!t.proto||t.isStatic)return true;
    if(t.proto==PROTO_ICMP)return t.peers.count({host,0});
    if(filtering==Independent)return true;
    if(filtering==Endpoint)return t.peers.count({host,port});
    auto i=t.peers.lower_bound({host,0});
    return i!=t.peers.end()&&i->first.first==host;
}
// Track only destinations previously contacted from inside. Receiving a
// packet from a different peer never extends another peer's lifetime.
bool observe(NatTranslation& t,bool out,Ipv4 other,uint16_t port,uint8_t flags,Ns now){
    if(t.isStatic){t.lastUsed=now;return true;}
    if(!t.proto){
        t.lastUsed=now;wake(now+timeoutBasic);return true;
    }
    auto key=NatTranslation::Peer{other,port};
    auto it=t.peers.find(key);
    if(it==t.peers.end()){
        if(!out)return true;
        // An existing endpoint-independent binding can carry a reset
        // in reply to an incoming packet (RFC 7857 sections 2.2, 7.1).
        // It must not refresh another peer or create a new conversation.
        if(t.proto==PROTO_TCP&&(flags&TCP_RST))return true;
        if(t.proto==PROTO_TCP&&(flags&TCP_FIN)){orphanClose();return false;}
        if(t.peers.size()>=4096||flowCount()>=65536){++exhausted;failed=true;return false;}
        it=t.peers.try_emplace(key).first;
        it->second.created=it->second.active=now;
    }
    auto& flow=it->second;
    if(out)++flow.sent;else ++flow.received;
    const bool reset=t.proto==PROTO_TCP&&(flags&TCP_RST);
    // A reset of a known session starts the closing timer once. Late
    // repeated resets do not extend it or keep the entire mapping alive.
    const bool closing=flow.state==NatTranslation::Closing;
    if(t.proto==PROTO_TCP)flow.tcp(out,flags);
    if((reset&&!closing)||(!reset&&(out||t.proto==PROTO_TCP)))flow.active=t.lastUsed=now;
    t.summarize();
    wake(deadline(t,port,flow));
    return true;
}
void policyText(std::ostream& out)const{
    for(const auto& t:timers())if(t.value!=t.initial)
        out<<"ip nat translation "<<t.name<<" "<<t.value/SEC<<"\n";
    for(auto& [key,seconds]:serviceTimeouts)
        out<<"ip nat translation port-timeout "<<(key.first==PROTO_TCP?"tcp ":"udp ")<<key.second<<" "<<seconds/SEC<<"\n";
    if(maxEntries!=8192)out<<"ip nat translation max-entries "<<maxEntries<<"\n";
    if(filtering!=Independent)out<<"ip nat translation filtering "<<filterName(filtering)<<"\n";
    if(preservePort)out<<"ip nat translation preserve-port\n";
    if(parity)out<<"ip nat translation parity\n";
    if(!paired)out<<"no ip nat translation paired-pool\n";
}
unsigned remaining(Ns end,Ns now)const{return end>now?unsigned((end-now+SEC-1)/SEC):0;}
std::string report(Ns now)const{
    std::ostringstream o;
    o<<"PAT  "<<filterName(filtering)<<"\n"<<translationsStr();
    o<<"\nЛокальный     Собеседник     TX / RX     Осталось     Состояние\n";
    size_t count=0;
    for(const auto& t:table){
        if(!t.proto)o<<t.insideLocal.str()<<"    IP    "<<remaining(lastDeadline(t),now)<<" с\n";
        for(const auto& [peer,f]:t.peers){
            if(++count>4096){o<<"Показаны первые 4096 сеансов.\n";return o.str();}
            o<<t.insideLocal.str()<<":"<<t.ilPort<<"    "<<peer.first.str();
            if(t.proto!=PROTO_ICMP)o<<":"<<peer.second;
            o<<"    "<<f.sent<<" / "<<f.received<<"    "<<remaining(deadline(t,peer.second,f),now)<<" с    "<<f.text()<<"\n";
        }
    }
    return o.str();
}
