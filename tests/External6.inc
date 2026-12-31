// All 129 possible prefix lengths, with each combination of optional fields.
// A link-state ID is an opaque key. It is not part of the IPv6 prefix.
static void extensionCodec(){
    const uint32_t seq=0x80000001u;
    auto id=o::Key{0,-1,o::externalType,0x76543210u,77};
    for(int bits=0;bits<=128;bits++)for(unsigned flags=0;flags<16;flags++){
        auto a=ip("2001:db8:fedc:ba98:7654:3210:abcd:9876").network(bits);
        o::External e;
        e.prefix={a,uint8_t(bits),0,uint16_t(flags&8?o::interType:0)};
        e.tagged=flags&1;e.e2=flags&4;e.cost=0xfedcbau;
        if(flags&2)e.forward=ip("2001:db8:7::1");
        if(e.tagged)e.tag=bits?0xfffffffeu:0;
        if(flags&8)e.reference=0x80000002u;
        auto body=o::externalBody(e);
        EXPECT(body.size()==size_t(8+4*((bits+31)/32)+4*bool(flags&1)+16*bool(flags&2)+4*bool(flags&8)));
        auto w=o::lsa(id,seq,body);
        EXPECT(o::valid(w.data(),w.size())&&w[20]==(flags&7)&&rd32(w.data()+20)%0x1000000==e.cost);
        auto k=o::key(10,1,w.data());
        EXPECT(!(k<id)&&!(id<k)&&k.scope(0,0)&&k.scope(56,2));
        o::External d;
        EXPECT(o::external(w.data(),w.size(),d)&&d.forward==e.forward&&d.tag==e.tag&&d.tagged==e.tagged);
        EXPECT(d.e2==e.e2&&d.reference==e.reference&&d.prefix.net==a&&d.prefix.bits==bits);
        for(int cut=0;cut<int(w.size());++cut)EXPECT(!o::external(w.data(),cut,d));
        // Size and checksum are valid but the presence bitmap is not.
        w[20]^=1;ospf_wire::checksum(w);EXPECT(!o::valid(w.data(),w.size()));
    }
    o::External e;e.forward=ip("fe80::100");
    EXPECT(o::externalBody(e).empty());
    e.forward=ip("2001:db8::1");
    auto w=o::lsa(id,seq,o::externalBody(e));
    EXPECT(o::valid(w.data(),w.size()));
    for(auto invalid:{"::","fe80::5","ff02::5","::1"}){
        ip(invalid).write(w.data()+28);ospf_wire::checksum(w);EXPECT(!o::valid(w.data(),w.size()));
    }
    auto type4=o::lsa({33,-1,o::asbrType,921,1},seq,{0,0,0,19,0,0,0,5,0,0,1,1});
    EXPECT(o::valid(type4.data(),type4.size())&&rd32(type4.data()+28)==257);
    wr32(type4.data()+28,0);ospf_wire::checksum(type4);EXPECT(!o::valid(type4.data(),type4.size()));
}
static size_t countType(const O& proc,uint16_t type){
    return std::count_if(proc.database.begin(),proc.database.end(),[&](const auto& cell){return cell.first.type==type;});
}
static void externalBackbone(){
    Lab l;l.link(0,0,1,0,circuit(10,1));l.link(1,1,2,0,circuit(0,3));l.link(2,1,3,0,circuit(20,5));
    l.host(0,1,true,10);l.host(3,1,false,20);l.proc(3).disable(1);
    auto target=ip("2001:db8:2::b");
    l.run(12*SEC);
    EXPECT(!l.ip6[0]->lookup(target));
    O::Policy x{31,2,0xfedcba98u,0,true};
    auto& p=l.proc(3);
    EXPECT(!p.redistribute({{'D',{o::infinity}}}));
    EXPECT(!p.redistribute({{'C',{1,3}}}));
    EXPECT(!p.redistribute({{'B',x}}));
    EXPECT(!p.redistribute({{'O',x}}));
    EXPECT(p.redistribute({{'C',x}}));l.run(6*SEC);
    for(int i=0;i<4;i++)EXPECT(countType(l.proc(i),o::externalType)==1);
    EXPECT(countType(l.proc(0),o::asbrType)==1&&countType(p,o::asbrType)==0);
    for(auto& [key,lsa]:l.proc(0).database)if(key.type==o::asbrType){
        EXPECT(key.area==10&&key.adv==2&&rd32(lsa.wire.data()+28)==4&&rd32(lsa.wire.data()+24)==8);
    }
    l.route(0,0,31,'2');l.route(1,1,31,'2');l.route(2,1,31,'2');
    auto route=l.ip6[0]->lookup(target);EXPECT(route&&route->internal==9&&route->tagged&&route->tag==x.tag);
    EXPECT(l.ping());
    x.type=1;
    EXPECT(p.redistribute({{'C',x}}));l.run(6*SEC);
    l.route(0,0,40,'1');l.route(1,1,39,'1');l.route(2,1,36,'1');EXPECT(l.ping());
    l.line(1,false);l.run(500*MS);EXPECT(!l.ip6[0]->lookup(target));
    // The AS-scoped LSA can still be cached when there is no way to
    // reach its ASBR. Re-establishing the path restores forwarding.
    l.line(1,true);l.run(9*SEC);l.route(0,0,40,'1');EXPECT(l.ping());
    auto port=circuit(20,4);port.passive=true;
    EXPECT(p.configure(1,port));l.run(6*SEC);
    EXPECT(countType(l.proc(0),o::externalType)==0);
    l.route(0,0,13,'I');EXPECT(l.ping());
    p.disable(1);l.run(6*SEC);l.route(0,0,40,'1');
    EXPECT(p.redistribute({}));l.run(SEC);
    EXPECT(countType(l.proc(0),o::externalType)==0&&countType(l.proc(0),o::asbrType)==0);
    EXPECT(!l.ip6[0]->lookup(target)&&!l.bad);
    // The default is conditional, cannot leak from redistribute static,
    // and is encoded as a zero-length prefix.
    O::Policy def{1,2};auto& table=l.ip6[3]->statics;
    EXPECT(p.redistribute({{'D',def}}));l.run(SEC);EXPECT(!l.ip6[0]->lookup(target));
    table.push_back({{},ip("2001:db8:2::c"),0,1,1});p.ribChanged();l.run(6*SEC);
    l.route(0,0,1,'2');EXPECT(l.ping());
    EXPECT(p.redistribute({{'S',x}}));l.run(SEC);EXPECT(!l.ip6[0]->lookup(target));
    table.clear();def.always=true;
    EXPECT(p.redistribute({{'D',def}}));l.run(6*SEC);l.route(0,0,1,'2');EXPECT(l.ping());
    p.stop();l.run(7*SEC);EXPECT(!l.ip6[0]->lookup(target)&&!l.bad);
}
static void externalChoices(){
    Lab l;l.link(0,0,1,0,circuit(0,6));l.link(0,1,2,0,circuit(0,40));
    // Both exits have a route to the same external prefix.
    auto target=ip("2001:db8:200::");
    for(int id:{1,2}){
        l.attach(l.r[id].ports[1].get(),l.sw.ports[id].get());
        l.ip6[id]->configure(1,manual("2001:db8:7::"+std::to_string(id)));
        l.ip6[id]->statics.push_back({target,ip("2001:db8:7::5"),64,1,1});
    }
    auto set=[&](unsigned a,unsigned b,unsigned type1,unsigned type2){
        EXPECT(l.proc(1).redistribute({{'S',{a,type1}}}));
        EXPECT(l.proc(2).redistribute({{'S',{b,type2}}}));
        l.run(6*SEC);
    };
    l.run(12*SEC);
    auto check=[&](int port,unsigned cost,char origin){l.route(0,port,cost,origin,"2001:db8:200::99");};
    set(20,10,2,2);check(1,10,'2');
    set(20,10,1,1);check(0,26,'1');
    set(20,20,2,2);check(0,20,'2');
    set(1,500,2,1);check(1,540,'1');
    set(44,10,1,1);
    std::set<int> paths;
    for(int i=1;i<=128;++i){
        auto dst=target;dst.b[15]=uint8_t(i);auto r=l.ip6[0]->lookup(dst);
        EXPECT(r&&r->origin=='1'&&r->metric==50);if(r)paths.insert(r->port);
    }
    EXPECT(paths.size()==2);
    l.line(0,false);l.run(500*MS);check(1,50,'1');
    l.line(0,true);l.run(9*SEC);set(21,19,2,2);check(1,19,'2');
    // Neither a floating static nor a more specific IPv6 route can
    // displace the active route for a different destination.
    l.ip6[0]->statics.push_back({target,ip("fe80::a"),64,0,120});
    l.ip6[0]->statics.push_back({target,ip("fe80::b"),128,0,1});
    check(1,19,'2');EXPECT(l.ip6[0]->lookup(target)->origin=='S'&&!l.bad);
}
static void externalForwarding(){
    Lab l;
    for(int id:{0,1}){
        l.attach(l.r[id].ports[0].get(),l.sw.ports[id].get());
        l.port(id,0,circuit(4,6,false),manual("2001:db8:6::"+std::to_string(id+1)));
    }
    auto next=ip("2001:db8:6::3"),target=ip("2001:db8:aa::");
    l.ip6[1]->statics.push_back({target,next,64,0,1});
    EXPECT(l.proc(1).redistribute({{'S',{17,1,777,0,true}}}));
    l.run(14*SEC);
    EXPECT(l.proc(0).full()==1&&countType(l.proc(0),o::externalType)==1);
    auto r=l.ip6[0]->lookup(target);
    EXPECT(r&&r->origin=='1'&&r->gateway==next&&r->port==0&&r->metric==23&&r->internal==6&&r->tag==777);
    // Global next hop on the local broadcast segment is usable as FA.
    // Link-local next hops must never leak to a different segment.
    l.ip6[1]->statics[0].gateway=ip("fe80::3");l.proc(1).ribChanged();l.run(SEC);
    r=l.ip6[0]->lookup(target);
    EXPECT(r&&r->gateway==l.ip6[1]->ports.at(0).link()&&r->metric==23&&!l.bad);
}

