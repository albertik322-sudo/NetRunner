// Separate physical send/receive paths for two VLANs on three 802.1Q trunks.
#include "Cli.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)&&++failures<32)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}while(false)
struct Station final:Node{
    int broadcasts=0;
    Station():Node(Kind::Pc){addPort("eth0");}
    Port* nic(){return ports.front().get();}
    void onFrame(Port&,const Frame& f)override{
        auto h=EthHdr::parse(f);
        if(h&&h->dst.isBroadcast()&&h->ethertype==0x88b6)++broadcasts;
    }
};
static std::string configure(SwitchL2& sw,const std::string& commands,bool success=true){
    Cli cli;setupSwitchCli(cli,sw);cli.execute("en");cli.execute("conf t");
    std::istringstream input(commands);std::string line,out;
    while(std::getline(input,line)){
        auto result=cli.execute(line);out+=result;
        if(success&&result.find('%')!=std::string::npos)std::cerr<<line<<" -> "<<result;
    }
    EXPECT((out.find('%')==std::string::npos)==success);return out;
}
static Port* nic(SwitchL2& s,int i){return s.ports.at(i).get();}
static void prepare(SwitchL2& sw,unsigned id){
    for(int i=1;i<=5;++i){
        auto p=sw.addSwitchPort("Fa0/"+std::to_string(i));
        p->mac=Mac{{2,0,0,0,uint8_t(id),uint8_t(i)}};
    }
    sw.vlanCreate(10,"Office");sw.vlanCreate(20,"Guest");
    for(int i:{0,1}){
        sw.setTrunk(nic(sw,i));sw.portCfg.at(nic(sw,i)).nativeVlan=10;
    }
    sw.setAccess(nic(sw,2),10);sw.setAccess(nic(sw,3),20);
}
struct Campus{
    Engine clock;
    SwitchL2 a,b,c;
    Station clients[3][2];
    std::vector<std::unique_ptr<Link>> cables;
    unsigned ie=0,tagged=0,untagged=0,tcn=0;
    Campus(bool rapid=true){
        auto mode=std::string("spanning-tree mode ")+(rapid?"rapid-pvst":"pvst");
        unsigned i=0;
        for(auto s:{&a,&b,&c}){
            prepare(*s,i+1);
            configure(*s,mode);
            for(unsigned j=0;j<2;++j){
                auto p=clients[i][j].nic();p->mac=Mac{{2,0,0,1,uint8_t(i+1),uint8_t(j+1)}};
                cables.emplace_back(connect(p,nic(*s,2+j)));
            }
            ++i;
        }
        configure(a,"spanning-tree vlan 10 root primary");
        configure(b,"spanning-tree vlan 20 root primary");
        configure(c,"spanning-tree vlan 1 priority 4096");
        connectBridges(a,0,b,0);connectBridges(a,1,c,0);connectBridges(b,1,c,1);
        for(auto s:{&a,&b,&c})s->boot(clock);
        advance(rapid?5*SEC:34*SEC);
    }
    void advance(Ns span){EXPECT(clock.runUntil(clock.now()+span,50000));}
    void connectBridges(SwitchL2& s,int i,SwitchL2& t,int j){
        auto& link=cables.emplace_back(connect(nic(s,i),nic(t,j)));
        link->observe=[this](const FrameSight& sight){
            auto& f=*sight.frame;auto h=EthHdr::parse(f);if(!h)return;
            if(h->dst==stpMulticast()){
                ++ie;EXPECT(h->ethertype<=1500);auto p=f.data()+17;
                if(p[3]!=0x80)EXPECT((rd16(p+17)&4095)==1);
                return;
            }
            if(h->dst!=l2::pvst)return;
            auto packet=l2::parsePvst(*h,f);EXPECT(packet);if(!packet)return;
            auto& v=*packet;
            if(v.tag){++tagged;EXPECT(v.tag==v.origin);}else ++untagged;
            if(v.size==4){++tcn;EXPECT(v.bpdu[3]==0x80);return;}
            auto bp=StpBpdu::parse(v.bpdu,v.size);EXPECT(bp);
            if(bp){
                EXPECT(((bp->bridgeId>>48)&4095)==v.origin);
                EXPECT(((bp->rootId>>48)&4095)==v.origin);
            }
        };
    }
    void flood(int vlan,int sender=2,bool all=true){
        int index=vlan==10?0:1;
        for(auto& site:clients)for(auto& station:site)station.broadcasts=0;
        auto& host=clients[sender][index];
        auto out=host.nic();
        host.sendFrame(clock,*out,makeFrame(Mac::broadcast(),out->mac,0x88b6,{1,2,3}));
        advance(2*MS);
        unsigned got=0;
        for(auto& site:clients){
            EXPECT(!site[1-index].broadcasts);
            EXPECT(site[index].broadcasts<2);
            got+=site[index].broadcasts;
        }
        if(got!=(all?2u:0u)){
            std::cerr<<"sender "<<sender<<" VLAN "<<vlan<<" ms "<<clock.now()/MS<<" frames "<<got<<'\n';
            for(auto s:{&a,&b,&c})std::cerr<<s->stpStr(vlan);
        }
        EXPECT(!host.broadcasts);EXPECT(got==(all?2u:0u));
    }
    void roots(bool fast){
        for(auto s:{&a,&b,&c}){
            EXPECT(s->rootId==c.bridgeId(1));
            EXPECT(s->instance(10)->rootId==a.bridgeId(10));
            EXPECT(s->instance(20)->rootId==b.bridgeId(20));
            EXPECT(s->rapid==fast&&s->perVlan&&s->extraTrees.size()==2);
            EXPECT(s->inconsistencies.empty());
        }
        EXPECT(c.instance(10)->rootPort==nic(c,0));
        EXPECT(c.instance(20)->rootPort==nic(c,1));
        EXPECT(c.portState(nic(c,0),20)==StpPortState::Blocking);
        EXPECT(c.portState(nic(c,1),10)==StpPortState::Blocking);
        EXPECT(c.overviewState(nic(c,0))==StpPortState::Forwarding);
        EXPECT(c.overviewState(nic(c,1))==StpPortState::Forwarding);
        EXPECT(c.portState(nic(c,2),1)==StpPortState::Disabled);
        EXPECT(tagged&&untagged&&ie);
        for(int i=0;i<3;++i){flood(10,i);flood(20,i);}
    }
    void cut(bool up){
        auto* l=cables.at(7).get();l->signal=up;l->flush();
        a.linksChanged();c.linksChanged();
    }
};
static void failover(bool rapid){
    Campus t(rapid);t.roots(rapid);
    auto& c=t.c;
    auto old=c.instance(20)->topologyCount;
    t.cut(false);t.advance(rapid?100*MS:32*SEC);
    EXPECT(c.instance(10)->rootPort==nic(c,1));
    EXPECT(c.instance(20)->rootPort==nic(c,1));
    EXPECT(c.instance(10)->rootPathCost==38&&c.instance(20)->rootPathCost==19);
    EXPECT(c.instance(20)->topologyCount==old);
    t.flood(10);t.flood(20);
    if(!rapid)EXPECT(t.tcn);
    t.cut(true);t.advance(rapid?5*SEC:33*SEC);t.roots(rapid);
}
static void changes(){
    Campus t;auto& c=t.c;
    auto keys=c.macTable.size();t.flood(20);
    auto peer=SwitchL2::macKey(20,t.clients[2][1].nic()->mac);
    EXPECT(c.macTable.count(peer));
    configure(c,"interface Fa0/1\nspanning-tree vlan 10 cost 80");
    t.advance(4*SEC);EXPECT(c.instance(10)->rootPort==nic(c,1));
    EXPECT(c.instance(20)->rootPort==nic(c,1)&&c.macTable.count(peer));
    t.flood(10);t.flood(20);
    configure(c,"interface Fa0/1\nno spanning-tree vlan 10 cost");t.advance(5*SEC);t.roots(true);
    configure(t.a,"spanning-tree vlan 20 root secondary");t.advance(5*SEC);
    configure(c,"spanning-tree vlan 10 root primary");t.advance(5*SEC);
    EXPECT(c.priorityFor(10)==20480&&t.a.priorityFor(20)==28672);
    EXPECT(t.a.instance(10)->rootId==c.bridgeId(10));
    EXPECT(t.b.instance(10)->rootId==c.bridgeId(10));
    EXPECT(t.a.instance(20)->rootId==t.b.bridgeId(20));t.flood(10);t.flood(20);
    configure(c,"spanning-tree vlan 10,20 priority 31",false);
    EXPECT(c.priorityFor(10)==20480);
    configure(c,"no spanning-tree vlan 10 priority");t.advance(6*SEC);t.roots(true);
    configure(c,"interface Fa0/1\nspanning-tree cost 41\nspanning-tree vlan 10,20 cost 40");
    EXPECT(c.portCost(nic(c,0),10)==40&&c.portCost(nic(c,0),1)==41);
    auto command=configure(c,"do show spanning-tree vlan 10");
    EXPECT(command.find("Rapid PVST+")!=std::string::npos&&command.find("VLAN 20")==std::string::npos);
    auto serialized=switchConfig(c);SwitchL2 clone;prepare(clone,3);configure(clone,serialized);
    EXPECT(switchConfig(clone)==serialized);
    configure(c,"spanning-tree mode rstp");EXPECT(!c.perVlan&&c.rapid&&c.extraTrees.empty());
    configure(c,"spanning-tree mode rapid-pvst");t.advance(5*SEC);
    EXPECT(c.perVlan&&c.rapid&&c.extraTrees.size()==2);
    for(int i=0;i<30;++i){
        t.c.vlanCreate(99);t.c.vlans.erase(99);t.c.vlanChanged();
    }
    t.advance(3*SEC);
    EXPECT(!c.instance(99)&&c.macTable.size()<=keys+6);
    t.flood(10);t.flood(20);
}
static void mismatch(){
    Campus t;auto& c=t.c;
    auto p=nic(c,0);auto cfg=c.portCfg[p];cfg.nativeVlan=20;
    c.setPortConfig(p,cfg);t.advance(5*SEC);
    EXPECT(c.inconsistent(p,20)&&c.inconsistent(p,10)&&!c.inconsistent(p,1));
    EXPECT(c.portState(p,20)==StpPortState::Blocking&&c.portState(p,10)==StpPortState::Blocking);
    EXPECT(c.portState(p,1)==StpPortState::Forwarding);
    EXPECT(configure(c,"do show spanning-tree inconsistentports").find("PVID-inconsistent")!=std::string::npos);
    t.flood(10);t.flood(20);
    cfg.nativeVlan=10;c.setPortConfig(p,cfg);t.advance(12*SEC);t.roots(true);
    cfg.trunkAllowed={1,20};c.setPortConfig(p,cfg);t.advance(8*SEC);
    EXPECT(c.portState(p,10)==StpPortState::Disabled);
    EXPECT(c.instance(10)->rootPort==nic(c,1));t.flood(10);t.flood(20);
}
static void priorityCycles(){
    Campus t;
    for(int k=0;k<8;++k){
        auto address=t.c.bridgeId(10);
        configure(t.c,"spanning-tree vlan 10 priority 0");t.advance(4*SEC);
        EXPECT(t.a.instance(10)->rootId==t.c.bridgeId(10));
        EXPECT(t.c.instance(10)->rootPort==nullptr);
        EXPECT(t.c.instance(10)->retired.count(address)==1);
        t.flood(10);t.flood(20);
        configure(t.c,"no spanning-tree vlan 10 priority");t.advance(4*SEC);
        EXPECT(t.c.instance(10)->rootId==t.a.bridgeId(10));
        EXPECT(t.c.instance(10)->rootPort==nic(t.c,0));
        EXPECT(t.c.instance(20)->rootPort==nic(t.c,1));
        t.flood(10);t.flood(20);
    }
    t.advance(24*SEC);
    EXPECT(t.c.instance(10)->retired.empty());
}
static void codec(){
    for(uint16_t vid:{1,10,20,4094})for(uint16_t native:{1,10,310}){
        StpBpdu b;b.bridgeId=b.rootId=uint64_t(32768+vid)<<48;
        l2::Bytes payload;b.write(payload);
        auto f=l2::pvstFrame({{2,0,0,0,1,1}},vid,native,payload);
        auto h=EthHdr::parse(f).value();auto v=l2::parsePvst(h,f);
        EXPECT(v&&v->origin==vid&&v->tag==(native==vid?0:vid)&&v->size==36);
        EXPECT(f.size()==(native==vid?64:68));
        auto n=native==vid?14:18;
        EXPECT(rd16(f.data()+n-2)==50&&rd16(f.data()+n+6)==0x010b);
        EXPECT(rd32(f.data()+n+44)==2&&rd16(f.data()+n+48)==vid);
        for(size_t i=0;i<f.size();++i){auto bad=f;bad.bytes.resize(i);EXPECT(!l2::parsePvst(h,bad));}
        f.bytes[f.size()-3]=3;EXPECT(!l2::parsePvst(h,f));
    }
}
static void sharedSegment(){
    for(auto mode:{phy::Full,phy::Half})for(bool lacp:{false,true}){
        Engine clock;SwitchL2 a,b;
        prepare(a,1);prepare(b,2);
        auto p=nic(a,0),q=nic(b,0);
        auto wire=connect(p,q);wire->profile.duplex=mode;wire->profile.speedMbps=100;
        wire->lengthM=90;
        unsigned hellos=0,proposals=0;
        wire->observe=[&](const FrameSight& s){
            auto& f=*s.frame;auto h=EthHdr::parse(f);if(!h||h->dst!=stpMulticast())return;
            auto msg=StpBpdu::parse(f.data()+17,f.size()-17);
            EXPECT(msg&&msg->version==2);
            if(!msg)return;
            ++hellos;if(msg->proposal||msg->agreement)++proposals;
        };
        for(auto sw:{&a,&b}){
            configure(*sw,"spanning-tree mode rapid-pvst");
            if(lacp)configure(*sw,"interface Fa0/1\nchannel-group 1 mode active");
            sw->boot(clock);
        }
        EXPECT(clock.runUntil(5*SEC,50000));
        if(lacp){
            if(mode==phy::Half){
                EXPECT(!a.selected(p)&&!b.selected(q));
                EXPECT(a.memberStatus(p)=="Half-duplex"&&b.memberStatus(q)=="Half-duplex");
                EXPECT(a.members.at(p).tx+b.members.at(q).tx==0&&!hellos);
                wire->signal=false;wire->flush();a.linksChanged();b.linksChanged();
                wire->profile.duplex=phy::Full;
                wire->signal=true;a.linksChanged();b.linksChanged();
                EXPECT(clock.runUntil(10*SEC,50000));
            }
            EXPECT(a.selected(p)&&b.selected(q));
            EXPECT(a.memberStatus(p)=="Bundled"&&b.memberStatus(q)=="Bundled");
            continue;
        }
        EXPECT(hellos>2);
        EXPECT((proposals>0)==(mode==phy::Full));
        for(auto entry:{std::pair{&a,p},std::pair{&b,q}}){
            auto [sw,port]=entry;
            for(int v:{1,10,20})EXPECT(sw->portState(port,v)==
                (mode==phy::Full?StpPortState::Forwarding:StpPortState::Listening));
        }
        EXPECT(clock.runUntil(18*SEC,50000));
        if(mode==phy::Half)EXPECT(a.portState(p,10)==StpPortState::Learning&&b.portState(q,10)==StpPortState::Learning);
        EXPECT(clock.runUntil(32*SEC,50000));
        for(int v:{1,10,20})EXPECT(a.portState(p,v)==StpPortState::Forwarding&&b.portState(q,v)==StpPortState::Forwarding);
        EXPECT(mode==phy::Full||!proposals);
        Cli c;setupSwitchCli(c,a);c.execute("en");
        auto info=c.execute("show interfaces status");
        EXPECT(info.find(mode==phy::Full?"Full-duplex":"Half-duplex")!=std::string::npos);
    }
}
int main(){
    sharedSegment();codec();priorityCycles();failover(true);failover(false);changes();mismatch();
    std::cout<<checks<<" PVST+ checks, "<<failures<<" failures\n";return failures?1:0;
}
