// IPv6 fragmentation is a source operation. At a transit firewall the full
// message is only used for inspection, never to change the sender's boundaries.
#pragma once
#include "Ip6Extensions.h"
#include "Ecn.h"
#include <tuple>
namespace net::v6 {
struct FragmentQueue {
    enum Result { Pending, Complete, Invalid, BadLength, BadOffset, ShortFirst, ResourceLimit };
    struct Set {
        Ns expires=0;
        size_t end=0,bytes=0;
        ecn::Merge marks;
        struct Part { Bytes wire; unsigned start; int input; };
        std::map<unsigned,Part> pieces;
    };
    using Key=std::tuple<int,Address,Address,uint32_t>;
    std::map<Key,Set> sets;
    size_t held=0;
    static constexpr size_t maxBytes=1u<<20,maxSets=64,maxPieces=256;
    static constexpr Ns timeout=60*SEC;
    using Parts=std::vector<Bytes>;
    static Parts split(const Bytes& wire,unsigned mtu,uint32_t id);
    Result accept(int i,const Bytes& wire,Ns now,Bytes& complete,Parts* originals=nullptr);
    void clear(int i);
};
}
