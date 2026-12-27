// Traditional address translation. A router can use static one-to-one
// mappings, published TCP/UDP ports, and an ACL-selected dynamic rule.
struct Pool { Ipv4 first,last,mask; };
std::map<std::string,Pool> pools;
std::string pool;
std::vector<NatTranslation> forwards;
uint64_t outgoing=0,incoming=0,exhausted=0;
bool failed=false;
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
    insideGlobal=Ipv4();pool.clear();patEnabled=true;table.clear();failed=false;
}
bool canUse(Pool p)const{
    if(!validPool(p))return false;
    for(auto& [a,b]:staticNat)if(b.v>=p.first.v&&b.v<=p.last.v)return false;
    for(auto& f:forwards)if(f.insideGlobal.v>=p.first.v&&f.insideGlobal.v<=p.last.v)return false;
    return true;
}
void age(Ns now){
    table.erase(std::remove_if(table.begin(),table.end(),[&](auto& t){
        return !t.isStatic&&now>=t.lastUsed&&now-t.lastUsed>=(t.proto==0||t.proto==PROTO_TCP?timeoutTcp:t.proto==PROTO_UDP?timeoutUdp:timeoutIcmp);
    }),table.end());
}
uint16_t allocPort(Ipv4 global={},uint8_t proto=0){
    // Never scan indefinitely, even in a deliberately saturated lab.
    for(size_t tries=0;tries<=table.size()+forwards.size()&&tries<63977;++tries){
        uint16_t p=nextPort++;
        if(nextPort>65000)nextPort=1024;
        auto busy=[&](auto& t){return t.igPort==p&&(!proto||t.proto==proto)&&(!global.v||t.insideGlobal==global);};
        if(!std::any_of(forwards.begin(),forwards.end(),busy)&&!std::any_of(table.begin(),table.end(),busy))return p;
    }
    return 0;
}
std::optional<NatTranslation> mapping(bool out,Ipv4 address,uint8_t proto,uint16_t port,Ns now,bool create){
    if(out){
        auto it=staticNat.find(address.v);
        if(it!=staticNat.end())return NatTranslation{address,it->second,0,0,0,now,true};
    }else{
        for(auto& [a,b]:staticNat)if(b==address)return NatTranslation{Ipv4(a),b,0,0,0,now,true};
    }
    auto matches=[&](const NatTranslation& t){
        if((out?t.insideLocal:t.insideGlobal)!=address)return false;
        return !t.proto||(t.proto==proto&&(out?t.ilPort:t.igPort)==port);
    };
    for(auto& rule:forwards)if(matches(rule)){rule.lastUsed=now;return rule;}
    for(auto& t:table)if(matches(t)){t.lastUsed=now;return t;}
    if(!out||!dynamic()||!create||(patEnabled&&!proto))return {};
    Ipv4 global=insideGlobal;
    auto allocation=pools.find(pool);
    if(allocation!=pools.end()){
        global=Ipv4();
        const auto& range=allocation->second;
        if(!validPool(range))return {};
        std::map<Ipv4,int> used;
        for(auto& t:table)++used[t.insideGlobal];
        int capacity=patEnabled?63977:1;
        for(uint32_t v=range.first.v;v<=range.last.v;++v){
            auto addr=Ipv4(v);
            if(used[addr]<capacity){global=addr;capacity=used[addr];if(!capacity)break;}
        }
    }
    auto allocated=global.v&&patEnabled?allocPort(global,proto):0;
    if(table.size()>=8192||!global.v||(patEnabled&&!allocated)){
        ++exhausted;failed=true;return {};
    }
    table.push_back({address,global,uint16_t(patEnabled?port:0),uint16_t(allocated),uint8_t(patEnabled?proto:0),now,false});
    return table.back();
}
static void ipSum(uint8_t* p){
    wr16(p+10,0);wr16(p+10,ipChecksum(p,20));
}
static uint16_t adjust(uint16_t sum,uint16_t oldWord,uint16_t newWord){
    uint32_t v=uint16_t(~sum)+uint16_t(~oldWord)+uint32_t(newWord);
    while(v>>16)v=(v&65535)+(v>>16);
    return uint16_t(~v);
}
// ICMP errors quote the sender's IP header and at least eight bytes. Restore
// the tuple in that quote so the receiving host can identify its socket.
bool quoted(uint8_t* quote,size_t size,Ns now,bool out,Ipv4& mapped){
    if(size<28)return false;
    auto h=Ipv4Hdr::parse(quote,size);
    if(!h||(h->flagsFrag&0x1fff))return false;
    uint8_t proto=h->proto;
    size_t field=out?2:0;
    auto body=quote+20;
    if(proto==PROTO_ICMP&&(body[0]==ICMP_ECHO||body[0]==ICMP_ECHOREPLY))field=4;
    else if(proto!=PROTO_TCP&&proto!=PROTO_UDP)return false;
    auto old=out?h->dst:h->src;
    auto oldPort=rd16(body+field);
    auto t=mapping(out,old,proto,oldPort,now,false);
    if(!t)return false;
    mapped=out?t->insideGlobal:t->insideLocal;
    auto port=t->proto?(out?t->igPort:t->ilPort):oldPort;
    size_t offset=proto==PROTO_UDP?6:proto==PROTO_TCP?16:2;
    if(size>=22+offset){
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
    wr32(quote+(out?16:12),mapped.v);wr16(body+field,port);ipSum(quote);
    return true;
}
bool translate(std::vector<uint8_t>& pkt,Ns now,bool out,bool enabled){
    failed=false;
    auto h=Ipv4Hdr::parse(pkt.data(),pkt.size());
    if(!h||h->totalLen>pkt.size()||h->totalLen<20||(h->flagsFrag&0x3fff))return false;
    auto l4=pkt.data()+20;size_t len=h->totalLen-20;
    uint8_t proto=h->proto;
    if((proto==PROTO_TCP&&len<20)||((proto==PROTO_ICMP||proto==PROTO_UDP)&&len<8))return false;
    age(now);
    Ipv4 mapped;
    if(proto==PROTO_ICMP&&(l4[0]==ICMP_DEST_UNREACH||l4[0]==ICMP_TIME_EXCEEDED)){
        if(!quoted(l4+8,len-8,now,out,mapped))return false;
    }else{
        auto address=out?h->src:h->dst;
        bool echo=proto==PROTO_ICMP&&(l4[0]==ICMP_ECHO||l4[0]==ICMP_ECHOREPLY);
        int field=echo?4:out?0:2;
        uint8_t key=echo||proto==PROTO_UDP||proto==PROTO_TCP?proto:0;
        auto rule=mapping(out,address,key,key?rd16(l4+field):0,now,enabled);
        if(!rule)return false;
        mapped=out?rule->insideGlobal:rule->insideLocal;
        if(rule->proto)wr16(l4+field,out?rule->igPort:rule->ilPort);
    }
    if(out){++outgoing;wr32(pkt.data()+12,mapped.v);}else{++incoming;wr32(pkt.data()+16,mapped.v);}
    ipSum(pkt.data());
    auto src=out?mapped:h->src,dst=out?h->dst:mapped;
    if(proto==PROTO_TCP){wr16(l4+16,0);wr16(l4+16,tcpChecksum(src,dst,l4,len));}
    if(proto==PROTO_UDP&&rd16(l4+6)){wr16(l4+6,0);wr16(l4+6,udpChecksumTx(src,dst,l4,len));}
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
