#include "Ipv4Fragments.h"
namespace net::ip4 {
bool valid(const Ipv4Hdr& h){
    if(h.totalLen<header||(h.flagsFrag&0x8000))return false;
    if(!fragmented(h))return true;
    const auto bytes=h.totalLen-header;
    if(!bytes||(h.flagsFrag&df)||((h.flagsFrag&mf)&&(bytes%8)))return false;
    const auto end=start(h)+bytes;
    return end<=maxPayload&&(!(h.flagsFrag&mf)||end<maxPayload);
}
bool mayReplyWithError(const uint8_t* original){
    const auto n=rd16(original+2);
    if(n<header||(rd16(original+6)&offsetMask))return false;
    const auto src=rd32(original+12),dst=rd32(original+16);
    if(!src||!(src>>24)||(src>>24)==127||src>=0xe0000000||!dst||dst>=0xe0000000)return false;
    if(original[9]!=PROTO_ICMP)return true;
    if(n<header+8)return false;
    // Do not generate another error in response to an ICMP error (RFC 1812).
    switch(original[header]){case 3:case 4:case 5:case 11:case 12:return false;}
    return true;
}
Bytes errorMessage(const uint8_t* original,size_t available,uint8_t type,uint8_t code,uint16_t mtu){
    // RFC 1812 section 4.3.2.3. Leave space for both outer headers.
    // Do not copy Ethernet padding or trust the advertised size of an
    // expired fragment when only the beginning of that fragment was kept.
    constexpr size_t limit=576-header-8;
    if(!original||available<header)return {};
    const auto length=std::min({available,size_t(rd16(original+2)),limit});
    if(original[9]==PROTO_ICMP&&length<header+8)return {};
    if(!mayReplyWithError(original))return {};
    Bytes message(8+length);
    message[0]=type;message[1]=code;
    if(mtu)wr16(message.data()+6,mtu);
    std::copy_n(original,length,message.data()+8);
    wr16(message.data()+2,ipChecksum(message.data(),message.size()));
    return message;
}
std::vector<Bytes> split(const Bytes& packet,unsigned mtu){
    auto h=Ipv4Hdr::parse(packet.data(),packet.size());
    if(!h||!valid(*h)||h->totalLen!=packet.size()||mtu<68)return {};
    if(packet.size()<=mtu)return {packet};
    if(h->flagsFrag&df)return {};
    const size_t stride=((mtu-header)/8)*8;
    const size_t first=start(*h),data=packet.size()-header;
    const bool tail=h->flagsFrag&mf;
    std::vector<Bytes> out;
    out.reserve((data+stride-1)/stride);
    for(size_t pos=0;pos<data;){
        size_t bytes=data-pos;
        if(bytes+header>mtu)bytes=stride;
        auto& f=out.emplace_back(header+bytes);
        h->totalLen=uint16_t(f.size());
        h->flagsFrag=uint16_t((first+pos)/8)|((pos+bytes<data||tail)?mf:0);
        h->write(f.data());
        std::copy_n(packet.data()+header+pos,bytes,f.data()+header);
        pos+=bytes;
    }
    return out;
}
void Reassembly::reset(){
    ++generation;buffers.clear();stored=0;armed=false;
}
void Reassembly::reap(Ns now,const Timeout& timeout){
    for(auto at=buffers.begin();at!=buffers.end();){
        auto& b=at->second;
        if(b.expires>now){++at;continue;}
        ++expired;stored-=b.bytes;
        auto first=std::move(b.first);auto domain=std::get<0>(at->first);
        at=buffers.erase(at);
        if(!first.empty()&&timeout&&mayReplyWithError(first.data()))timeout(domain,first);
    }
}
void Reassembly::arm(Engine& clock,const void* owner,const Timeout& timeout){
    if(armed||buffers.empty())return;
    Ns next=clock.now()+lifetime;
    for(auto& row:buffers)next=std::min(next,row.second.expires);
    armed=true;
    clock.scheduleEpochFor(owner,next-clock.now(),&generation,generation,[this,&clock,owner,timeout]{
        armed=false;reap(clock.now(),timeout);arm(clock,owner,timeout);
    });
}
Reassembly::Outcome Reassembly::input(Engine& clock,const void* owner,int scope,const Ipv4Hdr& h,
                                      const uint8_t* packet,const Timeout& timeout,const std::vector<uint32_t>& labels){
    ++parts;
    reap(clock.now(),timeout);
    Key key{scope,h.src.v,h.dst.v,h.id,h.proto,labels};
    auto it=buffers.find(key);
    auto discard=[&](){
        if(it!=buffers.end()){stored-=it->second.bytes;buffers.erase(it);}
        ++rejected;return Outcome{Result::Rejected,{}};
    };
    if(!valid(h)||!fragmented(h))return discard();
    if(it==buffers.end()){
        if(buffers.size()>=maxEntries)return discard();
        it=buffers.try_emplace(key).first;
        it->second.expires=clock.now()+lifetime;
        arm(clock,owner,timeout);
    }
    auto& b=it->second;
    if(!b.marks.add(ecn::get(h.tos)))return discard();
    const auto offset=start(h),n=h.totalLen-header,end=offset+n;
    const bool more=h.flagsFrag&mf;
    auto after=b.pieces.lower_bound(offset);
    if(after!=b.pieces.end()&&after->first==offset){
        const auto& prior=after->second;
        if(prior.more==more&&prior.data.size()==n&&std::equal(prior.data.begin(),prior.data.end(),packet+header)){
            ++duplicates;return {Result::Duplicate,{}};
        }
        return discard();
    }
    // A duplicate is harmless. Conflicting overlaps, contradictory last
    // fragments and holes beyond an established end invalidate the datagram.
    if((after!=b.pieces.end()&&(after->first<end||!more))||
       (after!=b.pieces.begin()&&std::prev(after)->first+std::prev(after)->second.data.size()>offset)||
       (b.end&&(end>b.end||(!more&&end!=b.end)||(more&&end>=b.end)))||
       b.pieces.size()>=maxParts||stored+n>maxStored)return discard();
    if(!more)b.end=end;
    if(!offset)b.first.assign(packet,packet+std::min<size_t>(h.totalLen,header+8));
    b.pieces.emplace_hint(after,offset,Part{{packet+header,packet+h.totalLen},more});
    b.bytes+=n;stored+=n;
    if(b.first.empty()||!b.end||b.bytes!=b.end)return {Result::Waiting,{}};
    Bytes assembled(header+b.end);
    std::copy_n(b.first.data(),header,assembled.data());
    assembled[1]=ecn::set(assembled[1],b.marks.result(ecn::get(assembled[1])));
    for(const auto& [pos,part]:b.pieces)std::copy(part.data.begin(),part.data.end(),assembled.begin()+header+pos);
    wr16(assembled.data()+2,uint16_t(assembled.size()));wr16(assembled.data()+6,0);
    wr16(assembled.data()+10,0);wr16(assembled.data()+10,ipChecksum(assembled.data(),header));
    stored-=b.bytes;buffers.erase(it);++completed;
    return {Result::Delivered,std::move(assembled)};
}
std::string Reassembly::Outcome::explanation()const{
    switch(status){
    case Result::Duplicate:return "Повтор фрагмента IPv4. Эта часть уже получена.";
    case Result::Delivered:return "Собраны все фрагменты IPv4.";
    case Result::Rejected:return "IPv4. Фрагменты несовместимы или превышен лимит буфера.";
    case Result::Waiting:return "Получена часть IPv4. Ожидаем остальные фрагменты до 60 с от начала сборки.";
    }
    return {};
}
} // namespace net::ip4
