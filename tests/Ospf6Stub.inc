// Ordinary stub areas. Topology: leaf --10-- ABR --0-- ABR --20-- ASBR.
// The external host is reachable only through the ABR's Type 3 default.
static void stubBackbone(){
    Lab l;l.link(0,0,1,0,circuit(10,2));l.link(1,1,2,0,circuit(0,3));l.link(2,1,3,0,circuit(20,5));
    l.host(0,1,true,10);l.host(3,1,false,20);l.proc(3).disable(1);l.lo(3,20);
    auto& leaf=l.proc(0);auto& abr=l.proc(1);
    auto target=ip("2001:db8:2::b");
    EXPECT(l.proc(3).redistribute({{'C',{31,2}}}));
    EXPECT(leaf.setStubs({{10,1}}));
    EXPECT(!leaf.setStubs({{0,1}})&&!leaf.setStubs({{10,0}})&&!leaf.setStubs({{10,o::infinity}}));
    EXPECT(leaf.stubs().size()==1&&leaf.isStub(10)&&!leaf.isStub(0));
    EXPECT(!leaf.redistribute({{'C',{}}})&&leaf.sources().empty());
    l.run(10*SEC);
    EXPECT(!leaf.full()&&abr.full()==1&&leaf.stats.badArea&&abr.stats.badArea);
    EXPECT(!leaf.lines.at(0).note.empty()&&!l.ip6[0]->lookup(target));
    auto normal=abr.neighbors.at({1,3}).history;
    // Cover both database exchange and incremental flooding, on real frames.
    bool watching=true;int wrong=0,hellos=0,dds=0,summaries=0;
    auto observe=l.cables[0]->observe;
    l.cables[0]->observe=[&,observe](const FrameSight& s){
        observe(s);
        auto& w=*s.frame;
        if(!watching||w.size()<70||rd16(w.data()+12)!=ETH_IPV6||w.data()[20]!=89)return;
        const auto p=w.data()+54;const auto len=rd16(p+2);
        if(size_t(len)+54>w.size()||rd32(p+8)!=10){++wrong;return;}
        if(p[1]==1){++hellos;if(len<36||(p[23]&0x1b)!=0x11)++wrong;return;}
        if(p[1]==2){++dds;if(len<28||(p[19]&0x1b)!=0x11)++wrong;}
        for(size_t pos=p[1]==2?28:p[1]==4?20:16;pos<len;){
            const auto h=p+pos;
            if(pos+(p[1]==3?12:20)>len){++wrong;break;}
            auto t=rd16(h+2);
            if(t==o::asbrType||t==o::externalType)++wrong;
            size_t bytes=p[1]==3?12:p[1]==4?rd16(h+18):20;
            if(!bytes||pos+bytes>len){++wrong;break;}
            if(p[1]==4&&t==o::interType&&bytes==28&&h[24]==0)++summaries;
            pos+=bytes;
        }
    };
    EXPECT(abr.setStubs({{10,17}}));l.run(14*SEC);
    EXPECT(leaf.full()==1&&abr.full()==2&&abr.neighbors.at({1,3}).history==normal);
    EXPECT(!countType(leaf,o::externalType)&&!countType(leaf,o::asbrType));
    EXPECT(countType(abr,o::externalType)==1&&countType(abr,o::asbrType)==1);
    auto verify=[&](unsigned cost){
        auto route=l.ip6[0]->lookup(target);
        EXPECT(route&&route->bits==0&&route->origin=='I'&&route->metric==cost+2&&route->gateway.local());
        int defaults=0;
        for(auto& [key,lsa]:leaf.database)if(key.type==o::interType&&lsa.wire[24]==0){
            ++defaults;
            EXPECT(key.adv==2&&key.area==10&&lsa.wire.size()==28&&rd32(lsa.wire.data()+20)==cost);
        }
        EXPECT(defaults==1&&l.ping());
        l.route(0,0,10,'I',"2001:db8::4");
        EXPECT(!l.ip6[2]->lookup(ip("2001:db8:dead::123")));
    };
    verify(17);
    // Metric-only edits preserve the adjacency and still obey MinLSInterval.
    const auto history=leaf.neighbors.at({0,2}).history;
    EXPECT(abr.setStubs({{10,23}}));l.run(7*SEC);
    EXPECT(leaf.neighbors.at({0,2}).history==history);verify(23);
    EXPECT(hellos&&dds&&summaries&&!wrong);watching=false;
    EXPECT(leaf.setStubs({})&&abr.setStubs({}));l.run(13*SEC);
    EXPECT(countType(leaf,o::externalType)==1&&countType(leaf,o::asbrType)==1);
    EXPECT(!l.ip6[0]->lookup(ip("2001:db8:dead::123")));
    l.route(0,0,31,'2');EXPECT(l.ping());
    EXPECT(leaf.setStubs({{10,1}})&&abr.setStubs({{10,1}}));l.run(12*SEC);
    EXPECT(!countType(leaf,o::externalType)&&!countType(leaf,o::asbrType));verify(1);
    l.line(1,false);l.run(7*SEC);
    EXPECT(leaf.full()==1&&!l.ip6[0]->lookup(target));
    l.line(1,true);l.run(12*SEC);verify(1);
    abr.stop();l.run(7*SEC);
    EXPECT(abr.stubs().empty()&&!leaf.full()&&!l.ip6[0]->lookup(target)&&!l.bad);
}

