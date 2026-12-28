// An isolated VLESS/TCP classroom profile (v0, IPv4, no add-ons).
// Both TCP legs use TcpStack. This file never opens a native socket.
// The unencrypted lab user ID is an exercise parameter, not a secret.
#pragma once
#include "Tcp.h"
#include "Engine.h"
#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <vector>
#include <map>
#include <string>

namespace net::proxy {
using Bytes=std::vector<uint8_t>;
using User=std::array<uint8_t,16>;
struct Target {
    User user{};
    Ipv4 ip;
    uint16_t port=80;
};
inline bool valid(Ipv4 ip){
    return ip.v>=0x01000000u&&ip.v<0xe0000000u&&(ip.v>>24)!=127;
}
inline std::optional<User> parseUser(const std::string& value){
    if(value.size()!=36)return {};
    User out{};size_t n=0;
    for(size_t i=0;i<36;i++){
        auto c=value[i];
        if(i==8||i==13||i==18||i==23){if(c!='-')return {};continue;}
        int hex=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;
        if(hex<0)return {};
        if(n%2)out[n/2]|=uint8_t(hex);else out[n/2]=uint8_t(hex<<4);
        ++n;
    }
    if(out==User{})return {};
    return out;
}
inline std::string userString(const User& user){
    static constexpr char alphabet[]="0123456789abcdef";
    std::string text;
    for(size_t i=0;i<user.size();++i){
        if(i==4||i==6||i==8||i==10)text+='-';
        text+=alphabet[user[i]>>4];text+=alphabet[user[i]&15];
    }
    return text;
}
constexpr size_t headerSize=26;
inline Bytes request(const Target& dest){
    Bytes data(headerSize); // v0, UUID, add-on length 0
    std::copy(dest.user.begin(),dest.user.end(),data.begin()+1);
    data[18]=1; // TCP
    wr16(data.data()+19,dest.port);data[21]=1; // IPv4
    wr32(data.data()+22,dest.ip.v);
    return data;
}
inline std::optional<Target> parse(const uint8_t* p,size_t n){
    if(n<headerSize||p[0]||p[17]||p[18]!=1||p[21]!=1)return {};
    Target result;
    std::copy_n(p+1,16,result.user.begin());
    result.port=rd16(p+19);result.ip=Ipv4(rd32(p+22));
    if(!result.port||!valid(result.ip)||result.user==User{})return {};
    return result;
}
enum class Mode {Off,Client,Server};
enum class Path {Via,Direct,Deny};
struct Rule {
    Ipv4 net;
    int prefix=24;
    Path action=Path::Via;
    bool matches(Ipv4 ip)const{return !((net.v^ip.v)&maskBits(prefix));}
};
struct Profile {
    Mode mode=Mode::Off;
    User user{};
    Ipv4 relay;
    uint16_t port=8443;
    std::vector<Rule> rules;
    bool enabled=true;
    bool is(Mode role)const{return enabled&&mode==role;}
    Path route(Ipv4 target)const{
        if(!enabled)return Path::Direct;
        for(auto& rule:rules)if(rule.matches(target))return rule.action;
        return mode==Mode::Client?Path::Via:Path::Direct;
    }
};
struct Service {
    struct Session {
        uint32_t back=0;
        bool connected=false,closing=false;
        Bytes pending;
        Ns due=0;
    };
    Profile profile;
    uint32_t epoch=0;
    std::map<uint32_t,Session> relays;
    uint64_t completed=0,rejected=0,uploaded=0,downloaded=0;
    std::string status;
    void stop(TcpStack& tcp){
        ++epoch;
        for(auto& [id,session]:relays)if(session.back)tcp.abortConn(session.back);
        if(profile.is(Mode::Server))tcp.unlisten(profile.port);
        relays.clear();
    }
    void apply(TcpStack& tcp,const Profile& cfg){
        stop(tcp);profile=cfg;
        if(profile.is(Mode::Server))tcp.listen(profile.port);
        completed=rejected=uploaded=downloaded=0;status.clear();
    }
    void fail(TcpStack& tcp,uint32_t id,const std::string& why){
        auto it=relays.find(id);if(it==relays.end())return;
        if(it->second.back)tcp.abortConn(it->second.back);
        tcp.abortConn(id);
        ++rejected;status=why;relays.erase(it);
    }
    // Handshake has a hard deadline. After that, bytes transferred on
    // either leg extend the idle deadline without creating an event per packet.
    void arm(TcpStack& tcp,Engine& eng,uint32_t id,Ns deadline){
        eng.scheduleFor(&tcp,std::max(deadline,eng.now()+1)-eng.now(),[this,&tcp,&eng,id,expected=epoch]{
            if(epoch!=expected)return;
            auto current=relays.find(id);
            if(current==relays.end())return;
            auto& state=current->second;
            if(state.due>eng.now())arm(tcp,eng,id,state.due);
            else fail(tcp,id,state.connected?"Прокси закрыл соединение из-за простоя.":"Прокси не дождался установления соединения.");
        });
    }
    void pump(TcpStack& tcp,Engine& eng,const std::function<Ipv4(Ipv4)>& source){
        if(!profile.is(Mode::Server))return;
        while(auto id=tcp.accept(profile.port)){
            if(relays.size()>=128){tcp.abortConn(*id);++rejected;continue;}
            auto& s=relays[*id];s.due=eng.now()+60*SEC;
            arm(tcp,eng,*id,s.due);
        }
        // Each virtual browser request owns a short-lived pair of connections.
        // Transfer stream data only after parsing the complete VLESS header.
        for(auto it=relays.begin();it!=relays.end();){
            auto id=it->first;auto& state=it->second;++it;
            if(!tcp.conns.count(id)||(state.back&&!tcp.conns.count(state.back))){
                fail(tcp,id,"Соединение с узлом прервано.");continue;
            }
            bool failed=false;
            bool closingBefore=state.closing&&state.connected;
            auto front=tcp.recv(id,65536);
            if(!front.empty())state.pending.insert(state.pending.end(),front.begin(),front.end());
            while(auto ev=tcp.pollEvent(id)){
                if(ev->kind==SockEvent::PeerClosed)state.closing=true;
                if(ev->kind==SockEvent::Reset||ev->kind==SockEvent::Closed||ev->kind==SockEvent::ConnUnreachable)
                    failed=true;
            }
            if(failed||state.pending.size()>128*1024){fail(tcp,id,"Клиент прервал передачу или превысил лимит.");continue;}
            if(!state.back){
                if(state.pending.size()<headerSize){
                    if(state.closing)fail(tcp,id,"Неполный заголовок VLESS.");
                    continue;
                }
                auto info=parse(state.pending.data(),state.pending.size());
                if(!info||info->user!=profile.user){fail(tcp,id,"Проверьте учебный UUID и формат VLESS.");continue;}
                auto src=source(info->ip);
                if(!src.v||src==info->ip){fail(tcp,id,"Нет пути от прокси до сайта.");continue;}
                if(profile.route(info->ip)==Path::Deny){fail(tcp,id,"Доступ к сайту запрещён правилом сервера.");continue;}
                state.back=tcp.connect(src,info->ip,info->port);
                if(!state.back){fail(tcp,id,"Нет свободного порта для соединения с сайтом.");continue;}
                state.pending.erase(state.pending.begin(),state.pending.begin()+headerSize);
                status="Запрос к "+info->ip.str()+" через "+src.str()+".";
            }
            auto reply=tcp.recv(state.back,65536);
            bool finalReply=tcp.conns.at(state.back).state==TcpState::TimeWait;
            while(auto ev=tcp.pollEvent(state.back)){
                if(ev->kind==SockEvent::Connected){
                    state.connected=true;state.due=eng.now()+300*SEC;
                    const uint8_t response[]={0,0};
                    if(!tcp.send(id,response,sizeof response))failed=true;
                }else if(ev->kind==SockEvent::PeerClosed)finalReply=true;
                else if(ev->kind==SockEvent::Reset||ev->kind==SockEvent::ConnUnreachable||ev->kind==SockEvent::ConnRefused||ev->kind==SockEvent::Closed)
                    failed=true;
            }
            if(failed){fail(tcp,id,"Удалённый сайт отклонил соединение или недоступен.");continue;}
            if(!state.connected)continue;
            if(state.closing&&!closingBefore){
                state.due=eng.now()+SEC;arm(tcp,eng,id,state.due);
            }else if(!reply.empty()||!state.pending.empty())state.due=eng.now()+(state.closing?SEC:300*SEC);
            if(!state.pending.empty()){
                if(tcp.conns.at(state.back).sendBuf.size()+state.pending.size()>512*1024||!tcp.send(state.back,state.pending.data(),state.pending.size())){fail(tcp,id,"Сайт закрыл сеанс.");continue;}
                uploaded+=state.pending.size();state.pending.clear();
            }
            if(state.closing)tcp.closeConn(state.back);
            if(!reply.empty()){
                if(tcp.conns.at(id).sendBuf.size()+reply.size()>512*1024||!tcp.send(id,reply.data(),reply.size())){
                    fail(tcp,id,"Клиент закрыл сеанс или размер ответа превышен.");continue;
                }
                downloaded+=reply.size();
            }
            if(finalReply){
                tcp.closeConn(state.back);tcp.closeConn(id);relays.erase(id);++completed;
            }
        }
    }
};
} // namespace net::proxy
