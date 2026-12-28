// Included from Bgp.h in net::bgp. The CLI and the graphical editor share
// one parser and formatter so policy stays identical when a project is loaded.
constexpr uint32_t noExport=0xffffff01u, noAdvertise=0xffffff02u, noExportSubconfed=0xffffff03u;
inline bool decimal(std::string_view word,unsigned& value,unsigned max){
    if(word.empty())return false;
    auto end=word.data()+word.size();
    auto result=std::from_chars(word.data(),end,value);
    return result.ec==std::errc{}&&result.ptr==end&&value<=max;
}
inline std::optional<uint32_t> readCommunity(std::string word){
    for(auto& c:word){
        if(c=='_')c='-';
        else if(c>='A'&&c<='Z')c=char(c+('a'-'A'));
    }
    if(word=="no-export")return noExport;
    if(word=="no-advertise")return noAdvertise;
    if(word=="local-as"||word=="no-export-subconfed")return noExportSubconfed;
    auto colon=word.find(':');unsigned asn=0,value=0;
    if(colon==word.npos||!decimal(std::string_view(word).substr(0,colon),asn,65534)||!asn||
       !decimal(std::string_view(word).substr(colon+1),value,65535))return {};
    return uint32_t(asn<<16)|value;
}
inline std::string communityText(uint32_t value){
    if(value==noExport)return "no-export";
    if(value==noAdvertise)return "no-advertise";
    if(value==noExportSubconfed)return "local-as";
    return std::to_string(value>>16)+":"+std::to_string(value&65535);
}
inline bool prefixName(const std::string& name){
    return !name.empty()&&name.size()<=32&&std::all_of(name.begin(),name.end(),[](char c){
        return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_';
    });
}
inline std::optional<Prefix> parsePrefix(const std::string& text){
    auto slash=text.find('/');if(slash==text.npos)return {};
    auto network=Ipv4::parse(text.substr(0,slash));unsigned bits=0;
    if(!network||network->v>=0xe0000000||!decimal(std::string_view(text).substr(slash+1),bits,32))return {};
    auto mask=maskBits(bits);
    if(network->v&~mask)return {};
    return Prefix{network->v,mask};
}
struct Prefix6 {
    v6::Address network;
    int bits=0;
    bool operator<(const Prefix6& p)const{return std::tie(network,bits)<std::tie(p.network,p.bits);}
    bool operator==(const Prefix6& p)const{return network==p.network&&bits==p.bits;}
    std::string str()const{return network.str()+"/"+std::to_string(bits);}
    bool valid()const{
        return bits>=0&&bits<=128&&network==network.network(bits)&&!network.multicast()&&!network.local()&&
               (network.usable()||(network.empty()&&bits<=96));
    }
};
inline std::optional<Prefix6> parsePrefix6(const std::string& text){
    auto slash=text.find('/');if(slash==text.npos)return {};
    auto network=v6::Address::parse(text.substr(0,slash));unsigned bits=0;
    if(!network||!decimal(std::string_view(text).substr(slash+1),bits,128))return {};
    Prefix6 p{*network,int(bits)};
    if(!p.valid())return {};
    return p;
}
struct Family4 {
    using Key=Prefix;
    static constexpr int width=32;
    static auto parse(const std::string& s){return parsePrefix(s);}
    static int bits(Prefix p){return length(p.second);}
    static bool covers(Prefix p,Prefix r){return (r.first&p.second)==p.first;}
    static auto name(Prefix p){return label(p);}
};
struct Family6 {
    using Key=Prefix6;
    static constexpr int width=128;
    static auto parse(const std::string& s){return parsePrefix6(s);}
    static int bits(Prefix6 p){return p.bits;}
    static bool covers(Prefix6 p,Prefix6 r){return p.network.contains(r.network,p.bits);}
    static auto name(Prefix6 p){return p.str();}
};
template<class Family>
struct Rule {
    using FamilyType=Family;
    typename Family::Key network{};
    int ge=-1,le=-1;
    bool permit=false;
    bool matches(typename Family::Key route)const{
        if(!Family::covers(network,route))return false;
        int n=Family::bits(route),base=Family::bits(network);
        return n>=(ge>=0?ge:base)&&n<=(le>=0?le:ge>=0?Family::width:base);
    }
    std::string text()const{
        std::string result=(permit?"permit ":"deny ")+Family::name(network);
        if(ge>=0)result+=" ge "+std::to_string(ge);
        if(le>=0)result+=" le "+std::to_string(le);
        return result;
    }
};
using PrefixRule=Rule<Family4>;
using PrefixList=std::map<int,PrefixRule>;
using PrefixList6=std::map<int,Rule<Family6>>;
using PrefixLists6=std::map<std::string,PrefixList6>;
using PrefixLists=std::map<std::string,PrefixList>;
// First matching sequence wins. A referenced but missing list fails closed.
template<class Lists>
inline bool allows(const Lists& lists,const std::string& name,typename Lists::mapped_type::mapped_type::FamilyType::Key route){
    if(name.empty())return true;
    auto it=lists.find(name);
    if(it!=lists.end())for(const auto& [seq,rule]:it->second)if(rule.matches(route))return rule.permit;
    return false;
}
template<class Family>
inline bool putRule(std::map<int,Rule<Family>>& list,const std::vector<std::string>& words,bool replace=true){
    size_t i=0;
    unsigned seq=0;
    if(words.size()>=2&&words[0]=="seq"){
        if(!decimal(words[1],seq,65535)||!seq)return false;
        i=2;
    }else{
        seq=list.empty()?5:unsigned(list.rbegin()->first)+5;
        if(seq>65535)return false;
    }
    if(i+2>words.size()||(words[i]!="permit"&&words[i]!="deny"))return false;
    if(list.count(int(seq))?!replace:list.size()>=256)return false;
    Rule<Family> r;r.permit=words[i++]=="permit";
    auto network=Family::parse(words[i++]);if(!network)return false;
    r.network=*network;
    while(i<words.size()){
        unsigned limit=0;
        if(i+2>words.size()||!decimal(words[i+1],limit,Family::width)||int(limit)<=Family::bits(r.network))return false;
        if(words[i]=="ge"&&r.ge<0&&r.le<0)r.ge=int(limit);
        else if(words[i]=="le"&&r.le<0)r.le=int(limit);
        else return false;
        i+=2;
    }
    if(r.le>=0&&r.ge>r.le)return false;
    list[int(seq)]=r;
    return true;
}
