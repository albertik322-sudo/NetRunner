// iperf3 control stream: state bytes, 37-byte cookie and bounded
// network-order length-prefixed JSON. No user text is executed or expanded.
#include "Throughput.h"
#include <charconv>
#include <iomanip>
#include <sstream>
namespace net::perf {
bool Config::valid()const{
    if((seconds!=0)==(bytes!=0)||seconds>15||bytes>(16u<<20)||dscp>63)return false;
    if(rate&&(rate<1000||rate>100000000))return false;
    if(udp)return !bytes&&seconds&&block>=128&&block<=8192&&rate&&
        uint64_t(rate)*seconds<=uint64_t(block)*8*100000;
    return block>=256&&block<=131072&&(!bytes||!rate||uint64_t(bytes)*8<=uint64_t(rate)*30);
}
namespace wire {
Text cookie(Ns time,uint64_t serial){
    Text s(cookieSize,0);
    uint64_t seed=phy::mix(time)^phy::mix(serial);
    for(size_t i=0;i<cookieSize-1;++i){
        seed=phy::mix(seed);
        s[i]="abcdefghijklmnopqrstuvwxyz0123456789"[seed%36];
    }
    return s;
}
bool validCookie(const Text& id){
    if(id.size()!=cookieSize||id.back()!=0)return false;
    return std::all_of(id.begin(),id.end()-1,[](char c){return c>=33&&c<=126;});
}
Text frame(const Text& json){
    if(json.empty()||json.size()>limit)return {};
    Text s(4,0);wr32(reinterpret_cast<uint8_t*>(s.data()),uint32_t(json.size()));
    s+=json;return s;
}
int extract(Text& buf,Text& json){
    if(buf.size()<4)return 0;
    auto n=rd32(reinterpret_cast<const uint8_t*>(buf.data()));
    if(!n||n>limit)return -1;
    if(buf.size()<4+n)return 0;
    json.assign(buf,4,n);buf.erase(0,4+n);return 1;
}
const char* name(uint8_t kind){
    switch(kind){
    case Start:return "TEST_START";
    case Running:return "TEST_RUNNING";
    case End:return "TEST_END";
    case Parameters:return "PARAM_EXCHANGE";
    case Create:return "CREATE_STREAMS";
    case StopServer:return "SERVER_TERMINATE";
    case StopClient:return "CLIENT_TERMINATE";
    case Results:return "EXCHANGE_RESULTS";
    case Display:return "DISPLAY_RESULTS";
    case Done:return "IPERF_DONE";
    case Denied:return "ACCESS_DENIED";
    default:return "";
    }
}
// The supported objects contain numbers, booleans, a TCP algorithm and
// one optional streams entry. Reject duplicate keys and partial values.
namespace {
struct Reader {
    const Text& s;
    size_t i=0;
    using Fields=std::map<Text,Text>;
    Fields head,row;
    explicit Reader(const Text& body):s(body){}
    void space(){
        while(i<s.size()&&(s[i]==' '||s[i]=='\t'||s[i]=='\r'||s[i]=='\n'))++i;
    }
    bool take(char c){
        space();if(i==s.size()||s[i]!=c)return false;
        ++i;return true;
    }
    bool digits(){
        auto pos=i;while(i<s.size()&&s[i]>='0'&&s[i]<='9')++i;
        return i!=pos;
    }
    bool object(Fields& fields,bool top){
        if(!take('{'))return false;
        do{
            if(fields.size()>=48||!take('"'))return false;
            auto at=i;
            while(i<s.size()&&((s[i]>='a'&&s[i]<='z')||(s[i]>='0'&&s[i]<='9')||s[i]=='_'))++i;
            auto key=s.substr(at,i-at);
            if(key.empty()||key.size()>64||!take('"')||!take(':')||fields.count(key))return false;
            if(key=="streams"){
                if(!top||!take('[')||!object(row,false)||!take(']'))return false;
                fields[key]="[]";continue;
            }
            space();at=i;
            if(top&&key=="congestion"){
                if(!take('"'))return false;
                at=i;
                while(i<s.size()&&s[i]>='a'&&s[i]<='z')++i;
                if(i==s.size()||s[i]!='"')return false;
                fields[key]=s.substr(at,i-at);++i;continue;
            }
            if(s.compare(i,4,"true")==0)i+=4;
            else if(s.compare(i,5,"false")==0)i+=5;
            else{
                if(i<s.size()&&s[i]=='-')++i;
                auto first=i;
                if(!digits()||(s[first]=='0'&&i>first+1))return false;
                if(i<s.size()&&s[i]=='.'){++i;if(!digits())return false;}
                if(i-at>30)return false;
            }
            fields[key]=s.substr(at,i-at);
        }while(take(','));
        return take('}');
    }
    bool read(){
        if(s.empty()||s.size()>limit||!object(head,true))return false;
        space();return i==s.size();
    }
    static bool number(const Text& text,uint64_t& value){
        if(text.empty())return false;
        auto r=std::from_chars(text.data(),text.data()+text.size(),value);
        return r.ec==std::errc{}&&r.ptr==text.data()+text.size();
    }
    static bool real(const Text& text,double& value){
        if(text.empty())return false;
        auto r=std::from_chars(text.data(),text.data()+text.size(),value);
        return r.ec==std::errc{}&&r.ptr==text.data()+text.size()&&std::isfinite(value)&&value>=0;
    }
    bool field(const Text& key,unsigned& out){
        uint64_t tmp=0;
        if(!number(head[key],tmp)||tmp>0xffffffffu)return false;
        out=unsigned(tmp);return true;
    }
};
}
Text parameters(const Config& c){
    if(!c.valid())return {};
    std::ostringstream s;s.imbue(std::locale::classic());
    s<<"{\""<<(c.udp?"udp":"tcp")<<"\":true,\"parallel\":1,\"omit\":0,\"time\":"<<c.seconds
     <<",\"num\":"<<c.bytes<<",\"blockcount\":0,\"len\":"<<c.block;
    if(!c.udp)s<<",\"congestion\":\""<<(c.cubic?"cubic":"reno")<<"\"";
    if(c.reverse)s<<",\"reverse\":true";
    if(c.rate)s<<",\"bandwidth\":"<<c.rate;
    if(c.dscp)s<<",\"tos\":"<<(c.dscp<<2);
    s<<'}';return frame(s.str());
}
bool parameters(const Text& json,Config& cfg){
    Reader r(json);auto& h=r.head;Config x;
    if(!r.read()||!r.row.empty()||h["parallel"]!="1"||h["omit"]!="0"||
       h["blockcount"]!="0"||h.count("udp")==h.count("tcp"))return false;
    x.udp=h.count("udp");x.reverse=h.count("reverse");
    if(h[x.udp?"udp":"tcp"]!="true"||(x.reverse&&h["reverse"]!="true"))return false;
    if(h.count("congestion")){
        if(x.udp||(h["congestion"]!="cubic"&&h["congestion"]!="reno"))return false;
        x.cubic=h["congestion"]=="cubic";
    }
    unsigned tos=0;
    if(!r.field("time",x.seconds)||!r.field("num",x.bytes)||!r.field("len",x.block)||
       (h.count("bandwidth")&&!r.field("bandwidth",x.rate))||
       (h.count("tos")&&(!r.field("tos",tos)||tos>252||(tos&3))))return false;
    x.dscp=tos>>2;
    if(!x.valid())return false;
    cfg=x;return true;
}
Text results(const Report& r,bool sender,bool tcp){
    std::ostringstream s;s.imbue(std::locale::classic());s<<std::fixed<<std::setprecision(9);
    s<<"{\"cpu_util_total\":0,\"cpu_util_user\":0,\"cpu_util_system\":0,\"sender_has_retransmits\":"
     <<(sender?(tcp?1:0):-1)<<",\"streams\":[{\"id\":1,\"bytes\":"<<r.bytes
     <<",\"retransmits\":"<<(sender&&tcp?std::to_string(r.retries):"-1")
     <<",\"jitter\":"<<r.jitter/1000.<<",\"errors\":"<<r.gaps<<",\"packets\":"<<r.packets
     <<",\"start_time\":0,\"end_time\":"<<double(r.span)/SEC
     <<",\"nr_late\":"<<r.late<<",\"nr_duplicates\":"<<r.duplicates<<",\"nr_ecn\":"<<r.ecn
     <<",\"nr_ce\":"<<r.marks<<",\"nr_cwnd_reductions\":"<<r.reductions
     <<",\"nr_cwnd_bytes\":"<<r.cwnd<<",\"nr_peak_cwnd_bytes\":"<<r.peakWindow
     <<",\"nr_cuts\":"<<r.cuts<<",\"nr_css\":"<<r.css
     <<",\"nr_repeated_bytes\":"<<r.repeatedBytes<<",\"nr_rtt_ms\":"<<r.rtt<<"}]}";
    return frame(s.str());
}
bool results(const Text& json,Report& r){
    Reader p(json);auto& m=p.row;
    if(!p.read()||m["id"]!="1"||m["start_time"]!="0")return false;
    auto count=[&](const char* key,uint64_t& v){return Reader::number(m[key],v)&&v<=uint64_t(1)<<34;};
    Report x;double interval=0;
    if(!count("bytes",x.bytes)||!count("packets",x.packets)||!count("errors",x.gaps)||
       (m["retransmits"]!="-1"&&!count("retransmits",x.retries))||
       !Reader::real(m["end_time"],interval)||interval>120||
       !Reader::real(m["jitter"],x.jitter)||x.jitter>120)return false;
    x.jitter*=1000;x.span=Ns(std::llround(interval*SEC));
    if((m.count("nr_late")&&!count("nr_late",x.late))||
       (m.count("nr_duplicates")&&!count("nr_duplicates",x.duplicates))||
       (m.count("nr_ce")&&!count("nr_ce",x.marks))||
       (m.count("nr_cwnd_reductions")&&!count("nr_cwnd_reductions",x.reductions))||
       (m.count("nr_repeated_bytes")&&!count("nr_repeated_bytes",x.repeatedBytes))||
       (m.count("nr_cwnd_bytes")&&!count("nr_cwnd_bytes",x.cwnd))||
       (m.count("nr_peak_cwnd_bytes")&&!count("nr_peak_cwnd_bytes",x.peakWindow))||
       (m.count("nr_cuts")&&!count("nr_cuts",x.cuts))||
       (m.count("nr_css")&&(!count("nr_css",x.css)||x.css>1))||
       (m.count("nr_rtt_ms")&&(!Reader::real(m["nr_rtt_ms"],x.rtt)||x.rtt>120000)))return false;
    x.ecn=m["nr_ecn"]=="1";r=x;return true;
}
} // namespace wire
} // namespace net::perf
