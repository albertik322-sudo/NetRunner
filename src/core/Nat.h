// Nat.h -- NAT/PAT по RFC 2663/3022: overload (masquerade) с трансляцией портов,
// статические записи, таймауты трансляций (UDP 5 мин, TCP 24 ч, ICMP 1 мин —
// как в реальных устройствах), inside/outside интерфейсы.
#pragma once
#include "Types.h"
#include "Frame.h"
#include "AccessList.h"
#include "Tcp.h"
#include <map>
#include <vector>
#include <optional>
#include <sstream>

namespace net {

// A translated address/port can be shared by multiple independent peers.
// RFC 4787/5382 mapping and inbound filtering are separate decisions.
struct NatTranslation {
    Ipv4 insideLocal;
    Ipv4 insideGlobal;
    uint16_t ilPort=0,igPort=0;
    uint8_t proto=0;
    Ns lastUsed=0;
    bool isStatic=false;
    enum TcpLife : uint8_t { Idle,Opening,Established,HalfClosed,Closing,Shared } tcpLife=Idle;
    struct Flow {
        TcpLife state=Idle;
        uint8_t finished=0;
        bool answered=false;
        Ns created=0,active=0;
        uint64_t sent=0,received=0;
        void tcp(bool out,uint8_t flags){
            if(flags&TCP_RST){state=Closing;return;}
            if((flags&TCP_SYN)&&!(flags&TCP_ACK)){
                if(state==Closing||state==Idle||state==HalfClosed){
                    state=Opening;finished=0;answered=false;
                }
                return;
            }
            // A delayed FIN after a reset must not revive the day-long
            // established timeout. Only a new SYN above starts over.
            if(state==Closing)return;
            if(flags&TCP_FIN){
                finished|=out?1:2;state=finished==3?Closing:HalfClosed;
            }else if(flags&TCP_ACK){
                if(flags&TCP_SYN)answered=true;
                else if((state==Opening&&answered)||state==Idle)state=Established;
            }
        }
        const char* text()const{
            switch(state){
            case Opening:return answered?"SYN, ACK":"SYN";
            case Established:return "Установлен";
            case HalfClosed:return "Закрыта одна сторона";
            case Closing:return "Завершение";
            default:return received?"Обмен":"Отправлено";
            }
        }
    };
    using Peer=std::pair<Ipv4,uint16_t>;
    std::map<Peer,Flow> peers;
    NatTranslation()=default;
    NatTranslation(Ipv4 local,Ipv4 global,uint16_t inside,uint16_t outside,uint8_t protocol,Ns now,bool fixed)
        :insideLocal(local),insideGlobal(global),ilPort(inside),igPort(outside),proto(protocol),lastUsed(now),isStatic(fixed){}
    void summarize(){
        tcpLife=proto!=PROTO_TCP||peers.empty()?Idle:peers.size()==1?peers.begin()->second.state:Shared;
    }
};

class Nat {
public:
    // inside global адрес — обычно адрес outside-интерфейса
    Ipv4 insideGlobal;
    bool patEnabled = true;    // overload
    uint16_t nextPort = 1024;  // first unprivileged port in this profile
    std::vector<NatTranslation> table;
    // статические записи: inside local -> inside global
    std::map<uint32_t, Ipv4> staticNat;

    #include "Translation.inc"
};

} // namespace net
