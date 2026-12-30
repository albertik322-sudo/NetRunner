// Traditional address translation. A router can use static one-to-one
// mappings, published TCP/UDP ports, and an ACL-selected dynamic rule.
struct Pool { Ipv4 first,last,mask; };
std::map<std::string,Pool> pools;
std::string pool;
std::vector<NatTranslation> forwards;
uint64_t outgoing=0,incoming=0,exhausted=0;
bool failed=false,invalidPacket=false,hairpin=false;
uint64_t reflected=0;
Ns timeoutTcp=24*3600*SEC,timeoutUdp=300*SEC,timeoutIcmp=60*SEC;
static bool addressOk(Ipv4 a){return a.octet(0)!=0&&a.octet(0)!=127&&a.octet(0)<224;}
static bool validPool(Pool p){
    auto inv=~p.mask.v;
    return addressOk(p.first)&&addressOk(p.last)&&inv>=3&&!(inv&(inv+1))&&p.mask.v&&p.first.v<=p.last.v&&
           p.last.v-p.first.v<4096&&!((p.first.v^p.last.v)&p.mask.v)&&(p.first.v&inv)&&(p.last.v&inv)!=inv;
}
bool poolAccepts(Ipv4 ip)const{
    auto found=pools.find(pool);
    return found!=pools.end()&&ip.v>=found->second.first.v&&ip.v<=found->second.last.v;
}
bool owns(Ipv4 addr)const{
    if(!addr.v)return false;
    for(const auto& [_,v]:staticNat)if(addr==v)return true;
    for(auto& rule:forwards)if(rule.insideGlobal==addr)return true;
    return poolAccepts(addr);
}
bool publish(Ipv4 local,Ipv4 global,int proto=0,int inPort=0,int outPort=0,bool erase=false){
    if(!addressOk(local)||!addressOk(global)||local==global)return false;
    if(proto&&(proto!=PROTO_TCP&&proto!=PROTO_UDP))return false;
    if(proto&&(inPort<1||inPort>65535||outPort<1||outPort>65535))return false;
    auto same=[&](auto& t){
        return t.insideGlobal==global&&t.proto==proto&&t.igPort==outPort&&t.insideLocal==local&&t.ilPort==inPort;
    };
    if(erase){
        if(!proto){
            auto it=staticNat.find(local.v);
            if(it!=staticNat.end()&&it->second==global)staticNat.erase(it);
        }else forwards.erase(std::remove_if(forwards.begin(),forwards.end(),same),forwards.end());
        return true;
    }
    if(poolAccepts(global))return false;
    for(auto& [a,b]:staticNat){
        if(!proto&&a==local.v&&b==global)return true;
        if(b==global||a==local.v)return false;
    }
    for(auto& rule:forwards){
        if(same(rule))return true;
        if(!proto||proto==rule.proto){
            if(rule.insideGlobal==global&&(!proto||rule.igPort==outPort))return false;
            if(rule.insideLocal==local&&(!proto||rule.ilPort==inPort))return false;
        }
    }
    if(forwards.size()+staticNat.size()>=2048||(!proto&&insideGlobal==global))return false;
    if(!proto)staticNat[local.v]=global;
    else forwards.push_back({local,global,uint16_t(inPort),uint16_t(outPort),uint8_t(proto),0,true});
    // A configured static reservation wins over an older dynamic mapping.
    table.erase(std::remove_if(table.begin(),table.end(),[&](auto& t){
        return (!proto||!t.proto||proto==t.proto)&&((t.insideGlobal==global&&(!proto||!t.proto||t.igPort==outPort))||
                (t.insideLocal==local&&(!proto||!t.proto||t.ilPort==inPort)));
    }),table.end());
    return true;
}
bool dynamic()const{return insideGlobal.v||!pool.empty();}
void clearDynamic(){
    insideGlobal=Ipv4();pool.clear();patEnabled=true;table.clear();failed=false;nextExpiry=0;
}
bool canUse(Pool p)const{
    if(!validPool(p))return false;
    for(auto& [a,b]:staticNat)if(b.v>=p.first.v&&b.v<=p.last.v)return false;
    for(auto& f:forwards)if(f.insideGlobal.v>=p.first.v&&f.insideGlobal.v<=p.last.v)return false;
    return true;
}
#include "NatSessions.inc"
bool busy(Ipv4 global,uint8_t proto,uint16_t p)const{
    auto conflict=[&](const auto& t){
        return t.igPort==p&&(!proto||t.proto==proto)&&(!global.v||t.insideGlobal==global);
    };
    return std::any_of(forwards.begin(),forwards.end(),conflict)||std::any_of(table.begin(),table.end(),conflict);
}
uint16_t allocPort(Ipv4 global={},uint8_t proto=0,uint16_t source=0){
    // No collision with static forwarding. Keep well-known local services
    // out of the PAT range. Parity is useful for paired RTP and RTCP.
    if(preservePort&&source>=1024&&!busy(global,proto,source))return source;
    bool sameParity=parity&&source&&proto==PROTO_UDP;
    const auto choices=std::min<size_t>(table.size()+forwards.size()+1,sameParity?32256:64512);
    for(size_t tries=0;tries<choices;++tries){
        if(nextPort<1024)nextPort=1024;
        if(sameParity&&((nextPort^source)&1)){
            ++nextPort;
            if(nextPort<1024)nextPort=1024;
        }
        uint16_t p=nextPort++;
        if(!busy(global,proto,p))return p;
    }
    return 0;
}
struct Binding {
    Ipv4 insideLocal,insideGlobal;
    uint16_t ilPort,igPort;
    uint8_t proto;
};
std::optional<Binding> mapping(bool out,Ipv4 address,uint8_t proto,uint16_t port,Ns now,bool create,
                               bool refresh=true,Ipv4 remote={},uint16_t remotePort=0,uint8_t flags=0){
    if(out){
        auto it=staticNat.find(address.v);
        if(it!=staticNat.end())return Binding{address,it->second,0,0,0};
    }else{
        for(auto& [a,b]:staticNat)if(b==address)return Binding{Ipv4(a),b,0,0,0};
    }
    auto matches=[&](const NatTranslation& t){
        if((out?t.insideLocal:t.insideGlobal)!=address)return false;
        return !t.proto||(t.proto==proto&&(out?t.ilPort:t.igPort)==port);
    };
    auto use=[&](NatTranslation& t)->std::optional<Binding>{
        if(!out&&!admits(t,remote,remotePort)){
            ++rejected;refused=true;return {};
        }
        if(!refresh&&!out&&t.proto&&!t.isStatic&&!t.peers.count({remote,remotePort})){
            ++rejected;refused=true;return {};
        }
        if(refresh&&!observe(t,out,remote,remotePort,flags,now))return {};
        return Binding{t.insideLocal,t.insideGlobal,t.ilPort,t.igPort,t.proto};
    };
    for(auto& rule:forwards)if(matches(rule))return use(rule);
    for(auto& t:table)if(matches(t))return use(t);
    if(!out||!dynamic()||!create||(patEnabled&&!proto))return {};
    // A client may still retransmit FIN after the WAN lease was
    // released. Don't allocate an unrelated port (RFC 5382 section 5).
    if(patEnabled&&proto==PROTO_TCP&&(flags&(TCP_FIN|TCP_RST))){
        orphanClose();return {};
    }
    if(table.size()>=maxEntries){++exhausted;failed=true;return {};}
    Ipv4 global=insideGlobal;
    auto allocation=pools.find(pool);
    if(allocation!=pools.end()){
        global=Ipv4();
        const auto& range=allocation->second;
        if(!validPool(range))return {};
        std::map<Ipv4,int> used;
        for(auto& t:table){
            if(patEnabled&&paired&&t.insideLocal==address){global=t.insideGlobal;break;}
            if(!patEnabled||t.proto==proto)++used[t.insideGlobal];
        }
        if(!global.v){
            int capacity=patEnabled?64512:1;
            for(uint32_t v=range.first.v;v<=range.last.v;++v){
                auto addr=Ipv4(v);
                if(used[addr]<capacity){global=addr;capacity=used[addr];if(!capacity)break;}
            }
        }
    }
    auto allocated=global.v&&patEnabled?allocPort(global,proto,port):0;
    if(!global.v||(patEnabled&&!allocated)){++exhausted;failed=true;return {};}
    table.emplace_back(address,global,uint16_t(patEnabled?port:0),uint16_t(allocated),
                       uint8_t(patEnabled?proto:0),now,false);
    auto createdBinding=use(table.back());
    if(!createdBinding)table.pop_back();else ++created;
    return createdBinding;
}
static void ipSum(uint8_t* p,size_t headerLength=Ipv4Hdr::LEN){
    wr16(p+10,0);wr16(p+10,ipChecksum(p,headerLength));
}
static uint16_t adjust(uint16_t sum,uint16_t oldWord,uint16_t newWord){
    uint32_t v=uint16_t(~sum)+uint16_t(~oldWord)+uint32_t(newWord);
    while(v>>16)v=(v&65535)+(v>>16);
    return uint16_t(~v);
}
// ICMP errors quote the sender's IP header and at least eight bytes. Restore
// the tuple in that quote so the receiving host can identify its socket.
bool quoted(uint8_t* quote,size_t size,Ns now,bool out,Ipv4 outer,Ipv4& mapped){
    // Unlike the outer IPv4 packet, a quote can include options and end
    // before Total Length. Skip the options without altering them (RFC 5508 §4.1).
    if(size<Ipv4Hdr::LEN||(quote[0]>>4)!=4)return false;
    const size_t ihl=(quote[0]&15)*4;
    size=std::min<size_t>(size,rd16(quote+2));
    if(ihl<Ipv4Hdr::LEN||size<ihl+8||(rd16(quote+6)&0x1fff)||ipChecksum(quote,ihl))return false;
    const auto src=Ipv4(rd32(quote+12)),dst=Ipv4(rd32(quote+16));
    if(src!=outer)return false;
    uint8_t proto=quote[9];
    size_t field=out?2:0;
    auto body=quote+ihl;
    if(proto==PROTO_ICMP&&(body[0]==ICMP_ECHO||body[0]==ICMP_ECHOREPLY))field=4;
    else if(proto!=PROTO_TCP&&proto!=PROTO_UDP)return false;
    auto old=out?dst:src;
    auto oldPort=rd16(body+field);
    auto peer=out?src:dst;
    auto service=proto==PROTO_ICMP?0:rd16(body+(out?0:2));
    auto t=mapping(out,old,proto,oldPort,now,false,false,peer,service);
    if(!t)return false;
    mapped=out?t->insideGlobal:t->insideLocal;
    auto port=t->proto?(out?t->igPort:t->ilPort):oldPort;
    size_t offset=proto==PROTO_UDP?6:proto==PROTO_TCP?16:2;
    if(size>=ihl+offset+2){
        auto value=rd16(body+offset);
        if(value||proto!=PROTO_UDP){
            if(proto!=PROTO_ICMP){
                value=adjust(value,uint16_t(old.v>>16),uint16_t(mapped.v>>16));
                value=adjust(value,uint16_t(old.v),uint16_t(mapped.v));
            }
            value=adjust(value,oldPort,port);
            wr16(body+offset,!value&&proto==PROTO_UDP?65535:value);
        }
    }
    wr32(quote+(out?16:12),mapped.v);wr16(body+field,port);ipSum(quote,ihl);
    return true;
}
bool translate(std::vector<uint8_t>& pkt,Ns now,bool out,bool enabled){
    failed=invalidPacket=refused=false;
    auto h=Ipv4Hdr::parse(pkt.data(),pkt.size());
    if(!h||h->totalLen>pkt.size()||h->totalLen<20||(h->flagsFrag&0x3fff))return false;
    auto l4=pkt.data()+20;size_t len=h->totalLen-20;
    uint8_t proto=h->proto;
    // Do not turn a corrupted packet into a valid one by recomputing a
    // checksum across corrupt data. Zero UDP checksum remains legal in IPv4.
    if((proto==PROTO_TCP&&(!TcpHdr::parse(l4,len)||tcpChecksum(h->src,h->dst,l4,len)))||
       (proto==PROTO_UDP&&(len<8||rd16(l4+4)<8||rd16(l4+4)>len||
          (rd16(l4+6)&&udpChecksum(h->src,h->dst,l4,rd16(l4+4)))))||
       (proto==PROTO_ICMP&&(len<8||ipChecksum(l4,len)))){
        invalidPacket=true;return false;
    }
    age(now);
    Ipv4 mapped;
    if(proto==PROTO_ICMP&&(l4[0]==ICMP_DEST_UNREACH||l4[0]==ICMP_TIME_EXCEEDED||l4[0]==12)){
        // ICMP errors must not refresh the original NAT binding (RFC 5508).
        size_t quotedLength=len-8;
        if(l4[5]&&size_t(l4[5])*4<quotedLength)quotedLength=4*l4[5];
        if(quotedLength<28)return false;
        auto innerDst=Ipv4(rd32(l4+24));
        if(!quoted(l4+8,quotedLength,now,out,h->dst,mapped))return false;
        if(out&&h->src!=innerDst){
            auto own=mapping(true,h->src,0,0,now,false,false);
            if(own)mapped=own->insideGlobal;
            else if(insideGlobal.v)mapped=insideGlobal;
        }
    }else{
        auto address=out?h->src:h->dst;
        // An Echo Request addressed to the router is not a reply, even
        // when an outside host happens to use our active translated ID.
        // A whole-address NAT still applies to requests in both directions.
        bool echo=proto==PROTO_ICMP&&l4[0]==(out?ICMP_ECHO:ICMP_ECHOREPLY);
        int field=echo?4:out?0:2;
        uint8_t key=echo||proto==PROTO_UDP||proto==PROTO_TCP?proto:0;
        auto rule=mapping(out,address,key,key?rd16(l4+field):0,now,enabled,true,out?h->dst:h->src,
                          (proto==PROTO_TCP||proto==PROTO_UDP)?rd16(l4+(out?2:0)):0,proto==PROTO_TCP?l4[13]:0);
        if(!rule)return false;
        mapped=out?rule->insideGlobal:rule->insideLocal;
        if(rule->proto)wr16(l4+field,out?rule->igPort:rule->ilPort);
    }
    if(out){++outgoing;wr32(pkt.data()+12,mapped.v);}else{++incoming;wr32(pkt.data()+16,mapped.v);}
    ipSum(pkt.data());
    auto src=out?mapped:h->src,dst=out?h->dst:mapped;
    if(proto==PROTO_TCP){wr16(l4+16,0);wr16(l4+16,tcpChecksum(src,dst,l4,len));}
    if(proto==PROTO_UDP&&rd16(l4+6)){wr16(l4+6,0);wr16(l4+6,udpChecksumTx(src,dst,l4,rd16(l4+4)));}
    if(proto==PROTO_ICMP){wr16(l4+2,0);wr16(l4+2,ipChecksum(l4,len));}
    return true;
}
bool translateOut(std::vector<uint8_t>& pkt,Ns now,bool allowDynamic=true){return translate(pkt,now,true,allowDynamic);}
bool translateIn(std::vector<uint8_t>& pkt,Ns now){return translate(pkt,now,false,true);}
std::string translationsStr()const{
    std::string out="Pro    Inside global        Inside local\n";
    for(auto& [local,global]:staticNat)out+="ip    "+global.str()+"    "+Ipv4(local).str()+"    static\n";
    auto describe=[&](const NatTranslation& t){
        std::string pr=t.proto==PROTO_TCP?"tcp":t.proto==PROTO_UDP?"udp":t.proto==PROTO_ICMP?"icmp":"ip";
        auto port=[&](int p){return t.proto?":"+std::to_string(p):std::string();};
        out+=pr+"   "+t.insideGlobal.str()+port(t.igPort)+"   "+t.insideLocal.str()+port(t.ilPort)+(t.isStatic?"   static\n":"\n");
    };
    for(auto& t:forwards)describe(t);
    for(auto& t:table)describe(t);
    return out;
}
