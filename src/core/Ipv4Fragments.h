// IPv4 without header options. RFC 791 §§2.3, 3.2 and RFC 1122 §3.3.2.
#pragma once
#include "Frame.h"
#include "Ecn.h"
#include "Engine.h"
#include <map>
#include <tuple>

namespace net::ip4 {
using Bytes=std::vector<uint8_t>;
inline constexpr uint16_t df=0x4000,mf=0x2000,offsetMask=0x1fff;
inline constexpr size_t header=Ipv4Hdr::LEN,maxPayload=65535-header;
inline bool fragmented(const Ipv4Hdr& h){return h.flagsFrag&(mf|offsetMask);}
inline size_t start(const Ipv4Hdr& h){return (h.flagsFrag&offsetMask)*8u;}
bool valid(const Ipv4Hdr& h);
bool mayReplyWithError(const uint8_t* original);
// available may be smaller than IPv4 total length after reassembly timeout.
Bytes errorMessage(const uint8_t* original,size_t available,uint8_t type,uint8_t code,uint16_t mtu=0);
std::vector<Bytes> split(const Bytes& packet,unsigned mtu);

struct Reassembly {
    enum class Result {Waiting,Duplicate,Delivered,Rejected};
    struct Outcome {
        Result status;
        Bytes packet;
        std::string explanation()const;
    };
    using Timeout=std::function<void(int,const Bytes&)>;
    static constexpr Ns lifetime=60*SEC;
    static constexpr size_t maxEntries=64,maxStored=1<<20,maxParts=256;
    size_t pending()const{return buffers.size();}
    size_t storage()const{return stored;}
    uint64_t completed=0,duplicates=0,expired=0,rejected=0,parts=0;
    void reset();
    // Call only after header checksum, total length and destination checks.
    // The timer is owned by the node, not by a resizable interface vector.
    Outcome input(Engine& clock,const void* owner,int scope,const Ipv4Hdr& h,
                  const uint8_t* packet,const Timeout& timeout,const std::vector<uint32_t>& labels={});
private:
    struct Part {Bytes data;bool more;};
    struct Buffer {
        ecn::Merge marks;
        Bytes first;
        std::map<size_t,Part> pieces;
        size_t bytes=0,end=0;
        Ns expires=0;
    };
    using Key=std::tuple<int,uint32_t,uint32_t,uint16_t,uint8_t,std::vector<uint32_t>>;
    std::map<Key,Buffer> buffers;
    size_t stored=0;
    bool armed=false;
    uint32_t generation=0;
    void arm(Engine& clock,const void* owner,const Timeout& timeout);
    void reap(Ns now,const Timeout& timeout);
};
}
