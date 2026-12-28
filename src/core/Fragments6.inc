// RFC 8200 §4.5, 6946 and 6980. Keep HBH and all headers up to and
// including Routing in every packet. Destination options after Routing
// belong to the fragmentable part and are covered by the byte offsets.
FragmentQueue::Parts FragmentQueue::split(const Bytes& wire,unsigned mtu,uint32_t id){
    auto h=Header::parse(wire.data(),wire.size());
    if(!h||wire.size()!=40u+h->length||mtu<1280||mtu>65535)return {};
    auto chain=Chain::walk(wire.data(),wire.size());
    if(!chain.ok()||chain.fragment)return {};
    if(wire.size()<=mtu)return {wire};
    unsigned start=chain.perEnd;
    if(mtu<start+16||chain.count>=Chain::maxHeaders||chain.at+8>40+Chain::maxBytes)return {};
    auto count=(mtu-start-8)&~7u;
    if(!chain.hasHeader(wire.data(),start+count))return {};
    const auto size=unsigned(wire.size()-start);
    Parts parts;
    for(unsigned at=0;at<size;at+=count){
        auto n=std::min(count,size-at);
        Bytes w(start+8+n);
        std::copy_n(wire.begin(),start,w.begin());
        w[chain.perField]=Fragment;w[start]=wire[chain.perField];
        wr16(w.data()+4,uint16_t(w.size()-40));wr32(w.data()+start+4,id);
        wr16(w.data()+start+2,uint16_t(at|(at+n<size)));
        std::copy_n(wire.begin()+start+at,n,w.begin()+start+8);
        parts.push_back(std::move(w));
    }
    return parts;
}
FragmentQueue::Result FragmentQueue::accept(int i,const Bytes& wire,Ns now,Bytes& complete,Parts* originals){
    complete.clear();if(originals)originals->clear();
    auto hdr=Header::parse(wire.data(),wire.size());
    if(!hdr||wire.size()!=40u+hdr->length)return Invalid;
    auto c=Chain::walk(wire.data(),wire.size());
    if(!c.ok()||!c.fragment)return Invalid;
    auto p=wire.data()+c.fragment;
    const unsigned start=c.fragment+8;
    unsigned off=rd16(p+2)&0xfff8u;
    bool more=p[3]&1;
    auto n=unsigned(wire.size()-start);
    if(!n)return Invalid;
    if(more&&(n&7))return BadLength;
    if(off+n+c.fragment-40>65535)return BadOffset;
    // RFC 8200 §4.5: global unicast fragments for a local endpoint may
    // arrive on different interfaces. Keep scoped addresses and transit
    // firewall inspection bound to the receiving link and security zone.
    bool scoped=originals||hdr->dst.multicast()||hdr->dst.local()||hdr->src.local()||hdr->src.empty();
    auto key=std::make_tuple(scoped?i:-1,hdr->src,hdr->dst,rd32(p+4));
    auto drop=[&](auto it,Result status){
        for(const auto& part:it->second.pieces)held-=part.second.wire.size();
        sets.erase(it);return status;
    };
    if(!off){
        auto chain=Chain::walk(wire.data(),wire.size(),Chain::Decode,true);
        if(!chain.ok()&&chain.problem==1)return Invalid;
        if(!chain.hasHeader(wire.data(),wire.size()))return ShortFirst;
        if(chain.next==ICMP&&wire[chain.at]>=133&&wire[chain.at]<=137)return Invalid;
        if(!more){
            // Atomic fragments neither consume nor disturb a pending set
            // with the same identification.
            complete.assign(wire.begin(),wire.begin()+c.fragment);complete[c.field]=p[0];
            complete.insert(complete.end(),wire.begin()+start,wire.end());
            wr16(complete.data()+4,uint16_t(complete.size()-40));
            if(originals)originals->push_back(wire);
            return Complete;
        }
    }
    auto it=sets.find(key);
    if(it!=sets.end()&&it->second.expires<=now){drop(it,Invalid);it=sets.end();}
    if(it==sets.end()){
        if(sets.size()>=maxSets||held+wire.size()>maxBytes)return ResourceLimit;
        it=sets.try_emplace(key).first;
        it->second.expires=now+timeout;
    }
    auto& set=it->second;
    if(!set.marks.add(ecn::get6(wire.data())))return drop(it,Invalid);
    if(set.end&&(off+n>set.end||(!more&&off+n!=set.end)))return drop(it,Invalid);
    auto pos=set.pieces.lower_bound(off);
    if(pos!=set.pieces.end()&&pos->first==off&&pos->second.wire==wire)return Pending;
    if(pos!=set.pieces.end()&&(off+n>pos->first||!more))return drop(it,Invalid);
    if(pos!=set.pieces.begin()){
        auto& prev=*std::prev(pos);
        if(prev.first+prev.second.wire.size()-prev.second.start>off)return drop(it,Invalid);
    }
    if(set.pieces.size()>=maxPieces||held+wire.size()>maxBytes)return drop(it,ResourceLimit);
    if(!more)set.end=off+n;
    set.pieces.emplace_hint(pos,off,Set::Part{wire,start,i});
    set.bytes+=n;held+=wire.size();
    if(!set.end||set.bytes<set.end)return Pending;
    auto& first=set.pieces.begin()->second.wire;
    // The per-fragment headers may differ. Only those from fragment zero
    // and its Next Header survive reassembly (RFC 8200 §4.5).
    auto head=Chain::walk(first.data(),first.size());
    if(head.fragment-40+set.end>65535)return drop(it,BadOffset);
    complete.assign(first.begin(),first.begin()+head.fragment);
    complete[head.field]=first[head.fragment];
    ecn::set6(complete.data(),set.marks.result(ecn::get6(first.data())));
    wr16(complete.data()+4,uint16_t(head.fragment-40+set.end));
    complete.reserve(head.fragment+set.end);
    for(auto& [offset,part]:set.pieces){
        complete.insert(complete.end(),part.wire.begin()+part.start,part.wire.end());
        held-=part.wire.size();
        if(originals)originals->push_back(std::move(part.wire));
    }
    sets.erase(it);return Complete;
}
void FragmentQueue::clear(int i){
    for(auto it=sets.begin();it!=sets.end();){
        const auto& group=it->second.pieces;
        if(std::none_of(group.begin(),group.end(),[i](auto& p){return p.second.input==i;})){++it;continue;}
        for(auto& p:it->second.pieces)held-=p.second.wire.size();
        it=sets.erase(it);
    }
}
void Stack::checkFragments(){
    for(auto it=fragments.sets.begin();it!=fragments.sets.end();){
        auto& set=it->second;
        if(set.expires>now()){delayUntil(set.expires);++it;continue;}
        Bytes first;
        for(auto& [offset,part]:set.pieces){
            auto& wire=part.wire;
            fragments.held-=wire.size();
            if(offset==0)first=std::move(wire);
        }
        int input=set.pieces.empty()?-1:set.pieces.begin()->second.input;
        it=fragments.sets.erase(it);++discards;++timeouts;
        if(first.empty())continue;
        if(auto h=Header::parse(first.data(),first.size());h&&owns(h->dst))error(input,*h,first.data(),3,1);
    }
}
