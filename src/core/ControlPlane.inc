// Router methods. Packets use the same queues and capture hooks as user traffic.
using Bytes=std::vector<uint8_t>;
void sendLocalFrame(int i, Ipv4 dst, uint8_t proto, const Bytes& payload, Mac mac, int ttl=1, Mac source={},uint8_t tos=0){
    if(!online(i)||ifaces[i].ip.isZero()||payload.size()>65515)return;
    Bytes pkt(20+payload.size());
    Ipv4Hdr h;h.src=ifaces[i].ip;h.dst=dst;h.ttl=ttl;h.proto=proto;h.tos=tos;
    h.totalLen=uint16_t(pkt.size());h.id=ipIdCounterLocal++;h.write(pkt.data());
    std::copy(payload.begin(),payload.end(),pkt.begin()+20);
    ethSend(i,mac,ETH_IPV4,pkt.data(),pkt.size(),source);
}
static Bytes udpPacket(Ipv4 src,Ipv4 dst,int sport,int dport,const Bytes& data){
    Bytes b(8+data.size());
    wr16(b.data(),sport);wr16(b.data()+2,dport);wr16(b.data()+4,b.size());
    std::copy(data.begin(),data.end(),b.begin()+8);
    wr16(b.data()+6,udpChecksumTx(src,dst,b.data(),b.size()));
    return b;
}
void sendDhcp(int i,const DhcpPkt& msg,Ipv4 relay=Ipv4()){
    Bytes data;msg.write(data);
    auto dst=relay.isZero()?Ipv4(0xffffffff):relay;
    if(relay.isZero()&&msg.msgType()==DHCP_ACK&&msg.ciaddr.v&&!(msg.flags&0x8000)){
        ipSendLocal(msg.ciaddr,PROTO_UDP,udpPacket(ifaces[i].ip,msg.ciaddr,67,68,data),ifaces[i].ip);
    }else if(relay.isZero()){
        sendLocalFrame(i,dst,PROTO_UDP,udpPacket(ifaces[i].ip,dst,67,68,data),Mac::broadcast(),64);
    }else{
        Route rt;if(!lookup(dst,rt))return;
        int out=rt.connected?rt.ifIndex:direct(rt.nextHop);
        if(out>=0) ipSendLocal(dst,PROTO_UDP,udpPacket(ifaces[out].ip,dst,67,67,data));
    }
}
void refreshPool(DhcpServer& pool)const{
    pool.excluded=exclusions;
    for(auto& local:ifaces)if(local.ip.v)pool.excluded.emplace_back(local.ip,local.ip);
    for(auto& entry:standby)if(auto vip=entry.second.vip;vip.v)pool.excluded.emplace_back(vip,vip);
}
void handleDhcp(int i,DhcpPkt msg){
    if(msg.op==2 && !msg.giaddr.isZero()) {
        for(int j=0;j<int(ifaces.size());++j)if(ifaces[j].ip==msg.giaddr && !ifaces[j].helper.isZero()){
            decision="DHCP Relay передаёт ответ в сеть клиента.";
            sendDhcp(j,msg);break;
        }
        return;
    }
    if(msg.op!=1||msg.hops>=16)return;
    auto& in=ifaces[i];
    if(in.ip.isZero())return;
    if(!in.helper.isZero() && msg.giaddr.isZero()){
        msg.giaddr=in.ip;++msg.hops;
        decision="DHCP Relay добавил giaddr "+in.ip.str()+" и отправил запрос серверу "+in.helper.str()+".";
        sendDhcp(i,msg,in.helper);return;
    }
    // A T1 request and a release arrive directly by unicast even for
    // clients originally configured through a relay.
    auto subnet=msg.giaddr.v?msg.giaddr:(msg.ciaddr.v?msg.ciaddr:in.ip);
    for(auto& [name,pool]:pools){
        if(!pool.poolStart.isZero() && ((pool.poolStart.v^subnet.v)&pool.mask.v)==0){
            pool.serverIp=in.ip;refreshPool(pool);
            auto reply=pool.handle(msg,eng->now());
            auto type=msg.msgType();
            decision="DHCP · "+name+". ";
            if(reply)decision+=reply->msgType()==DHCP_NAK?"Запрошенный адрес отклонён.":
                (reply->msgType()==DHCP_OFFER?"Предложен адрес ":"Аренда подтверждена. ")+reply->yiaddr.str();
            else if(type==DHCP_RELEASE)decision+="Клиент освобождает адрес "+msg.ciaddr.str()+".";
            else if(type==DHCP_DECLINE)decision+="Клиент сообщил о конфликте адресов.";
            else if(type==DHCP_DISCOVER&&!pool.availableCount(eng->now()))decision+="Все доступные адреса заняты.";
            else decision+="Запрос не требует ответа.";
            if(reply)sendDhcp(i,*reply,msg.giaddr);
            return;
        }
    }
    decision="Для адреса "+subnet.str()+" нет пула DHCP.";
}
bool controlPacket(int i,const Ipv4Hdr& h,const uint8_t* p,size_t len,bool local){
    if(h.proto==eigrp::proto&&eigrpAs&&(h.dst.v==eigrp::allRouters||local)){
        receiveEigrp(i,h.src,h.dst,p,len);return true;
    }
    if(i>=0&&h.proto==89&&ospfId&&len>=24&&(h.dst.v==0xe0000005||h.dst.v==0xe0000006||local)){
        if(h.ttl==1)receiveOspf(i,h.src,h.dst,p,len);
        return true;
    }
    if(h.proto!=PROTO_UDP||len<8)return false;
    auto n=rd16(p+4);
    if(n<8||n>len||(rd16(p+6)&&udpChecksum(h.src,h.dst,p,n)!=0))return true;
    if(rd16(p+2)==hsrp::port&&h.dst.v==hsrp::allRouters){
        if(h.ttl==1&&rd16(p)==hsrp::port)receiveStandby(i,h.src,p+8,n-8);
        return true;
    }
    if(rd16(p+2)==67 && local) {
        auto msg=DhcpPkt::parse(p+8,n-8);
        if(msg)handleDhcp(i,*msg);
        return true;
    }
    if(rd16(p+2)==520 && rd16(p)==520 && rip && (local||h.dst.v==0xe0000009)){
        receiveRip(i,h.src,p+8,n-8);return true;
    }
    return false;
}

