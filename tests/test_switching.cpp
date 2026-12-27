#include "Cli.h"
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
    EXPECT(x.a.stpState.at(q)==StpPortState::Forwarding);
    EXPECT(x.ping());
    x.cfg(x.ac,"no shutdown");x.advance(3*SEC);
    EXPECT(x.a.logical(q)==p);EXPECT(x.ping());
    x.cfg(x.ac,"interface port-channel 1\nswitchport mode trunk\nswitchport trunk allowed vlan 1,20-30");
    EXPECT(x.a.portCfg.at(p).trunkAllowed.size()==12);EXPECT(x.a.portCfg.at(q).trunkAllowed.count(30)==1);
    x.roundtrip(x.ac);
    x.cfg(x.ac,"interface range Fa0/2-3\nno channel-group 1");
    EXPECT(!x.a.hasBundles);
    if(l!="on"){
        x.advance(5*SEC);EXPECT(!x.b.selected(x.b.ports[1].get()));
    }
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
    x.cfg(x.ac,"no vlan 32");x.advance(2*SEC);EXPECT(!x.b.vlans.count(32));
    x.roundtrip(x.bc);
    x.cfg(x.bc,"vtp mode transparent\nvlan 333");
    x.cfg(x.ac,"vlan 444");x.advance(2*SEC);EXPECT(!x.b.vlans.count(444));EXPECT(x.b.vlans.count(333));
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
int main(){
    codec();bundle("active","passive",true);bundle("active","active",true);bundle("passive","passive",false);
    bundle("on","on",true);bundle("desirable","auto",true);bundle("auto","auto",false);
    bundle("active","desirable",false);
    trunk("dynamic auto","dynamic desirable",true);trunk("dynamic auto","dynamic auto",false);
    trunk("trunk","dynamic auto",true);
    rate();vtp();
    std::cout<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;
}

