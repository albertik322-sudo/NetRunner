// Router methods. Packets use the same queues and capture hooks as user traffic.
using Bytes=std::vector<uint8_t>;
void sendLocalFrame(int i, Ipv4 dst, uint8_t proto, const Bytes& payload, Mac mac, int ttl=1, Mac source={},uint8_t tos=0){
    if(!online(i)||ifaces[i].ip.isZero()||payload.size()>65515)return;
    Bytes pkt(20+payload.size());
    Ipv4Hdr h;h.src=ifaces[i].ip;h.dst=dst;h.ttl=ttl;h.proto=proto;h.tos=tos;
    h.totalLen=uint16_t(pkt.size());h.id=ipIdCounterLocal++;h.flagsFrag=0;h.write(pkt.data());
    std::copy(payload.begin(),payload.end(),pkt.begin()+20);
    if(pkt.size()>ipMtu(i)){
        auto parts=ip4::split(pkt,ipMtu(i));fragmentsSent+=parts.size();
        for(auto& part:parts)ethSend(i,mac,ETH_IPV4,part.data(),part.size(),source);
    }else ethSend(i,mac,ETH_IPV4,pkt.data(),pkt.size(),source);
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
    auto dst=relay.isZero()?msg.clientDestination():relay;
    if(relay.isZero()&&msg.ciaddr.v&&!dst.isLimitedBroadcast()){
        ipSendLocal(dst,PROTO_UDP,udpPacket(ifaces[i].ip,dst,67,68,data),ifaces[i].ip);
    }else if(relay.isZero()){
        auto mac=dst.isLimitedBroadcast()?Mac::broadcast():msg.chaddr;
        sendLocalFrame(i,dst,PROTO_UDP,udpPacket(ifaces[i].ip,dst,67,68,data),mac,64);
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
Bytes relayOption(int i)const{
    auto& p=*ports[i];
    auto name=p.name.substr(0,245);
    Bytes value={1,uint8_t(name.size())};
    value.insert(value.end(),name.begin(),name.end());
    value.insert(value.end(),{2,6});
    value.insert(value.end(),p.mac.b.begin(),p.mac.b.end());
    return value;
}
// Distinguish the switch's option (keep it for the return circuit) from
// this router's own option (remove it here). Bind replies to the request.
struct RelayRecord {
    Ns expires;
    Ipv4 server;
    Bytes option;
    bool downstream;
};
std::map<std::tuple<int,Mac,uint32_t>,RelayRecord> relayRecords;
void handleDhcp(int i,DhcpPkt msg,Ipv4 source,uint16_t sport){
    if(i<0||i>=int(ifaces.size())||sport!=(msg.giaddr.v?67:68))return;
    if(msg.op==2 && !msg.giaddr.isZero()) {
        for(int j=0;j<int(ifaces.size());++j)if(ifaces[j].ip==msg.giaddr && !ifaces[j].helper.isZero()){
            if(source!=ifaces[j].helper)return;
            auto record=relayRecords.find({j,msg.chaddr,msg.xid});
            if(record==relayRecords.end()||record->second.expires<=eng->now()||
               record->second.server!=source||!online(j))return;
            if(auto relay=msg.option(82)){
                if(*relay!=record->second.option)return;
                if(record->second.downstream){
                    if(!ifaces[j].relayTrusted)return;
                }else msg.removeOption(82);
            }
            if(msg.msgType()==DHCP_ACK||msg.msgType()==DHCP_NAK)relayRecords.erase(record);
            decision="DHCP Relay передаёт ответ в сеть клиента.";
            sendDhcp(j,msg);break;
        }
        return;
    }
    if(msg.op!=1||msg.hops>=16)return;
    auto& in=ifaces[i];
    bool stamped=msg.option(82)!=nullptr;
    if(stamped&&!msg.giaddr.v&&!in.relayTrusted){
        decision="DHCP. В запросе с нулевым giaddr есть опция 82. Порт "+ports[i]->name+" не доверяет метке коммутатора.";
        return;
    }
    if(in.ip.isZero())return;
    if(!in.helper.isZero() && msg.giaddr.isZero()){
        msg.giaddr=in.ip;++msg.hops;
        if(relayInformation&&!stamped)msg.addOpt(82,relayOption(i));
        if(msg.msgType()!=DHCP_RELEASE&&msg.msgType()!=DHCP_DECLINE){
            if(relayRecords.size()>=4096){
                for(auto it=relayRecords.begin();it!=relayRecords.end();){
                    if(it->second.expires<=eng->now())it=relayRecords.erase(it);else ++it;
                }
            }
            auto key=std::make_tuple(i,msg.chaddr,msg.xid);
            if(relayRecords.size()>=4096&&!relayRecords.count(key))return;
            auto option=msg.option(82);
            relayRecords[key]={eng->now()+60*SEC,in.helper,option?*option:Bytes{},stamped};
        }
        decision="DHCP Relay добавил giaddr "+in.ip.str()+" и отправил запрос серверу "+in.helper.str()+".";
        sendDhcp(i,msg,in.helper);return;
    }
    // A T1 request and a release arrive directly by unicast even for
    // clients originally configured through a relay.
    auto subnet=msg.giaddr.v?msg.giaddr:(msg.ciaddr.v?msg.ciaddr:in.ip);
    for(auto& [name,pool]:pools){
        if(!pool.poolStart.isZero() && ((pool.poolStart.v^subnet.v)&pool.mask.v)==0){
            pool.serverIp=in.ip;refreshPool(pool);
            auto reply=pool.handle(msg,eng->now(),in.relayTrusted);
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
    if(i>=0&&rd16(p+2)==hsrp::port&&(h.dst.v==hsrp::allRouters||h.dst.v==hsrp::allV2)){
        if(h.ttl==1&&rd16(p)==hsrp::port)receiveStandby(i,h.src,h.dst,p+8,n-8);
        return true;
    }
    if(i>=0&&local&&rd16(p)==67&&rd16(p+2)==68&&wan.count(i)){
        auto& w=wan.at(i);
        if(!w.active||w.released||(!h.dst.isLimitedBroadcast()&&h.dst!=ifaces[i].ip))return true;
        auto msg=DhcpPkt::parse(p+8,n-8);
        if(!msg)return true;
        w.client.handle(*msg,ports[i]->mac);
        if(!w.issue.empty())decision=w.issue;
        else if(w.client.state==DhcpClient::State::Probing)
            decision="DHCP · проверяем "+w.client.offered.str()+" на "+ports[i]->name+" через ARP.";
        return true;
    }
    if(rd16(p+2)==67 && local) {
        auto msg=DhcpPkt::parse(p+8,n-8);
        if(msg)handleDhcp(i,std::move(*msg),h.src,rd16(p));
        return true;
    }
    if(i>=0&&rd16(p+2)==520&&rip&&(local||h.dst.v==ripGroup)){
        if(h.dst.v!=ripGroup||h.ttl==1)receiveRip(i,h.src,p+8,n-8,rd16(p));
        return true;
    }
    return false;
}

struct Network { Ipv4 base,wild; uint32_t area=0; };
bool rip=false;
std::vector<Network> ripNetworks,ospfNetworks;
std::set<int> passiveRip,passiveOspf;
using Prefix=std::pair<uint32_t,uint32_t>;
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
#include "Rip.inc"
#include "Ospf.inc"
#include "EigrpProcess.inc"
#include "Standby.inc"
#include "Border.inc"
#include "Tunnels.inc"

void routingTick(bool restart=false) {
    if(!eng||!powered||(!rip&&!ospfId&&!eigrpAs&&!bgpAs&&tunnels.empty()&&standby.empty()))return;
    if(!tunnels.empty())greTick();
    if(rip)ripTick(restart);
    if(ospfId)ospfTick(restart);
    if(eigrpAs)eigrpTick(restart);
    if(bgpAs)bgpTick();
    if(!tunnels.empty())tunnelTick();
    if(!standby.empty())standbyTick();
    eng->scheduleEpochFor(this,SEC,&routingEpoch,routingEpoch,[this](){routingTick();});
}
void refreshRoutingLinks(){
    // An unrelated port coming up must not interrupt forwarding on a live link.
    for(int i=0;i<int(ifaces.size());++i){
        const auto& in=ifaces[i];
        if(in.arp.empty()&&in.arpPending.empty()&&waiters.empty())continue;
        if(!powered||!online(i))clearArp(i);
    }
    if(!wan.empty())syncWan();
    // Retain unaffected adjacencies, LSAs and learned routes on a link change.
    ++routingEpoch;
    if(ldpChanged)ldpChanged();
    if(!powered){relayRecords.clear();ospfReset(true);eigrpStop();for(auto& it:standby)it.second.restart();bgpStop();for(auto& t:tunnels)t.second.state={};}
    if(eng&&powered&&(rip||ospfId||eigrpAs||bgpAs||!tunnels.empty()||!standby.empty()))
        eng->scheduleEpochFor(this,MS,&routingEpoch,routingEpoch,[this](){routingTick(true);});
}
// A local change to one IGP does not terminate unrelated BGP sockets.
void updateIgp(char origin){
    if(origin=='R'&&!rip)clearRip();
    if(origin=='O'&&!ospfId)ospfReset(true);
    if(origin=='D'&&!eigrpAs)eigrpStop();
    if(origin=='R'&&!rip)learned.erase(std::remove_if(learned.begin(),learned.end(),[&](auto& r){return r.origin==origin;}),learned.end());
    refreshRoutingLinks();
}
void restartRouting(){
    if(!wan.empty())syncWan();
    ++routingEpoch;
    if(ldpChanged)ldpChanged();
    if(!powered){relayRecords.clear();ospfReset(true);eigrpStop();for(auto& it:standby)it.second.restart();bgpStop();for(auto& t:tunnels)t.second.state={};}
    eigrpStop();clearRip();ospfReset();learned.clear();
    if(powered&&bgpAs)bgpStop(true);
    if(eng && powered && (rip||ospfId||eigrpAs||bgpAs||!tunnels.empty()||!standby.empty()))
        eng->scheduleEpochFor(this,MS,&routingEpoch,routingEpoch,[this](){routingTick(true);});
}