struct Network { Ipv4 base,wild; uint32_t area=0; };
bool rip=false, pendingUpdate=false;
std::vector<Network> ripNetworks,ospfNetworks;
std::set<int> passiveRip,passiveOspf;
using Prefix=std::pair<uint32_t,uint32_t>;
struct Via {Route route; Ns refreshed;};
std::map<Prefix,Via> ripRib;
uint32_t routingEpoch=0;
Ns lastRip=0;
int ospfId=0;
Ipv4 routerId;
const Network* bestSelector(Ipv4 address,const std::vector<Network>& nets)const{
    const Network* match=nullptr;int bits=-1;
    for(auto& n:nets)if(!((address.v^n.base.v)&~n.wild.v)){
        int specificity=0;for(auto v=~n.wild.v;v;v&=v-1)++specificity;
        if(specificity>bits){match=&n;bits=specificity;}
    }
    return match;
}
std::optional<uint32_t> areaFor(int i,const std::vector<Network>& nets)const{
    if(!online(i)||!ifaces[i].vrf.empty()||ifaces[i].ip.isZero())return {};
    if(auto n=bestSelector(ifaces[i].ip,nets))return n->area;
    return {};
}
void installRip(){
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& rt){return rt.origin=='R';}),learned.end());
    for(auto& [_,v]:ripRib)if(v.route.metric<16)learned.push_back(v.route);
}
void sendRip(){
    for(int i=0;i<int(ifaces.size());++i){
        if(!areaFor(i,ripNetworks)||passiveRip.count(i))continue;
        Bytes data{2,2,0,0};
        auto flush=[&](){
            auto dst=Ipv4(0xe0000009);
            sendLocalFrame(i,dst,17,udpPacket(ifaces[i].ip,dst,520,520,data),Mac{{1,0,0x5e,0,0,9}});
            data.resize(4);
        };
        auto add=[&](uint32_t net,uint32_t mask,int metric){
            size_t k=data.size();data.resize(k+20);
            auto p=data.data()+k;wr16(p,2);wr32(p+4,net&mask);wr32(p+8,mask);wr32(p+16,metric);
            if(data.size()==504)flush();
        };
        for(int j=0;j<int(ifaces.size());++j)
            if(i!=j && areaFor(j,ripNetworks))add(ifaces[j].ip.v,ifaces[j].mask.v,1);
        for(auto& [prefix,v]:ripRib)add(prefix.first,prefix.second,v.route.ifIndex==i?16:std::min(v.route.metric+1,16));
        if(data.size()>4)flush();
    }
}
void receiveRip(int i,Ipv4 src,const uint8_t* p,size_t n){
    if(!areaFor(i,ripNetworks)||direct(src)!=i||isOwnAddress(src)||n<4||p[0]!=2||p[1]!=2||(n-4)%20)return;
    decision="Обновление RIPv2 от "+src.str()+". Метрика 16 означает недоступную сеть.";
    bool changed=false;
    for(size_t k=4;k+20<=n;k+=20){
        if(rd16(p+k)!=2)continue;
        uint32_t net=rd32(p+k+4),mask=rd32(p+k+8),metric=rd32(p+k+16);
        if(metric<1||metric>16||(net&~mask)||((~mask)&(~mask+1)))continue;
        bool own=false;
        for(auto& in:ifaces)if(in.vrf.empty()&&!in.ip.isZero()&&in.mask.v==mask&&(in.ip.v&mask)==net)own=true;
        if(own)continue;
        Prefix prefix{net,mask};auto it=ripRib.find(prefix);
        if(it!=ripRib.end()){
            auto& rt=it->second.route;
            if(rt.nextHop!=src && rt.metric<=int(metric))continue;
            if(rt.nextHop==src && rt.metric==int(metric)){
                if(metric<16)it->second.refreshed=eng->now();
                continue;
            }
        }else if(metric==16||ripRib.size()>=4096)continue;
        ripRib[prefix]={{Ipv4(net),Ipv4(mask),src,i,false,120,int(metric),'R'},eng->now()};
        changed=true;
    }
    if(changed){installRip();pendingUpdate=true;}
}
#include "Ospf.inc"
#include "EigrpProcess.inc"
#include "Standby.inc"
#include "Border.inc"
#include "Tunnels.inc"

