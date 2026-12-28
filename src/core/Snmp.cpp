#include "Snmp.h"
#include <charconv>
#include <limits>
#include <algorithm>
#include <utility>
namespace net::snmp {
using String=std::string;
String dotted(const Oid& value){
    String s;for(auto u:value){if(!s.empty())s+='.';s+=std::to_string(u);}return s;
}
Oid oid(const String& text){
    if(text.empty()||text.size()>1408||text.back()=='.')return {};
    const char* p=text.data();const char* end=p+text.size();
    if(*p=='.')++p;
    Oid path;
    while(p<end){
        uint32_t v=0;
        auto r=std::from_chars(p,end,v);
        if(r.ec!=std::errc{}||(r.ptr!=end&&*r.ptr!='.')||path.size()>=128)return {};
        path.push_back(v);
        if(r.ptr==end)break;
        p=r.ptr+1;
    }
    if(path.size()<2||path[0]>2||(path[0]<2&&path[1]>39))return {};
    return path;
}
String Value::show()const{
    switch(tag){
    case Octets:return bytes;
    case Object:return dotted(path);
    case Address:return Ipv4(uint32_t(number)).str();
    case Integer:return std::to_string(int32_t(number));
    case TimeTicks:return std::to_string(number/100)+"."+std::to_string(100+number%100).substr(1)+" с";
    case NoObject:return "Нет такого объекта";
    case NoInstance:return "Нет такого экземпляра";
    case End:return "Конец таблицы";
    case Null:return "";
    default:return std::to_string(number);
    }
}
String kind(Tag tag){
    switch(tag){
    case Get:return "Get";
    case GetNext:return "GetNext";
    case Bulk:return "GetBulk";
    case Set:return "Set";
    case Trap:return "Trap";
    case Inform:return "InformRequest";
    case Response:return "Response";
    default:return "SNMP";
    }
}
namespace {
// ASN.1 BER definite lengths and signed INTEGER. Application unsigned types
// use the leading zero octet when the first bit of the magnitude is set.
void push(Bytes& out,Tag type,const Bytes& data){
    out.push_back(type);auto len=data.size();
    if(len<128)out.push_back(uint8_t(len));
    else if(len<256){out.push_back(0x81);out.push_back(uint8_t(len));}
    else {out.push_back(0x82);out.push_back(uint8_t(len>>8));out.push_back(uint8_t(len));}
    out.insert(out.end(),data.begin(),data.end());
}
void numeric(Bytes& out,Tag tag,uint64_t v){
    if(tag==Integer)v=uint64_t(int64_t(int32_t(v)));
    bool negative=tag==Integer&&int32_t(v)<0;
    Bytes b;
    do{
        b.push_back(uint8_t(v));v=(v>>8)|(negative?0xff00000000000000ULL:0ULL);
    }while(v!=(negative?UINT64_MAX:0ULL)||((b.back()&128)!=0)!=negative);
    std::reverse(b.begin(),b.end());push(out,tag,b);
}
bool object(Bytes& out,const Oid& value){
    if(value.size()<2||value.size()>128||value[0]>2||(value[0]<2&&value[1]>=40))return false;
    Bytes b;
    auto arc=[&](uint64_t n){
        size_t first=b.size();b.push_back(n&127);
        while((n>>=7))b.push_back((n&127)|128);
        std::reverse(b.begin()+first,b.end());
    };
    arc(uint64_t(value[0])*40+value[1]);
    for(size_t i=2;i<value.size();++i)arc(value[i]);
    push(out,Object,b);return true;
}
bool variable(Bytes& out,const Value& v){
    switch(v.tag){
    case Integer:case Counter:case Counter64:case TimeTicks:case Gauge:numeric(out,v.tag,v.number);return true;
    case Address:{
        Bytes ip(4);wr32(ip.data(),uint32_t(v.number));push(out,Address,ip);return true;
    }
    case Octets:push(out,Octets,Bytes(v.bytes.begin(),v.bytes.end()));return true;
    case Object:return object(out,v.path);
    case Null:case NoObject:case NoInstance:case End:push(out,v.tag,{});return true;
    default:return false;
    }
}
struct Reader {
    const uint8_t* p=nullptr;
    size_t n=0;
    bool part(Tag tag,Reader& value){
        if(n<2||p[0]!=tag)return false;
        size_t len=p[1];p+=2;n-=2;
        if(len&128){
            size_t count=len&127;
            if(count==0||count>4||count>n)return false;
            len=0;while(count--){len=(len<<8)|*p++;--n;}
        }
        if(len>n)return false;
        value=Reader{p,len};p+=len;n-=len;return true;
    }
    bool integer(int& value){
        Reader q;if(!part(Integer,q)||!q.n||q.n>4)return false;
        uint32_t acc=(q.p[0]&128)?UINT32_MAX:0;
        for(size_t i=0;i<q.n;i++)acc=(acc<<8)|q.p[i];
        value=int32_t(acc);return true;
    }
    bool name(Oid& dest){
        Reader q;if(!part(Object,q)||q.n==0)return false;
        dest.clear();uint64_t number=0;int shift=0;
        for(size_t i=0;i<q.n;++i){
            auto byte=q.p[i];
            if((!shift&&byte==128)||++shift>5)return false;
            number=(number<<7)|(byte&127);
            if(byte&128)continue;
            if(dest.empty()){
                uint32_t a=number>=80?2:number>=40?1:0;dest.push_back(a);number-=a*40;
            }
            if(number>UINT32_MAX||dest.size()>=128)return false;
            dest.push_back(uint32_t(number));number=0;shift=0;
        }
        return !shift&&dest.size()>=2;
    }
    bool data(Value& v){
        if(!n)return false;
        v.tag=Tag(*p);Reader q;
        switch(v.tag){
        case Object:return name(v.path);
        case Integer:{
            int value=0;if(!integer(value))return false;v.number=uint32_t(value);return true;
        }
        case Counter:case Gauge:case TimeTicks:case Counter64:{
            unsigned width=v.tag==Counter64?8:4;
            if(!part(v.tag,q)||!q.n||q.n>width+1||(q.n==width+1&&q.p[0])||(q.p[0]&0x80))return false;
            v.number=0;for(size_t i=0;i<q.n;++i)v.number=v.number*256+q.p[i];
            return true;
        }
        case Address:if(!part(Address,q)||q.n!=4)return false;v.number=rd32(q.p);return true;
        case Octets:if(!part(Octets,q))return false;v.bytes.assign(reinterpret_cast<const char*>(q.p),q.n);return true;
        case Null:case NoObject:case NoInstance:case End:return part(v.tag,q)&&!q.n;
        default:return false;
        }
    }
};
}
Bytes Message::encode()const{
    if(community.empty()||community.size()>64||fields.size()>128||index<0||status<0)return {};
    Bytes message,bindings,pdu,out;
    numeric(message,Integer,1);
    push(message,Octets,Bytes(community.begin(),community.end()));
    numeric(pdu,Integer,uint32_t(id));numeric(pdu,Integer,status);numeric(pdu,Integer,index);
    for(const auto& item:fields){
        Bytes pair;
        if(!object(pair,item.name)||item.value.bytes.size()>8192||!variable(pair,item.value))return {};
        push(bindings,Sequence,pair);
        if(bindings.size()>64000)return {};
    }
    push(pdu,Sequence,bindings);push(message,type,pdu);push(out,Sequence,message);return out;
}
std::optional<Message> Message::read(const uint8_t* bytes,size_t length){
    if(!bytes||!length||length>65507)return {};
    Reader root{bytes,length},message,group,pdu,list;
    Message result;
    int version=0;
    if(!root.part(Sequence,message)||root.n||!message.integer(version)||version!=1||
       !message.part(Octets,group)||group.n==0||group.n>64||!message.n)return {};
    result.community.assign(reinterpret_cast<const char*>(group.p),group.n);
    result.type=Tag(*message.p);
    if(result.type!=Get&&result.type!=GetNext&&result.type!=Bulk&&result.type!=Response&&result.type!=Set&&result.type!=Trap&&result.type!=Inform)return {};
    if(!message.part(result.type,pdu)||message.n||!pdu.integer(result.id)||!pdu.integer(result.status)||
       !pdu.integer(result.index)||result.status<0||result.index<0||!pdu.part(Sequence,list)||pdu.n)return {};
    while(list.n){
        Reader pair;Var item;
        if(result.fields.size()>=128||!list.part(Sequence,pair)||!pair.name(item.name)||!pair.data(item.value)||pair.n)return {};
        result.fields.push_back(std::move(item));
    }
    return result;
}
#include "SnmpAgent.inc"
#include "SnmpManager.inc"
}