static void stubRedundancy(){
    Lab l;l.link(0,0,1,0,circuit(10,2));l.link(0,1,2,0,circuit(10,5));
    l.link(1,1,3,0,circuit(0,3));l.link(2,1,3,1,circuit(0,3));
    l.host(0,2,true,10);l.host(3,2,false);l.proc(3).disable(2);
    EXPECT(l.proc(3).redistribute({{'C',{31,2}}}));
    EXPECT(l.proc(0).setStubs({{10,1}})&&l.proc(1).setStubs({{10,8}})&&l.proc(2).setStubs({{10,3}}));
    l.run(14*SEC);l.route(0,1,8,'I');EXPECT(l.ping());
    EXPECT(l.proc(1).setStubs({{10,6}}));l.run(7*SEC);
    std::set<int> paths;
    for(auto& route:l.proc(0).routes)if(!route.bits&&route.origin=='I'&&route.metric==8)paths.insert(route.port);
    EXPECT(paths.size()==2&&paths.count(0)&&paths.count(1));
    l.line(3,false);l.run(7*SEC);l.route(0,0,8,'I');EXPECT(l.ping());
    l.line(2,false);l.run(7*SEC);EXPECT(!l.ip6[0]->lookup(ip("2001:db8:2::b")));
    l.line(3,true);l.run(12*SEC);l.route(0,1,8,'I');EXPECT(l.ping()&&!l.bad);
}

static void stubFloodScope(){
    Lab l;l.link(0,0,1,0,circuit(10,2,false));l.link(1,1,2,0,circuit(0,3));
    auto& leaf=l.proc(0);auto& abr=l.proc(1);
    O::Policy d;d.always=true;d.metric=99;
    EXPECT(leaf.redistribute({{'D',d}})&&!leaf.setStubs({{10,1}}));
    EXPECT(leaf.stubs().empty()&&leaf.sources().count('D'));
    EXPECT(leaf.redistribute({})&&leaf.setStubs({{10,1}}));
    EXPECT(abr.setStubs({{10,17}})&&abr.redistribute({{'D',d}}));
    l.run(16*SEC);
    EXPECT(leaf.full()==1&&abr.full()==2);
    if(leaf.full()!=1||abr.full()!=2)return;
    EXPECT(countType(leaf,o::networkType)==1&&!countType(leaf,o::externalType));
    EXPECT(countType(l.proc(2),o::externalType)==1);
    auto outside="2001:db8:deaf::8";
    l.route(0,0,19,'I',outside);l.route(2,0,99,'2',outside);
    B external;
    for(auto& [key,lsa]:abr.database){
        if(key.adv!=abr.rid)continue;
        if(key.type==o::externalType)external=lsa.wire;
        if(key.type==o::routerType||key.type==o::linkType||key.type==o::networkType)
            EXPECT((lsa.wire[23]&0x1b)==(key.area?0x11:0x13));
        if(key.type==o::routerType)EXPECT((lsa.wire[20]&3)==(key.area?1:3));
    }
    if(external.empty()){EXPECT(false);return;}
    auto receive=[](O& dst,uint32_t peer,uint8_t type,const B& body){
        v6::Header h{dst.neighbors.at({0,peer}).source,o::allSpf,89,1};
        auto packet=o::packet(h,type,peer,10,0,body);
        dst.receive(0,h,packet.data()+40,packet.size()-40);
    };
    // Both LSAs have valid length, Fletcher checksum and syntax. Their
    // flooding scope alone forbids processing, requesting or acknowledging.
    const o::Key ext{0,-1,o::externalType,7,77},via{10,-1,o::asbrType,92,77};
    auto type5=o::lsa(ext,0x80000001u,{external.begin()+20,external.end()});
    auto type4=o::lsa(via,0x80000001u,{0,0,0,19,0,0,0,5,0,0,0,77});
    EXPECT(o::valid(type5.data(),type5.size())&&o::valid(type4.data(),type4.size()));
    B update{0,0,0,2};update.insert(update.end(),type5.begin(),type5.end());
    update.insert(update.end(),type4.begin(),type4.end());
    for(auto* dst:{&leaf,&abr}){
        auto sent=dst->stats.sent;
        receive(*dst,dst==&abr?1:2,4,update);
        EXPECT(!dst->database.count(ext)&&!dst->database.count(via));
        EXPECT(dst->stats.sent[5]==sent[5]&&dst->stats.sent[4]==sent[4]);
    }
    // Even an existing Type 5 on the ABR cannot be read from its stub
    // interface via LS Request or put on a database-description request list.
    B req{0,0};req.insert(req.end(),external.begin()+2,external.begin()+12);
    auto sent=abr.stats.sent[4];receive(abr,1,3,req);
    auto& n=abr.neighbors.at({0,1});
    EXPECT(abr.stats.sent[4]==sent&&n.state==O::ExStart);
    B dd{0,0,0,17};v6::add16(dd,1280);v6::add16(dd,0);v6::add32(dd,n.serial);
    dd.insert(dd.end(),type5.begin(),type5.begin()+20);
    receive(abr,1,2,dd);
    EXPECT(n.state==O::ExStart&&n.wanted.empty()&&!n.outstanding.count(ext));
}