void routingTick(bool restart=false) {
    if(!eng||!powered||(!rip&&!ospfId&&!eigrpAs&&!bgpAs&&tunnels.empty()&&standby.empty()))return;
    auto now=eng->now();
    if(rip){
        for(auto it=ripRib.begin();it!=ripRib.end();){
            auto& v=it->second;
            if(v.route.metric<16 && (now-v.refreshed>=180*SEC||!areaFor(v.route.ifIndex,ripNetworks))){
                v.route.metric=16;v.refreshed=now;pendingUpdate=true;
            }
            if(v.route.metric==16 && now-v.refreshed>=120*SEC)it=ripRib.erase(it);else ++it;
        }
        if(restart||pendingUpdate||now-lastRip>=30*SEC){
            installRip();sendRip();lastRip=now;pendingUpdate=false;
        }
    }
    if(ospfId)ospfTick(restart);
    if(eigrpAs)eigrpTick(restart);
    if(bgpAs)bgpTick();
    if(!tunnels.empty())tunnelTick();
    if(!standby.empty())standbyTick();
    eng->scheduleEpochFor(this,SEC,&routingEpoch,routingEpoch,[this](){routingTick();});
}
void refreshRoutingLinks(){
    // Retain unaffected adjacencies, LSAs and learned routes on a link change.
    ++routingEpoch;
    if(ldpChanged)ldpChanged();
    if(!powered){ospfReset(true);eigrpStop();for(auto& it:standby)it.second.restart();bgpStop();for(auto& t:tunnels)t.second.state={};}
    if(eng&&powered&&(rip||ospfId||eigrpAs||bgpAs||!tunnels.empty()||!standby.empty()))
        eng->scheduleEpochFor(this,MS,&routingEpoch,routingEpoch,[this](){routingTick(true);});
}
// A local change to one IGP does not terminate unrelated BGP sockets.
void updateIgp(char origin){
    if(origin=='R')ripRib.clear();
    if(origin=='O'&&!ospfId)ospfReset(true);
    if(origin=='D'&&!eigrpAs)eigrpStop();
    if(origin=='R')learned.erase(std::remove_if(learned.begin(),learned.end(),[&](auto& r){return r.origin==origin;}),learned.end());
    refreshRoutingLinks();
}
void restartRouting(){
    ++routingEpoch;
    if(ldpChanged)ldpChanged();
    if(!powered){ospfReset(true);eigrpStop();for(auto& it:standby)it.second.restart();bgpStop();for(auto& t:tunnels)t.second.state={};}
    eigrpStop();ripRib.clear();ospfReset();learned.clear();
    if(powered&&bgpAs)bgpStop(true);
    if(eng && powered && (rip||ospfId||eigrpAs||bgpAs||!tunnels.empty()||!standby.empty()))
        eng->scheduleEpochFor(this,MS,&routingEpoch,routingEpoch,[this](){routingTick(true);});
}
