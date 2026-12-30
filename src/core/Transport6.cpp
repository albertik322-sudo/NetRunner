#include "Transport6.h"
#include "Throughput.h"
#include "Router.h"
#include <sstream>

namespace net::v6 {
Transport::Transport(Stack& stack)
    :ip(stack),node(ip.node),timer(ip.engine),host(dynamic_cast<Host*>(&node)),
     streams(node,timer,tcp,[this](Ipv4 dst){return source(dst);}){
    tcp.cfg.ipv6=true;tcp.cfg.mssLocal=1440;
    if(host)tcp.hostOptions=&host->tcp.cfg;
    if(host&&host->kind==Node::Kind::Server)tcp.cfg.rxWindow.reset();
    if(!node.ports.empty()){
        tcp.clientPorts.seed(node.ports.front()->mac,0x606,timer.now());
        udp.clientPorts.seed(node.ports.front()->mac,0x611,timer.now());
    }
    tcp.now=[this]{return timer.now();};
    if(host){
        tcp.identifyPath=[this](Ipv4 from,Ipv4 to){
            auto n=outgoingNeighbor(from,to).second;
            return n?n->binding:0u;
        };
        tcp.confirmPath=[this](Ipv4 from,Ipv4 to,uint32_t binding){
            // RFC 4861 §7.3.1. Only a fresh ACK on the original outbound
            // path can confirm the next hop, including an off-link gateway.
            auto [i,n]=outgoingNeighbor(from,to);
            if(n&&binding&&n->binding==binding)ip.confirmNeighbor(i,*n);
        };
    }
    tcp.routeMtu=[this](Ipv4,Ipv4 dst){
        auto r=ip.lookup(address(dst),scope(dst));
        return r?ip.pathMtu(r->port,address(dst)):1280u;
    };
    tcp.pseudo=[this](Ipv4 from,Ipv4 to,const uint8_t* segment,size_t n){
        return Header{address(from),address(to),TCP}.sum(segment,n);
    };
    udp.pseudo=[this](Ipv4 from,Ipv4 to,const uint8_t* datagram,size_t n){
        return Header{address(from),address(to),UDP}.sum(datagram,n);
    };
    tcp.wakeAt=[this](Ns when){schedule(when);};
    tcp.output=[this](Ipv4 dst,Ipv4 src,const Bytes& data,ecn::Code code,uint8_t dscp){wire(src,dst,TCP,data,code,dscp);};
    udp.output=[this](Ipv4 src,Ipv4 dst,const Bytes& data){wire(src,dst,UDP,data);};
    dns.attach(timer,this,udp,tcp,host?host->dnsServer:emptyZone,[this](Ipv4 dst){return source(dst);});
    if(host)http.localTime=[this](){return Ns(std::max<int64_t>(0,host->services.clock.now(timer.now())));};
    services();
}
Transport::~Transport(){timer.cancel(this);timer.cancel(&tcp);}
std::pair<int,Neighbor*> Transport::outgoingNeighbor(Ipv4 from,Ipv4 to){
    auto src=address(from),dst=address(to);
    if(!node.powered||!src.usable()||!dst.usable()||!ip.owns(src)||ip.owns(dst))return {-1,nullptr};
    auto route=ip.lookup(dst,scope(to));
    if(!route||!ip.online(route->port)||(src.local()&&scope(from)!=route->port))return {-1,nullptr};
    auto& cache=ip.ports.at(route->port).cache;
    auto it=cache.find(route->gateway.empty()?dst:route->gateway);
    if(it==cache.end()||it->second.state==Incomplete)return {-1,nullptr};
    return {route->port,&it->second};
}
Ipv4 Transport::endpoint(Address addr,int port,bool create){
    if(!addr.usable())return {};
    if(!addr.local())port=-1;
    else if(port<0){
        auto r=ip.lookup(addr);if(!r)return {};
        port=r->port;
    }
    Key key{addr,port};
    if(auto pos=identifiers.find(key);pos!=identifiers.end())return pos->second;
    if(!create||table.size()>65535)return {};
    Ipv4 id(uint32_t(table.size()));
    table.push_back(key);identifiers.emplace(key,id);
    return id;
}
int Transport::scope(Ipv4 id)const{return id.v<table.size()?table[id.v].second:-1;}
Address Transport::address(Ipv4 id)const{return id.v<table.size()?table[id.v].first:Address();}
Ipv4 Transport::source(Ipv4 dst){
    if(!dst.v||!node.powered)return {};
    auto addr=address(dst);
    auto r=ip.lookup(addr,scope(dst));if(!r||!ip.online(r->port))return {};
    return endpoint(ip.sourceFor(r->port,addr),r->port);
}
Address Transport::firstAddress(const DnsResolver::Result& answer){
    if(answer.status=="NOERROR")for(auto& r:answer.records)
        if(r.type==RT_AAAA&&r.rdata.size()==16){
            auto a=Address::read(r.rdata.data());
            if(a.usable()&&source(endpoint(a)).v)return a;
        }
    return {};
}
bool Transport::ready()const{
    for(auto& [i,port]:ip.ports)if(port.online)for(auto& u:port.addresses)
        if(u.ready()&&!u.ip.local())return true;
    return false;
}
std::optional<Transport::Key> Transport::resolver()const{
    for(auto& [i,port]:ip.ports)if(port.online){
        auto server=!port.cfg.dns.empty()?port.cfg.dns:!port.client.dns.empty()?port.client.dns:port.rdn;
        if(!server.usable())continue;
        auto r=ip.lookup(server,server.local()?i:-1);
        if(r&&!ip.sourceFor(r->port,server).empty())return Key{server,r->port};
    }
    return {};
}
void Transport::services(){
    if(host){
        if(host->dnsServerOn&&host->dnsServer.mode==DnsServer::Recursive){
            host->wireStacks();
            dns.pairWithV4(host->dns,[this](const std::string& name){
                auto a=Address::parse(name);
                return a&&a->usable()&&!a->local()?endpoint(*a):Ipv4();
            });
        }
        dns.listen(host->dnsServerOn);
        if(host->httpServerOn){
            http.pages=host->httpServer.pages;
            if(!http.running)http.pump(tcp,&timer);
        }else if(http.running){
            tcp.unlisten(http.port);http.running=false;http.conns.clear();
        }
    }
    if(ip.onServices)ip.onServices(*this);
}
void Transport::schedule(Ns when){
    if(!when||(due&&due<=when))return;
    due=std::max(when,timer.now()+1);auto generation=++epoch;
    timer.scheduleEpochFor(this,due-timer.now(),&epoch,generation,[this]{
        due=0;auto next=tcp.tick();pump();if(next)schedule(next);
    });
}
void Transport::pump(){
    dns.pump();streams.pump();
    if(http.running)http.pump(tcp,&timer);
}
bool Transport::resolve(const std::string& name,uint16_t type,DnsResolver::Callback done,bool stream,bool cache){
    auto r=resolver();if(!r)return false;
    auto server=endpoint(r->first,r->second);if(!server.v)return false;
    dns.server=server;dns.lookup(name,type,std::move(done),stream,cache);
    return true;
}
bool Transport::datagram(Address dst,uint16_t sport,uint16_t dport,const Bytes& data,int port){
    auto remote=endpoint(dst,port),local=source(remote);
    if(!local.v||!dport||!sport||data.size()>65527)return false;
    udp.sendTo(local,sport,remote,dport,data.data(),data.size());return true;
}
uint32_t Transport::connect(Address dst,uint16_t dport,int port){
    auto remote=endpoint(dst,port),local=source(remote);
    return !local.v?0:tcp.connect(local,remote,dport);
}
void Transport::get(Address dst,uint16_t port,const std::string& name,const std::string& path,
                    HttpClient::Callback done,http::Options opts,bool pooled,uint32_t opened){
    auto remote=endpoint(dst),local=source(remote);
    if(!local.v){done(false,"Нет пути IPv6 к "+dst.str()+". Проверьте адрес и шлюз.");return;}
    auto server=name.empty()||name.find(':')!=std::string::npos?"["+dst.str()+"]":name;
    HttpClient::get(tcp,&timer,local,remote,server,path,std::move(done),port,nullptr,opts,pooled?&browser:nullptr,opened);
}
std::string Transport::state()const{
    std::ostringstream s;
    s<<"IPv6   TCP ↑ "<<tcp.segsOut<<"  ↓ "<<tcp.segsIn<<"   UDP ↑ "<<udp.out<<"  ↓ "<<udp.in
     <<"\nПовторы TCP   "<<tcp.retransmitted<<"   Изменений PMTU   "<<mtuUpdates
     <<"   Отброшено   "<<rejected<<"\nECN   получено CE "<<tcp.ecnMarks<<"   уменьшений окна "<<tcp.ecnReductions
     <<"\nЗамеров RTT по метке "<<tcp.timestampSamples<<"   отброшено PAWS "<<tcp.pawsDrops<<"   без метки "<<tcp.missingTimestamp<<"\n";
    for(auto& [port,_]:udp.socks)s<<"UDP   [::]:"<<port<<"\n";
    for(auto& [port,_]:tcp.listeners)s<<"TCP   [::]:"<<port<<"   LISTEN\n";
    for(auto& [_,t]:tcp.conns)if(t.state!=TcpState::Closed){
        s<<"TCP   ["<<address(t.localIp).str()<<"]:"<<t.localPort<<"   ["<<address(t.remoteIp).str()<<"]:"
         <<t.remotePort<<"   "<<tcpStateName(t.state)<<"   MSS "<<t.sndMss<<"   CWND "<<t.cwnd<<" Б   ECN "<<(t.ecnOk?"да":"нет")
         <<"\n  Окно партнёра "<<t.sndWnd<<" Б   наше окно "<<t.rcvWnd<<" Б   TS "<<(t.timestamps?"да":"нет");
        if(t.scaled)s<<"   WS партнёра × "<<(1u<<t.sndShift)<<"   наш × "<<(1u<<t.rcvShift);
        s<<"\n";
    }
    return s.str();
}
void Transport::wire(Ipv4 from,Ipv4 to,uint8_t next,const Bytes& payload,ecn::Code code,uint8_t dscp){
    const Address src=address(from),dst=address(to);
    if(!node.powered||!src.usable()||!dst.usable()||!ip.owns(src)||payload.size()>65535||payload.size()<8)return;
    uint8_t hops=64;
    bool control=false;
    if(next==TCP&&(rd16(payload.data())==bgp::port||rd16(payload.data()+2)==bgp::port)){
        if(auto router=dynamic_cast<Router*>(&node);router&&router->bgpAs){
            auto peer=router->bgpPeers.find(dst);
            if(peer!=router->bgpPeers.end()){
                control=true;
                hops=peer->second.ttl(peer->second.asn==router->bgpAs);
                dscp=48;
            }
        }
    }
    const auto r=ip.lookup(dst,scope(to),!control);if(!r)return;
    const auto i=r->port;
    if(src.local()&&scope(from)!=i)return;
    Header h{src,dst,next,hops};h.traffic=ecn::set(uint8_t(dscp<<2),code);
    // RFC 6437: a stable non-zero flow label per direction and flow, not
    // a counter which would send consecutive segments to different paths.
    uint64_t hash=phy::mix((uint64_t(next)<<32)|rd32(payload.data()));
    for(unsigned k=0;k<16;k+=4)
        hash=phy::mix(hash^((uint64_t(rd32(src.b.data()+k))<<32)|rd32(dst.b.data()+k)));
    h.label=uint32_t(hash&0xfffff);if(!h.label)h.label=1;
    if(next==UDP){
        auto it=udp.socks.find(rd16(payload.data()));
        if(it!=udp.socks.end())h.traffic=uint8_t((it->second.dscp&63)<<2);
        if(history.size()>=256)history.pop_front();
        history.push_back({src,dst,rd16(payload.data()),rd16(payload.data()+2),rd16(payload.data()+4),
                           rd16(payload.data()+6),timer.now()+60*SEC});
    }
    auto packet=h.packet(payload,false); // native checksum already computed by the socket
    if(ip.owns(dst)){
        timer.scheduleFor(this,US,[this,i,packet=std::move(packet)]{
            if(node.powered)ip.receive(i,packet.data(),packet.size(),node.ports[i]->mac,true);
        });
        return;
    }
    auto hop=r->gateway.empty()?dst:r->gateway;
    auto mtu=ip.pathMtu(i,dst);
    if(packet.size()<=mtu){
        if(!ip.output(i,hop,packet))++ip.discards;
        return;
    }
    if(next==TCP){
        // A route may change after the SYN. Notify the sender only after it
        // has entered the segment in the retransmission queue.
        timer.scheduleFor(this,1,[this,from,to,mtu,payload]{
            if(tcp.reducePath(from,to,payload.data(),unsigned(payload.size()+40),mtu))++mtuUpdates;
        });
        return;
    }
    auto parts=FragmentQueue::split(packet,mtu,++ip.fragmentId);
    if(parts.empty()){++ip.discards;return;}
    ++ip.fragmented;
    for(auto& part:parts)if(!ip.output(i,hop,part)){++ip.discards;return;}
}
bool Transport::input(int i,const Header& h,const uint8_t* p,size_t n){
    if(n<(h.next==TCP?20u:8u)||h.sum(p,n)||(h.next==UDP&&(rd16(p+4)!=n||!rd16(p+6)))){
        ++rejected;++ip.discards;node.decision="IPv6 · ошибочная длина или контрольная сумма транспорта.";
        return true;
    }
    auto remote=endpoint(h.src,i),local=endpoint(h.dst,i);
    if(!local.v||!remote.v){++ip.discards;return true;}
    if(h.next==TCP){
        if(rd16(p)==bgp::port||rd16(p+2)==bgp::port){
            if(auto router=dynamic_cast<Router*>(&node);router&&router->bgpAs){
                router->bgpSegment(h.src,h.dst,h.hops,ecn::get(h.traffic),tcp,remote,local,p,n);
                return true;
            }
        }
        if(p[13]&TCP_SYN)services();
        node.decision="TCP через IPv6 · обработано транспортным стеком.";
        if(tcp.input(remote,local,p,n,ecn::get(h.traffic)))pump();
        else{++rejected;++ip.discards;node.decision="TCP через IPv6 · неверный заголовок.";}
        return true;
    }
    if(rd16(p+2)==DNS_PORT)services();
    node.decision="UDP через IPv6 · доставлено на порт "+std::to_string(rd16(p+2))+".";
    if(udp.input(remote,local,p,n))return true;
    node.decision="UDP через IPv6 · порт закрыт. Отправляем ICMPv6 Port Unreachable.";
    return false;
}
bool Transport::control(int i,const Header& h,const uint8_t* p,size_t n){
    if(n<56||p[0]<1||p[0]>4)return false;
    auto orig=Header::parse(p+8,n-8,true);
    if(!orig||orig->src!=h.dst||!ip.owns(orig->src))return false;
    auto header=Chain::walk(p+8,n-8,Chain::Decode,true);
    if(!header.ok()||(header.next!=TCP&&header.next!=UDP)||header.at+8>std::min(n-8,size_t(40)+orig->length))return false;
    auto l=endpoint(orig->src,i,false),r=endpoint(orig->dst,i,false);
    if(!l.v||!r.v)return false;
    auto q=p+8+header.at;
    if(header.next==UDP){
        while(!history.empty()&&history.front().expires<=timer.now())history.pop_front();
        bool found=false;
        for(auto& d:history)if(d.from==orig->src&&d.to==orig->dst&&d.src==rd16(q)&&d.dst==rd16(q+2)&&
            (header.fragment?d.length>=40u+orig->length-header.at:d.length==40u+orig->length-header.at)&&
            d.length==rd16(q+4)&&d.sum==rd16(q+6)){found=true;break;}
        if(!found)return false;
        if(p[0]==1){++unreachable;node.decision="ICMPv6 · получено сообщение о недоступности UDP.";return true;}
    }
    if(p[0]!=2||p[1])return false;
    const unsigned mtu=rd32(p+4);
    auto route=ip.lookup(orig->dst,scope(r));
    if(!route||mtu<1280||mtu>=40u+orig->length||mtu>=ip.pathMtu(route->port,orig->dst))return false;
    if(header.next==TCP&&(header.at!=40||orig->length<20||!tcp.reducePath(l,r,q,40+orig->length,mtu)))return false;
    ip.rememberMtu(route->port,orig->dst,mtu);
    ++mtuUpdates;node.decision="ICMPv6 · для передачи к "+orig->dst.str()+" принят MTU "+std::to_string(mtu)+".";
    return true;
}
} // namespace net::v6
