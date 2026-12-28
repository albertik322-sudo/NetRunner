// A train consists of many outstanding probes. The send interval is independent
// of the receive deadline. The sequence and opaque data survive PAT, even if a
// router translates the ICMP identifier. Only the sending host can score a reply.
constexpr uint16_t seriesId=0x4e52;
constexpr Ns responseWindow=3*SEC;
struct TestHop {
    int wire=0,from=0,to=0,parent=0;
    bool reply=false,received=false,lost=false;
    QString decision;
};

struct Reading {
    Ns sent=0,elapsed=0;
    int forward=0,back=0;
    bool received=false,reached=false,returned=false;
    std::vector<TestHop> hops;
    List path(int number,int& origin) const{
        List ids;
        for(int i=number;i>0&&ids.size()<256;i=hops[i-1].parent){
            origin=hops[i-1].from;ids.prepend(hops[i-1].wire);
        }
        return ids;
    }
    QString diagnose(Network& net,int wire,int source,bool six)const{
        int last=back?back:forward;
        auto discovery=six?QString("NDP"):QString("ARP");
        if(!last){
            auto h=net.get(source)->host();
            if(std::none_of(h->ports.begin(),h->ports.end(),[&](auto& p){return h->carrier(*p);}))return "У отправителя нет активной линии.";
            if(!six&&!h->targetFor().v)return "У отправителя нет адреса IPv4.";
            return "Запрос не вышел из узла. Проверьте шлюз, "+discovery+" и доступность ближайшего порта.";
        }
        const auto& leg=hops[last-1];QString name=net.get(leg.to)->name();
        if(leg.lost||leg.decision.contains("ACL")||leg.decision.contains("TTL")||leg.decision.contains("не найден")||
           leg.decision.contains("не разрешает")||leg.decision.contains("отклонён"))return name+" · "+leg.decision;
        if(wire&&(leg.to==net.cables.at(wire).a||leg.to==net.cables.at(wire).b))
            return name+" · Последний приём рядом с обрывом. Проверьте резервный путь.";
        if(reached&&!back)return "Запрос достиг цели, но ответ не вышел. Проверьте обратный маршрут и "+discovery+".";
        return name+" · Дальше "+(back?"ответ":"запрос")+" не наблюдался в течение 3 с.";
    }
};

