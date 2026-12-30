#include "Dns.h"
#include "Engine.h"
#include "Ip6Packet.h"
#include "Udp.h"
#include <algorithm>
#include <charconv>
#include <limits>
#include <set>
#include <sstream>

namespace net {
namespace {
constexpr std::pair<uint16_t,const char*> types[]={
    {RT_A,"A"},{RT_AAAA,"AAAA"},{RT_CNAME,"CNAME"},{RT_PTR,"PTR"},{RT_NS,"NS"},
    {RT_SOA,"SOA"},{RT_MX,"MX"},{RT_TXT,"TXT"},{RT_SRV,"SRV"},{RT_OPT,"OPT"},{RT_ANY,"ANY"}
};
void add16(DnsBytes& b,uint16_t n){auto size=b.size();b.resize(size+2);wr16(b.data()+size,n);}
void add32(DnsBytes& b,uint32_t n){auto size=b.size();b.resize(size+4);wr32(b.data()+size,n);}
bool namesOnly(uint16_t t){return t==RT_CNAME||t==RT_PTR||t==RT_NS;}
bool domainOf(const std::string& child,const std::string& origin){
    return origin.empty()||origin==child||(child.size()>origin.size()&&child[child.size()-origin.size()-1]=='.'&&
        child.compare(child.size()-origin.size(),origin.size(),origin)==0);
}
std::string cacheKey(const std::string& name,uint16_t type){return name+"|"+std::to_string(type);}
bool cacheableAliases(const std::vector<DnsMsg::Record>& chain){
    return !chain.empty()&&std::all_of(chain.begin(),chain.end(),
        [](const auto& rr){return rr.type==RT_CNAME&&rr.ttl!=0;});
}
}
std::string dnsType(uint16_t type){
    for(auto& [id,s]:types)if(id==type)return s;
    return "TYPE"+std::to_string(type);
}
uint16_t dnsType(const std::string& name){
    auto key=dnsCanonical(name);
    for(auto& [id,s]:types)if(dnsCanonical(s)==key)return id;
    return 0;
}
std::string dnsCanonical(std::string text){
    if(!text.empty()&&text.back()=='.')text.pop_back();
    for(char& c:text)if(c>='A'&&c<='Z')c=char(c+32);
    return text;
}
bool dnsValid(const std::string& raw){
    auto name=dnsCanonical(raw);
    if(name.empty()||name.size()>253)return false;
    size_t count=0;
    for(char c:name){
        if(c=='.'){if(!count)return false;count=0;continue;}
        if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_')||++count>63)return false;
    }
    return count!=0;
}
bool dnsWriteName(DnsBytes& out,const std::string& name){
    if(!name.empty()&&name!="."&&!dnsValid(name))return false;
    size_t at=0;
    while(at<name.size()&&name[at]!='.'){
        auto end=std::min(name.find('.',at),name.size());
        out.push_back(uint8_t(end-at));out.insert(out.end(),name.begin()+at,name.begin()+end);
        at=end+1;
    }
    out.push_back(0);return true;
}
std::optional<std::string> dnsReadName(const uint8_t* pkt,size_t len,size_t& pos){
    std::string name;size_t p=pos,jumpEnd=0;
    unsigned jumps=0;
    // A pointer always refers to a previous suffix. Refuse reserved label
    // formats, forward references, pointers into the header and >255 bytes.
    size_t limit=len;
    while(p<limit){
        auto n=pkt[p++];
        if(!n){pos=jumpEnd?jumpEnd:p;return name;}
        if((n&0xc0)==0xc0){
            if(p>=limit||++jumps>32)return {};
            size_t where=((n&63)<<8)|pkt[p];
            if(where<12||where>=p-1)return {};
            if(!jumpEnd)jumpEnd=p+1;
            limit=p-1;p=where;continue;
        }
        if(n>63||p+n>limit||name.size()+(name.empty()?0:1)+n>253)return {};
        if(!name.empty())name.push_back('.');
        for(size_t i=0;i<n;++i){
            auto c=pkt[p++];
            if(c==0||c=='.')return {};
            name.push_back(char(c));
        }
    }
    return {};
}
namespace {
// RFC 2782. A target in SRV RDATA is a complete, uncompressed DNS name.
// Check the boundaries independently of labels elsewhere in the message.
std::optional<std::string> srvTarget(const uint8_t* data,size_t size){
    if(size<7)return {};
    for(size_t p=6;p<size;){
        auto n=data[p++];
        if(n>63||p+n>size)return {};
        if(!n){
            if(p!=size)return {};
            size_t pos=6;
            return dnsReadName(data,size,pos);
        }
        p+=n;
    }
    return {};
}
std::optional<std::string> writeSrv(DnsBytes& bytes,const std::string& value){
    std::istringstream input(value);
    std::string word;
    for(int i=0;i<3;++i){
        if(!(input>>word))return {};
        uint16_t number=0;
        auto end=word.data()+word.size();
        auto result=std::from_chars(word.data(),end,number);
        if(result.ec!=std::errc{}||result.ptr!=end)return {};
        add16(bytes,number);
    }
    std::string target;
    if(!(input>>target)||input>>word||(target!="."&&!dnsValid(target)))return {};
    target=dnsCanonical(target);
    if(!dnsWriteName(bytes,target))return {};
    return target;
}
struct NameWriter {
    DnsBytes& out;
    std::map<std::string,uint16_t> positions;
    bool put(std::string name){
        if(!name.empty()&&name!="."&&!dnsValid(name))return false;
        if(!name.empty()&&name.back()=='.')name.pop_back();
        size_t pos=0;
        while(pos<name.size()){
            auto suffix=name.substr(pos);
            auto it=positions.find(suffix);
            if(it!=positions.end()){add16(out,0xc000|it->second);return true;}
            if(out.size()<0x4000)positions.emplace(suffix,uint16_t(out.size()));
            auto end=std::min(name.find('.',pos),name.size());
            out.push_back(uint8_t(end-pos));out.insert(out.end(),name.begin()+pos,name.begin()+end);
            pos=end+1;
        }
        out.push_back(0);return true;
    }
    bool record(const DnsMsg::Record& r){
        if(!put(r.name)||r.rdata.size()>65535)return false;
        add16(out,r.type);add16(out,r.rclass);add32(out,r.ttl);
        auto start=out.size();add16(out,0);
        const auto& d=r.rdata;
        if(r.type==RT_SRV&&!srvTarget(d.data(),d.size()))return false;
        if(namesOnly(r.type)||r.type==RT_MX||r.type==RT_SOA){
            size_t pos=0;
            if(r.type==RT_MX){
                if(d.size()<3)return false;
                add16(out,rd16(d.data()));pos=2;
            }
            for(int i=0;i<(r.type==RT_SOA?2:1);++i){
                auto name=dnsReadName(d.data(),d.size(),pos);
                if(!name||!put(*name))return false;
            }
            if(d.size()!=pos+(r.type==RT_SOA?20:0))return false;
            out.insert(out.end(),d.begin()+pos,d.end());
        }else out.insert(out.end(),d.begin(),d.end());
        if(out.size()>65535)return false;
        wr16(out.data()+start,uint16_t(out.size()-start-2));return true;
    }
};
}
void DnsMsg::write(DnsBytes& out)const{
    out.assign(12,0);
    NameWriter writer{out,{}};
    wr16(out.data(),id);
    uint16_t flags=(qr?0x8000:0)|uint16_t((opcode&15)<<11)|(aa?0x400:0)|
        (tc?0x200:0)|(rd?0x100:0)|(ra?0x80:0)|(rcode&15);
    wr16(out.data()+2,flags);
    wr16(out.data()+4,uint16_t(questions.size()));wr16(out.data()+6,uint16_t(answers.size()));
    wr16(out.data()+8,uint16_t(authorities.size()));wr16(out.data()+10,uint16_t(additionals.size()));
    for(auto& q:questions){
        if(!writer.put(q.name)||out.size()>65531){out.clear();return;}
        add16(out,q.type);add16(out,q.qclass);
    }
    for(auto rr:{&answers,&authorities,&additionals})
        for(auto& r:*rr)if(!writer.record(r)){out.clear();return;}
}
std::optional<DnsMsg> DnsMsg::parse(const uint8_t* p,size_t len){
    if(len<12||len>65535)return {};
    DnsMsg m;m.id=rd16(p);auto f=rd16(p+2);
    m.qr=f&0x8000;m.opcode=(f>>11)&15;m.aa=f&0x400;m.tc=f&0x200;
    m.rd=f&0x100;m.ra=f&0x80;m.rcode=f&15;
    size_t pos=12;
    auto qd=rd16(p+4);
    if(qd>4)return {};
    for(unsigned i=0;i<qd;++i){
        auto name=dnsReadName(p,len,pos);if(!name||pos+4>len)return {};
        m.questions.push_back({*name,rd16(p+pos),rd16(p+pos+2)});pos+=4;
    }
    bool opt=false;
    auto parseRecords=[&](auto& list,uint16_t count){
        for(unsigned i=0;i<count;++i){
            auto name=dnsReadName(p,len,pos);if(!name||pos+10>len)return false;
            Record r{*name,rd16(p+pos),rd16(p+pos+2),rd32(p+pos+4),{}};
            size_t size=rd16(p+pos+8);pos+=10;
            size_t end=pos+size;if(end>len)return false;
            if(r.type==RT_OPT){
                if(opt||!name->empty()||&list!=&m.additionals)return false;
                opt=true;
                for(size_t k=pos;k<end;){
                    if(k+4>end)return false;
                    k+=4+rd16(p+k+2);if(k>end)return false;
                }
            }else if(r.ttl&0x80000000u)r.ttl=0;
            if(r.rclass==RC_IN&&((r.type==RT_A&&size!=4)||(r.type==RT_AAAA&&size!=16)))return false;
            if(r.type==RT_SRV&&!srvTarget(p+pos,size))return false;
            if(namesOnly(r.type)||r.type==RT_MX||r.type==RT_SOA){
                if(r.type==RT_MX){
                    if(size<3)return false;
                    add16(r.rdata,rd16(p+pos));pos+=2;
                }
                for(int j=0;j<(r.type==RT_SOA?2:1);++j){
                    auto target=dnsReadName(p,len,pos);
                    if(!target||pos>end||!dnsWriteName(r.rdata,*target))return false;
                }
                if(pos+(r.type==RT_SOA?20:0)!=end)return false;
            }
            if(r.type==RT_TXT){
                if(!size)return false;
                for(auto i=pos;i<end;){i+=1+p[i];if(i>end)return false;}
            }
            r.rdata.insert(r.rdata.end(),p+pos,p+end);pos=end;
            list.push_back(std::move(r));
        }
        return true;
    };
    if(!parseRecords(m.answers,rd16(p+6))||!parseRecords(m.authorities,rd16(p+8))||
       !parseRecords(m.additionals,rd16(p+10))||pos!=len)return {};
    return m;
}
uint16_t DnsMsg::udpSize()const{
    for(auto& r:additionals)if(r.type==RT_OPT)return std::max<uint16_t>(512,r.rclass);
    return 512;
}
std::string DnsMsg::Record::text()const{
    if(type==RT_SRV){
        auto target=srvTarget(rdata.data(),rdata.size());if(!target)return {};
        auto p=rdata.data();
        return std::to_string(rd16(p))+" "+std::to_string(rd16(p+2))+" "+
               std::to_string(rd16(p+4))+" "+(target->empty()?".":*target);
    }
    if(type==RT_A&&rdata.size()==4)return Ipv4(rd32(rdata.data())).str();
    if(type==RT_AAAA&&rdata.size()==16){
        v6::Address a;std::copy(rdata.begin(),rdata.end(),a.b.begin());return a.str();
    }
    if(type==RT_TXT){
        std::string value;
        for(size_t i=0;i<rdata.size();){
            auto n=rdata[i++];if(i+n>rdata.size())return {};
            value.append(rdata.begin()+i,rdata.begin()+i+n);i+=n;
        }
        return value;
    }
    if(namesOnly(type)||type==RT_SOA||type==RT_MX){
        size_t pos=type==RT_MX?2:0;
        auto name=dnsReadName(rdata.data(),rdata.size(),pos);if(!name)return {};
        if(type==RT_MX)return std::to_string(rd16(rdata.data()))+" "+*name;
        if(type!=RT_SOA)return *name;
        auto second=dnsReadName(rdata.data(),rdata.size(),pos);
        if(!second||pos+20!=rdata.size())return {};
        std::string soa=*name+" "+*second;
        for(size_t i=pos;i<pos+20;i+=4)soa+=" "+std::to_string(rd32(rdata.data()+i));
        return soa;
    }
    return std::to_string(rdata.size())+" Б";
}
std::optional<uint32_t> DnsMsg::Record::negativeTtl()const{
    if(type!=RT_SOA||rclass!=RC_IN||rdata.size()<22)return {};
    return std::min(ttl,rd32(rdata.data()+rdata.size()-4));
}

bool DnsServer::add(const std::string& raw,uint16_t type,const std::string& value,uint32_t ttl,uint16_t preference){
    if((!dnsValid(raw)&&!(raw=="."&&mode==Authoritative&&origin.empty()))||
       !inZone(raw)||ttl>0x7fffffffu||zone.size()>=1024||
       (mode==Authoritative&&type==RT_CNAME&&dnsCanonical(raw)==origin))return false;
    auto name=dnsCanonical(raw);
    DnsBytes bytes;
    if(type==RT_A){
        auto ip=Ipv4::parse(value);if(!ip)return false;
        add32(bytes,ip->v);
    }else if(type==RT_AAAA){
        auto ip=v6::Address::parse(value);if(!ip)return false;
        bytes.assign(ip->b.begin(),ip->b.end());
    }else if(type==RT_SRV){
        auto target=writeSrv(bytes,value);if(!target)return false;
        for(const auto& rr:zone)if(rr.type==RT_CNAME&&rr.name==*target)return false;
    }else if(namesOnly(type)||type==RT_MX){
        if(!dnsValid(value))return false;
        if(type==RT_CNAME)for(const auto& rr:zone)
            if(rr.type==RT_SRV&&srvTarget(rr.rdata.data(),rr.rdata.size())==name)return false;
        if(type==RT_MX)add16(bytes,preference);
        dnsWriteName(bytes,dnsCanonical(value));
    }else if(type==RT_TXT){
        if(value.size()>255)return false;
        bytes.push_back(uint8_t(value.size()));bytes.insert(bytes.end(),value.begin(),value.end());
    }else return false;
    for(auto& rr:zone)if(rr.name==name){
        if(rr.type==type&&rr.rdata==bytes)return true;
        if(rr.type==RT_CNAME||type==RT_CNAME)return false;
    }
    zone.push_back({name,type,ttl,std::move(bytes)});return true;
}
void DnsServer::addA(const std::string& name,Ipv4 ip,uint32_t ttl){add(name,RT_A,ip.str(),ttl);}
void DnsServer::addCname(const std::string& name,const std::string& target,uint32_t ttl){add(name,RT_CNAME,target,ttl);}
void DnsServer::addPtr(const std::string& name,const std::string& target,uint32_t ttl){add(name,RT_PTR,target,ttl);}
bool DnsServer::inZone(const std::string& raw)const{
    return mode==Flat||(mode==Authoritative&&domainOf(dnsCanonical(raw),origin));
}
bool DnsServer::sendsReferral(const std::string& name,DnsMsg& r)const{
    if(mode!=Authoritative)return false;
    // The first zone cut from the apex wins, even if the entered master
    // file contains records below the cut. Sibling glue is allowed only
    // from data inside this parent. RFC 1034 §4.3.2 and RFC 9471.
    std::string cut;
    for(auto& rr:zone)if(rr.type==RT_NS&&rr.name!=origin&&domainOf(name,rr.name)&&
                        (cut.empty()||rr.name.size()<cut.size()))cut=rr.name;
    if(cut.empty())return false;
    r.aa=!r.answers.empty();
    std::set<std::string> servers;
    for(auto& rr:zone)if(rr.type==RT_NS&&rr.name==cut){
        r.authorities.push_back({rr.name,rr.type,RC_IN,rr.ttl,rr.rdata});
        servers.insert(dnsCanonical(r.authorities.back().text()));
    }
    for(auto& rr:zone)if((rr.type==RT_A||rr.type==RT_AAAA)&&servers.count(rr.name)&&inZone(rr.name))
        r.additionals.push_back({rr.name,rr.type,RC_IN,rr.ttl,rr.rdata});
    // OPT is conventionally the last pseudo-record.
    if(r.additionals.size()>1&&r.additionals.front().type==RT_OPT)
        std::rotate(r.additionals.begin(),r.additionals.begin()+1,r.additionals.end());
    return true;
}
namespace {
// A local server only creates class IN records. Never duplicate an answer
// as a hint and keep a single TTL per RRset, including ANY and glue (RFC 2181).
using RecordKey=std::pair<std::string,uint16_t>;
void uniformTtl(std::vector<DnsMsg::Record>& records){
    if(records.size()<2)return;
    std::map<RecordKey,uint32_t> minimum;
    for(const auto& rr:records)if(rr.type!=RT_OPT){
        auto [i,inserted]=minimum.emplace(RecordKey{rr.name,rr.type},rr.ttl);
        if(!inserted)i->second=std::min(i->second,rr.ttl);
    }
    for(auto& rr:records)if(rr.type!=RT_OPT)rr.ttl=minimum.at({rr.name,rr.type});
}
// Only attach locally known addresses. A delegation has its own glue rules.
void addressHints(const DnsServer& server,DnsMsg& reply){
    std::set<std::string> targets;
    std::set<RecordKey> answered;
    for(const auto& record:reply.answers){
        if(record.type==RT_A||record.type==RT_AAAA)answered.emplace(record.name,record.type);
        if(record.type!=RT_NS&&record.type!=RT_MX&&record.type!=RT_SRV)continue;
        size_t pos=record.type==RT_SRV?6:record.type==RT_MX?2:0;
        auto host=dnsReadName(record.rdata.data(),record.rdata.size(),pos);
        if(host&&!host->empty()&&server.inZone(*host))targets.insert(dnsCanonical(*host));
    }
    if(targets.empty())return;
    if(server.mode==DnsServer::Authoritative){
        for(const auto& rr:server.zone)if(rr.type==RT_NS&&rr.name!=server.origin){
            for(auto i=targets.begin();i!=targets.end();){
                if(domainOf(*i,rr.name))i=targets.erase(i);else ++i;
            }
        }
    }
    for(const auto& rr:server.zone)if((rr.type==RT_A||rr.type==RT_AAAA)&&targets.count(rr.name)&&
                                      !answered.count({rr.name,rr.type})){
        reply.additionals.push_back({rr.name,rr.type,RC_IN,rr.ttl,rr.rdata});
    }
    if(reply.additionals.size()>1&&reply.additionals.front().type==RT_OPT)
        std::rotate(reply.additionals.begin(),reply.additionals.begin()+1,reply.additionals.end());
}
}
DnsMsg DnsServer::answer(const DnsMsg& q)const{
    DnsMsg r;r.id=q.id;r.rd=q.rd;r.qr=true;r.opcode=q.opcode;
    r.ra=mode==Recursive;
    if(q.opcode){r.rcode=4;return r;}
    if(q.questions.size()!=1||q.qr){r.rcode=1;return r;}
    r.questions=q.questions;
    const auto& question=q.questions[0];
    if(question.qclass!=RC_IN){r.rcode=5;return r;}
    for(auto& opt:q.additionals)if(opt.type==RT_OPT){
        // EDNS version 0. Higher versions receive BADVERS via extended RCODE.
        bool bad=(opt.ttl>>16)&255;
        r.additionals.push_back({{},RT_OPT,1232,bad?0x01000000u:0u,{}});
        if(bad)return r;
    }
    if(mode==Recursive)return r; // Async resolution is handled by serve().
    r.aa=true;
    std::set<std::string> seen;
    auto current=dnsCanonical(question.name);
    for(;;){
        if(!seen.insert(current).second||seen.size()>17){
            r.answers.clear();r.rcode=2;r.aa=false;break;
        }
        if(!inZone(current)){
            if(r.answers.empty()){r.rcode=5;r.aa=false;}
            break;
        }
        if(sendsReferral(current,r))break;
        bool exists=mode==Authoritative&&current==origin,found=false;
        std::string alias;
        for(const auto& rr:zone){
            if(rr.name!=current){exists|=domainOf(rr.name,current);continue;}
            exists=true;
            if(rr.type!=question.type&&question.type!=RT_ANY&&rr.type!=RT_CNAME)continue;
            DnsMsg::Record record{rr.name,rr.type,RC_IN,rr.ttl,rr.rdata};
            if(rr.type==RT_CNAME&&question.type!=RT_CNAME&&question.type!=RT_ANY)alias=dnsCanonical(record.text());
            else found=true;
            r.answers.push_back(std::move(record));
        }
        if(!alias.empty()){current=alias;continue;}
        if(found){
            if(question.type==RT_MX||question.type==RT_NS||question.type==RT_SRV||question.type==RT_ANY)
                addressHints(*this,r);
            break;
        }
        // Only the flat lab directory has no separately configured zone
        // origins. Supply one SOA at the common two-label suffix for negative
        // answers. Empty non-terminals exist and give NOERROR/NODATA.
        auto origin=current;auto dot=current.rfind('.');
        if(dot!=std::string::npos&&dot){
            auto previous=current.rfind('.',dot-1);if(previous!=std::string::npos)origin=current.substr(previous+1);
        }
        if(mode==Authoritative)origin=this->origin;
        auto suffix=origin.empty()?"":"."+origin;
        DnsBytes value;
        if(!dnsWriteName(value,"ns"+suffix)||!dnsWriteName(value,"hostmaster"+suffix)){
            value.clear();dnsWriteName(value,"ns");dnsWriteName(value,"hostmaster");
        }
        for(uint32_t n:{1u,3600u,600u,86400u,negativeSeconds})add32(value,n);
        DnsMsg::Record soa{origin,RT_SOA,RC_IN,negativeSeconds,std::move(value)};
        if(exists&&question.type==RT_SOA&&current==origin)r.answers.push_back(soa);
        else{r.rcode=exists?0:3;r.authorities.push_back(soa);}
        break;
    }
    uniformTtl(r.answers);
    uniformTtl(r.authorities);
    uniformTtl(r.additionals);
    return r;
}
DnsBytes DnsServer::reply(const DnsMsg& q,bool tcp){
    auto r=answer(q);
    if(!r.rcode&&mode==Recursive)r.rcode=5; // No transport to perform iteration.
    return payload(q,std::move(r),tcp);
}
DnsBytes DnsServer::payload(const DnsMsg& q,DnsMsg answerMsg,bool tcp){
    ++queries;if(tcp)++tcpQueries;
    if(!answerMsg.aa&&!answerMsg.authorities.empty()&&answerMsg.authorities.front().type==RT_NS)++stats.referrals;
    DnsBytes b;answerMsg.write(b);
    auto limit=tcp?65535u:std::min<uint16_t>(1232,q.udpSize());
    // Omit optional address hints before signalling truncation (RFC 2181 §9).
    // Referral glue is required and must take the TC path when incomplete.
    if((b.empty()||b.size()>limit)&&answerMsg.authorities.empty()&&!answerMsg.additionals.empty()){
        auto& additional=answerMsg.additionals;
        additional.erase(std::remove_if(additional.begin(),additional.end(),
            [](const auto& rr){return rr.type==RT_A||rr.type==RT_AAAA;}),additional.end());
        answerMsg.write(b);
    }
    if(b.empty()||b.size()>limit){
        // Do not present part of a required RRset as a complete answer.
        answerMsg.authorities.clear();answerMsg.answers.clear();
        auto& additional=answerMsg.additionals;
        additional.erase(std::remove_if(additional.begin(),additional.end(),
            [](auto& rr){return rr.type!=RT_OPT;}),additional.end());
        if(tcp){answerMsg.aa=false;answerMsg.rcode=2;}
        else{++truncated;answerMsg.tc=true;}
        answerMsg.write(b);
    }
    return b;
}
#include "DnsIterator.inc"

std::string DnsResolver::Result::message()const{
    std::string s="DNS · "+status+". ";
    if(status=="NXDOMAIN")s+="Сервер не нашёл такого имени. Проверьте написание и зону.";
    else if(status=="NODATA")s+="Имя есть, но нет записи нужного типа.";
    else if(status=="SERVFAIL")s+="Сервер не смог получить ответ. Проверьте цепочку CNAME и делегирование на DNS-сервере.";
    else if(status=="REFERRAL")s+="Этот сервер направляет запрос к другой зоне. Спросите указанный NS или выберите рекурсивный сервер.";
    else if(status=="ALIAS")s+="Целевое имя относится к другой зоне. Спросите рекурсивный сервер.";
    else if(status=="TCP_FAILED"||(status=="TIMEOUT"&&tcp))s+="Нет ответа по TCP. Проверьте путь и разрешение TCP 53.";
    else if(status=="TIMEOUT")s+="Сервер не ответил. Проверьте адрес DNS, службу и разрешение UDP 53.";
    else if(status=="NO_ROUTE")s+="Нет пути к серверу. Проверьте адрес ПК и шлюз.";
    else if(status=="REFUSED")s+="Сервер отказался отвечать на этот запрос.";
    else if(status=="BUSY")s+="Слишком много одновременных запросов. Повторите позже.";
    else s+="Проверьте имя и параметры запроса.";
    if(cached)s+=" Ответ из кэша. Для повторного запроса используйте ipconfig /flushdns.";
    return s;
}
std::optional<Ipv4> DnsResolver::Result::address()const{
    if(status!="NOERROR")return {};
    for(auto& r:records)if(r.type==RT_A&&r.rdata.size()==4)return Ipv4(rd32(r.rdata.data()));
    return {};
}

void DnsResolver::attach(Engine& timer,const void* host,UdpStack& socket,TcpStack& streams,DnsServer& local,
                         std::function<Ipv4(Ipv4)> route){
    clock=&timer;owner=host;udp=&socket;tcp=&streams;authority=&local;source=std::move(route);
    listening=false;wake=0;channels.clear();pending.clear();
    life=std::make_shared<DnsResolver*>(this);
}
void DnsResolver::listen(bool on){
    if(!clock||listening==on)return;
    if(!on){
        listening=false;udp->close(DNS_PORT);tcp->unlisten(DNS_PORT);
        if(authority)authority->flush();
        for(auto it=channels.begin();it!=channels.end();){
            if(it->second.incoming){tcp->abortConn(it->first);it=channels.erase(it);}else ++it;
        }
        return;
    }
    if(!udp->bind(DNS_PORT))return;
    if(!tcp->listen(DNS_PORT)){udp->close(DNS_PORT);return;}
    listening=true;
    udp->socks.at(DNS_PORT).onReceive=[this](const UdpSock::Dgram& d){
        if(!d.srcPort||!d.srcIp.v||!d.dstIp.v||d.dstIp.isLimitedBroadcast())return;
        auto q=DnsMsg::parse(d.data.data(),d.data.size());if(!q||q->qr)return;
        serve(*q,false,[this,local=d.dstIp,remote=d.srcIp,port=d.srcPort](const DnsBytes& reply){
            if(!reply.empty())udp->sendTo(local,DNS_PORT,remote,port,reply.data(),reply.size());
        });
    };
}
void DnsResolver::clearClient(){
    cache.clear();
    if(authority)authority->flush();
    for(auto& [id,p]:pending)if(p.port)udp->close(p.port);
    pending.clear();
    for(auto it=channels.begin();it!=channels.end();){
        if(!it->second.incoming){tcp->abortConn(it->first);it=channels.erase(it);}else ++it;
    }
}
void DnsResolver::resolve(const std::string& name,std::function<void(std::optional<Ipv4>)> cb){
    lookup(name,RT_A,[cb=std::move(cb)](const Result& r){cb(r.address());});
}
void DnsResolver::lookup(const std::string& name,uint16_t type,Callback cb,bool tcpOnly,bool useCache,bool recurse){
    if(!cb)return;
    if(!clock||!server.v||(!dnsValid(name)&&name!=".")||!type||type==RT_OPT){cb(Result{"INVALID",{}});return;}
    auto keyName=dnsCanonical(name);
    if(useCache&&!tcpOnly&&recurse){
        auto it=cache.find(cacheKey(keyName,type));
        if(it==cache.end())it=cache.find(cacheKey(keyName,0));
        if(it!=cache.end()){
            if(it->second.server==server&&it->second.expiresAt>clock->now()){
                ++cacheHits;auto value=it->second.answer;value.cached=true;
                auto remain=(it->second.expiresAt-clock->now())/SEC;
                for(auto& record:value.records)record.ttl=uint32_t(std::min<Ns>(remain,record.ttl));
                cb(value);return;
            }
            cache.erase(it);
        }
    }
    for(auto& [id,p]:pending)if(!p.raw&&p.rd==recurse&&p.peer==server&&p.type==type&&p.name==keyName&&p.direct==tcpOnly){
        if(p.callbacks.size()<256)p.callbacks.push_back(std::move(cb));else cb(Result{"BUSY",{}});
        return;
    }
    if(pending.size()>=256){cb(Result{"BUSY",{}});return;}
    Pending p;p.peer=server;p.local=source(server);p.type=type;p.name=keyName;p.direct=tcpOnly;
    if(!p.local.v){cb(Result{"NO_ROUTE",{}});return;}
    p.rd=recurse;p.callbacks.push_back(std::move(cb));submit(std::move(p));
}
void DnsResolver::pairWithV4(DnsResolver& v4,std::function<Ipv4(const std::string&)> endpoint){
    partner=v4.life;v4.partner=life;endpoint6=std::move(endpoint);
}
void DnsResolver::iterate(const std::string& target,const std::string& name,uint16_t type,Raw cb){
    auto other=partner.lock();
    bool v6=target.find(':')!=std::string::npos;
    auto via=v6==bool(endpoint6)?this:other?*other:nullptr;
    if(!via||!via->clock||v6!=bool(via->endpoint6)||via->pending.size()>=256){cb(nullptr);return;}
    auto ip=v6?via->endpoint6(target):Ipv4::parse(target).value_or(Ipv4());
    if(!ip.v||(!v6&&(!ip.octet(0)||ip.octet(0)>=224))){cb(nullptr);return;}
    Pending p;p.peer=ip;p.local=via->source(ip);
    if(!p.local.v||p.peer==p.local){cb(nullptr);return;}
    p.rd=false;p.name=name;p.type=type;p.raw=std::move(cb);
    via->submit(std::move(p));
}
void DnsResolver::submit(Pending p){
    // Deterministic transaction sequence for reproducing classroom traces.
    do{cursor=1664525u*cursor+1013904223u;p.id=uint16_t(cursor>>16);}while(pending.count(p.id));
    if(!p.direct){
        p.port=udp->ephemeralPort();
        if(!p.port||!udp->bind(p.port,p.local)){
            if(p.raw)p.raw(nullptr);
            else for(auto& cb:p.callbacks)cb(Result{"BUSY",{}});
            return;
        }
        udp->socks.at(p.port).onReceive=[this,port=p.port](const UdpSock::Dgram& d){
            auto msg=DnsMsg::parse(d.data.data(),d.data.size());
            if(!msg||d.srcPort!=DNS_PORT){++ignored;return;}
            receive(*msg,port,0,d.srcIp,d.dstIp);
        };
    }
    uint16_t id=p.id;bool stream=p.direct;pending.emplace(id,std::move(p));
    if(stream)sendTcp(id);else sendUdp(id);
}
void DnsResolver::arm(Ns deadline){
    if(!deadline||(wake&&wake<=deadline))return;
    wake=deadline;
    clock->scheduleFor(owner,deadline>clock->now()?deadline-clock->now():1,[this,deadline]{
        if(deadline==wake){wake=0;tick();}
    });
}
DnsBytes DnsResolver::query(const Pending& p)const{
    DnsMsg q;q.id=p.id;q.rd=p.rd;q.questions.push_back({p.name,p.type,RC_IN});
    if(udpPayload)q.additionals.push_back({{},RT_OPT,std::max<uint16_t>(udpPayload,512),0,{}});
    DnsBytes b;q.write(b);return b;
}
void DnsResolver::sendUdp(uint16_t id){
    auto& p=pending.at(id);
    auto b=query(p);
    ++p.tries;++udpQueries;
    p.due=clock->now()+(p.raw?800*MS:p.tries==3?4*SEC:2*SEC);arm(p.due);
    udp->sendTo(p.local,p.port,p.peer,DNS_PORT,b.data(),b.size());
}
void DnsResolver::sendTcp(uint16_t id){
    auto& p=pending.at(id);
    if(p.port){udp->close(p.port);p.port=0;++tcpFallbacks;}
    for(auto& [key,channel]:channels)if(!channel.incoming&&channel.peer==p.peer&&channel.local==p.local){
        auto it=tcp->conns.find(key);
        if(it!=tcp->conns.end()&&(it->second.state==TcpState::Established||it->second.state==TcpState::SynSent)){
            p.stream=key;break;
        }
    }
    if(!p.stream){
        if(channels.size()>=128){complete(id,Result{"BUSY",{}});return;}
        p.stream=tcp->connect(p.local,p.peer,DNS_PORT);
        if(!p.stream){complete(id,Result{"TCP_FAILED",{},true});return;}
        channels.emplace(p.stream,Channel{false,p.peer,p.local,{},{},0});
    }
    auto& channel=channels.at(p.stream);
    auto q=query(p);add16(channel.queued,uint16_t(q.size()));channel.queued.insert(channel.queued.end(),q.begin(),q.end());
    ++tcpQueries;channel.idle=p.due=clock->now()+(p.raw?2*SEC:5*SEC);arm(p.due);
    if(pumping)arm(clock->now()+1);else pump();
}
void DnsResolver::closeOutgoing(uint16_t id,const DnsMsg* answer){
    auto it=pending.find(id);if(it==pending.end())return;
    auto transaction=std::move(it->second);pending.erase(it);
    if(transaction.port)udp->close(transaction.port);
    transaction.raw(answer);
}
void DnsResolver::saveResult(const Pending& p,const std::string& qname,const Result& reply,uint32_t ttl){
    if(ttl&&server==p.peer&&p.rd){
        auto name=cacheKey(qname,p.type);
        auto missing=cacheKey(qname,0);
        if(reply.status=="NXDOMAIN"&&reply.records.empty()){
            for(auto i=cache.lower_bound(qname+"|");i!=cache.end()&&i->first.rfind(qname+"|",0)==0;)
                i=cache.erase(i);
            name=missing;
        }else cache.erase(missing);
        if(cache.size()>=512&&!cache.count(name)){
            auto expire=std::min_element(cache.begin(),cache.end(),[](auto& a,auto& b){
                return a.second.expiresAt<b.second.expiresAt;
            });
            cache.erase(expire);
        }
        cache[name]={reply,p.peer,clock->now()+Ns(ttl)*SEC};
    }
}
void DnsResolver::complete(uint16_t id,Result reply,uint32_t ttl){
    auto it=pending.find(id);if(it==pending.end())return;
    if(it->second.raw){closeOutgoing(id,nullptr);return;}
    auto p=std::move(it->second);pending.erase(it);
    if(p.port)udp->close(p.port);
    saveResult(p,p.name,reply,ttl);
    for(auto& cb:p.callbacks)cb(reply);
}
void DnsResolver::receive(const DnsMsg& msg,uint16_t port,uint32_t connection,Ipv4 remote,Ipv4 local){
    auto it=pending.find(msg.id);
    if(!msg.qr||msg.opcode||msg.questions.size()!=1||it==pending.end()){++ignored;return;}
    auto& p=it->second;auto& q=msg.questions[0];
    if(p.port!=port||p.stream!=connection||p.peer!=remote||p.local!=local||
       q.qclass!=RC_IN||p.type!=q.type||p.name!=dnsCanonical(q.name)){++ignored;return;}
    if(msg.tc&&!connection){sendTcp(msg.id);return;}
    if(p.raw){closeOutgoing(msg.id,msg.tc?nullptr:&msg);return;}
    Result reply{"NOERROR",{},connection!=0};
    if(msg.tc){reply.status="TRUNCATED";complete(msg.id,reply);return;}
    if(msg.rcode&&msg.rcode!=3){
        reply.status=msg.rcode==2?"SERVFAIL":msg.rcode==5?"REFUSED":msg.rcode==1?"FORMERR":"NOTIMP";
        complete(msg.id,reply,msg.rcode==2?2:0);return;
    }
    std::set<std::string> seen;
    auto current=p.name;uint32_t ttl=0x7fffffffu;
    for(;;){
        if(seen.size()>=17||!seen.insert(current).second){
            reply.status="SERVFAIL";complete(msg.id,reply,2);return;
        }
        bool found=false;std::string alias;
        for(auto& r:msg.answers){
            if(r.rclass!=RC_IN||dnsCanonical(r.name)!=current)continue;
            if(r.type==RT_CNAME&&p.type!=RT_CNAME&&p.type!=RT_ANY)alias=dnsCanonical(r.text());
            else if(r.type==p.type||p.type==RT_ANY)found=true;
            else continue;
            ttl=std::min(ttl,r.ttl);reply.records.push_back(r);
        }
        if(found&&!msg.rcode&&alias.empty()){complete(msg.id,reply,ttl);return;}
        if(!alias.empty()&&!found){current=alias;continue;}
        break;
    }
    for(auto& rr:msg.authorities){
        auto neg=rr.negativeTtl();if(!neg||!domainOf(current,dnsCanonical(rr.name)))continue;
        reply.status=msg.rcode==3?"NXDOMAIN":"NODATA";
        // RFC 2308 §§1,5. The SOA denies the final name. Its negative TTL
        // can outlive a cacheable alias, but the complete chain cannot.
        if(current!=p.name&&cacheableAliases(reply.records))
            saveResult(p,current,{reply.status,{},reply.tcp},*neg);
        complete(msg.id,reply,std::min(ttl,*neg));return;
    }
    if(!msg.rcode){
        std::set<std::string> ns;
        for(auto& r:msg.authorities)if(r.type==RT_NS&&r.rclass==RC_IN&&domainOf(current,dnsCanonical(r.name))){
            reply.records.push_back(r);ns.insert(dnsCanonical(r.text()));
        }
        if(!ns.empty()){
            for(auto& r:msg.additionals)if((r.type==RT_A||r.type==RT_AAAA)&&ns.count(dnsCanonical(r.name)))reply.records.push_back(r);
            reply.status="REFERRAL";complete(msg.id,reply);return;
        }
        if(!reply.records.empty()&&current!=p.name){reply.status="ALIAS";complete(msg.id,reply);return;}
    }
    if(msg.rcode==3||msg.answers.empty()){
        reply.status=msg.rcode==3?"NXDOMAIN":"NODATA";complete(msg.id,reply);
    }else ++ignored;
}

void DnsResolver::pump(){
    if(!clock||pumping||(!listening&&channels.empty()))return;
    pumping=true;
    const auto now=clock->now();
    if(listening)while(auto id=tcp->accept(DNS_PORT)){
        if(channels.size()>=128){tcp->abortConn(*id);continue;}
        auto& t=tcp->conns.at(*id);
        channels.emplace(*id,Channel{true,t.remoteIp,t.localIp,{},{},now+5*SEC});
    }
    // Deliver client callbacks outside iteration. A callback can start a new
    // transaction, reconfigure a service or close several sockets at once.
    struct Delivery {DnsMsg message;uint32_t id;Ipv4 peer,local;};
    std::vector<Delivery> responses;
    std::vector<uint32_t> closed;
    for(auto it=channels.begin();it!=channels.end();){
        auto id=it->first;auto& c=it->second;
        auto found=tcp->conns.find(id);
        bool done=found==tcp->conns.end()||found->second.state==TcpState::Closed;
        if(!done){
            auto& t=found->second;
            t.events.clear();
            if(t.state==TcpState::Established||t.state==TcpState::CloseWait){
                if(!t.recvBuf.empty()){
                    auto input=tcp->recv(id,t.recvBuf.size());
                    c.received.insert(c.received.end(),input.begin(),input.end());c.idle=now+5*SEC;
                }
                size_t next=0;
                while(c.received.size()-next>=2){
                    auto count=rd16(c.received.data()+next);
                    if(count<12){done=true;break;}
                    if(next+2+count>c.received.size())break;
                    auto msg=DnsMsg::parse(c.received.data()+next+2,count);
                    if(!msg||msg->qr==c.incoming){done=true;break;}
                    next+=2+count;
                    if(c.incoming){
                        serve(*msg,true,[this,id](const DnsBytes& b){
                            auto pos=channels.find(id);auto conn=tcp->conns.find(id);
                            if(pos==channels.end()||conn==tcp->conns.end()||!pos->second.incoming)return;
                            auto& channel=pos->second;
                            if(b.empty()||channel.queued.size()+conn->second.sendBuf.size()+b.size()>512*1024){
                                tcp->abortConn(id);channel.idle=0;return;
                            }
                            add16(channel.queued,uint16_t(b.size()));
                            channel.queued.insert(channel.queued.end(),b.begin(),b.end());
                            channel.idle=clock->now()+5*SEC;
                            if(!pumping)pump();
                        });
                    }else responses.push_back({std::move(*msg),id,c.peer,c.local});
                }
                if(next)c.received.erase(c.received.begin(),c.received.begin()+next);
                if(!done&&!c.queued.empty()){
                    if(!tcp->send(id,c.queued.data(),c.queued.size()))done=true;
                    c.queued.clear();c.idle=now+5*SEC;
                }
                if(t.state==TcpState::CloseWait)done=true;
            }
        }
        if(done||c.idle<=now){
            if(!c.incoming)closed.push_back(id);
            if(found!=tcp->conns.end()&&found->second.state!=TcpState::Closed)tcp->closeConn(id);
            it=channels.erase(it);
        }else{arm(c.idle);++it;}
    }
    pumping=false;
    for(auto& d:responses)receive(d.message,0,d.id,d.peer,d.local);
    for(auto id:closed){
        std::vector<uint16_t> errors;
        for(auto& [key,p]:pending)if(p.stream==id)errors.push_back(key);
        for(auto key:errors)complete(key,Result{"TCP_FAILED",{},true});
    }
}
void DnsResolver::tick(){
    std::vector<uint16_t> due;
    for(auto& [key,p]:pending)if(clock->now()>=p.due)due.push_back(key);else arm(p.due);
    for(auto id:due){
        auto it=pending.find(id);if(it==pending.end())continue;
        // RFC 9520 §3.1. At most three datagrams to one server.
        // The iterator alternates servers itself.
        if(!it->second.stream&&!it->second.raw&&it->second.tries<3){sendUdp(id);continue;}
        ++timeouts;
        complete(id,Result{"TIMEOUT",{},it->second.stream!=0},1);
    }
    pump();
}
std::string DnsResolver::display()const{
    std::ostringstream s;
    if(clock)for(auto& [key,item]:cache){
        if(item.server!=server||item.expiresAt<=clock->now())continue;
        s<<key.substr(0,key.find('|'))<<"   "<<item.answer.status<<"   TTL "<<(item.expiresAt-clock->now())/SEC<<" с\n";
        for(auto& r:item.answer.records)s<<"  "<<dnsType(r.type)<<"  "<<r.text()<<"\n";
    }
    return s.str().empty()?"Кэш DNS пуст.\n":s.str();
}
} // namespace net
