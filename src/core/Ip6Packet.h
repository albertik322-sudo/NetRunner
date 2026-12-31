// Wire types shared by the simulator and packet inspector (RFC 8200, 4291, 5952).
#pragma once
#include "Frame.h"
#include <string>
#include <array>
#include <map>
#include <utility>
namespace net::v6 {
using Bytes=std::vector<uint8_t>;
struct Address {
    std::array<uint8_t,16> b{};
    bool operator<(const Address& other)const{return b<other.b;}
    bool operator==(const Address& other)const{return b==other.b;}
    bool operator!=(const Address& other)const{return b!=other.b;}
    bool empty()const{return *this==Address{};}
    bool multicast()const{return b[0]==0xff;}
    bool local()const{return b[0]==0xfe&&(b[1]&0xc0)==0x80;}
    bool loop()const{return b[15]==1&&network(120).empty();}
    bool usable()const{return !empty()&&!multicast()&&!loop()&&!network(96).empty()&&
        !(network(80).empty()&&b[10]==255&&b[11]==255);}
    Address network(int bits)const{
        Address a;
        if(bits<0||bits>128)return a;
        std::copy_n(b.begin(),bits/8,a.b.begin());
        if(bits%8)a.b[bits/8]=uint8_t(b[bits/8]&(0xff<<(8-bits%8)));
        return a;
    }
    bool contains(Address ip,int bits)const{return ip.network(bits)==network(bits);}
    static Address read(const uint8_t* src){Address a;std::copy_n(src,16,a.b.begin());return a;}
    void write(uint8_t* dst)const{std::copy_n(b.begin(),16,dst);}
    static Address group(uint32_t tail){
        Address a;a.b[0]=0xff;a.b[1]=2;wr32(a.b.data()+12,tail);return a;
    }
    Address solicited()const{
        auto a=group(0xff000000|(rd32(b.data()+12)&0xffffff));a.b[11]=1;
        return a;
    }
    Mac groupMac()const{return Mac{{0x33,0x33,b[12],b[13],b[14],b[15]}};}
    Address eui(Mac m)const{
        auto a=network(64);auto& x=a.b;
        x[8]=m.b[0]^2;x[9]=m.b[1];x[10]=m.b[2];x[11]=0xff;x[12]=0xfe;x[13]=m.b[3];x[14]=m.b[4];x[15]=m.b[5];
        return a;
    }
    static Address link(Mac m){Address a;a.b[0]=0xfe;a.b[1]=0x80;return a.eui(m);}
    static std::optional<Address> parse(const std::string& raw){
        if(raw.size()<2||raw.size()>45)return {};
        std::string s=raw;
        if(s.find('.')!=std::string::npos){
            auto sep=s.rfind(':');if(sep==std::string::npos)return {};
            auto ipv4=Ipv4::parse(s.substr(sep+1));if(!ipv4)return {};
            char tail[16];snprintf(tail,sizeof tail,"%x:%x",ipv4->v>>16,ipv4->v&65535);
            s=s.substr(0,sep+1)+tail;
        }
        auto split=s.find("::");
        if(split!=std::string::npos&&s.find("::",split+1)!=std::string::npos)return {};
        auto words=[](const std::string& part,std::vector<uint16_t>& out){
            if(part.empty())return true;
            if(part.back()==':')return false;
            for(size_t p=0;p<part.size();){
                uint16_t val=0;
                size_t start=p;
                while(p<part.size()&&part[p]!=':'){
                    auto ch=part[p++];
                    if(ch>='A'&&ch<='F')ch=char(ch+32);
                    if(ch>='0'&&ch<='9')val=uint16_t((val<<4)+ch-'0');
                    else if(ch>='a'&&ch<='f')val=uint16_t((val<<4)+ch-'a'+10);
                    else return false;
                    if(p-start>4)return false;
                }
                if(p==start||out.size()>=8)return false;
                out.push_back(val);++p;
            }
            return true;
        };
        std::vector<uint16_t> first,last;
        if(!words(s.substr(0,split),first))return {};
        if(split==std::string::npos){if(first.size()!=8)return {};}
        else if(!words(s.substr(split+2),last)||first.size()+last.size()>=8)return {};
        Address a;int i=0;
        for(auto w:first){wr16(a.b.data()+i,w);i+=2;}
        i=16-int(last.size())*2;
        for(auto w:last){wr16(a.b.data()+i,w);i+=2;}
        return a;
    }
    std::string str()const{
        int best=-1,n=1;
        for(int i=0;i<8;){
            if(rd16(b.data()+2*i)){++i;continue;}
            int start=i;
            while(i<8&&!rd16(b.data()+i*2))++i;
            if(i-start>n){best=start;n=i-start;}
        }
        std::string s;
        for(int i=0;i<8;){
            if(i==best){s+="::";i+=n;continue;}
            if(!s.empty()&&s.back()!=':')s.push_back(':');
            char buf[5];snprintf(buf,sizeof buf,"%x",unsigned(rd16(b.data()+2*i)));s+=buf;++i;
        }
        return s;
    }
};
struct Route {
    Address network,gateway;
    int bits=0,port=0,distance=1;
    char origin='S';
    unsigned metric=0;
    // SPF distance to ASBR or forwarding address. E2 uses it as a tie-breaker.
    unsigned internal=0;
    uint32_t tag=0;
    bool tagged=false;
};
constexpr uint8_t ICMP=58,UDP=17,TCP=6;
inline const Address all=Address::group(1),routers=Address::group(2),servers=Address::group(0x10002);
struct Header {
    Address src,dst;
    uint8_t next=ICMP,hops=64;
    uint16_t length=0;
    uint32_t label=0;
    uint8_t traffic=0;
    static std::optional<Header> parse(const uint8_t* b,size_t n,bool quoted=false){
        if(n<40||b[0]>>4!=6||(!quoted&&rd16(b+4)+size_t(40)>n))return {};
        return Header{Address::read(b+8),Address::read(b+24),b[6],b[7],rd16(b+4),rd32(b)&0xfffff,uint8_t((rd16(b)>>4)&255)};
    }
    uint16_t sum(const uint8_t* data,size_t n)const{
        if(n>65535||(!data&&n))return 0xffff;
        std::array<uint8_t,40> ph{};
        src.write(ph.data());dst.write(ph.data()+16);wr32(ph.data()+32,uint32_t(n));ph[39]=next;
        // The pseudo-header ends on a 16-bit boundary. Accumulate the two
        // partial sums directly instead of allocating and copying the payload.
        uint32_t total=uint16_t(~ipChecksum(ph.data(),ph.size()))+uint16_t(~ipChecksum(data,n));
        total=(total&65535)+(total>>16);
        return uint16_t(~total);
    }
    Bytes packet(Bytes payload,bool checksum=true)const{
        if(payload.size()>65535)return {};
        if(checksum&&((next==ICMP&&payload.size()>=4)||(next==UDP&&payload.size()>=8)||(next==TCP&&payload.size()>=20))){
            auto dest=payload.data()+(next==UDP?6:next==TCP?16:2);
            wr16(dest,0);auto c=sum(payload.data(),payload.size());wr16(dest,!c&&next==UDP?0xffff:c);
        }
        Bytes b(40+payload.size());
        wr32(b.data(),0x60000000u|(uint32_t(traffic)<<20)|(label&0xfffff));wr16(b.data()+4,uint16_t(payload.size()));
        b[6]=next;b[7]=hops;src.write(b.data()+8);dst.write(b.data()+24);std::copy(payload.begin(),payload.end(),b.begin()+40);
        return b;
    }
};
inline void add16(Bytes& b,uint16_t n){b.push_back(n>>8);b.push_back(n&255);}
inline void add32(Bytes& b,uint32_t n){add16(b,uint16_t(n>>16));add16(b,uint16_t(n));}
inline void option(Bytes& b,uint16_t type,const Bytes& data){
    add16(b,type);add16(b,uint16_t(data.size()));b.insert(b.end(),data.begin(),data.end());
}
inline const char* dhcpName(int t){
    switch(t){case 1:return "Solicit";case 2:return "Advertise";case 3:return "Request";case 4:return "Confirm";
    case 5:return "Renew";case 6:return "Rebind";case 7:return "Reply";case 8:return "Release";case 9:return "Decline";
    case 11:return "Information-request";case 12:return "Relay-forward";case 13:return "Relay-reply";default:return "DHCPv6";}
}
// RFC 9915 §§7, 19. Relays preserve the entire enclosed message, including
// options not understood locally. Interface-ID is opaque at the server.
struct Relay {
    static constexpr unsigned limit=8;
    uint8_t type=12,hops=0;
    Address link,peer;
    Bytes interfaceId,linkLayer,inner;
    static std::optional<Relay> parse(const uint8_t* b,size_t n){
        if(n<34||n>65527||(b[0]!=12&&b[0]!=13))return {};
        Relay r;r.type=b[0];r.hops=b[1];
        r.link=Address::read(b+2);r.peer=Address::read(b+18);
        if(!r.peer.usable()||(!r.link.empty()&&!r.link.usable()))return {};
        b+=34;n-=34;
        while(n){
            if(n<4)return {};
            auto tag=rd16(b),len=rd16(b+2);
            n-=4;b+=4;if(n<len)return {};
            auto target=tag==9?&r.inner:tag==18?&r.interfaceId:tag==79?&r.linkLayer:nullptr;
            if(target){
                if(!len||!target->empty()||(tag==79&&len<3))return {};
                target->assign(b,b+len);
            }
            n-=len;b+=len;
        }
        if(r.inner.size()<4)return {};
        return r;
    }
    Bytes encode()const{
        size_t n=38+inner.size()+(interfaceId.empty()?0:4+interfaceId.size())+
                 (linkLayer.empty()?0:4+linkLayer.size());
        if(n>65527||inner.size()<4)return {};
        Bytes b(34);b.reserve(n);b[0]=type;b[1]=hops;
        link.write(b.data()+2);peer.write(b.data()+18);
        if(!interfaceId.empty())option(b,18,interfaceId);
        if(!linkLayer.empty())option(b,79,linkLayer);
        option(b,9,inner);
        return b;
    }
};
// RFC 9915 §§21.21–22. One IA_PD can carry several prefixes, including
// a withdrawal (zero lifetime) alongside a replacement on renumbering.
struct IaPrefix {
    Address network;
    int bits=0;
    uint32_t preferred=0,valid=0;
    std::string str()const{return network.str()+"/"+std::to_string(bits);}
};
struct IaPd {
    uint32_t iaid=0,t1=0,t2=0;
    uint16_t status=0;
    std::vector<IaPrefix> prefixes;
};
struct Dhcp {
    uint8_t type=0;
    uint32_t xid=0,iaid=0,t1=0,t2=0,preferred=0,valid=0;
    uint16_t status=0; // IA_NA, independent of message and IAADDR status
    int preference=-1,elapsed=-1;
    uint32_t solMax=0,infoMax=0,refresh=0;
    Address ip,dns;
    Bytes client,server;
    bool ia=false;
    std::vector<IaPd> pd;
    uint16_t messageStatus=0,addressStatus=0;
    // One active IAADDR per IA_NA. A Reply can also withdraw the previous
    // address in the same IA, before or after the replacement (§18.2.10.1).
    Address withdrawn;
    bool withdrawalFirst=false;
    static std::optional<Dhcp> parse(const uint8_t* b,size_t n){
        if(n<4||n>65535||b[0]==12||b[0]==13)return {};
        Dhcp d;d.type=b[0];d.xid=rd32(b)&0xffffff;
        // Only a client validates these timers. Servers ignore the values
        // in client requests, even when they are inconsistent (RFC 9915 §21).
        const bool response=d.type==2||d.type==7;
        auto options=[&](auto&& parse,const uint8_t* p,size_t size,int level,uint16_t& code)->bool{
            while(size){
                if(size<4)return false;
                int t=rd16(p);auto len=rd16(p+2);size-=4;p+=4;if(len>size)return false;
                if(level==0&&(t==1||t==2)){
                    auto& val=t==1?d.client:d.server;
                    if(len<3||len>130||!val.empty())return false;
                    val.assign(p,p+len);
                }else if(!level&&t==7){
                    if(len!=1||d.preference>=0)return false;
                    d.preference=p[0];
                }else if(!level&&t==8){
                    if(len!=2||d.elapsed>=0)return false;
                    d.elapsed=rd16(p);
                }else if(!level&&(t==82||t==83||t==32)){
                    if(len!=4)return false;
                    auto value=rd32(p);
                    if(t==32)d.refresh=std::max(600u,value);
                    else if(value>=60&&value<=86400)(t==82?d.solMax:d.infoMax)=value;
                }else if(!level&&t==25){
                    if(len<12)return false;
                    auto id=rd32(p),a=rd32(p+4),z=rd32(p+8);
                    if(response&&z&&a>z){p+=len;size-=len;continue;}
                    for(auto& prev:d.pd)if(prev.iaid==id)return false;
                    d.pd.push_back({id,a,z,0,{}});
                    if(!parse(parse,p+12,len-12,3,d.pd.back().status))return false;
                }else if(level==3&&t==26){
                    if(len<25)return false;
                    auto pref=rd32(p),valid=rd32(p+4);int bits=p[8];
                    if((!response||pref<=valid)&&bits<=128){
                        auto net=Address::read(p+9).network(bits);
                        if(!net.local()&&!net.multicast())
                            d.pd.back().prefixes.push_back({net,bits,pref,valid});
                    }
                    uint16_t unused=0;
                    if(!parse(parse,p+25,len-25,4,unused))return false;
                }else if(!level&&t==3){
                    if(len<12||d.ia)return false;
                    d.ia=true;d.iaid=rd32(p);d.t1=rd32(p+4);d.t2=rd32(p+8);
                    if(response&&d.t2&&d.t1>d.t2){d.ia=false;p+=len;size-=len;continue;}
                    if(!parse(parse,p+12,len-12,1,d.status))return false;
                }else if(level==1&&t==5){
                    if(len<24)return false;
                    auto ip=Address::read(p);
                    auto preferred=rd32(p+16),valid=rd32(p+20);
                    uint16_t status=0;
                    if(!parse(parse,p+24,len-24,2,status))return false;
                    if((!response||preferred<=valid)&&ip.usable()&&!ip.local()){
                        if(!d.ip.empty()){
                            if(d.type!=7||!d.withdrawn.empty()||d.ip==ip||bool(valid)==bool(d.valid)||
                               d.addressStatus||status)return false;
                            d.withdrawalFirst=!d.valid;
                            d.withdrawn=d.withdrawalFirst?d.ip:ip;
                        }
                        if(d.ip.empty()||valid){
                            d.ip=ip;d.preferred=preferred;d.valid=valid;d.addressStatus=status;
                        }
                    }
                }else if(t==13){
                    if(len<2)return false;
                    code=rd16(p);
                }else if(!level&&t==23){
                    if(len<16||len%16)return false;
                    d.dns=Address::read(p);
                }
                p+=len;size-=len;
            }
            return true;
        };
        if(!options(options,b+4,n-4,0,d.messageStatus))return {};
        return d;
    }
    Bytes encode(bool response=false,uint16_t elapsed=0)const{
        Bytes b;add32(b,(uint32_t(type)<<24)|(xid&0xffffff));
        if(!client.empty())option(b,1,client);
        if(!server.empty())option(b,2,server);
        if(!response){
            Bytes time;add16(time,elapsed);option(b,8,time);
            if(type!=8&&type!=9){
                Bytes wanted{0,23,0,24};
                if(type==1)add16(wanted,82);
                if(type==11){add16(wanted,83);add16(wanted,32);}
                option(b,6,wanted);
            }
        }else{
            if(type==2&&preference>=0)option(b,7,{uint8_t(preference)});
            auto timer=[&](uint16_t tag,uint32_t secs){
                if(secs){Bytes bytes;add32(bytes,secs);option(b,tag,bytes);}
            };
            timer(82,solMax);timer(83,infoMax);timer(32,refresh);
        }
        if(!withdrawn.empty()&&(!ia||type!=7||ip.empty()||ip==withdrawn||!valid||addressStatus||
                                !withdrawn.usable()||withdrawn.local()))return {};
        if(ia){
            Bytes data;add32(data,iaid);add32(data,t1);add32(data,t2);
            auto address=[&](Address a,uint32_t pref,uint32_t life,uint16_t code){
                Bytes raw(a.b.begin(),a.b.end());add32(raw,pref);add32(raw,life);
                if(code){Bytes err;add16(err,code);option(raw,13,err);}
                option(data,5,raw);
            };
            if(!withdrawn.empty()&&withdrawalFirst)address(withdrawn,0,0,0);
            if(!ip.empty())address(ip,preferred,valid,addressStatus);
            if(!withdrawn.empty()&&!withdrawalFirst)address(withdrawn,0,0,0);
            if(status){Bytes err;add16(err,status);option(data,13,err);}
            option(b,3,data);
        }
        if(messageStatus||(!ia&&status)){
            Bytes err;add16(err,messageStatus?messageStatus:status);option(b,13,err);
        }
        for(auto& a:pd){
            Bytes data;add32(data,a.iaid);add32(data,a.t1);add32(data,a.t2);
            for(auto& net:a.prefixes){
                if(net.bits<0||net.bits>128||data.size()>65535-29)return {};
                Bytes raw;add32(raw,net.preferred);add32(raw,net.valid);raw.push_back(uint8_t(net.bits));
                raw.insert(raw.end(),net.network.b.begin(),net.network.b.end());
                option(data,26,raw);
            }
            if(a.status){Bytes err;add16(err,a.status);option(data,13,err);}
            if(data.size()>65535||b.size()+data.size()+4>65527)return {};
            option(b,25,data);
        }
        if(!dns.empty())option(b,23,Bytes(dns.b.begin(),dns.b.end()));
        return b;
    }
};
}