struct TestTrace {
    std::vector<Reading> rows;
    struct Ref {int row,hop;};
    std::map<std::pair<int,uint64_t>,Ref> pending;
    int source,target;
    bool six;
    size_t entries=0;
    bool limited=false;
    TestTrace(int a,int b,bool ipv6):source(a),target(b),six(ipv6){}
    static std::vector<uint8_t> payload(uint16_t sequence){
        std::vector<uint8_t> data(32);
        wr32(data.data(),0x4e525431);wr16(data.data()+4,sequence);
        for(unsigned i=6;i<data.size();++i)data[i]=uint8_t('a'+(i+sequence)%26);
        return data;
    }
    int match(const uint8_t* p,size_t n,Ns time)const{
        if(n!=40||p[1]||rd32(p+8)!=0x4e525431)return -1;
        uint16_t seq=rd16(p+6);
        if(!seq||seq>rows.size()||rd16(p+12)!=seq||time<rows[seq-1].sent||time-rows[seq-1].sent>responseWindow)return -1;
        for(unsigned i=6;i<32;++i)if(p[i+8]!=uint8_t('a'+(i+seq)%26))return -1;
        return seq-1;
    }
    void accept(const uint8_t* p,size_t n,Ns time){
        int i=match(p,n,time);
        if(i<0||rd16(p+4)!=seriesId||rows[i].received)return;
        rows[i].received=true;rows[i].elapsed=time-rows[i].sent;
    }
    int decode(uint16_t type,const uint8_t* p,size_t n,Ns time,bool& reply,int depth=0)const{
        if(depth>3)return -1;
        if(type==mpls::etherType){
            auto frame=mpls::Packet::parse(p,n);if(!frame)return -1;
            return decode(ETH_IPV4,frame->payload.data(),frame->payload.size(),time,reply,depth+1);
        }
        if(type==ETH_IPV4){
            auto h=Ipv4Hdr::parse(p,n);
            if(!h||h->totalLen>n||h->totalLen<28||ip4::fragmented(*h))return -1;
            n=h->totalLen-20;p+=20;
            if(h->proto==47){
                uint32_t key=0;uint16_t inner=rd16(p+2);
                size_t at=vpn::greStart(p,n,key,inner);
                return at&&at<n?decode(inner,p+at,n-at,time,reply,depth+1):-1;
            }
            if(six||h->proto!=PROTO_ICMP||(p[0]!=ICMP_ECHO&&p[0]!=ICMP_ECHOREPLY))return -1;
            reply=p[0]==ICMP_ECHOREPLY;
        }else if(type==ETH_IPV6&&six){
            auto h=v6::Header::parse(p,n);if(!h)return -1;
            auto chain=v6::Chain::walk(p,n,v6::Chain::Decode);
            if(!chain.ok()||chain.next!=v6::ICMP||chain.at+8>40u+h->length)return -1;
            n=40u+h->length-chain.at;p+=chain.at;
            if(p[0]!=128&&p[0]!=129)return -1;
            reply=p[0]==129;
        }else return -1;
        return match(p,n,time);
    }
    void send(Network& net,Ipv4 ip,v6::Address ip6){
        rows.emplace_back();rows.back().sent=net.engine.now();
        const auto seq=uint16_t(rows.size());auto body=payload(seq);
        auto src=net.get(source);
        if(six)src->ipv6->sendEcho(ip6,seriesId,seq,body);
        else{
            body.insert(body.begin(),8,0);body[0]=ICMP_ECHO;
            wr16(body.data()+4,seriesId);wr16(body.data()+6,seq);
            wr16(body.data()+2,ipChecksum(body.data(),body.size()));
            src->host()->ipSend(ip,PROTO_ICMP,body);
        }
    }
    void install(Network& net,Ipv4 ip,v6::Address ip6){
        if(six)net.get(source)->ipv6->onEchoReply=[this,&net,ip6](v6::Address from,const uint8_t* p,size_t n){
            if(from==ip6)accept(p,n,net.engine.now());
        };
        else net.get(source)->host()->onEchoReply=[this,&net,ip](Ipv4 from,const uint8_t* p,size_t n){
            if(from==ip)accept(p,n,net.engine.now());
        };
        for(auto& [key,cable]:net.cables)cable.link->lookup=[this,id=key](uint64_t seq){
            auto it=pending.find({id,seq});
            return it==pending.end()?0:((it->second.row+1)<<12)|it->second.hop;
        };
        net.capture=[this,&net](int id,const FrameSight& sight){
            const auto& f=*sight.frame;
            if(f.size()<42)return;
            int at=rd16(f.data()+12)==ETH_VLAN?18:14;bool reply=false;
            int i=decode(rd16(f.data()+at-2),f.data()+at,f.size()-at,sight.time,reply);
            if(i<0)return;
            auto& hops=rows[i].hops;
            if(hops.size()>=2048||entries>=250000){limited=true;return;}
            auto& line=net.cables.at(id);
            int a=sight.dir?line.b:line.a,b=sight.dir?line.a:line.b;
            int parent=(sight.parent>>12)==(i+1)?sight.parent&4095:0;
            auto valid=[&](int n){return n>0&&n<=int(hops.size())&&hops[n-1].to==a&&hops[n-1].reply==reply;};
            if(!valid(parent)){
                // ARP and NDP may have released a queued datagram later.
                parent=0;
                for(int n=int(hops.size());n>0;--n)if(valid(n)&&hops[n-1].received){parent=n;break;}
            }
            hops.push_back({id,a,b,parent,reply,false,sight.lost,{}});++entries;
            pending[{id,sight.serial}]={i,int(hops.size())};
        };
        net.delivery=[this,&net](int wire,uint64_t seq,const std::string& reason){
            auto it=pending.find({wire,seq});if(it==pending.end())return;
            auto& row=rows[it->second.row];
            int n=it->second.hop;pending.erase(it);
            if(net.engine.now()-row.sent>responseWindow)return;
            auto& leg=row.hops[n-1];leg.received=!leg.lost;leg.decision=qs(reason);
            if(!leg.reply&&!row.reached){row.forward=n;row.reached=leg.received&&leg.to==target;}
            if(leg.reply&&!row.returned){row.back=n;row.returned=leg.received&&leg.to==source;}
        };
    }
};
