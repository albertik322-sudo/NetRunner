// RFC 2545 §§3–4, RFC 4760. AFI 2, SAFI 1. The transport socket and
// the advertised next hop are independent. Path attributes follow the MP
// attribute, never an IPv4 NEXT_HOP or trailing IPv4 NLRI.
inline bool global6(v6::Address a){return a.usable()&&!a.local();}
inline Bytes base6(const Path6* v,bool internal,bool as4=true){
    Bytes b{0,2,1};
    if(!v)return b;
    if(!global6(v->global)||(!v->local.empty()&&!v->local.local()))return {};
    b.push_back(v->local.empty()?16:32);
    b.insert(b.end(),v->global.b.begin(),v->global.b.end());
    if(!v->local.empty())b.insert(b.end(),v->local.b.begin(),v->local.b.end());
    b.push_back(0);
    return pathAttributes(b,v->path,internal,as4,true)?b:Bytes{};
}
// Append exactly the prefixes which fit in one record. Callers advance
// Adj-RIB-Out only after successful handoff of the entire record to TCP.
inline Bytes pack6(const Bytes& base,const std::vector<Prefix6>& prefixes,size_t& pos){
    if(base.size()<3||pos>=prefixes.size())return {};
    const bool reach=base.size()!=3;
    const size_t head=reach?size_t(5+base[3]):3;
    if(base.size()<head)return {};
    size_t i=pos,mpSize=head;
    for(;i<prefixes.size();++i){
        auto& p=prefixes[i];
        if(!p.valid())return {};
        const auto size=mpSize+1+(p.bits+7)/8;
        if(19+4+(size>255?4:3)+size+base.size()-head>4096)break;
        mpSize=size;
    }
    if(i==pos)return {};
    Bytes data{0,0,0,0,uint8_t(mpSize>255?0x90:0x80),uint8_t(reach?14:15)};
    if(mpSize>255)u16(data,uint16_t(mpSize));else data.push_back(uint8_t(mpSize));
    data.insert(data.end(),base.begin(),base.begin()+head);
    for(;pos<i;++pos){
        auto& p=prefixes[pos];
        data.push_back(uint8_t(p.bits));
        data.insert(data.end(),p.network.b.begin(),p.network.b.begin()+(p.bits+7)/8);
    }
    data.insert(data.end(),base.begin()+head,base.end());
    wr16(data.data()+2,uint16_t(data.size()-4));
    return record(Update,data);
}
inline bool attribute6(int code,int flags,const uint8_t* a,size_t n,Delta& d){
    const bool reach=code==14;
    if(n<(reach?5u:3u))return false;
    size_t i=3;
    if((flags&0xe0)!=0x80)d.invalid6=true;
    if(reach){
        if(size_t(5+a[3])>n)return false;
        if(a[3]!=16&&a[3]!=32)d.invalid6=true;
        else{
            d.global6=v6::Address::read(a+4);
            if(!global6(d.global6))d.invalid6=true;
            if(a[3]==32){
                d.local6=v6::Address::read(a+20);
                if(!d.local6.local())d.invalid6=true;
            }
        }
        i=5+a[3]; // Reserved octet is ignored on receipt
    }
    auto& prefixes=reach?d.announce6:d.withdraw6;
    while(i<n){
        const int bits=a[i++];
        const size_t bytes=(bits+7)/8;
        if(bits>128||i+bytes>n)return false;
        v6::Address prefix;
        std::copy_n(a+i,bytes,prefix.b.begin());i+=bytes;
        // The unused low bits of the last octet are not significant.
        prefixes.push_back({prefix.network(bits),bits});
    }
    return true;
}
