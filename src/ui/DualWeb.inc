// RFC 8305, two-family profile. Work on the first routable address per
// family. Race only TCP establishment, so even in a tie only one HTTP
// request or TLS ClientHello reaches an application. No system resolver.
namespace {
using OpenPage=std::function<void(Ipv4,v6::Address,uint32_t,bool)>;
struct WebRace:std::enable_shared_from_this<WebRace>{
    Device& d;
    Host& h;
    Engine& timer;
    quint64 epoch;
    std::weak_ptr<unsigned> life;
    std::string name;
    uint16_t port;
    bool secure;
    OpenPage open;
    struct Attempt {
        bool answered=false,tried=false;
        Ipv4 peer;
        uint32_t id=0;
        bool reused=false;
    } attempt[2];
    bool over=false;
    Ns holdA=0,next=0;
    WebRace(Device& device,const QUrl& url,OpenPage callback)
        :d(device),h(*d.host()),timer(*h.eng),epoch(d.webEpoch),life(d.ipv6->sockets().lifetime),
         name(url.host().toStdString()),port(uint16_t(url.port(url.scheme()=="https"?443:80))),
         secure(url.scheme()=="https"),open(std::move(callback)){}
    v6::Transport* native()const{
        if(life.expired()||!d.ipv6)return nullptr;
        return d.ipv6->activeSockets();
    }
    TcpStack* stack(int family)const{
        if(!family)return &h.tcp;
        auto t=native();return t?&t->tcp:nullptr;
    }
    void close(int family){
        auto& a=attempt[family];
        if(a.id)if(auto tcp=stack(family)){
            tcp->callbacks.erase(a.id);tcp->abortConn(a.id);
        }
        a.id=0;
    }
    bool ended(){
        if(over)return true;
        if(epoch==d.webEpoch)return false;
        over=true;close(0);close(1);return true;
    }
    void fail(){
        if(ended())return;
        over=true;close(0);close(1);
        d.webStatus["state"]="error";
        d.web=attempt[0].tried||attempt[1].tried?
             "Нет ответа по IPv6 и IPv4. Проверьте шлюзы и порт сайта.":
             "Нет доступного адреса сайта. Проверьте DNS, маршруты и записи A и AAAA.";
    }
    void poll(int family){
        if(ended())return;
        auto& a=attempt[family];auto tcp=stack(family);
        if(!a.id||!tcp)return;
        auto i=tcp->conns.find(a.id);
        if(i==tcp->conns.end()||i->second.state==TcpState::Closed){
            tcp->callbacks.erase(a.id);a.id=0;next=0;advance();return;
        }
        if(i->second.state!=TcpState::Established)return;
        over=true;tcp->callbacks.erase(a.id);close(1-family);
        d.webStatus["fallback"]=!family&&attempt[1].tried;
        open(a.peer,family?native()->address(a.peer):v6::Address(),a.id,a.reused);
    }
    void advance(){
        if(ended())return;
        auto now=timer.now();
        if(!native()){attempt[1].id=0;attempt[1].answered=true;next=0;}
        if(next>now&&(attempt[0].id||attempt[1].id))return;
        for(int family:{1,0}){
            auto& a=attempt[family];
            if(!a.answered||!a.peer.v||a.tried)continue;
            if(!family&&!attempt[1].answered&&holdA>now)return;
            a.tried=true;
            auto tcp=stack(family);if(!tcp)continue;
            auto local=family?native()->source(a.peer):h.sourceFor(a.peer);
            if(!local.v)continue;
            if(!secure){
                auto& browser=family?native()->browser:h.browser;
                a.id=browser.take(*tcp,http::connectionKey(local,a.peer,name,port),now);
                if(a.id){a.reused=true;poll(family);return;}
            }
            a.id=tcp->connect(local,a.peer,port);if(!a.id)continue;
            tcp->callbacks[a.id]=[self=shared_from_this(),family]{self->poll(family);};
            next=now+250*MS;
            timer.scheduleFor(&h,250*MS,[self=shared_from_this()]{self->advance();});
            return;
        }
        if(!attempt[0].id&&!attempt[1].id&&attempt[0].answered&&attempt[1].answered)fail();
    }
    void result(int family,const DnsResolver::Result& answer){
        if(ended())return;
        auto& a=attempt[family];a.answered=true;
        if(family){
            if(auto transport=native())a.peer=transport->endpoint(transport->firstAddress(answer));
        }else{
            if(answer.status=="NOERROR")for(auto& record:answer.records)
                if(record.type==RT_A&&record.rdata.size()==4){
                    Ipv4 addr(rd32(record.rdata.data()));
                    if(addr.v&&addr.octet(0)<224&&h.sourceFor(addr).v){a.peer=addr;break;}
                }
            if(a.peer.v&&!attempt[1].answered){
                holdA=timer.now()+50*MS;
                timer.scheduleFor(&h,50*MS,[self=shared_from_this()]{self->advance();});
            }
        }
        advance();
    }
    void begin(){
        auto self=shared_from_this();
        auto resolver=h.resolverAddress();auto nativeDns=native()->resolver();
        if(!nativeDns&&!resolver.v){fail();return;}
        timer.scheduleFor(&h,12*SEC,[self]{self->fail();});
        for(int family:{1,0}){
            if(over)break;
            auto done=[self,family](auto& answer){self->result(family,answer);};
            auto type=family?RT_AAAA:RT_A;
            if(nativeDns&&native()->resolve(name,type,done))continue;
            h.dns.server=resolver;h.dns.lookup(name,type,done);
        }
    }
};
}
