// VPN-IPv4 in a provider AS. RFC 4364 §4.2, RFC 4360, RFC 5668.
// The same printable identifier has two distinct uses. Its 8-byte layout
// is a two-octet RD type or an extended community with subtype 2.
struct RouteTag {
    uint16_t type=0;
    uint32_t admin=0,value=0;
    bool valid()const{
        if(!admin||type>2)return false;
        if(!type)return admin<=65535;
        return value<=65535&&(type==2||unicast(Ipv4(admin)));
    }
    bool operator<(const RouteTag& t)const{return std::tie(type,admin,value)<std::tie(t.type,t.admin,t.value);}
    bool operator==(const RouteTag& t)const{return type==t.type&&admin==t.admin&&value==t.value;}
    std::string str()const{return (type==1?Ipv4(admin).str():std::to_string(admin))+":"+std::to_string(value);}
    void write(uint8_t* p,bool target=false)const{
        wr16(p,target?uint16_t(type*256+2):type);
        if(!type){wr16(p+2,uint16_t(admin));wr32(p+4,value);}
        else{wr32(p+2,admin);wr16(p+6,uint16_t(value));}
    }
    static RouteTag read(const uint8_t* p,bool target=false){
        RouteTag tag;tag.type=target?p[0]:rd16(p);
        if(!tag.type){tag.admin=rd16(p+2);tag.value=rd32(p+4);}
        else{tag.admin=rd32(p+2);tag.value=rd16(p+6);}
        return tag;
    }
};
using Targets=std::set<RouteTag>;
inline std::string targetList(const Targets& tags){
    std::string s;for(auto& t:tags){if(!s.empty())s+=",";s+=t.str();}return s;
}
inline std::optional<RouteTag> routeTag(const std::string& str){
    size_t i=str.find(':');if(!i||i==std::string::npos||i+1>=str.size())return {};
    auto number=[](std::string_view s,uint32_t& v){
        auto end=s.data()+s.size();auto r=std::from_chars(s.data(),end,v);
        return r.ec==std::errc{}&&r.ptr==end;
    };
    RouteTag t;
    if(!number(std::string_view(str).substr(i+1),t.value))return {};
    if(str.find('.')<i){
        auto ip=Ipv4::parse(str.substr(0,i));if(!ip)return {};
        t.type=1;t.admin=ip->v;
    }else{
        if(!number(std::string_view(str).substr(0,i),t.admin))return {};
        t.type=t.admin>65535?2:0;
    }
    if(!t.valid())return {};
    return t;
}
inline bool readTargets(const std::string& s,Targets& tags){
    Targets out;
    if(!s.empty())for(size_t start=0;;){
        auto end=s.find(',',start);
        auto tag=routeTag(s.substr(start,end-start));if(!tag)return false;
        out.insert(*tag);if(out.size()>64)return false;
        if(end==std::string::npos)break;
        start=end+1;
    }
    tags=std::move(out);return true;
}
struct VpnKey {
    RouteTag rd;
    Prefix prefix;
    bool operator<(const VpnKey& k)const{return std::tie(rd,prefix)<std::tie(k.rd,k.prefix);}
    bool operator==(const VpnKey& k)const{return rd==k.rd&&prefix==k.prefix;}
    std::string str()const{return rd.str()+" · "+label(prefix);}
};
struct VpnPolicy {
    RouteTag rd;
    Targets imports,exports;
    bool accepts(const Targets& tags)const{
        for(auto& t:tags)if(imports.count(t))return true;
        return false;
    }
};
