// Stateful filtering of transit packets. The lookup sees post-DNAT/pre-SNAT
// addresses on both legs. A failed egress ACL or NAT allocation cannot open a hole.
#pragma once
#include "Frame.h"
#include "Tcp.h"
#include "Ip6Packet.h"
#include <charconv>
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
// UDP/69 merely starts a transfer. Match a single server-selected TID to
// this client's exact socket, both zones, and the original server address.
// TFTP payload validation proper remains in the endpoint implementation.
struct Tftp {
    enum Type { None,Read,Write,Data,Ok,Error,Options };
    Type type=None;
    unsigned options=0;
    bool request()const{return type==Read||type==Write;}
    bool accepts(Tftp first)const{
        if(!request())return false;
        if(first.type==Error)return true;
        if(first.type==Options)return first.options&&!(first.options&~options);
        return type==Read?first.type==Data:first.type==Ok;
    }
    static Tftp parse(const uint8_t* p,size_t n,uint16_t destination){
        if(n<4||p[0]||!p[1]||p[1]>6)return {};
        const auto type=Type(p[1]);
        if(type==Data)return n<=516&&rd16(p+2)==1?Tftp{type}:Tftp{};
        if(type==Ok)return n==4&&!rd16(p+2)?Tftp{type}:Tftp{};
        if(n>512||p[n-1]!=0)return {};
        if(type==Error)return n>=5?Tftp{type}:Tftp{};
        size_t i=2;
        auto token=[&](){
            std::string result;
            while(i<n&&p[i]){
                auto c=p[i++];result+=char(c>='A'&&c<='Z'?c+32:c);
            }
            if(i<n)++i;
            return result;
        };
        if(type==Read||type==Write){
            if(destination!=69||token().empty())return {};
            auto mode=token();if(mode!="octet"&&mode!="netascii")return {};
        }
        unsigned mask=0;
        while(i<n){
            auto key=token(),value=token();
            auto bit=key=="blksize"?1u:key=="timeout"?2u:key=="tsize"?4u:key=="windowsize"?8u:0u;
            if(!bit||(bit&mask)||value.empty()||value.find_first_not_of("0123456789")!=std::string::npos)return {};
            mask|=bit;
        }
        return {type,mask};
    }
};
struct Flow {
    Tftp tftp;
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
        // Incomplete transport headers in ICMP quotes are normal. A whole
        // IPv4 segment must pass checksum validation before creating state.
        if(!quote&&(proto==6||proto==17||proto==1)&&k.src.address.find(':')==std::string::npos){
            auto a=Ipv4::parse(k.src.address),bip=Ipv4::parse(k.dst.address);
            if(!a||!bip||(proto==1&&ipChecksum(b,n))||
               (proto==6&&tcpChecksum(*a,*bip,b,n))||
               (proto==17&&n>=8&&rd16(b+6)&&rd16(b+4)>=8&&rd16(b+4)<=n&&udpChecksum(*a,*bip,b,rd16(b+4)))){
                f.valid=false;return f;
            }
        }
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
                else f.tftp=Tftp::parse(b+8,rd16(b+4)-8,k.dst.port);
            }
        }else if(proto==1||proto==58){
            if(n<8){f.valid=false;return f;}
            f.type=b[0];
            if(f.echo(true)||f.echo(false)){k.query=rd32(b+4);f.valid=b[1]==0;}
            else if(!quote&&proto==1&&(f.type==3||f.type==11||f.type==12)&&n>=36){
                auto h=Ipv4Hdr::parse(b+8,n-8);
                if(h&&h->totalLen>=28&&!(h->flagsFrag&0x1fff)&&h->src.str()==k.dst.address){
                    auto inner=parse(to,from,h->src.str(),h->dst.str(),h->proto,b+28,n-28,true);
                    if(inner.valid)f.related=inner.key;
                }
            }
        }
        return f;
    }
};
// Compile network prefixes at configuration time. Empty fields remain
// dual-stack wildcards. /0 deliberately matches only its address family.
struct Prefix {
    int bits=-1;
    Ipv4 network;
    v6::Address network6;
    bool ipv6=false;
    bool configure(const std::string& field){
        bits=-1;auto cut=field.find('/');
        if(cut==std::string::npos)return true;
        int n=-1;
        auto end=field.data()+field.size();
        auto parsed=std::from_chars(field.data()+cut+1,end,n);
        if(parsed.ec!=std::errc{}||parsed.ptr!=end||n<0)return false;
        const auto base=field.substr(0,cut);
        ipv6=base.find(':')!=std::string::npos;
        if(ipv6){
            auto ip=v6::Address::parse(base);
            if(!ip||ip->multicast()||n>128||ip->network(n)!=*ip)return false;
            network6=*ip;
        }else{
            auto ip=Ipv4::parse(base);
            if(!ip||ip->octet(0)>=224||n>32||(ip->v&~maskBits(n)))return false;
            network=*ip;
        }
        bits=n;return true;
    }
    bool matches(const std::string& field,const std::string& value)const{
        if(bits<0)return field.empty()||field==value;
        if((value.find(':')!=std::string::npos)!=ipv6)return false;
        if(ipv6){
            auto v=v6::Address::parse(value);return v&&network6.contains(*v,bits);
        }
        auto v=Ipv4::parse(value);return v&&(v->v&maskBits(bits))==network.v;
    }
};
struct Rule {
    int from=LAN,to=WAN,proto=0,port=0,action=Inspect;
    std::string source,target; // host, network prefix or any
    Prefix srcRange,dstRange;
    int portEnd=0;
    bool tftp=false;
    bool compile(){
        return srcRange.configure(source)&&dstRange.configure(target)&&
               (!portEnd||((proto==6||proto==17)&&port>0&&portEnd>=port&&portEnd<=65535))&&
               (!tftp||(proto==17&&port==69&&(!portEnd||portEnd==69)&&action==Inspect));
    }
    uint64_t count=0;
    Rule()=default;
    Rule(int a,int b):from(a),to(b){}
    bool matches(const Key& k)const{
        return k.src.zone==from&&k.dst.zone==to&&
            (!proto||k.proto==proto||(proto==1&&k.proto==58))&&
            (!port||(k.dst.port>=port&&k.dst.port<=(portEnd?portEnd:port)))&&
            srcRange.matches(source,k.src.address)&&dstRange.matches(target,k.dst.address);
    }
};
enum State { Syn, SynAck, Open, Closing, Datagram, Echo };
struct Timeouts {
    uint32_t handshake=240,open=7440,closing=30,udp=300,exchange=300,icmp=60;
    bool operator==(const Timeouts& t)const{
        return handshake==t.handshake&&open==t.open&&closing==t.closing&&udp==t.udp&&exchange==t.exchange&&icmp==t.icmp;
    }
};
struct Session {
    Key key;
    State state=Datagram;
    int rule=-1;
    uint32_t a=0,b=0;
    Ns expires=0;
    uint64_t sent=0,received=0;
    bool finA=false,finB=false,transfer=false;
    Tftp expect;
    Ns expectUntil=0;
    const char* text()const{
        if(transfer)return "TFTP · данные";
        if(expect.request())return "TFTP · ожидание порта";
        switch(state){case Syn:return "SYN";case SynAck:return "SYN, ACK";case Open:return "Установлен";
            case Closing:return "Завершение";case Echo:return "Ожидание ответа";default:return received?"Обмен":"Запрос";}
    }
    void touch(Ns now,const Timeouts& t){
        auto seconds=state==Echo?t.icmp:state==Datagram?(received?t.exchange:t.udp):
                     state==Open?t.open:state==Closing?t.closing:t.handshake;
        expires=now+Ns(seconds)*SEC;
    }
};
struct Result {
    bool allow=false;
    std::string reason;
    int rule=-1;
    Key flow;
    std::optional<Session> change;
    std::optional<Key> consume;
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
    size_t maxSessions=limit;
    Timeouts timeouts;
    uint64_t relatedTransfers=0,expired=0;
    int zone(int port)const{
        if(port<0)return VPN;
        auto it=zones.find(port);
        return it==zones.end()?Closed:it->second;
    }
    void defaults(){
        timeouts=Timeouts{};maxSessions=limit;
        enabled=true;zones={{0,LAN},{1,WAN},{2,DMZ},{3,Guest}};
        rules={{LAN,WAN},{LAN,DMZ},{LAN,VPN}};clear();
    }
    void clear(){
        sessions.clear();events.clear();nextExpiry=allowed=blocked=answers=0;
        relatedTransfers=expired=0;
        for(auto& rule:rules)rule.count=0;
    }
    void expire(Ns now){
        if(!nextExpiry||nextExpiry>now)return;
        nextExpiry=0;
        for(auto it=sessions.begin();it!=sessions.end();){
            if(it->second.expires<=now){++expired;it=sessions.erase(it);continue;}
            if(it->second.expectUntil<=now)it->second.expect={};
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
        // A TFTP response is the first packet of a second UDP flow. Only
        // expect it for a specifically inspected request, once, in reverse.
        if(!current&&k.proto==17&&k.src.port&&k.src.port!=69&&f.tftp.type!=Tftp::None){
            auto original=k.reverse();original.dst.port=69;
            auto parent=active(original);
            if(parent&&parent->expect.accepts(f.tftp)&&now<parent->expectUntil){
                r.rule=parent->rule;
                if(sessions.size()>=maxSessions)return done(false,"Таблица сеансов заполнена.");
                Session s;s.key=k.reverse();s.state=Datagram;s.rule=r.rule;s.received=1;
                s.transfer=true;s.touch(now,timeouts);r.change=s;r.consume=original;
                return done(true,"TFTP · сервер выбрал порт "+std::to_string(k.src.port)+" для запрошенной передачи.");
            }
        }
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
            if(k.proto==17&&s.rule>=0&&s.rule<int(rules.size())&&rules[s.rule].tftp&&!s.transfer){
                if(!back&&f.tftp.request()){s.expect=f.tftp;s.expectUntil=now+300*SEC;}
                if(back)s.expect={};
            }
            (back?s.received:s.sent)++;s.touch(now,timeouts);r.change=s;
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
            }else if(k.proto==17){
                s.state=Datagram;
                if(rule.tftp&&f.tftp.request()){s.expect=f.tftp;s.expectUntil=now+300*SEC;}
            }
            else if((k.proto==1||k.proto==58)&&f.echo(false))s.state=Echo;
            else return done(false,"Для отслеживания нужны TCP, UDP или запрос ping.");
            if(!restart&&sessions.size()>=maxSessions)return done(false,"Таблица сеансов заполнена.");
            s.touch(now,timeouts);r.change=s;
            return done(true,"Открыт сеанс. Ответ разрешён.");
        }
        if(k.src.zone==k.dst.zone)return done(true,"Передача внутри одной зоны.");
        return done(false,"Нет подходящего правила или активного сеанса.");
    }
    void commit(const Result& r,Ns now){
        if(!enabled)return;
        if(r.allow)++allowed;else ++blocked;
        if(r.rule>=0&&r.rule<int(rules.size()))++rules[r.rule].count;
        if(r.allow&&r.consume){
            auto it=sessions.find(*r.consume);
            if(it!=sessions.end()){it->second.expect={};++relatedTransfers;}
        }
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
