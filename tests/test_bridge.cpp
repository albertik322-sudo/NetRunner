// Ethernet and common tree integration on deterministic virtual links.
#include "SwitchL2.h"
#include <iostream>

using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<30)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
struct Endpoint final:Node{
    std::vector<Frame> packets;
    Endpoint(uint8_t n):Node(Kind::Pc){addPort("eth0")->mac=Mac{{2,0,0,0,2,n}};}
    Port* nic(){return ports.front().get();}
    void onFrame(Port&,const Frame& f)override{if(EthHdr::parse(f)->dst.isBroadcast())packets.push_back(f);}
};
struct Topology {
    Engine e;
    SwitchL2 a,b,c;
    Endpoint x{1},y{2},z{3};
    std::vector<std::unique_ptr<Link>> cables;
    unsigned config=0,proposal=0,agreement=0,tcn=0,ack=0;
    Port* port(SwitchL2& s,size_t id){return s.ports.at(id).get();}
    Link* wire(Port* p,Port* q){
        auto l=connect(p,q);
        l->observe=[this](const FrameSight& s){
            auto f=s.frame;auto h=EthHdr::parse(*f);
            if(!h||h->dst!=stpMulticast())return;
            auto p=f->data()+17;
            if(p[3]==0x80){++tcn;return;}
            auto b=StpBpdu::parse(p,f->size()-17);
            if(!b){EXPECT(false);return;}
            if(b->tcAck)++ack;
            if(b->version==2){
                if(b->proposal)++proposal;
                if(b->agreement)++agreement;
                EXPECT(b->role!=0&&(!b->forward||b->learn)&&p[35]==0);
                EXPECT(!b->proposal||(!b->agreement&&b->role==3));
            }else ++config;
        };
        cables.emplace_back(std::move(l));return cables.back().get();
    }
    void advance(Ns span){
        EXPECT(e.runUntil(e.now()+span,50000));
    }
    Topology(bool rapid,bool triangle=true,bool mixed=false){
        unsigned n=1;
        for(auto s:{&a,&b,&c}){
            for(int i=1;i<=5;++i)s->addSwitchPort("Fa"+std::to_string(i))->mac=Mac{{2,0,0,0,1,uint8_t(n++)}};
            s->rapid=rapid&&(!mixed||s!=&b);
        }
        wire(port(a,0),port(b,0));wire(port(b,1),port(c,1));
        if(triangle)wire(port(a,2),port(c,2));
        wire(port(a,3),x.nic());wire(port(b,3),y.nic());wire(port(c,3),z.nic());
        for(auto s:{&a,&b,&c})s->boot(e);
    }
    void broadcast(){
        auto nb=y.packets.size(),nc=z.packets.size();
        x.sendFrame(e,*x.nic(),makeFrame(Mac::broadcast(),x.nic()->mac,0x88b5,{5,3}));advance(MS);
        if(y.packets.size()!=nb+1||z.packets.size()!=nc+1){
            std::cerr<<"broadcast "<<e.now()<<" rapid "<<a.rapid<<" got "<<y.packets.size()-nb<<", "<<z.packets.size()-nc<<"\n";
            for(auto sw:{&a,&b,&c})std::cerr<<sw->stpStr();
        }
        EXPECT(y.packets.size()==nb+1&&z.packets.size()==nc+1);
    }
    void linkState(Link* l,bool up){
        l->signal=up;l->flush();
        static_cast<SwitchL2*>(l->end[0]->owner)->linksChanged();
        static_cast<SwitchL2*>(l->end[1]->owner)->linksChanged();
    }
    void stable(unsigned count=1){
        unsigned blocked=0;
        for(auto sw:{&a,&b,&c}){
            EXPECT(sw->rootId==a.bridgeId());
            for(auto& [p,state]:sw->stpState){
                if(state==StpPortState::Blocking)++blocked;
                else if(sw->carrier(*p))EXPECT(state==StpPortState::Forwarding);
            }
        }
        EXPECT(blocked==count);
    }
};
static void rapid(){
    Topology t(true);t.advance(10*MS);
    EXPECT(t.proposal&&t.agreement);
    t.stable();t.broadcast();
    EXPECT(t.c.rootPort==t.port(t.c,2)&&t.c.stpState.at(t.port(t.c,1))==StpPortState::Blocking);
    t.linkState(t.cables.at(2).get(),false);
    EXPECT(t.c.rootPort==t.port(t.c,1)&&t.c.stpState.at(t.port(t.c,1))==StpPortState::Forwarding);
    EXPECT(t.c.rootPathCost==38);
    t.stable(0);t.broadcast();
    t.linkState(t.cables.at(2).get(),true);t.advance(10*MS);
    t.stable();t.broadcast();
    t.advance(12*SEC);t.stable();t.broadcast();
    EXPECT(t.c.stpStr().find("alternate")!=std::string::npos);
    EXPECT(t.c.stpStr().find("802.1w")!=std::string::npos);
    // Loss of BPDUs without an immediate carrier notification.
    t.cables.at(2)->signal=false;t.cables.at(2)->flush();
    t.advance(8*SEC);
    EXPECT(t.c.rootPort==t.port(t.c,1));t.broadcast();
}
static void indirect(){
    // A is the root. C prefers the two Gigabit hops to A to a direct
    // FastEthernet uplink. B loses its upstream carrier. C learns this
    // from B's *inferior* BPDU on a perfectly healthy Gigabit link.
    Topology t(true);
    for(int id:{0,1})for(auto p:t.cables[id]->end)p->speed=1'000'000'000;
    t.advance(35*SEC);t.stable();t.broadcast();
    EXPECT(t.c.rootPort==t.port(t.c,1)&&t.c.rootPathCost==8);
    auto alternate=t.port(t.c,2);
    EXPECT(t.c.stpState.at(alternate)==StpPortState::Blocking);
    for(int i=0;i<3;i++){
        auto count=t.c.topologyCount;
        t.linkState(t.cables.at(0).get(),false);
        t.advance(100*MS);
        EXPECT(t.c.rootPort==alternate&&t.c.rootPathCost==19);
        EXPECT(t.b.rootPort==t.port(t.b,1)&&t.b.rootPathCost==23);
        EXPECT(t.c.topologyCount>count);
        t.stable(0);t.broadcast();
        t.advance(3*SEC);
        t.linkState(t.cables.at(0).get(),true);t.advance(100*MS);
        EXPECT(t.c.rootPort==t.port(t.c,1)&&t.c.rootPathCost==8);
        t.stable();t.broadcast();t.advance(5*SEC);
    }
}
static void classic(){
    Topology t(false);t.advance(14*SEC);
    EXPECT(t.config>0&&!t.proposal&&!t.agreement);
    EXPECT(t.b.stpState.at(t.port(t.b,0))==StpPortState::Listening);
    t.advance(SEC);EXPECT(t.b.stpState.at(t.port(t.b,0))==StpPortState::Learning);
    t.advance(16*SEC);t.stable();t.broadcast();
    EXPECT(t.tcn>0&&t.ack>0);
    t.linkState(t.cables.at(2).get(),false);t.advance(3*SEC);
    EXPECT(t.c.rootPort==t.port(t.c,1)&&t.c.stpState.at(t.port(t.c,1))==StpPortState::Listening);
    t.advance(29*SEC);t.stable(0);t.broadcast();
    Topology mixed(true,false,true);mixed.advance(4*SEC);
    EXPECT(mixed.c.stpState.at(mixed.port(mixed.c,1))!=StpPortState::Forwarding);
    mixed.advance(30*SEC);mixed.stable(0);mixed.broadcast();
}
static void expiry(){
    Engine e;SwitchL2 s;s.rapid=true;
    SwitchL2 remote;
    auto p=s.addSwitchPort("Fa0");p->mac=Mac{{2,0,0,0,0,2}};
    auto q=remote.addSwitchPort("Fa0");q->mac=Mac{{2,0,0,0,0,1}};
    auto l=connect(p,q);remote.stpEnabled=false;
    s.boot(e);
    StpBpdu b;b.version=b.type=2;b.role=3;b.rootId=b.bridgeId=remote.bridgeId();b.portId=0x8001;b.proposal=true;
    std::vector<uint8_t> v;b.write(v);v.push_back(0);
    s.receiveTree(p,v.data(),v.size());
    EXPECT(s.rootPort==p);
    e.runUntil(5*SEC);EXPECT(s.rootPort==p);
    e.runUntil(6*SEC);EXPECT(!s.rootPort&&s.rootId==s.bridgeId());
    b.version=b.type=0;b.messageAge=18*256;b.proposal=false;b.write(v);
    s.receiveTree(p,v.data(),v.size());EXPECT(s.rootPort==p);
    e.runUntil(7*SEC);EXPECT(s.rootPort==p);
    e.runUntil(8*SEC);EXPECT(!s.rootPort);
    b.messageAge=b.maxAge;b.write(v);s.receiveTree(p,v.data(),v.size());EXPECT(!s.rootPort);
}
static void filtering(){
    Engine e;Endpoint a(1),b(2),c(3);SwitchL2 sw;sw.stpEnabled=false;sw.eng=&e;
    auto in=sw.addSwitchPort("access"),out=sw.addSwitchPort("trunk"),other=sw.addSwitchPort("guest");
    auto x=connect(a.nic(),in),y=connect(b.nic(),out),z=connect(c.nic(),other);
    sw.setAccess(in,27);sw.setTrunk(out);sw.setAccess(other,27);
    auto& secure=sw.portCfg[in];secure.secure=true;secure.violation="restrict";
    auto send=[&](Mac dst,Mac src,uint16_t tag){
        auto f=makeFrame(dst,src,ETH_VLAN,{uint8_t(tag>>8),uint8_t(tag),0x88,0xb5,1,2});
        a.sendFrame(e,*a.nic(),std::move(f));e.runIdle();
    };
    send(Mac::broadcast(),a.nic()->mac,44);
    EXPECT(secure.learned.empty()&&sw.macTable.empty()&&b.packets.empty());
    send(Mac::broadcast(),Mac::broadcast(),0);
    send(Mac::broadcast(),Mac::zero(),0);
    send(Mac{{1,0x80,0xc2,0,0,14}},a.nic()->mac,0);
    EXPECT(secure.learned.empty()&&sw.macTable.empty()&&b.packets.empty());
    send(Mac::broadcast(),a.nic()->mac,0xb000);
    EXPECT(b.packets.size()==1&&rd16(b.packets[0].data()+14)==0xb01b);
    EXPECT(c.packets.size()==1&&rd16(c.packets[0].data()+12)==0x88b5);
    EXPECT(secure.learned.size()==1&&sw.macTable.count(sw.macKey(27,a.nic()->mac)));
    send(Mac::broadcast(),b.nic()->mac,0);EXPECT(secure.violations==1&&b.packets.size()==1&&in->up);
    secure.violation="protect";send(Mac::broadcast(),b.nic()->mac,0);
    EXPECT(secure.violations==1&&b.packets.size()==1&&in->up);
    auto& moved=sw.portCfg[other];moved.secure=true;moved.violation="restrict";
    c.sendFrame(e,*c.nic(),makeFrame(Mac::broadcast(),a.nic()->mac,0x88b5,{1,2}));e.runIdle();
    EXPECT(moved.violations==1&&moved.learned.empty()&&b.packets.size()==1);
    secure.violation="shutdown";send(Mac::broadcast(),b.nic()->mac,0);
    EXPECT(!in->up&&secure.violations==2);
}
int main(){
    rapid();indirect();classic();expiry();filtering();
    std::cout<<"Bridge: "<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;
}
