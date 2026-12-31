// Wire-level RFC 6793 examples. The legacy UPDATE is assembled independently
// of the sender so a symmetric codec mistake cannot pass these checks.
static void compatibilityPaths(){
    using namespace bgp;
    const auto peer=ip("192.0.2.1");
    const Prefix key{ip("203.0.113.0").v,maskBits(24)};
    const uint32_t origin=4200000111u;
    auto read=[&](Bytes attrs,bool wide=false){
        Bytes body{0,0};
        u16(body,uint16_t(attrs.size()));
        body.insert(body.end(),attrs.begin(),attrs.end());
        putPrefix(body,key);
        Delta d;
        EXPECT(parseUpdate(body.data(),body.size(),d,wide));
        EXPECT(!d.treatAsWithdraw&&d.announce.size()==1&&d.announce.front()==key);
        return d.path;
    };
    Bytes base{0x40,1,1,0,0x40,2,6,2,2};
    u16(base,65002);u16(base,uint16_t(asTrans));
    base.insert(base.end(),{0x40,3,4});u32(base,peer.v);
    // A legacy speaker prepended its own AS to AS_PATH and passed AS4_PATH
    // unchanged with Partial set. Only the matching suffix is reconstructed.
    auto attributes=base;
    attributes.insert(attributes.end(),{0xe0,17,6,2,1});u32(attributes,origin);
    Path path{peer,{65002,origin}};
    EXPECT(read(attributes)==path);
    auto old=announce(key,path,false,false);
    EXPECT(!old.empty());
    if(!old.empty()){
        Delta d;
        EXPECT(parseUpdate(old.data()+19,old.size()-19,d,false)&&!d.treatAsWithdraw&&d.path==path);
        EXPECT(d.restoredAs4==2&&d.wirePath.empty());
        EXPECT(inspectUpdate(old.data()+19,old.size()-19,d)&&d.restoredAs4==2&&d.path==path);
        EXPECT(d.wirePath==std::vector<uint32_t>({65002,asTrans}));
        EXPECT(old.size()>37&&rd16(old.data()+32)==65002&&rd16(old.data()+34)==asTrans);
        Bytes extra{0xc0,17,10,2,2};u32(extra,65002);u32(extra,origin);
        EXPECT(std::search(old.begin(),old.end(),extra.begin(),extra.end())!=old.end());
    }
    auto simple=announce(key,Path{peer,{65002,65003}},false,false);
    EXPECT(simple.size()==19+4+base.size()+4);
    // A bad supplemental path must not withdraw a valid ordinary path.
    auto fallback=Path{peer,{65002,asTrans}};
    auto wrong=base;wrong.insert(wrong.end(),{0xc0,17,6,2,2});u32(wrong,origin);
    EXPECT(read(wrong)==fallback);
    auto broken=attributes;
    broken[base.size()+2]=8;
    broken.insert(broken.end(),{2,0}); // valid prefix followed by an empty segment
    EXPECT(read(broken)==fallback);
    auto confed=base;
    confed.insert(confed.end(),{0xc0,17,12,3,1});
    u32(confed,65123);confed.insert(confed.end(),{2,1});u32(confed,origin);
    EXPECT(read(confed)==path);
    auto longer=base;longer.insert(longer.end(),{0xc0,17,14,2,3});
    for(auto number:{65002u,65003u,origin})u32(longer,number);
    EXPECT(read(longer)==fallback);
    // A real legacy aggregator supersedes the transition attributes.
    auto aggregate=attributes;
    aggregate.insert(aggregate.end(),{0xc0,7,6});u16(aggregate,65001);u32(aggregate,peer.v);
    aggregate.insert(aggregate.end(),{0xc0,18,8});u32(aggregate,origin);u32(aggregate,peer.v);
    EXPECT(read(aggregate).as==fallback.as);
    wr16(aggregate.data()+attributes.size()+3,uint16_t(asTrans));
    auto rebuilt=read(aggregate);
    EXPECT(rebuilt.as==path.as);
    auto legacy=announce(key,rebuilt,false,false);
    if(legacy.size()>=23){
        Bytes marker{0xc0,7,6};u16(marker,uint16_t(asTrans));u32(marker,peer.v);
        Bytes wide{0xc0,18,8};u32(wide,origin);u32(wide,peer.v);
        EXPECT(std::search(legacy.begin(),legacy.end(),marker.begin(),marker.end())!=legacy.end());
        EXPECT(std::search(legacy.begin(),legacy.end(),wide.begin(),wide.end())!=legacy.end());
    }else EXPECT(false);
    auto modern=announce(key,rebuilt,false,true);
    if(modern.size()>=23){
        Bytes aggr{0xc0,7,8};u32(aggr,origin);u32(aggr,peer.v);
        EXPECT(std::search(modern.begin(),modern.end(),aggr.begin(),aggr.end())!=modern.end());
    }else EXPECT(false);
    Bytes current{0x40,1,1,0,0x40,2,6,2,1};
    u32(current,65002);current.insert(current.end(),{0x40,3,4});u32(current,peer.v);
    current.insert(current.end(),{0xc0,17,6,2,1});u32(current,origin);
    auto plain=Path{peer,{65002}};
    EXPECT(read(current,true)==plain);
    // An iBGP aggregate can have an empty AS_PATH. In a saved event with no
    // OPEN, the length of AGGREGATOR is the only clue to the AS width.
    for(auto number:{65002u,origin})for(bool wide:{false,true}){
        Path local{peer,{}};
        local.aggregator=Aggregator{number,peer};
        auto wire=announce(key,local,true,wide);
        Delta captured,accepted;
        EXPECT(wire.size()>23&&parseUpdate(wire.data()+19,wire.size()-19,accepted,wide,true)
               &&!accepted.treatAsWithdraw&&accepted.path.aggregator==local.aggregator);
        EXPECT(wire.size()>23&&inspectUpdate(wire.data()+19,wire.size()-19,captured)
               &&!captured.treatAsWithdraw&&captured.path.aggregator==local.aggregator);
    }
    // Exercise both extended-length fields and the supported maximum path.
    path.as.resize(128,origin);
    auto large=announce(key,path,false,false);
    Delta d;
    EXPECT(large.size()>23&&parseUpdate(large.data()+19,large.size()-19,d,false)&&!d.treatAsWithdraw&&d.path==path);
}

static void compatibilityCli(){
    Router first,copy;Cli c,restored;setupRouterCli(c,first);setupRouterCli(restored,copy);
    config(c,"router bgp 65002\nneighbor 10.0.2.2 remote-as 65003\nneighbor 10.0.2.2 dont-capability-negotiate\nend");
    auto saved=routerConfig(first);
    EXPECT(saved.find("neighbor 10.0.2.2 dont-capability-negotiate")!=std::string::npos);
    config(restored,saved);EXPECT(routerConfig(copy)==saved);
    config(c,"router bgp 65002\naddress-family ipv6 unicast");
    EXPECT(c.execute("neighbor 10.0.2.2 activate").find('%')==0);
    config(c,"exit-address-family\nno neighbor 10.0.2.2 dont-capability-negotiate\naddress-family ipv6 unicast\nneighbor 10.0.2.2 activate\nexit-address-family");
    EXPECT(c.execute("neighbor 10.0.2.2 dont-capability-negotiate").find('%')==0);
    EXPECT(routerConfig(first).find("dont-capability-negotiate")==std::string::npos);
    config(c,"neighbor 192.0.2.5 remote-as 4200000111");
    EXPECT(c.execute("neighbor 192.0.2.5 dont-capability-negotiate").find('%')==0);
    EXPECT(!bgp::validAs(bgp::asTrans));
}