// R1 has only link-local addressing on the shared Ethernet. The DR's
// Intra-Area-Prefix-LSA still tells R1 that R3 (the FA) is on this link.
static void externalUnnumberedLan(){
    Lab l;
    for(int id:{0,1,2})l.attach(l.r[id].ports[0].get(),l.sw.ports[id].get());
    l.port(0,0,circuit(0,6,false));
    l.port(1,0,circuit(0,6,false),manual("2001:db8:6::2"));
    l.ip6[2]->configure(0,manual("2001:db8:6::3"));
    l.host(0,1,true);l.host(2,1,false);l.proc(2).disable(1);
    auto next=ip("2001:db8:6::3"),target=ip("2001:db8:2::b");
    l.ip6[1]->statics.push_back({target.network(64),next,64,0,1});
    EXPECT(l.proc(1).redistribute({{'S',{17,1,777,0,true}}}));
    l.run(14*SEC);
    l.ip6[2]->statics.push_back({ip("2001:db8:1::"),l.ip6[0]->ports.at(0).link(),64,0,1});
    EXPECT(l.proc(0).lines.at(0).local.empty()&&l.proc(0).full()==1);
    auto onLink=l.ip6[0]->lookup(next);
    EXPECT(onLink&&onLink->origin=='O'&&onLink->port==0&&onLink->gateway.empty());
    EXPECT(countType(l.proc(0),o::externalType)==1);
    for(auto& [key,lsa]:l.proc(0).database)if(key.type==o::externalType){
        o::External x;
        EXPECT((lsa.wire[20]&2)&&o::external(lsa.wire.data(),lsa.wire.size(),x)&&x.forward==next);
    }
    auto r=l.ip6[0]->lookup(target);
    EXPECT(r&&r->gateway==next&&r->port==0&&r->metric==23&&r->internal==6&&r->tag==777);
    EXPECT(l.ping()&&!l.bad);
}

