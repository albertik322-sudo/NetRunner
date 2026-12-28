#pragma once
#include "Firewall.h"
#include <algorithm>
#include <map>
#include <tuple>

// Per capture, independent of the forwarding plane. Learn the server TID
// from the first valid answer on this link (RFC 1350 section 4). PAT may
// allocate a low port and may translate two identical client ports differently.
class TftpTrace {
    using Key=std::tuple<int,int,uint32_t,uint16_t,uint32_t>;
    using Message=net::fw::Tftp;
    struct Exchange { Message request;uint16_t server=0;net::Ns last=0; };
    std::map<Key,Exchange> requests;
public:
    void clear(){requests.clear();}
    bool observe(int wire,int vlan,net::Ns now,const net::Ipv4Hdr& ip,uint16_t src,uint16_t dst,const uint8_t* p,size_t n){
        if(!src||!dst||n<4||p[0]||!p[1]||p[1]>6)return false;
        const auto code=Message::Type(p[1]);
        const Key forward{wire,vlan,ip.src.v,src,ip.dst.v};
        if(dst==69){
            auto msg=Message::parse(p,n,dst);
            if(!msg.request())return msg.type==Message::Error;
            if(requests.size()>=2048&&!requests.count(forward)){
                auto oldest=std::min_element(requests.begin(),requests.end(),[](auto& a,auto& b){return a.second.last<b.second.last;});
                requests.erase(oldest);
            }
            requests[forward]={msg,0,now};return true;
        }
        if(code==Message::Read||code==Message::Write||requests.empty())return false;
        auto classify=[&](const Key& k,bool fromServer){
            auto it=requests.find(k);
            if(it==requests.end())return false;
            auto& e=it->second;
            if(now>e.last+300*net::SEC){requests.erase(it);return false;}
            const auto tid=fromServer?src:dst;
            if(!e.server){
                if(!fromServer||!e.request.accepts(Message::parse(p,n,dst)))return false;
                e.server=tid;
            }else if(e.server!=tid)return false;
            const bool data=fromServer==(e.request.type==Message::Read);
            if(code==Message::Data&&(!data||n>65468||!net::rd16(p+2)))return false;
            if(code==Message::Ok&&(data||n!=4))return false;
            if(code==Message::Options&&(!fromServer||!e.request.accepts(Message::parse(p,n,dst))))return false;
            if(code==Message::Error&&(n<5||p[n-1]!=0))return false;
            e.last=std::max(e.last,now);
            return true;
        };
        return classify(Key{wire,vlan,ip.dst.v,dst,ip.src.v},true)||classify(forward,false);
    }
};
