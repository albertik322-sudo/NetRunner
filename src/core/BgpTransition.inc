// RFC 6793 sections 4 and 6. Only the wire representation depends on the
// peering. Decision, loop detection and export work on the reconstructed ASNs.
inline void putSequence(Bytes& b,const std::vector<uint32_t>& path,bool wide,uint8_t code){
    const size_t n=path.empty()?0:2+path.size()*(wide?4:2);
    b.push_back(uint8_t((code==2?0x40:0xc0)|(n>255?0x10:0)));
    b.push_back(code);
    if(n>255)u16(b,uint16_t(n));else b.push_back(uint8_t(n));
    if(!n)return;
    b.insert(b.end(),{2,uint8_t(path.size())});
    for(auto number:path){
        if(wide)u32(b,number);
        else u16(b,uint16_t(number>65535?asTrans:number));
    }
}
inline void putAggregator(Bytes& b,const Aggregator& entry,bool wide,uint8_t code){
    auto [asn,id]=entry;
    b.insert(b.end(),{0xc0,code,uint8_t(wide?8:6)});
    if(wide)u32(b,asn);
    else u16(b,uint16_t(asn>65535?asTrans:asn));
    u32(b,id.v);
}
// The RIB models ordered AS_SEQUENCE segments only. An AS_SET cannot be
// flattened without changing path length and loop detection.
inline bool getSequence(const uint8_t* a,size_t size,bool wide,bool supplement,std::vector<uint32_t>& path){
    const size_t step=wide?4:2;
    size_t k=0;
    while(k<size){
        if(size-k<2)return false;
        const auto type=a[k++],count=a[k++];
        if(!count||count*step>size-k)return false;
        if(supplement&&(type==3||type==4)){k+=count*step;continue;}
        if(type!=2||path.size()+count>128)return false;
        for(size_t j=0;j<count;++j,k+=step){
            const auto number=wide?rd32(a+k):rd16(a+k);
            if(!validAs(number)&&number!=asTrans)return false;
            path.push_back(number);
        }
    }
    return true;
}
inline std::optional<Aggregator> getAggregator(const uint8_t* a,size_t size,bool wide){
    if(size!=(wide?8u:6u))return {};
    const auto asn=wide?rd32(a):rd16(a);
    if(!validAs(asn)&&asn!=asTrans)return {};
    return Aggregator{asn,Ipv4(rd32(a+size-4))};
}

struct Transition {
    std::vector<uint32_t> path;
    std::optional<Aggregator> aggregate;
    void restore(Delta& d,bool inspect)const{
        auto& current=d.path;
        if(current.aggregator&&aggregate){
            // A legacy speaker aggregated the route again. The old
            // supplemental attributes no longer describe the resulting path.
            if(current.aggregator->first!=asTrans)return;
            current.aggregator=aggregate;
        }
        if(path.empty()||path.size()>current.as.size())return;
        // Transit ASes can prepend without modifying AS4_PATH. Preserve
        // exactly that leading part, even if it also contains AS_TRANS.
        if(inspect)d.wirePath=current.as;
        std::copy(path.begin(),path.end(),current.as.end()-path.size());
        d.restoredAs4=path.size();
    }
};
