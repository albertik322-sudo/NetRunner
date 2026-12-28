#pragma once
#include "Frame.h"
#include <optional>

namespace net::coap {
using Bytes=std::vector<uint8_t>;
enum Type:uint8_t { Con,Non,Ack,Reset };
struct Message {
    Type type=Con;
    uint8_t code=0;
    uint16_t id=0;
    Bytes token;
    std::string path,payload;
    std::optional<uint32_t> observe,format,accept;
    bool badOption=false;
};
inline Bytes token(uint32_t n){
    Bytes b(4);wr32(b.data(),n);return b;
}
inline bool newer(uint32_t n,uint32_t before){
    auto d=(n-before)&0xffffffU;return d>0&&d<0x800000U;
}
// RFC 7252 sections 3 and 5. Only simple, local URI paths are served.
// Unknown elective options can be ignored. Unknown critical ones require 4.02.
inline std::optional<Message> read(const uint8_t* p,size_t n){
    if(n<4||n>1400||(p[0]>>6)!=1)return {};
    size_t bytes=p[0]&15;
    if(bytes>8||4+bytes>n||(!p[1]&&n!=4))return {};
    Message m;m.type=Type((p[0]>>4)&3);m.code=p[1];m.id=rd16(p+2);
    if((m.type==Reset&&m.code)||(m.type==Ack&&m.code&&m.code<64))return {};
    m.token.assign(p+4,p+4+bytes);
    size_t pos=4+bytes;unsigned option=0;
    auto extend=[&](unsigned& value){
        if(value<13)return true;
        if(value==13&&pos<n){value=13+p[pos++];return true;}
        if(value==14&&pos+2<=n){value=269+rd16(p+pos);pos+=2;return true;}
        return false;
    };
    while(pos<n){
        auto first=p[pos++];
        if(first==255){
            if(pos==n)return {};
            m.payload.assign(reinterpret_cast<const char*>(p+pos),n-pos);break;
        }
        unsigned delta=first>>4,len=first&15;
        if(!extend(delta)||!extend(len)||delta>65535-option||len>n-pos)return {};
        option+=delta;
        auto number=[&](std::optional<uint32_t>& dest,unsigned maxBytes){
            if(len>maxBytes||dest){m.badOption=true;return;}
            uint32_t v=0;for(size_t i=0;i<len;++i)v=(v<<8)|p[pos+i];dest=v;
        };
        switch(option){
        case 6:number(m.observe,3);break;
        case 11:
            if(len>255)m.badOption=true;
            if(!m.path.empty())m.path+='/';
            m.path.append(reinterpret_cast<const char*>(p+pos),len);
            break;
        case 12:number(m.format,2);break;
        case 17:number(m.accept,2);break;
        default:if(option&1)m.badOption=true;break;
        }
        pos+=len;
    }
    return m;
}
// Encoder for the demonstrator's fixed resources (a single short Uri-Path
// segment), Observe and text/plain. It never silently truncates long options.
inline Bytes encode(Type type,uint8_t code,uint16_t id,const Bytes& key={},
                    const std::string& path={},const std::string& body={},std::optional<uint32_t> watch={}){
    if(key.size()>8||path.size()>12||(watch&&*watch>0xffffff))return {};
    Bytes out{uint8_t(0x40|(uint8_t(type)<<4)|key.size()),code,uint8_t(id>>8),uint8_t(id)};
    out.insert(out.end(),key.begin(),key.end());
    unsigned last=0;
    if(watch){
        unsigned n=*watch>65535?3:*watch>255?2:*watch>0?1:0;
        out.push_back(uint8_t(0x60+n));last=6;
        while(n){--n;out.push_back(uint8_t(*watch>>(n*8)));}
    }
    if(!path.empty()){
        out.push_back(uint8_t(((11-last)<<4)|path.size()));last=11;
        out.insert(out.end(),path.begin(),path.end());
    }
    if(!body.empty()){
        out.push_back(uint8_t((12-last)<<4));out.push_back(255);
        out.insert(out.end(),body.begin(),body.end());
    }
    return out;
}
}
