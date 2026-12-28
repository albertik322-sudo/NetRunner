#include "Access6.h"
#include "AccessList.h"
#include "Dscp.h"
#include <algorithm>
#include <charconv>
#include <sstream>
namespace net::v6 {
namespace {
int decimal(const std::string& s,int last){
    if(s.empty()||s[0]<'0'||s[0]>'9')return -1;
    int n=0;auto end=s.data()+s.size();auto r=std::from_chars(s.data(),end,n);
    return r.ec==std::errc{}&&r.ptr==end&&n<=last?n:-1;
}
const std::map<int,std::string> protocols{
    {-1,"ipv6"},{6,"tcp"},{17,"udp"},{47,"gre"},{50,"esp"},{51,"ahp"},{58,"icmp"},
    {59,"no-next"},{88,"eigrp"},{89,"ospf"},{103,"pim"},{112,"vrrp"}
};
const std::map<int,std::string> messages{
    {1,"unreachable"},{2,"packet-too-big"},{3,"time-exceeded"},{4,"parameter-problem"},
    {128,"echo-request"},{129,"echo-reply"},{130,"mld-query"},{131,"mld-report"},{132,"mld-reduction"},
    {133,"router-solicitation"},{134,"router-advertisement"},{135,"nd-ns"},{136,"nd-na"},{137,"redirect"}
};
constexpr const char* ops[]={"","eq","gt","lt","range","neq"};
int service(const std::string& s){
    static const std::map<std::string,int> names{
        {"www",80},{"http",80},{"https",443},{"telnet",23},{"ftp",21},{"ssh",22},{"domain",53},
        {"dns",53},{"ntp",123},{"bgp",179},{"dhcpv6-client",546},{"dhcpv6-server",547},{"snmp",161}
    };
    auto p=names.find(s);return p==names.end()?decimal(s,65535):p->second;
}

}
Flow6 Flow6::read(const Header& h,const uint8_t* p,size_t n){
    Flow6 f;f.src=h.src;f.dst=h.dst;f.protocol=h.next;f.dscp=h.traffic>>2;f.label=h.label;
    if((h.next==TCP||h.next==UDP)&&n>=4){f.sport=rd16(p);f.dport=rd16(p+2);}
    if(h.next==TCP&&n>=14)f.flags=p[13];
    if(h.next==ICMP&&n>=2){f.type=p[0];f.code=p[1];}
    return f;
}
bool Match6::matches(Address address,int number)const{
    return network.contains(address,prefix)&&(!op||(number>=0&&number<=65535&&
           Acl::matchPort(uint16_t(number),op,uint16_t(port),uint16_t(last))));
}
std::string Match6::text()const{
    std::string s=!prefix?"any":prefix==128?"host "+network.str():network.str()+"/"+std::to_string(prefix);
    if(op>0&&op<=5){
        s+=" "+std::string(ops[op])+" "+std::to_string(port);
        if(op==4)s+=" "+std::to_string(last);
    }
    return s;
}
std::string Rule6::protoName(int p){auto i=protocols.find(p);return i==protocols.end()?std::to_string(p):i->second;}
std::string Rule6::icmpName(int t){auto i=messages.find(t);return i==messages.end()?std::to_string(t):i->second;}
std::string Rule6::text()const{
    if(!remark.empty())return "remark "+remark;
    auto s=std::string(permit?"permit ":"deny ")+protoName(protocol)+" "+src.text()+" "+dst.text();
    if(established)s+=" established";
    if(type>=0)s+=" "+icmpName(type);
    if(code>=0)s+=" "+std::to_string(code);
    if(dscp>=0)s+=" dscp "+std::to_string(dscp);
    if(label>=0)s+=" flow-label "+std::to_string(label);
    if(log)s+=" log";
    return s;
}
bool Rule6::matches(const Flow6& flow)const{
    return remark.empty()&&(protocol<0||protocol==flow.protocol)&&src.matches(flow.src,flow.sport)&&
        dst.matches(flow.dst,flow.dport)&&(!established||(flow.flags&(TCP_ACK|TCP_RST)))&&
        (type<0||type==flow.type)&&(code<0||code==flow.code)&&
        (dscp<0||dscp==flow.dscp)&&(label<0||label==flow.label);
}
std::optional<Rule6> Rule6::parse(const std::string& line){
    if(line.empty()||line.size()>640||line.find_first_of("\r\n")!=std::string::npos||line.find('\0')!=std::string::npos)return {};
    std::istringstream input(line);
    std::vector<std::string> tokens;
    for(std::string word;input>>word;)tokens.push_back(word);
    size_t i=0;
    auto peek=[&](){
        std::string word=i<tokens.size()?tokens[i]:std::string();
        for(char& c:word)if(c>='A'&&c<='Z')c+='a'-'A';
        return word;
    };
    auto take=[&](){auto s=peek();if(i<tokens.size())++i;return s;};
    Rule6 e;
    if(peek()=="sequence"||decimal(peek(),Acl::maxSequence)>=0){
        if(peek()=="sequence")++i;
        e.sequence=decimal(take(),Acl::maxSequence);if(e.sequence<=0)return {};
    }
    auto action=take();
    if(action=="remark"){
        while(i<tokens.size()){if(!e.remark.empty())e.remark+=" ";e.remark+=tokens[i++];}
        if(e.remark.empty()||e.remark.size()>256)return {};
        return e;
    }
    if(action!="deny"&&action!="permit")return {};
    e.permit=action=="permit";
    auto proto=take();if(proto=="icmpv6")proto="icmp";
    e.protocol=decimal(proto,255);
    if(e.protocol<0){
        auto it=std::find_if(protocols.begin(),protocols.end(),[&](auto& p){return p.second==proto;});
        if(it==protocols.end())return {};
        e.protocol=it->first;
    }
    auto endpoint=[&](Match6& m){
        auto word=take();
        if(word!="any"){
            bool host=word=="host";if(host)word=take();
            auto split=word.find('/');
            if(host!=(split==std::string::npos))return false;
            auto ip=Address::parse(word.substr(0,split));
            m.prefix=host?128:decimal(word.substr(split+1),128);
            if(!ip||m.prefix<0)return false;
            m.network=ip->network(m.prefix);
        }
        if(e.protocol==6||e.protocol==17){
            auto next=peek();
            for(int op=1;op<=5;++op)if(next==ops[op]){
                m.op=op;++i;m.port=service(take());if(m.port<0)return false;
                if(op==4){m.last=service(take());if(m.last<m.port)return false;}
                break;
            }
        }
        return true;
    };
    if(!endpoint(e.src)||!endpoint(e.dst))return {};
    while(i<tokens.size()){
        auto key=take();
        if(key=="log"&&!e.log)e.log=true;
        else if(key=="established"&&e.protocol==6&&!e.established)e.established=true;
        else if(key=="dscp"&&e.dscp<0){e.dscp=ds::parse(take());if(e.dscp<0)return {};}
        else if(key=="flow-label"&&e.label<0){e.label=decimal(take(),0xfffff);if(e.label<0)return {};}
        else if(key=="sequence"&&!e.sequence){e.sequence=decimal(take(),Acl::maxSequence);if(e.sequence<=0)return {};}
        else if(e.protocol==58&&e.type<0){
            if(key=="echo")key="echo-request";
            e.type=decimal(key,255);
            if(e.type<0)for(auto& [num,text]:messages)if(key==text){e.type=num;break;}
            if(e.type<0)return {};
            if(decimal(peek(),255)>=0)e.code=decimal(take(),255);
        }else return {};
    }
    return e;
}
bool Filter6::insert(Rule6 e,bool replace){
    int n=e.sequence;
    if(n<0)return false;
    if(!n){
        int last=entries.empty()?0:entries.rbegin()->first;
        if(last>Acl::maxSequence-10)return false;
        n=e.sequence=last+10;
    }
    if(entries.count(n)?!replace:entries.size()>=Access6::ruleLimit)return false;
    entries[n]=std::move(e);return true;
}
Decision6 Filter6::check(const Flow6& flow)const{
    bool empty=true;
    for(auto& [seq,e]:entries){
        if(!e.remark.empty())continue;
        empty=false;
        if(e.matches(flow))return {e.permit,Decision6::Rule,seq};
    }
    if(empty)return {true,Decision6::Empty};
    // IOS-style explicit rules precede both automatic NS/NA permits.
    if(flow.protocol==58&&(flow.type==135||flow.type==136))return {true,Decision6::Discovery};
    return {false,Decision6::Deny};
}
Decision6 Filter6::count(const Flow6& flow){
    auto d=check(flow);
    if(d.reason==Decision6::Rule)++entries.at(d.sequence).hits;
    if(d.reason==Decision6::Deny)++implicitDeny;
    if(d.reason==Decision6::Discovery)++discovery;
    return d;
}
void Filter6::clear(){
    implicitDeny=discovery=0;
    for(auto& [_,r]:entries){r.hits=0;r.logged=0;}
}
bool Access6::valid(const std::string& name){
    return !name.empty()&&name.size()<=64&&name.find_first_not_of("0123456789")!=std::string::npos&&
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")==std::string::npos;
}
bool Access6::create(const std::string& name){
    return valid(name)&&lists.size()<listLimit&&lists.emplace(name,Filter6{}).second;
}
bool Access6::remove(const std::string& name){
    if(!lists.erase(name))return false;
    for(auto it=bindings.begin();it!=bindings.end();){
        if(it->second==name)it=bindings.erase(it);else ++it;
    }
    return true;
}
bool Access6::bind(int port,bool inbound,const std::string& name){
    if(port<0)return false;
    if(name.empty()){bindings.erase({port,inbound});return true;}
    if(!lists.count(name))return false;
    bindings[{port,inbound}]=name;return true;
}
std::string Access6::bound(int port,bool inbound)const{
    auto it=bindings.find({port,inbound});
    return it==bindings.end()?"":it->second;
}
}
