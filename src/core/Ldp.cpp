#include "Ldp.h"
namespace net::ldp {
namespace {
void u16(Bytes& b,uint16_t value){size_t n=b.size();b.resize(n+2);wr16(b.data()+n,value);}
void u32(Bytes& b,uint32_t value){size_t n=b.size();b.resize(n+4);wr32(b.data()+n,value);}
void tlv(Bytes& b,uint16_t type,const Bytes& data){
    u16(b,type);u16(b,uint16_t(data.size()));b.insert(b.end(),data.begin(),data.end());
}
}
std::string Message::name()const{
    switch(type){
        case Notification:return "Notification";
        case Hello:return "Hello";
        case Init:return "Initialization";
        case Keepalive:return "KeepAlive";
        case Address:return "Address";
        case WithdrawAddress:return "Address Withdraw";
        case Mapping:return "Label Mapping";
        case Withdraw:return "Label Withdraw";
        case Release:return "Label Release";
        default:return "LDP";
    }
}
Bytes Message::encode()const{
    if(!mpls::hostIp(router))return {};
    Bytes b;
    u16(b,1);u16(b,0);u32(b,router.v);u16(b,0);
    u16(b,type);u16(b,0);u32(b,id);
    Bytes value;
    switch(type){
        case Notification:
            u32(value,status);u32(value,relatedId);u16(value,relatedType);tlv(b,0x300,value);break;
        case Hello:
            u16(value,hold);u16(value,0);tlv(b,0x400,value);
            if(peer.v){value.clear();u32(value,peer.v);tlv(b,0x401,value);}
            break;
        case Init:
            if(!mpls::hostIp(peer)||!hold)return {};
            u16(value,1);u16(value,hold);u16(value,0);u16(value,maxPdu);u32(value,peer.v);u16(value,0);
            tlv(b,0x500,value);break;
        case Address:case WithdrawAddress:
            if(addresses.empty()||addresses.size()>128)return {};
            u16(value,1);
            for(auto& ip:addresses)u32(value,ip.v);
            tlv(b,0x101,value);break;
        case Mapping:case Withdraw:case Release:{
            if(!prefix.valid())return {};
            value={2,0,1,uint8_t(prefix.length)};
            u32(value,prefix.network.v);value.resize(4+(prefix.length+7)/8);
            tlv(b,0x100,value);
            if(type==Mapping||labelPresent){
                if(!mpls::regular(label)&&label!=mpls::implicitNull&&label)return {};
                value.clear();u32(value,label);tlv(b,0x200,value);
            }
            break;
        }
        case Keepalive:break;
        default:return {};
    }
    wr16(b.data()+2,uint16_t(b.size()-4));wr16(b.data()+12,uint16_t(b.size()-14));
    return b;
}
int Message::pduSize(const uint8_t* p,size_t n){
    if(n<4)return 0;
    if(!p||rd16(p)!=1)return -1;
    int size=rd16(p+2)+4;
    return size<18||size>4100?-1:size;
}
bool Message::decode(const uint8_t* p,size_t n,std::vector<Message>& out,bool diagnostics){
    if(!p||n<18||pduSize(p,n)!=int(n)||rd16(p+8)!=0)return false;
    auto rid=Ipv4(rd32(p+4));if(!mpls::hostIp(rid))return false;
    n-=10;p+=10;std::vector<Message> messages;
    while(n){
        if(n<8)return false;
        uint16_t type=rd16(p),length=rd16(p+2);
        if(length<4||size_t(length)+4>n)return false;
        Message v;v.type=Type(type&0x7fff);v.router=rid;v.id=rd32(p+4);
        auto q=p+8;size_t left=length-4;
        p+=length+4;n-=length+4;
        if(v.type!=Notification&&v.type!=Hello&&v.type!=Init&&v.type!=Keepalive&&v.type!=Mapping&&v.type!=Withdraw&&v.type!=Release&&v.type!=Address&&v.type!=WithdrawAddress){
            if(type&0x8000)continue;
            if(diagnostics){v.status=4;messages.push_back(v);continue;}
            return false;
        }
        bool common=false,hasLabel=false;
        while(left){
            if(left<4)return false;
            uint16_t t=rd16(q),l=rd16(q+2);q+=4;left-=4;
            if(size_t(l)>left)return false;
            switch(t&0x3fff){
            case 0x300:
                if(v.type!=Notification||l!=10||common)return false;
                v.status=rd32(q);v.relatedId=rd32(q+4);v.relatedType=rd16(q+8);common=true;break;
            case 0x400:
                if(v.type!=Hello||l!=4||common||(rd16(q+2)&0x8000))return false;
                common=true;v.hold=rd16(q);if(!v.hold)v.hold=15;break;
            case 0x401:
                if(v.type!=Hello||l!=4||v.peer.v)return false;
                v.peer=Ipv4(rd32(q));break;
            case 0x500:
                if(v.type!=Init||l!=14||common||rd16(q)!=1||!rd16(q+2)||(q[4]&0xc0)||rd16(q+12))return false;
                v.hold=rd16(q+2);v.maxPdu=rd16(q+6);if(v.maxPdu<=255)v.maxPdu=4096;
                v.peer=Ipv4(rd32(q+8));common=true;break;
            case 0x101:
                if((v.type!=Address&&v.type!=WithdrawAddress)||common||l<6||l>514||l%4!=2||rd16(q)!=1)return false;
                for(size_t i=2;i<l;i+=4)v.addresses.emplace_back(rd32(q+i));
                common=true;break;
            case 0x100:{
                if((v.type!=Mapping&&v.type!=Withdraw&&v.type!=Release)||common||l<4||q[0]!=2||rd16(q+1)!=1||
                   q[3]>32||l!=4+(q[3]+7)/8)return false;
                uint32_t network=0;
                for(int i=4;i<l;++i)network|=uint32_t(q[i])<<(24-8*(i-4));
                v.prefix={Ipv4(network&maskBits(q[3])),q[3]};
                common=true;break;
            }
            case 0x200:
                if((v.type!=Mapping&&v.type!=Withdraw&&v.type!=Release)||l!=4||hasLabel)return false;
                v.label=rd32(q);if(v.label&&v.label!=mpls::implicitNull&&!mpls::regular(v.label))return false;
                v.labelPresent=hasLabel=true;break;
            default:
                if(!(t&0x8000)){
                    if(!diagnostics||v.type==Notification)return false;
                    v.status=6;
                }
            }
            q+=l;left-=l;
        }
        if((v.type!=Keepalive&&!common)||(v.type==Mapping&&!hasLabel))return false;
        messages.push_back(std::move(v));
    }
    out=std::move(messages);return true;
}
#include "LdpProcess.inc"
}
