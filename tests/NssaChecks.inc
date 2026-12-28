// The two ABRs see the same prefixes through different physical links.
// The advertising ASBR is a further hop away so that the forwarding
// address must be resolved from OSPF paths, not from an adjacent port.
static void nssa(){
    Lab l;Router core,low,high,branch,edge;Host pc,server;
    l.router(core,{"10.0.1.1","10.0.2.1","10.0.3.1"});
    l.router(low,{"10.0.1.2","10.7.1.1"});
    l.router(high,{"10.0.2.2","10.7.2.1"});
    l.router(branch,{"10.7.1.2","10.7.2.2","10.7.3.1"});
    l.router(edge,{"10.7.3.2","172.16.0.1"});
    auto area=[&](Router& r){
        r.ospfNetworks.push_back({ip("10.7.0.0"),ip("0.0.255.255"),7});
        r.nssaAreas[7]={};
    };
    for(auto r:{&low,&high,&branch,&edge})area(*r);
    edge.ospfConnected=true;edge.ospfMetric=30;
    core.ospfStatic=true;core.addStaticRoute(ip("203.0.113.0"),24,ip("10.0.3.2"));
    l.pc(pc,"10.0.3.2","10.0.3.1");l.pc(server,"172.16.0.80","172.16.0.1");
    l.wire(core,0,low,0);l.wire(core,1,high,0);l.wire(low,1,branch,0);
    l.wire(high,1,branch,1);l.wire(branch,2,edge,0);
    l.wire(edge,1,server,0);l.wire(pc,0,core,2);
    int nssaHello=0,transitHello=0,type7=0,type5=0,withdraw7=0,withdraw5=0;
    for(int i=0;i<5;++i)l.cables[i]->observe=[&,i](const FrameSight& s){
        auto f=s.frame;if(f->size()<58||rd16(f->data()+12)!=ETH_IPV4||f->data()[23]!=89)return;
        auto p=f->data()+34;auto n=rd16(p+2);EXPECT(n+34u<=f->size()&&!ipChecksum(p,n));
        EXPECT(rd32(p+8)==unsigned(i<2?0:7));
        if(p[1]==1){
            auto options=p[30]&10;EXPECT(options==(i<2?2:8));
            if(i<2)++transitHello;else ++nssaHello;
        }
        if(p[1]!=4||n<64)return;
        auto h=p+28;
        if(h[3]==7){
            ++type7;EXPECT(i>=2&&n==64);
            if(rd16(h)>=3600)++withdraw7;
            if(h[2]&8)EXPECT(rd32(h+28));
        }
        if(h[3]==5){
            ++type5;EXPECT(i<2&&n==64);
            if(rd16(h)>=3600)++withdraw5;
        }
        if(h[3]==4)EXPECT(i<2);
    };
    l.start({&core,&low,&high,&branch,&edge});
    l.run(9*SEC);
    for(auto r:{&core,&low,&high,&branch,&edge})l.quiet(*r);
    EXPECT(nssaHello&&transitHello&&type7&&type5);
    EXPECT(low.translators.at(7).winner==high.rid()&&high.translators.at(7).translating);
    EXPECT(low.translators.at(7).holdUntil>l.e.now()&&low.translators.at(7).translating);
    EXPECT(countType(branch,7,7)==1&&!countType(branch,5,7)&&!countType(branch,4,7));
    EXPECT(countType(core,7)==0&&countType(core,5)==3);
    const auto net=ip("172.16.0.0").v,fa=ip("10.7.3.2").v;
    const Key fromEdge{7,7,edge.rid(),net},fromHigh{0,5,high.rid(),net},fromLow{0,5,low.rid(),net};
    auto& local=branch.database.at(fromEdge).raw;auto& translated=core.database.at(fromHigh).raw;
    EXPECT((local[2]&8)&&!(translated[2]&8)&&rd32(local.data()+28)==fa);
    EXPECT(std::equal(local.begin()+20,local.end(),translated.begin()+20));
    Route out;
    auto route=[&](Router& r,int cost,const char* code){
        EXPECT(r.lookup(server.ip,out)&&out.metric==cost&&r.ospfRouteName(out)==code);
        EXPECT(out.net.v==net&&out.prefixLen()==24);
    };
    route(core,30,"O E2");route(low,30,"O N2");route(branch,30,"O N2");
    EXPECT(!branch.lookup(ip("203.0.113.5"),out));
    EXPECT(l.reaches(pc,server.ip)&&l.reaches(server,pc.ip));
    l.run(43*SEC);
    EXPECT(!low.translators.at(7).translating&&high.translators.at(7).translating);
    EXPECT(!core.database.count(fromLow)&&core.database.count(fromHigh)&&withdraw5);
    EXPECT(countType(core,5)==2);
    edge.ospfMetricType=1;edge.updateIgp('O');l.run(3*SEC);
    route(core,33,"O E1");route(low,32,"O N1");route(branch,31,"O N1");
    Cli inspect;setupRouterCli(inspect,branch);inspect.execute("en");
    auto db=inspect.execute("show ip ospf database nssa-external");
    EXPECT(db.find("NSSA External")!=std::string::npos&&db.find("P=1")!=std::string::npos);
    EXPECT(db.find("FA 10.7.3.2")!=std::string::npos);
    EXPECT(inspect.execute("show ip route ospf").find("O N1")!=std::string::npos);
    // An untranslated Type-7 default must stay inside the NSSA.
    low.nssaAreas[7].defaultRoute=true;low.updateIgp('O');l.run(3*SEC);
    EXPECT(branch.lookup(ip("203.0.113.5"),out)&&!out.mask.v&&branch.ospfRouteName(out)=="O N2");
    EXPECT(branch.database.count({7,7,low.rid(),0})&&!(branch.database.at({7,7,low.rid(),0}).raw[2]&8));
    EXPECT(countType(core,5)==2&&!core.lookup(ip("198.51.100.1"),out));
    for(auto r:{&low,&high}){r->nssaAreas[7]={true,false,false};r->updateIgp('O');}
    l.run(5*SEC);
    EXPECT(countType(branch,3,7)==2&&countType(branch,7,7)==1);
    EXPECT(branch.lookup(pc.ip,out)&&!out.mask.v&&branch.ospfRouteName(out)=="O IA");
    EXPECT(l.reaches(pc,server.ip)&&l.reaches(server,pc.ip));
    // Suppress the only route to the forwarding address without suppressing
    // the external LSA itself. It must remain visible but not be installed.
    for(auto r:{&low,&high}){
        r->nssaAreas[7]={};
        r->ospfRanges[{7,{ip("10.7.3.0").v,0xffffff00u}}]=false;
        r->updateIgp('O');
    }
    l.run(5*SEC);
    EXPECT(core.database.count(fromHigh)&&!core.lookup(Ipv4(fa),out)&&!core.lookup(server.ip,out));
    for(auto r:{&low,&high}){r->ospfRanges.clear();r->updateIgp('O');}
    l.run(5*SEC);route(core,33,"O E1");
    l.cut(3,true);l.run(6*SEC);
    EXPECT(low.translators.at(7).translating&&core.database.count(fromLow));
    EXPECT(core.lookup(server.ip,out)&&out.nextHop==ip("10.0.1.2")&&l.reaches(pc,server.ip));
    l.cut(3,false);l.run(48*SEC);
    EXPECT(!low.translators.at(7).translating&&high.translators.at(7).translating&&l.reaches(server,pc.ip));
    low.nssaAreas[7].always=true;low.updateIgp('O');l.run(48*SEC);
    EXPECT(!high.translators.at(7).translating&&low.translators.at(7).translating);
    EXPECT((branch.database.at({7,1,low.rid(),low.rid()}).raw[20]&16)!=0);
    EXPECT(!core.database.count(fromHigh)&&core.database.count(fromLow));
    // Same forwarding address, two different prefix lengths. Verify both
    // advertisements survive the Link State ID allocation after translation.
    edge.ospfStatic=true;edge.addStaticRoute(Ipv4(net),25,server.ip);edge.updateIgp('O');l.run(3*SEC);
    EXPECT(countType(branch,7,7)==2&&countType(core,5)==3);
    EXPECT(core.lookup(server.ip,out)&&out.prefixLen()==25);
    edge.staticRoutes.clear();edge.ospfConnected=false;edge.updateIgp('O');l.run(5*SEC);
    EXPECT(withdraw7>=2&&!countType(branch,7,7)&&!core.lookup(server.ip,out)&&!core.database.count(fromLow));
    edge.ospfConnected=true;edge.updateIgp('O');l.run(6*SEC);
    EXPECT(l.reaches(pc,server.ip));
    // Both stub and NSSA have E=0. N must be checked independently.
    edge.nssaAreas.clear();edge.stubAreas.insert(7);edge.updateIgp('O');
    l.cables[4]->observe={};l.run(7*SEC);
    EXPECT(edge.neighbors.empty()&&!full(branch,edge,2)&&!core.lookup(server.ip,out));
    edge.stubAreas.clear();edge.nssaAreas[7]={};edge.updateIgp('O');l.run(7*SEC);
    EXPECT(full(branch,edge,2)&&l.reaches(pc,server.ip));
    for(auto r:{&core,&low,&high,&branch,&edge})l.quiet(*r);
    Cli cli;setupRouterCli(cli,low);cli.execute("en");cli.execute("conf t");
    cli.execute("router ospf 2");
    for(auto line:{"area 0 nssa","area 7 stub","area -1 nssa","area 4294967296 nssa"})
        EXPECT(cli.execute(line).find('%')!=std::string::npos);
    for(auto line:{"area 7 nssa default-information-originate","no area 7 nssa translate type7 always","area 7 nssa no-summary"})
        EXPECT(cli.execute(line).find('%')==std::string::npos);
    EXPECT(low.nssaAreas.at(7).noSummary&&!low.nssaAreas.at(7).defaultRoute&&!low.nssaAreas.at(7).always);
    EXPECT(cli.running().find("area 7 nssa no-summary")!=std::string::npos);
    cli.execute("no area 7 nssa");EXPECT(low.nssaAreas.empty());
}