static void stubRoleChanges(){
    Lab l;l.link(0,0,1,0,circuit(10));l.link(1,1,2,0,circuit(0));
    auto& p=l.proc(1);auto& stack=*l.ip6[1];
    O::Policy d;d.always=true;d.metric=37;
    EXPECT(l.proc(0).setStubs({{10,1}})&&p.setAreaPolicy({{10,12}},{{'D',d}}));
    l.run(12*SEC);
    auto retained=[&]{
        return p.lines.count(1)&&p.lines.at(1).cfg.area==0&&stack.enabled(1)&&
               p.sources().count('D')&&p.sources().at('D').metric==37&&p.stubs().at(10)==12;
    };
    EXPECT(retained()&&p.full()==2);
    // Neither regular nor stub adjacencies accept an NSSA N-bit.
    for(int port:{0,1}){
        auto area=port?0u:10u;
        B hello(20);wr32(hello.data(),1);hello[4]=1;hello[7]=uint8_t(8|(port?0x13:0x11));
        wr16(hello.data()+8,1);wr16(hello.data()+10,4);
        v6::Header h{ip("fe80::99"),o::allSpf,89,1};
        auto packet=o::packet(h,1,99,area,0,hello);
        auto bad=p.stats.badArea;
        p.receive(port,h,packet.data()+40,packet.size()-40);
        EXPECT(!p.neighbors.count({port,99})&&p.stats.badArea==bad+1&&p.full()==2);
    }
    EXPECT(!p.configure(1,circuit(10))&&retained());
    EXPECT(!p.setAreaPolicy({{10,8}},{{'D',{o::infinity}}})&&retained());
    EXPECT(!p.setAreaPolicy({{10,0}},{})&&retained());
    EXPECT(!p.disable(1)&&retained()&&p.full()==2);
    stack.configure(1,{});EXPECT(retained()&&p.full()==2);
    if(!retained())return;
    // Carrier loss and administrative shutdown suspend origination but
    // retain policies. Interface removal is a distinct configuration edit.
    auto portUp=[&](bool up){
        // Match Network::linksChanged and peerChanged for an admin edit.
        l.r[1].ports[1]->up=up;stack.linksChanged();l.ip6[2]->linksChanged();
    };
    portUp(false);l.run(7*SEC);
    EXPECT(retained()&&p.full()==1&&!countType(p,o::externalType));
    portUp(true);l.run(12*SEC);
    EXPECT(retained()&&p.full()==2&&countType(p,o::externalType)==1);
    EXPECT(p.disable(0)&&p.disable(1)&&p.lines.empty()&&p.sources().count('D'));
    EXPECT(!p.configure(0,circuit(10))&&p.lines.empty());
    EXPECT(p.configure(1,circuit(0))&&p.configure(0,circuit(10))&&retained());
    // A user can drop redistribution and move the last normal line.
    EXPECT(p.setAreaPolicy({{10,7}},{}));
    stack.configure(1,{});EXPECT(!stack.enabled(1)&&!p.lines.count(1)&&p.lines.count(0));
    l.run(7*SEC);EXPECT(!countType(p,o::externalType)&&!l.bad);
}
