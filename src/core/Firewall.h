// Stateful filtering of transit packets. The lookup sees post-DNAT/pre-SNAT
// addresses on both legs. A failed egress ACL or NAT allocation cannot open a hole.
#pragma once
#include "Frame.h"
#include "Tcp.h"
#include <deque>
#include <map>
#include <tuple>

namespace net::fw {
enum Zone { Closed=0, LAN, WAN, DMZ, VPN, Guest };
enum Action { Inspect, Pass, Drop };
inline std::string name(int z) {
    switch(z){case LAN:return "LAN";case WAN:return "WAN";case DMZ:return "DMZ";
              case VPN:return "VPN";case Guest:return "Гости";default:return "Закрыто";}
}
inline std::string service(int proto){
    switch(proto){case 0:return "IP";case 1:return "ICMP";case 58:return "ICMPv6";case 6:return "TCP";
        case 17:return "UDP";case 50:return "ESP";case 47:return "GRE";default:return "IP "+std::to_string(proto);}
}
struct End {
    int zone=0;
    std::string address;
    uint16_t port=0;
    bool operator<(const End& b)const{return std::tie(zone,address,port)<std::tie(b.zone,b.address,b.port);}
    std::string text()const{
        if(!port)return address;
        return (address.find(':')==std::string::npos?address:"["+address+"]")+":"+std::to_string(port);
    }
};
struct Key {
    int proto=0;
    End src,dst;
    uint32_t query=0; // ICMP Echo identifier AND sequence
    Key reverse()const{return {proto,dst,src,query};}
    bool operator<(const Key& k)const{return std::tie(proto,src,dst,query)<std::tie(k.proto,k.src,k.dst,k.query);}
    std::string text()const{return service(proto)+" "+src.text()+" → "+dst.text();}
};
struct Flow {
    Key key;
    int type=-1;
    uint8_t flags=0;
    uint32_t seq=0,ack=0;
    bool valid=true;
    std::optional<Key> related;
    bool echo(bool back)const{return type==(key.proto==58?(back?129:128):(back?0:8));}
    static Flow parse(int from,int to,std::string src,std::string dst,int proto,const uint8_t* b,size_t n,bool quote=false){
        Flow f;
        auto& k=f.key;k={proto,{from,std::move(src)},{to,std::move(dst)}};
        if(proto==6||proto==17){
            if(n<8){f.valid=false;return f;}
            k.src.port=rd16(b);k.dst.port=rd16(b+2);
            if(!quote){
                if(proto==6){
                    auto h=TcpHdr::parse(b,n);
                    if(!h){f.valid=false;return f;}
                    f.flags=h->flags;f.seq=h->seq;f.ack=h->ack;
                    if((f.flags&TCP_SYN)&&(f.flags&(TCP_RST|TCP_FIN)))f.valid=false;
                }else if(rd16(b+4)<8||rd16(b+4)>n)f.valid=false;
            }
        }else if(proto==1||proto==58){
            if(n<8){f.valid=false;return f;}
            f.type=b[0];
            if(f.echo(true)||f.echo(false)){k.query=rd32(b+4);f.valid=b[1]==0;}
            else if(!quote&&proto==1&&(f.type==3||f.type==11||f.type==12)&&n>=36){
                auto h=Ipv4Hdr::parse(b+8,n-8);
                if(h&&!(h->flagsFrag&0x3fff)&&h->src.str()==k.dst.address){
                    auto inner=parse(to,from,h->src.str(),h->dst.str(),h->proto,b+28,n-28,true);
                    if(inner.valid)f.related=inner.key;
                }
            }
        }
        return f;
    }
};
struct Rule {
    int from=LAN,to=WAN,proto=0,port=0,action=Inspect;
    std::string source,target; // exact address or empty
    uint64_t count=0;
    Rule()=default;
    Rule(int a,int b):from(a),to(b){}
    bool matches(const Key& k)const{
        return k.src.zone==from&&k.dst.zone==to&&
            (!proto||k.proto==proto||(proto==1&&k.proto==58))&&(!port||k.dst.port==port)&&
            (source.empty()||source==k.src.address)&&(target.empty()||target==k.dst.address);
    }
};
enum State { Syn, SynAck, Open, Closing, Datagram, Echo };
struct Session {
    Key key;
    State state=Datagram;
    int rule=-1;
    uint32_t a=0,b=0;
    Ns expires=0;
    uint64_t sent=0,received=0;
    bool finA=false,finB=false;
    const char* text()const{
        switch(state){case Syn:return "SYN";case SynAck:return "SYN, ACK";case Open:return "Установлен";
            case Closing:return "Завершение";case Echo:return "Ожидание ответа";default:return received?"Обмен":"Запрос";}
    }
    void touch(Ns now){
        auto seconds=state==Echo?60:state==Datagram?300:state==Open?7440:state==Closing?30:240;
        expires=now+Ns(seconds)*SEC;
    }
};
struct Result {
    bool allow=false;
    std::string reason;
    int rule=-1;
    Key flow;
    std::optional<Session> change;
    bool remove=false;
};
struct Entry {
    Ns when=0;
    Key key;
    bool pass=false;
    int rule=-1;
    std::string reason;
    int repeat=1;
};
struct Screen {
    bool enabled=false;
    std::map<int,int> zones;
    std::vector<Rule> rules;
    std::map<Key,Session> sessions;
    std::deque<Entry> events;
    uint64_t allowed=0,blocked=0,answers=0;
    Ns nextExpiry=0;
    static constexpr int limit=4096;
    int zone(int port)const{
        if(port<0)return VPN;
        auto it=zones.find(port);
        return it==zones.end()?Closed:it->second;
    }
    void defaults(){
        enabled=true;zones={{0,LAN},{1,WAN},{2,DMZ},{3,Guest}};
        rules={{LAN,WAN},{LAN,DMZ},{LAN,VPN}};clear();
    }
    void clear(){
        sessions.clear();events.clear();nextExpiry=allowed=blocked=answers=0;
        for(auto& rule:rules)rule.count=0;
    }
    void expire(Ns now){
        if(!nextExpiry||nextExpiry>now)return;
        nextExpiry=0;
        for(auto it=sessions.begin();it!=sessions.end();){
            if(it->second.expires<=now){it=sessions.erase(it);continue;}
            if(!nextExpiry||nextExpiry>it->second.expires)nextExpiry=it->second.expires;
            ++it;
        }
    }
    Result decide(const Flow& f,Ns now)const{
        Result r;auto& k=f.key;r.flow=k;
        auto done=[&](bool ok,const std::string& reason){r.allow=ok;r.reason=reason;return r;};
        if(!enabled)return done(true,"Фильтрация выключена.");
        if(!f.valid)return done(false,"Некорректный транспортный заголовок.");
        if(!k.src.zone||!k.dst.zone)return done(false,"У одного из портов закрыта пересылка.");
        auto active=[&](const Key& key)->const Session*{
            auto i=sessions.find(key);
            return i!=sessions.end()&&i->second.expires>now?&i->second:nullptr;
        };
        if(f.related){
            const auto* s=active(*f.related);
            if(!s)s=active(f.related->reverse());
            if(s){r.rule=s->rule;return done(true,"Ошибка ICMP относится к активному сеансу.");}
        }
        auto* current=active(k);
        bool back=!current;
        if(!current)current=active(k.reverse());
        bool syn=(f.flags&(TCP_SYN|TCP_ACK|TCP_RST|TCP_FIN))==TCP_SYN;
        bool synAck=(f.flags&(TCP_SYN|TCP_ACK|TCP_RST|TCP_FIN))==(TCP_SYN|TCP_ACK);
        bool restart=current&&!back&&current->state==Closing&&syn;
        // A new echo request in the opposite direction is not an echo reply.
        if(current&&!restart&&(current->state!=Echo||f.echo(back))){
            auto s=*current;r.rule=s.rule;
            if(k.proto==6){
                bool ack=f.flags&TCP_ACK;
                if(f.flags&TCP_RST){
                    if(s.state==Syn&&(!back||!ack||f.ack!=s.a+1))return done(false,"Сброс не соответствует запросу TCP.");
                    r.remove=true;
                }else if(!back&&syn&&f.seq==s.a&&(s.state==Syn||s.state==SynAck)){
                    // Retransmission of first leg
                }else if(back&&synAck&&f.ack==s.a+1&&(s.state==Syn||f.seq==s.b)){
                    if(s.state!=Open){s.b=f.seq;s.state=SynAck;}
                }else if(s.state==SynAck&&!back&&ack&&!(f.flags&TCP_SYN)&&f.ack==s.b+1&&f.seq==s.a+1){
                    s.state=Open;
                }else if((s.state!=Open&&s.state!=Closing)||!ack||(f.flags&TCP_SYN)){
                    return done(false,"Пакет не соответствует этапу установления TCP.");
                }
                if(f.flags&TCP_FIN){
                    (back?s.finB:s.finA)=true;
                    if(s.finA&&s.finB)s.state=Closing;
                }
            }else if(s.state==Echo&&back)r.remove=true;
            (back?s.received:s.sent)++;s.touch(now);r.change=s;
            return done(true,back?"Ответ в отслеживаемом сеансе.":"Продолжение сеанса.");
        }
        int index=0;
        for(auto& rule:rules){
            if(!rule.matches(k)){++index;continue;}
            r.rule=index;
            if(rule.action==Drop)return done(false,"Запрещено правилом.");
            if(rule.action==Pass)return done(true,"Разрешено без отслеживания ответа.");
            Session s;s.key=k;s.rule=index;s.sent=1;
            if(k.proto==6){
                if(!syn)return done(false,"Новый сеанс TCP должен начинаться с SYN.");
                s.state=Syn;s.a=f.seq;
            }else if(k.proto==17)s.state=Datagram;
            else if((k.proto==1||k.proto==58)&&f.echo(false))s.state=Echo;
            else return done(false,"Для отслеживания нужны TCP, UDP или запрос ping.");
            if(!restart&&sessions.size()>=limit)return done(false,"Таблица сеансов заполнена.");
            s.touch(now);r.change=s;
            return done(true,"Открыт сеанс. Ответ разрешён.");
        }
        if(k.src.zone==k.dst.zone)return done(true,"Передача внутри одной зоны.");
        return done(false,"Нет подходящего правила или активного сеанса.");
    }
    void commit(const Result& r,Ns now){
        if(!enabled)return;
        if(r.allow)++allowed;else ++blocked;
        if(r.rule>=0&&r.rule<int(rules.size()))++rules[r.rule].count;
        if(r.change){
            auto& s=*r.change;
            if(r.allow&&s.key.src.address!=r.flow.src.address)++answers;
            if(r.remove)sessions.erase(s.key);
            else{sessions[s.key]=s;if(!nextExpiry||nextExpiry>s.expires)nextExpiry=s.expires;}
        }
        if(!events.empty()){
            auto& e=events.front();
            if(e.pass==r.allow&&e.rule==r.rule&&e.reason==r.reason&&!(e.key<r.flow)&&!(r.flow<e.key)){
                e.when=now;++e.repeat;return;
            }
        }
        events.push_front({now,r.flow,r.allow,r.rule,r.reason});
        if(events.size()>64)events.pop_back();
    }
    std::string explain(const Result& r)const{
        return "Экран "+name(r.flow.src.zone)+" → "+name(r.flow.dst.zone)+
            (r.rule>=0?" · №"+std::to_string(r.rule+1):"")+(r.allow?" · разрешено. ":" · отброшено. ")+r.reason;
    }
};
}