// Two parallel links to the ASBR inside area 0. Another ABR also
// advertises a shorter inter-area route to that same ASBR via area 10.
static void externalIntraBeforeSummary(){
    Lab l;
    l.link(0,0,1,0,circuit(0,50));l.link(0,3,1,3,circuit(0,50));
    l.link(0,1,2,0,circuit());l.link(1,1,2,1,circuit(10,1));
    l.host(0,2,true);l.host(1,2,false);l.proc(1).disable(2);
    EXPECT(l.proc(1).redistribute({{'C',{21,1}}}));
    l.run(14*SEC);
    auto target=ip("2001:db8:2::b");
    auto paths=[&](char origin,unsigned internal){
        std::set<int> ports;
        for(const auto& r:l.proc(0).routes)if(r.network==target.network(64)&&r.bits==64){
            EXPECT(r.origin==origin&&r.internal==internal&&r.metric==(origin=='2'?21:internal+21));
            ports.insert(r.port);
        }
        return ports;
    };
    auto summary=l.proc(0).database.find({0,-1,o::asbrType,2,3});
    EXPECT(summary!=l.proc(0).database.end()&&rd32(summary->second.wire.data()+24)==1&&
           rd32(summary->second.wire.data()+28)==2);
    EXPECT(paths('1',50)==std::set<int>({0,3}));EXPECT(l.ping());
    l.line(0,false);l.run(6*SEC);
    EXPECT(paths('1',50)==std::set<int>({3}));EXPECT(l.ping());
    l.line(1,false);l.run(7*SEC);
    EXPECT(paths('1',2)==std::set<int>({1}));EXPECT(l.ping());
    l.line(0,true);l.run(9*SEC);
    EXPECT(l.proc(1).redistribute({{'C',{21,2}}}));l.run(6*SEC);
    EXPECT(paths('2',50)==std::set<int>({0}));EXPECT(l.ping()&&!l.bad);
}

