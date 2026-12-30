#include "Cli.h"
#include "Management.h"
#include <iostream>

using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
struct Lab {
    Engine e;
    SwitchL2 a,b;
    Cli ac,bc;
    Host left,right;
    int macId=1;
    std::vector<std::unique_ptr<Link>> cables;
    std::map<unsigned,int> counters;
    std::map<const Link*,int> broadcasts;
    void assign(Node& n){for(auto& p:n.ports)p->mac=Mac{{2,1,1,0,0,uint8_t(macId++)}};}
    void setup(SwitchL2& s,Cli& c){
        for(int i=1;i<=5;++i)s.addSwitchPort("Fa0/"+std::to_string(i));
        assign(s);s.rapid=true;s.boot(e);setupSwitchCli(c,s);c.mode=Mode::Config;
    }
    void wire(Node& l,int i,Node& r,int j){
        auto cable=connect(l.ports[i].get(),r.ports[j].get());
        cable->observe=[this](const FrameSight& s){
            auto& f=*s.frame;auto h=EthHdr::parse(f);if(!h)return;
            if(h->dst.isBroadcast())broadcasts[s.link]++;
            auto ctl=l2::parse(*h,f);if(ctl.pid)counters[ctl.pid]++;
        };
        cables.push_back(std::move(cable));
    }
    Lab(int lines=2){
        setup(a,ac);setup(b,bc);
        assign(left);assign(right);left.eng=right.eng=&e;
        left.ip=Ipv4::bytes(10,4,0,1);right.ip=Ipv4::bytes(10,4,0,2);
        left.mask=right.mask=Ipv4::bytes(255,255,255,0);
        wire(left,0,a,0);wire(right,0,b,0);
        for(int j=1;j<=lines;++j)wire(a,j,b,lines+1-j);
        a.linksChanged();b.linksChanged();
    }
    void advance(Ns dt){EXPECT(e.runUntil(e.now()+dt,50000));}
    bool ping(){
        auto id=left.nextIdent;left.ping(right.ip,1);advance(200*MS);
        return left.pings.at(id).received==1;
    }
    void cfg(Cli& c,std::string text){
        if(!c.config())c.mode=Mode::Config;
        std::istringstream input(text);
        std::string line;
        while(std::getline(input,line)){
            auto answer=c.execute(line);
            if(!answer.empty())std::cerr<<line<<" -> "<<answer;
            EXPECT(answer.empty());
        }
    }
    void roundtrip(Cli& c){
        SwitchL2 copy;Cli dst;setup(copy,dst);auto text=c.running();
        cfg(dst,text);EXPECT(dst.running()==text);
        e.cancel(&copy);
    }
};
static void bundle(std::string l,std::string r,bool up){
    Lab x;
    x.cfg(x.ac,"interface range Fa0/2 - 3\nchannel-group 1 mode "+l);
    x.cfg(x.bc,"int range fa0/2-3\nchannel-group 8 mode "+r);
    auto p=x.a.ports[1].get(),q=x.a.ports[2].get();
    x.advance(6*SEC);
    EXPECT(x.a.selected(p)==up);EXPECT(x.b.selected(x.b.ports[1].get())==up);
    EXPECT(x.ping()==up);
    if(!up)return;
    EXPECT(x.a.logical(q)==p);
    auto remote=SwitchL2::macKey(1,x.right.nic().mac);
    auto local=SwitchL2::macKey(1,x.left.nic().mac);
    EXPECT(x.a.macTable.count(remote)&&x.a.macTable.at(remote).port==p);
    auto stamp=x.a.macTable.count(remote)?x.a.macTable.at(remote).learnedAt:0;
    EXPECT(stamp&&x.a.macTableStr().find("Po1")!=std::string::npos);
    EXPECT(x.a.stpState.at(p)==StpPortState::Forwarding);
    EXPECT(x.a.stpState.at(q)==StpPortState::Forwarding);
    EXPECT(x.ac.execute("do show etherchannel summary").find("Fa0/2(P)")!=std::string::npos);
    EXPECT(x.broadcasts[x.cables[2].get()]+x.broadcasts[x.cables[3].get()]==1);
    EXPECT(x.broadcasts[x.cables[1].get()]==1);
    if(l!="on"){
        EXPECT(x.counters[SwitchL2::ieee(l)?l2::lacp:l2::pagp]>=4);
        EXPECT(x.a.members[p].peer.key==8);
    }
    x.cfg(x.ac,"interface Fa0/2");
    EXPECT(!x.ac.execute("switchport access vlan 777").empty());
    EXPECT(!x.a.vlans.count(777));
    x.cfg(x.ac,"shutdown");
    EXPECT(!x.a.selected(p));EXPECT(x.a.logical(q)==q);
    EXPECT(x.a.macTable.count(local));
    EXPECT(x.a.macTable.count(remote)&&x.a.macTable.at(remote).port==q&&x.a.macTable.at(remote).learnedAt==stamp);
    EXPECT(x.a.stpState.at(q)==StpPortState::Forwarding);
    EXPECT(x.ping());
    x.cfg(x.ac,"no shutdown");x.advance(3*SEC);
    EXPECT(x.a.macTable.count(remote)&&x.a.macTable.at(remote).port==p);
    EXPECT(x.a.logical(q)==p);EXPECT(x.ping());
    x.cfg(x.ac,"interface port-channel 1\nswitchport mode trunk\nswitchport trunk allowed vlan 1,20-30");
    EXPECT(x.a.portCfg.at(p).trunkAllowed.size()==12);EXPECT(x.a.portCfg.at(q).trunkAllowed.count(30)==1);
    x.roundtrip(x.ac);
    x.cfg(x.ac,"interface range Fa0/2-3\nno channel-group 1");
    EXPECT(!x.a.hasBundles);
    if(l!="on"){
        // Physical carrier is intact. Loss of control frames is observed
        // using the negotiated long timeout, not an administrative shutdown.
        x.advance(5*SEC);EXPECT(x.b.selected(x.b.ports[1].get()));
        x.advance((SwitchL2::ieee(l)?90:105)*SEC);EXPECT(!x.b.selected(x.b.ports[1].get()));
    }
}
static void learningBoundaries(){
    Lab x(1);x.advance(8*SEC);
    EXPECT(x.ping());
    auto a=SwitchL2::macKey(1,x.left.nic().mac),b=SwitchL2::macKey(1,x.right.nic().mac);
    auto unused=x.a.ports[2].get(),client=x.a.ports[0].get();
    auto known=[&](){return x.a.macTable.count(a)&&x.a.macTable.count(b);};
    EXPECT(known());
    x.a.setPortConfig(client,x.a.portCfg.at(client));EXPECT(known());
    auto quiet=x.a.portCfg.at(unused);quiet.stormPps=40;
    x.a.setPortConfig(unused,quiet);EXPECT(known());
    x.cfg(x.ac,"vlan 15\nname Voice");EXPECT(known());
    x.cfg(x.ac,"int Fa0/3\nswitchport access vlan 15");EXPECT(known());
    x.cfg(x.ac,"int Fa0/1\nswitchport access vlan 15");
    EXPECT(!x.a.macTable.count(a)&&x.a.macTable.count(b));
    x.cfg(x.ac,"int Fa0/1\nswitchport access vlan 1");
    EXPECT(!x.a.macTable.count(a)&&x.a.macTable.count(b));
    EXPECT(x.ping());
    auto voice=SwitchL2::macKey(15,x.left.nic().mac);
    x.a.macTable[voice]={unused,x.e.now()};
    x.cfg(x.ac,"exit\nno vlan 15");
    EXPECT(known()&&!x.a.macTable.count(voice));
    x.cfg(x.ac,"int Fa0/1\nshutdown");
    EXPECT(!x.a.macTable.count(a)&&x.a.macTable.count(b));
}
static void learnedOnLogicalPorts(){
    Lab x;
    for(auto c:{&x.ac,&x.bc})x.cfg(*c,"interface range Fa0/2-3\nchannel-group 1 mode on");
    x.advance(8*SEC);
    EXPECT(x.ping());
    auto peer=SwitchL2::macKey(1,x.right.nic().mac),local=SwitchL2::macKey(1,x.left.nic().mac);
    EXPECT(x.a.macTable.count(peer));
    x.cfg(x.ac,"interface Fa0/2\nno channel-group 1");
    EXPECT(x.a.macTable.count(peer)&&x.a.macTable.at(peer).port==x.a.ports[2].get());
    x.cfg(x.ac,"interface Fa0/3\nno channel-group 1");
    EXPECT(!x.a.macTable.count(peer)&&x.a.macTable.count(local));
    Lab y(1);
    for(auto c:{&y.ac,&y.bc})y.cfg(*c,"interface Fa0/2\nswitchport mode trunk");
    y.advance(8*SEC);EXPECT(y.ping());
    y.cfg(y.ac,"switchport trunk allowed vlan 1,42");
    EXPECT(y.a.macTable.count(peer)&&y.a.macTable.count(local));
    y.cfg(y.ac,"switchport trunk allowed vlan 42");
    EXPECT(!y.a.macTable.count(peer)&&y.a.macTable.count(local));
}
static void cpuAgeLimit(){
    Lab x(1);
    for(auto s:{&x.a,&x.b})s->setTreeMode(false,false);
    x.advance(70*SEC);
    Management cpu(x.a,Mac{{2,0,0,1,1,10}});
    cpu.configure(1,Ipv4::bytes(10,4,0,254),24,Ipv4{});
    const auto peer=x.right.nic().mac;
    auto frame=makeFrame(peer,cpu.host.nic().mac,0x88b5,{1});
    x.a.macTable[SwitchL2::macKey(1,peer)]={x.a.ports[1].get(),x.e.now()-16*SEC};
    auto stamp=x.a.floodStamp;
    cpu.onFrame(*cpu.ports.front(),frame);
    EXPECT(x.a.floodStamp==stamp);
    x.a.changedUntil=x.e.now()+20*SEC;
    cpu.onFrame(*cpu.ports.front(),frame);
    EXPECT(x.a.floodStamp==stamp+1);
}
static void trunk(std::string l,std::string r,bool up){
    Lab x(1);
    auto access="interface Fa0/1\nswitchport access vlan 42\ninterface Fa0/2\nswitchport mode ";
    x.cfg(x.ac,access+l);x.cfg(x.bc,access+r);
    x.advance(5*SEC);EXPECT(x.ping()==up);
    for(auto s:{&x.a,&x.b})EXPECT((s->portCfg.at(s->ports[1].get()).mode==SwitchL2::PortMode::Trunk)==up);
    EXPECT(x.counters[l2::dtp]>=2);
    x.roundtrip(x.ac);
}
static void vtp(){
    Lab x(1);
    x.cfg(x.ac,"vtp mode server\nvtp domain SCHOOL\nvlan 32\nname group32\ninterface Fa0/2\nswitchport mode trunk");
    x.cfg(x.bc,"vtp mode client\nvtp domain OTHER\ninterface Fa0/2\nswitchport mode trunk");
    x.advance(5*SEC);EXPECT(!x.b.vlans.count(32));
    x.cfg(x.bc,"vtp domain SCHOOL");
    EXPECT(!x.bc.execute("vlan 20").empty());
    for(int id=101;id<310;++id)x.a.vlanCreate(id);
    x.advance(3*SEC);
    EXPECT(x.counters[l2::vtp]>4);EXPECT(x.b.vlans.size()==x.a.vlans.size());
    EXPECT(x.b.vlans[32].name=="group32");EXPECT(x.b.vtpRevision==x.a.vtpRevision);
    EXPECT(x.ping());
    auto old=SwitchL2::macKey(32,x.left.nic().mac);
    x.b.macTable[old]={x.b.ports[1].get(),x.e.now()};
    x.cfg(x.ac,"no vlan 32");x.advance(2*SEC);EXPECT(!x.b.vlans.count(32));
    EXPECT(!x.b.macTable.count(old)&&x.b.macTable.count(SwitchL2::macKey(1,x.left.nic().mac)));
    x.roundtrip(x.bc);
    x.cfg(x.bc,"vtp mode transparent\nvlan 333");
    x.cfg(x.ac,"vlan 444");x.advance(2*SEC);EXPECT(!x.b.vlans.count(444));EXPECT(x.b.vlans.count(333));
}
static void controlTimers(){
    Lab x(1);
    auto a=x.a.ports[1].get(),b=x.b.ports[1].get();
    x.cfg(x.ac,"interface Fa0/2\nswitchport mode dynamic desirable");
    x.cfg(x.bc,"interface Fa0/2\nswitchport mode dynamic auto");
    x.advance(4*SEC);auto exchanges=x.counters[l2::dtp];EXPECT(exchanges>1);
    EXPECT(x.b.portCfg[b].mode==SwitchL2::PortMode::Trunk);
    x.advance(22*SEC);EXPECT(x.counters[l2::dtp]==exchanges);
    x.advance(7*SEC);EXPECT(x.counters[l2::dtp]>=exchanges+2);
    // Keep carrier while suppressing all further DTP from one end.
    x.cfg(x.ac,"interface Fa0/2\nswitchport mode trunk\nswitchport nonegotiate");
    x.advance(296*SEC);EXPECT(x.b.portCfg[b].mode==SwitchL2::PortMode::Trunk);
    x.advance(4*SEC);EXPECT(x.b.portCfg[b].mode==SwitchL2::PortMode::Access);
    EXPECT(x.a.portCfg[a].mode==SwitchL2::PortMode::Trunk);
    Lab y(1);
    y.cfg(y.ac,"vtp mode server\nvtp domain UNI\nvlan 128\ninterface Fa0/2\nswitchport mode trunk");
    y.cfg(y.bc,"vtp mode client\nvtp domain UNI\ninterface Fa0/2\nswitchport mode trunk");
    y.advance(12*SEC);
    auto target=y.b.ports[1].get();
    EXPECT(y.b.vlans.count(128));
    auto announcements=y.counters[l2::vtp];
    y.advance(278*SEC);EXPECT(y.counters[l2::vtp]==announcements);
    y.advance(15*SEC);EXPECT(y.counters[l2::vtp]==announcements+2);
    // Lost database followed by a newer periodic summary, then a missing
    // subset. A request over the existing trunk must repair both states.
    auto summary=[&](uint8_t parts){
        l2::Vtp m;m.domain="UNI";m.revision=y.a.vtpRevision;
        auto raw=m.header(1,parts);
        y.b.receiveVtp(target,{l2::vtp,raw.data(),raw.size()});
    };
    --y.b.vtpRevision;y.b.vlans.erase(128);summary(0);
    EXPECT(y.b.members[target].vtpRetry>y.e.now());
    y.advance(50*MS);EXPECT(y.b.vlans.count(128)&&!y.b.members[target].vtpRetry);
    --y.b.vtpRevision;y.b.vlans.erase(128);summary(2);
    y.advance(4*SEC);EXPECT(!y.b.vlans.count(128));
    y.advance(3*SEC);EXPECT(y.b.vlans.count(128)&&y.b.pendingVtp.empty());
    l2::Vtp db;db.domain="UNI";
    auto request=db.request(173);auto decoded=l2::Vtp::decode({l2::vtp,request.data(),request.size()});
    EXPECT(request.size()==38&&decoded&&decoded->code==3&&decoded->startValue==173);
    request[2]=1;EXPECT(!l2::Vtp::decode({l2::vtp,request.data(),request.size()}));
}
static void lacpTimers(){
    Lab x(1);
    auto a=x.a.ports[1].get(),b=x.b.ports[1].get();
    x.cfg(x.ac,"interface Fa0/2\nchannel-group 1 mode active\nlacp rate fast");
    x.cfg(x.bc,"interface Fa0/2\nchannel-group 4 mode passive");
    x.advance(2*SEC);EXPECT(!x.a.selected(a)&&!x.b.selected(b));
    x.advance(3*SEC);
    auto& local=x.a.members[a];auto& remote=x.b.members[b];
    EXPECT(local.synced&&local.collecting&&local.distributing&&x.ping());
    EXPECT(x.a.actorOn(a).flags==0x3f&&x.b.actorOn(b).flags==0x3c);
    auto id=x.a.actorOn(a);auto tx=local.tx,rx=local.rx;
    x.advance(10*SEC);
    EXPECT(local.tx==tx&&local.rx==rx+10); // partner honors A's request
    EXPECT(remote.tx==local.rx&&remote.rx==local.tx);
    EXPECT(x.ac.execute("do show lacp internal").find("fast")!=std::string::npos);
    EXPECT(x.ac.execute("do show lacp counters").find("Fa0/2")!=std::string::npos);
    x.roundtrip(x.ac);
    x.cfg(x.bc,"no channel-group 4");
    auto remaining=local.expires-x.e.now();
    EXPECT(remaining<=3*SEC&&remaining>0);
    x.advance(remaining-1);EXPECT(x.a.selected(a));
    x.advance(1);EXPECT(!x.a.selected(a)&&local.expired&&local.timeouts==1);
    EXPECT((x.a.actorOn(a).flags&0xf8)==0x80);
    x.advance(3*SEC);EXPECT(!local.expired&&!local.peer.present());
    EXPECT((x.a.actorOn(a).flags&0xf8)==0x40);
    x.cfg(x.bc,"channel-group 4 mode active");
    x.advance(5*SEC);EXPECT(x.a.selected(a)&&x.ping());
    // An actor echoing the wrong key or port priority must not distribute.
    auto bad=id;bad.key=7;
    auto inject=[&](l2::Endpoint back){
        auto f=l2::Exchange{x.b.actorOn(b),back}.encode(b->mac,true);
        x.a.receiveChannel(a,l2::parse(*EthHdr::parse(f),f));
    };
    inject(bad);EXPECT(!local.distributing&&!x.a.selected(a));
    bad=id;bad.portPriority=100;inject(bad);EXPECT(!local.synced);
    x.advance(4*SEC);EXPECT(x.ping());
    x.cfg(x.ac,"int Fa0/2\nno lacp rate");
    x.advance(4*SEC);EXPECT(!x.a.portCfg.at(a).lacpFast);
    EXPECT(local.expires-x.e.now()>80*SEC);
}
static void lacpMinimum(){
    Lab x(3);
    x.cfg(x.ac,"lacp system-priority 100\ninterface range Fa0/2-4\nchannel-group 10 mode active\n"
               "lacp rate fast\ninterface Fa0/4\nlacp port-priority 10\ninterface port-channel 10\n"
               "port-channel min-links 2\nlacp max-bundle 2");
    x.cfg(x.bc,"interface range Fa0/2-4\nchannel-group 20 mode passive\ninterface port-channel 20\n"
               "port-channel min-links 2\nlacp max-bundle 2");
    x.advance(6*SEC);
    auto has=[&](SwitchL2& s,int i){return s.selected(s.ports[i].get());};
    auto p=x.a.ports[1].get(),q=x.a.ports[2].get(),r=x.a.ports[3].get();
    EXPECT(x.a.systemPriority==100&&x.b.members[x.b.ports[3].get()].peer.systemPriority==100);
    EXPECT(has(x.a,1)&&!has(x.a,2)&&has(x.a,3));
    EXPECT(has(x.b,1)&&!has(x.b,2)&&has(x.b,3));
    EXPECT(x.a.members[q].standby&&x.ac.execute("do show etherchannel summary").find("Fa0/3(H)")!=std::string::npos);
    EXPECT(x.a.aggregateRate(p)==200'000'000&&x.a.portCost(p)==12);
    EXPECT(x.ping());
    EXPECT(!x.ac.execute("port-channel min-links 3").empty());
    EXPECT(!x.ac.execute("lacp max-bundle 1").empty());
    EXPECT(!x.ac.execute("lacp rate longer").empty());
    EXPECT(!x.ac.execute("lacp port-priority 0").empty());
    x.roundtrip(x.ac);x.roundtrip(x.bc);
    x.cfg(x.ac,"interface Fa0/2\nshutdown");x.b.linksChanged();x.advance(4*SEC);
    EXPECT(!has(x.a,1)&&has(x.a,2)&&has(x.a,3)&&x.ping());
    x.cfg(x.ac,"interface Fa0/3\nshutdown");x.b.linksChanged();x.advance(2*SEC);
    EXPECT(!x.a.macTable.count(SwitchL2::macKey(1,x.right.nic().mac)));
    EXPECT(x.a.macTable.count(SwitchL2::macKey(1,x.left.nic().mac)));
    EXPECT(!has(x.a,3)&&x.a.memberStatus(r)=="MinLinks"&&!x.ping());
    x.cfg(x.ac,"interface port-channel 10\nno port-channel min-links");
    x.cfg(x.bc,"interface port-channel 20\nno port-channel min-links");
    x.advance(4*SEC);
    EXPECT(has(x.a,3)&&x.a.portCost(r)==19&&x.ping());
    x.cfg(x.ac,"interface range Fa0/2-3\nno shutdown");x.b.linksChanged();x.advance(6*SEC);
    EXPECT(has(x.a,1)&&!has(x.a,2)&&has(x.a,3)&&x.ping());
    x.cfg(x.ac,"interface port-channel 10\nno lacp max-bundle");
    x.cfg(x.bc,"interface port-channel 20\nno lacp max-bundle");
    x.advance(4*SEC);EXPECT(has(x.a,2)&&x.a.portCost(q)==9&&x.ping());
    x.cfg(x.ac,"no channel-group 10");EXPECT(!x.a.hasBundles&&x.a.maximumLinks.empty()&&x.a.minimumLinks.empty());
}
static void rate(){
    Lab x(1);
    x.cfg(x.ac,"int Fa0/1\nstorm-control broadcast level pps 3");
    x.advance(4*SEC);
    auto frame=makeFrame(Mac::broadcast(),x.left.nic().mac,0x88b5,{0,1,2});
    for(int i=0;i<6;++i)x.left.sendFrame(x.e,x.left.nic(),frame);
    x.advance(10*MS);EXPECT(x.broadcasts[x.cables[1].get()]==3);EXPECT(x.a.members[x.a.ports[0].get()].drops==3);
    x.advance(SEC);x.left.sendFrame(x.e,x.left.nic(),frame);x.advance(10*MS);
    EXPECT(x.broadcasts[x.cables[1].get()]==4);
    x.cfg(x.ac,"no storm-control broadcast");
    for(int i=0;i<5;++i)x.left.sendFrame(x.e,x.left.nic(),frame);
    x.advance(10*MS);EXPECT(x.broadcasts[x.cables[1].get()]==9);
}
static void codec(){
    Mac id{{2,0,0,0,0,11}};
    for(bool ieee:{false,true}){
        auto packet=l2::Exchange{{id,42,18,7},{id,1,2,6}}.encode(id,ieee);
        auto h=EthHdr::parse(packet);EXPECT(h);
        auto message=l2::Exchange::decode(l2::parse(*h,packet));
        EXPECT(message && message->actor.system==id&&message->actor.key==42&&message->partner.port==2);
        EXPECT(packet.size()==(ieee?124:68));
        for(size_t size=packet.size();size>0;--size){
            packet.bytes.resize(size-1);
            if(auto header=EthHdr::parse(packet)){
                auto view=l2::parse(*header,packet);auto msg=l2::Exchange::decode(view);
                if(size<=74)EXPECT(!msg);
            }
        }
    }
    l2::Vtp advertisement;advertisement.domain="CAMPUS";advertisement.revision=7;
    advertisement.vlans={{1,"default"},{20,"Training"}};
    auto packets=advertisement.encode();EXPECT(packets.size()==2);
    auto part=packets.back();auto msg=l2::Vtp::decode({l2::vtp,part.data(),part.size()});
    EXPECT(msg&&msg->vlans==advertisement.vlans);
    part[40]=0;EXPECT(!l2::Vtp::decode({l2::vtp,part.data(),part.size()}));
}
static void secureAddresses(){
    Lab x(1);
    auto cli=[&](std::string value){return x.ac.execute("switchport port-security "+value);};
    x.cfg(x.ac,"interface Fa0/1\nswitchport port-security\nswitchport port-security violation protect");
    const auto addr=x.left.nic().mac.str();
    const std::string direct="mac-address "+addr;
    EXPECT(cli(direct).empty());
    EXPECT(cli(direct).empty()); // idempotent
    EXPECT(x.ac.running().find("switchport port-security "+direct+"\n")!=std::string::npos);
    EXPECT(!cli("mac-address 0200.0102.0304").empty()); // limit reached
    EXPECT(!cli("mac-address 00:00:00:00:00:00").empty());
    EXPECT(!cli("mac-address 01:00:00:00:00:01").empty());
    EXPECT(!cli("mac-address 02:00:00:00:00:02x").empty());
    x.advance(4*SEC);
    EXPECT(x.ping());
    EXPECT(cli("maximum 2").empty());
    EXPECT(cli("mac-address 0200.0102.0304").empty());
    EXPECT(!cli("maximum 1").empty());
    EXPECT(cli("mac-address sticky").empty());
    x.roundtrip(x.ac);
    EXPECT(x.ac.execute("no switchport port-security mac-address 02:00:01:02:03:04").empty());
    EXPECT(x.ac.running().find("02:00:01:02:03:04")==std::string::npos);
    EXPECT(cli("maximum 1").empty());
    EXPECT(x.ac.running().find("sticky "+addr)==std::string::npos);
    x.roundtrip(x.ac);
}
int main(){
    learnedOnLogicalPorts();
    cpuAgeLimit();
    learningBoundaries();
    secureAddresses();
    codec();bundle("active","passive",true);bundle("active","active",true);bundle("passive","passive",false);
    bundle("on","on",true);bundle("desirable","auto",true);bundle("auto","auto",false);
    bundle("active","desirable",false);
    trunk("dynamic auto","dynamic desirable",true);trunk("dynamic auto","dynamic auto",false);
    trunk("trunk","dynamic auto",true);
    rate();vtp();controlTimers();lacpTimers();lacpMinimum();
    std::cout<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;
}

