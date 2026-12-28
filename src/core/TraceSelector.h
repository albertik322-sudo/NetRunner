// Display filters read captured frame bytes. They do not affect admission,
// forwarding, protocol classification or what is stored in the ring.
#pragma once
#include "Ip6Extensions.h"
#include "Dscp.h"

#include "TraceExchange.h"

namespace net::trace {
struct Selector {
    enum Layer { Any, V4, V6, Tcp, Udp, Icmp, Icmp6, Tagged, Labels };
    Layer layer=Any;
    std::optional<Exchange> exchange;
    enum Field { Valid, Endpoint, Port, Class, Tag, Direction };
    enum Side { Either, From, To };
    Side side=Either;
    int port=-1,dscp=-1,vlan=-1,length=0;
    bool ce=false;
    std::optional<Ipv4> ip;
    std::optional<v6::Address> ip6;
    std::optional<Mac> mac;
    bool active()const{return ip||ip6||mac||port>=0||dscp>=0||vlan>=0||ce||layer!=Any||exchange;}
    static int number(const std::string& value,int max){
        if(value.empty()||value[0]<'0'||value[0]>'9')return -1;
        int n;auto end=value.data()+value.size();
        auto r=std::from_chars(value.data(),end,n);
        return (r.ec==std::errc{}&&r.ptr==end&&n<=max)?n:-1;
    }
    Field set(std::string addr,const std::string& service,const std::string& mark,const std::string& tag,int dir=0,bool congestion=false){
        Selector s;
        if(dir<0||dir>2)return Direction;
        s.side=Side(dir);s.ce=congestion;
        if(!addr.empty()){
            if(addr.size()>52)return Endpoint;
            auto slash=addr.find('/');
            auto host=addr.substr(0,slash);
            s.ip=Ipv4::parse(host);
            if(!s.ip)s.ip6=v6::Address::parse(host);
            if(s.ip||s.ip6){
                auto max=s.ip?32:128;
                s.length=slash==std::string::npos?max:number(addr.substr(slash+1),max);
                if(s.length<0)return Endpoint;
            }else{
                if(addr.size()!=17)return Endpoint;
                for(size_t i=0;i<addr.size();++i){
                    auto c=addr[i];
                    if(i%3==2){
                        if(c!=':'&&c!='-')return Endpoint;
                        addr[i]=':';
                    }else if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return Endpoint;
                }
                s.mac=Mac::parse(addr);
                if(!s.mac)return Endpoint;
            }
        }
        if(!service.empty()&&(s.port=number(service,65535))<0)return Port;
        if(!mark.empty()&&(s.dscp=ds::parse(mark))<0)return Class;
        if(!tag.empty()&&(s.vlan=number(tag,4094))<0)return Tag;
        if(s.side!=Either&&s.port<0&&!s.ip&&!s.ip6&&!s.mac)return Direction;
        *this=s;return Valid;
    }
    bool either(bool src,bool dst)const{return (side!=To&&src)||(side!=From&&dst);}
    bool addresses(Ipv4 a,Ipv4 b)const{
        auto mask=maskBits(length);
        return !ip6&&(!ip||either(!((a.v^ip->v)&mask),!((b.v^ip->v)&mask)));
    }
    bool tos(int value)const{return (dscp<0||(value>>2)==dscp)&&(!ce||(value&3)==3);}
    static std::optional<Exchange> identify(const Frame& f){
        Exchange key;
        return Selector{}.inspect(f,&key)?std::make_optional(key):std::nullopt;
    }
    bool matches(const Frame& f)const{return !active()||inspect(f,nullptr);}
private:
    bool transportLayer()const{return layer==Tcp||layer==Udp||layer==Icmp||layer==Icmp6;}
    bool transport(Exchange key,unsigned type,const uint8_t* p,size_t n,bool more,Exchange* out)const{
        if((layer==Tcp&&type!=6)||(layer==Udp&&type!=17)||
           (layer==Icmp&&(key.six||type!=1))||(layer==Icmp6&&(!key.six||type!=58)))return false;
        key.protocol=type;
        if(type==6||type==17){
            // A non-initial fragment has neither a visible TCP header nor ports.
            if(n<4)return false;
            key.a.port=rd16(p);key.b.port=rd16(p+2);
            if(port>=0&&!either(key.a.port==port,key.b.port==port))return false;
            if(!out&&!exchange&&!transportLayer())return true;
            if(type==6){
                if(n<20||(p[12]>>4)<5||size_t(p[12]>>4)*4>n)return false;
            }else{
                if(n<8)return false;
                const size_t size=rd16(p+4);
                if(size<8||(!more&&size>n))return false;
                if((out||exchange)&&size<=n)key.udp(p+8,size-8);
            }
        }else if(type==(key.six?58u:1u)){
            if(port>=0||n<8)return false;
            if(!out&&!exchange)return true; // include errors, NDP, router advertisements
            if(!key.icmp(p,n))return false;
        }else return false;
        if(out)*out=key;
        return !exchange||key.same(*exchange);
    }
    bool inspect(const Frame& f,Exchange* out)const{
        if(f.size()<14)return false;
        auto p=f.data();
        if(mac&&!either(std::equal(mac->b.begin(),mac->b.end(),p+6),std::equal(mac->b.begin(),mac->b.end(),p)))return false;
        unsigned type=rd16(p+12);p+=14;
        size_t n=f.size()-14;
        bool tagged=false,anyTag=false;
        for(int i=0;i<2&&(type==ETH_VLAN||type==0x88a8);++i){
            if(n<4)return false;
            anyTag=true;tagged|=(rd16(p)&4095)==vlan;
            type=rd16(p+2);n-=4;p+=4;
        }
        if((vlan>=0&&!tagged)||(layer==Tagged&&!anyTag))return false;
        if(layer==Labels&&type!=0x8847&&type!=0x8848)return false;
        const bool l4=out||exchange||port>=0||transportLayer();
        if(!l4&&!ip&&!ip6&&dscp<0&&!ce&&layer!=V4&&layer!=V6)return true;
        // Look through an MPLS label stack, never through an encrypted payload.
        if(type==0x8847||type==0x8848){
            for(unsigned depth=0;depth<16;++depth){
                if(n<5)return false;
                bool bottom=(p[2]&1)!=0;
                n-=4;p+=4;
                if(bottom){type=p[0]>>4==4?ETH_IPV4:p[0]>>4==6?0x86dd:0;break;}
            }
        }
        if((layer==V4&&type!=ETH_IPV4)||(layer==V6&&type!=0x86dd))return false;
        if(type==ETH_ARP){
            if(transportLayer()||port>=0||dscp>=0||ce)return false;
            auto a=ArpPkt::parse(p,n);
            if(!a||!addresses(a->spa,a->tpa))return false;
            if(!out&&!exchange)return true;
            Exchange k;if(!k.resolve(*a))return false;
            if(out)*out=k;
            return !exchange||k.same(*exchange);
        }
        if(type==ETH_IPV4){
            if(n<20||(p[0]>>4)!=4||!tos(p[1])||!addresses(Ipv4(rd32(p+12)),Ipv4(rd32(p+16))))return false;
            size_t header=size_t(p[0]&15)*4,total=rd16(p+2);
            if(header<20||total<header||total>n)return false;
            if(!l4)return true;
            if(rd16(p+6)&8191)return false;
            Exchange k;k.a.ip=Ipv4(rd32(p+12));k.b.ip=Ipv4(rd32(p+16));
            return transport(k,p[9],p+header,total-header,(rd16(p+6)&0x2000)!=0,out);
        }
        if(type==0x86dd){
            auto h=v6::Header::parse(p,n);
            if(!h||ip||!tos(h->traffic)||(ip6&&!either(ip6->contains(h->src,length),ip6->contains(h->dst,length))))return false;
            if(!l4)return true;
            auto c=v6::Chain::walk(p,n,v6::Chain::Decode,true);
            Exchange k;k.six=true;k.a.ip6=h->src;k.b.ip6=h->dst;
            return c.ok()&&c.at<=40u+h->length&&
                   transport(k,c.next,p+c.at,40u+h->length-c.at,c.fragment&&(p[c.fragment+3]&1),out);
        }
        return false;
    }
};
}