// Feed actual LS Updates. Moving a link between Router-LSA fragments
// must not allow a later fragment to grant or deny ASBR capability.
static void externalRouterFragments(){
    Lab l;l.link(0,0,1,0,circuit(0,7));l.link(0,1,2,0,circuit(9,4));l.run(11*SEC);
    auto& p=l.proc(0);
    o::Key first{0,-1,o::routerType,0,2},last{0,-1,o::routerType,7,2};
    auto saved=p.database.at(first).wire;
    EXPECT(saved.size()==40);
    auto seq=rd32(saved.data()+12)+1;
    auto send=[&](const std::vector<B>& payload){
        B b;v6::add32(b,uint32_t(payload.size()));
        for(auto& w:payload){
            EXPECT(o::valid(w.data(),w.size()));
            b.insert(b.end(),w.begin(),w.end());
        }
        v6::Header h{p.neighbors.at({0,2}).source,o::allSpf,89,1};
        auto pkt=o::packet(h,4,2,0,0,b);
        EXPECT(o::packetOk(h,pkt.data()+40,pkt.size()-40));
        p.receive(0,h,pkt.data()+40,pkt.size()-40);l.run(1100*MS);
    };
    o::External e;e.e2=true;e.cost=19;e.prefix={ip("2001:db8:99::"),64};
    auto ext=o::lsa({0,-1,o::externalType,3,2},0x80000001u,o::externalBody(e));
    auto target=ip("2001:db8:99::a");
    send({o::lsa(last,seq,{2,0,0,19}),ext});
    EXPECT(p.database.count(last)&&countType(p,o::externalType)==1&&!l.ip6[0]->lookup(target));
    B links(saved.begin()+20,saved.end());links[3]=0;
    // The destination supports Demand Circuits (DC). The ABR itself
    // does not. Its Inter-Area-Router-LSA must describe the destination.
    send({o::lsa(last,seq+1,links),o::lsa(first,seq,{2,0,0,0x33})});
    auto r=l.ip6[0]->lookup(target);
    EXPECT(r&&r->origin=='2'&&r->metric==19&&r->internal==7&&r->port==0);
    const o::Key summary{9,-1,o::asbrType,2,1};
    auto it=l.proc(2).database.find(summary);
    EXPECT(it!=l.proc(2).database.end()&&rd32(it->second.wire.data()+20)==0x33);
    r=l.ip6[2]->lookup(target);
    EXPECT(r&&r->origin=='2'&&r->metric==19&&r->internal==11&&r->port==0);
    links[0]=2;links[3]=19;
    send({o::lsa(first,seq+1,{2,0,0,18}),o::lsa(last,seq+2,links)});
    EXPECT(!l.ip6[0]->lookup(target)&&!l.ip6[2]->lookup(target)&&!l.proc(2).database.count(summary));
    // A summary must describe another router, not its originating ABR.
    send({o::lsa(first,seq+2,{1,0,0,19}),
          o::lsa({0,-1,o::asbrType,5,2},seq,{0,0,0,19,0,0,0,1,0,0,0,2})});
    EXPECT(!l.ip6[0]->lookup(target)&&!l.bad&&p.full()==2);
}
