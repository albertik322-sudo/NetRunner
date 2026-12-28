// Parsed by both IOS-style input and the inspector. Keep the saved spelling
// canonical so toggling between the two editors is lossless.
inline std::string aclProtocol(uint8_t p){
    switch(p){
    case 0:return "ip";
    case PROTO_ICMP:return "icmp";
    case PROTO_TCP:return "tcp";
    case PROTO_UDP:return "udp";
    case 47:return "gre";
    case 88:return "eigrp";
    case 89:return "ospf";
    default:return std::to_string(int(p));
    }
}
inline int aclProtocolNumber(const std::string& p){
    if(p=="ip")return 0;
    for(int v:{1,6,17,47,88,89})if(aclProtocol(uint8_t(v))==p)return v;
    return integer(p,1,255);
}
inline std::string aclIcmp(int type){
    switch(type){
    case 0:return "echo-reply";
    case 3:return "unreachable";
    case 5:return "redirect";
    case 8:return "echo";
    case 11:return "time-exceeded";
    default:return std::to_string(type);
    }
}
inline int aclIcmpNumber(const std::string& s){
    for(int v:{0,3,5,8,11})if(aclIcmp(v)==s)return v;
    return integer(s,0,255);
}
inline int aclKind(const std::string& name){
    // 0 standard, 1 extended, 2 named, -1 invalid numeric ID or syntax
    if(name.empty()||name.size()>64||name.find_first_of(" \t\r\n?")!=std::string::npos)return -1;
    if(name.find_first_not_of("0123456789")!=std::string::npos)return 2;
    int id=integer(name,1,2699);
    if((id>=1&&id<=99)||(id>=1300&&id<=1999))return 0;
    if((id>=100&&id<=199)||(id>=2000&&id<=2699))return 1;
    return -1;
}
inline std::string aclLine(const AclEntry& e,bool extended){
    if(!e.remark.empty())return "remark "+e.remark;
    std::ostringstream o;
    auto addr=[&](Ipv4 ip,Ipv4 wild){
        if(wild.isLimitedBroadcast())o<<" any";
        else if(wild.isZero())o<<" host "<<ip.str();
        else o<<" "<<ip.str()<<" "<<wild.str();
    };
    auto port=[&](int op,int n,int last){
        if(op)o<<" "<<(op==1?"eq":op==2?"gt":op==3?"lt":op==5?"neq":"range")<<" "<<n;
        if(op==4)o<<" "<<last;
    };
    o<<(e.permit?"permit":"deny");
    if(extended)o<<" "<<aclProtocol(e.proto);
    addr(e.src,e.srcWild);
    if(extended){
        port(e.srcPortOp,e.srcPort,e.srcPort2);addr(e.dst,e.dstWild);port(e.dstPortOp,e.dstPort,e.dstPort2);
        if(e.established)o<<" established";
        if(e.icmpType>=0)o<<" "<<aclIcmp(e.icmpType);
        if(e.icmpCode>=0)o<<" "<<e.icmpCode;
        if(e.dscp>=0)o<<" dscp "<<ds::name(e.dscp);
        if(e.precedence>=0)o<<" precedence "<<e.precedence;
    }
    if(e.log)o<<" log";
    return o.str();
}
inline std::string aclText(const Acl& acl,bool status=false){
    std::ostringstream o;
    int previous=0;
    for(int i=0;i<int(acl.entries.size());++i){
        auto& e=acl.entries[i];
        o<<" ";
        int number=acl.seq(i);
        if(status||int64_t(previous)+10!=number)o<<number<<" ";
        o<<aclLine(e,acl.extended);
        if(status&&e.remark.empty())o<<"   ("<<e.hits<<")";
        o<<"\n";previous=number;
    }
    if(status){
        if(acl.entries.empty())o<<" Правил пока нет. На интерфейсе фильтрация не действует.\n";
        else o<<" Неявный запрет   ("<<acl.implicitHits<<")\n";
    }
    return o.str();
}
inline bool parseRule(Acl& acl,Args& a,size_t pos){
    if(pos>=a.size()||acl.entries.size()>=Acl::limit)return false;
    AclEntry e;
    if(int seq=integer(a[pos],1,Acl::maxSequence);seq>0){
        e.sequence=seq;
        if(++pos>=a.size())return false;
    }
    if(lower(a[pos])=="remark"){
        if(a.size()-pos>54)return false;
        while(++pos<a.size())e.remark+=(e.remark.empty()?"":std::string(" "))+a[pos];
        return !e.remark.empty()&&e.remark.size()<=256&&e.remark.find_first_of("?\r\n")==std::string::npos&&acl.insert(e);
    }
    const auto action=lower(a[pos++]);
    if(action!="permit"&&action!="deny")return false;
    e.permit=action=="permit";
    auto take=[&](){return pos<a.size()?lower(a[pos++]):std::string{};};
    if(acl.extended){
        int p=aclProtocolNumber(take());
        if(p<0)return false;
        e.proto=uint8_t(p);
    }
    auto address=[&](Ipv4& base,Ipv4& wild){
        auto s=take();if(s=="any"){wild=Ipv4(0xffffffff);return true;}
        bool host=s=="host";
        auto ip=Ipv4::parse(host?take():s);if(!ip)return false;
        base=*ip;wild=Ipv4();
        if(!host&&pos<a.size())if(auto w=Ipv4::parse(a[pos])){wild=*w;++pos;return true;}
        return host||!acl.extended;
    };
    auto port=[&](int& op,uint16_t& n,uint16_t& end){
        if(pos==a.size()||(e.proto!=6&&e.proto!=17))return true;
        auto s=lower(a[pos]);op=s=="eq"?1:s=="gt"?2:s=="lt"?3:s=="range"?4:s=="neq"?5:0;
        if(!op)return true;
        ++pos;
        auto value=[&](){
            auto name=take();
            if(name=="www"||name=="http")return 80;
            if(name=="domain")return 53;
            if(name=="https")return 443;
            if(name=="ssh")return 22;
            if(name=="ftp")return 21;
            if(name=="telnet")return 23;
            if(name=="bootpc")return 68;
            if(name=="bootps")return 67;
            if(name=="ntp")return 123;
            return integer(name,0,65535);
        };
        int v=value();
        if(v<0)return false;
        n=uint16_t(v);
        if(op==4){int b=value();if(b<v)return false;end=uint16_t(b);}
        return true;
    };
    if(!address(e.src,e.srcWild))return false;
    if(acl.extended&&(!port(e.srcPortOp,e.srcPort,e.srcPort2)||!address(e.dst,e.dstWild)||!port(e.dstPortOp,e.dstPort,e.dstPort2)))return false;
    if(e.proto==PROTO_TCP&&pos<a.size()&&lower(a[pos])=="established"){++pos;e.established=true;}
    auto qualifier=[&](){
        if(pos>=a.size())return true;
        auto s=lower(a[pos]);return s=="log"||s=="dscp"||s=="precedence";
    };
    if(e.proto==PROTO_ICMP&&!qualifier()){
        e.icmpType=aclIcmpNumber(take());
        if(e.icmpType<0)return false;
        if(!qualifier()){
            e.icmpCode=integer(take(),0,255);
            if(e.icmpCode<0)return false;
        }
    }
    if(acl.extended&&pos<a.size()){
        auto name=lower(a[pos]);
        if(name=="dscp"){++pos;e.dscp=ds::parse(take());if(e.dscp<0)return false;}
        if(name=="precedence"){++pos;e.precedence=ds::precedence(take());if(e.precedence<0)return false;}
    }
    if(pos<a.size()&&lower(a[pos])=="log"){e.log=true;++pos;}
    return pos==a.size()&&acl.insert(e);
}
inline std::string printAcl(const Acl& list){
    return std::string(list.extended?"Extended":"Standard")+" IP access list "+list.name+"\n"+aclText(list,true);
}
