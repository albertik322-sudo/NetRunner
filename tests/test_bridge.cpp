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
static void tableChanges(){
    // Two parallel uplinks. Swap their costs without dropping carrier.
    // Both local edge MACs and the old path to the peer are fresh at t=0.
    Topology t(false,false);
    auto other=t.wire(t.port(t.a,2),t.port(t.b,2));
    Endpoint extra{4};auto edge=t.wire(t.port(t.a,4),extra.nic());
    for(auto sw:{&t.a,&t.b,&t.c}){
        sw->maxAgeS=6;sw->helloTimeS=1;sw->forwardDelayS=4;sw->agingTime=12*SEC;
        sw->treeCosts[t.port(*sw,0)][0]=10;
        sw->treeCosts[t.port(*sw,2)][0]=20;
        sw->linksChanged();
    }
    t.advance(21*SEC);
    auto send=[&](Endpoint& src){
        src.sendFrame(t.e,*src.nic(),makeFrame(Mac::broadcast(),src.nic()->mac,0x88b5,{5,3}));t.advance(MS);
    };
    auto a=t.a.macKey(1,t.x.nic()->mac),b=t.b.macKey(1,t.y.nic()->mac);
    auto z=t.a.macKey(1,extra.nic()->mac);
    send(t.x);send(t.y);
    EXPECT(t.b.rootPort==t.port(t.b,0)&&t.b.stpState.at(t.port(t.b,2))==StpPortState::Blocking);
    EXPECT(t.a.macTable.count(a)&&t.a.macTable.count(b)&&t.b.macTable.count(b));
    unsigned notification=0,ack=0;
    other->observe=[&](const FrameSight& s){
        if(EthHdr::parse(*s.frame)->dst!=stpMulticast())return;
        auto p=s.frame->data()+17;
        if(s.dir==1&&p[3]==0x80)++notification;
        if(s.dir==0&&p[3]==0&&(p[4]&0x81)==0x81)++ack;
    };
    t.b.treeCosts[t.port(t.b,2)][0]=1;t.b.recompute();t.b.announceTree();
    t.advance(1450*MS);
    EXPECT(t.b.rootPort==t.port(t.b,2)&&t.b.stpState.at(t.port(t.b,0))==StpPortState::Blocking);
    EXPECT(notification==1&&ack==1&&!t.b.tcnPending);
    EXPECT(t.a.changedUntil>t.e.now()&&t.b.changedUntil>t.e.now());
    EXPECT(t.a.macTable.count(a)&&t.a.macTable.count(b)&&t.b.macTable.count(b));
    // A blocked port still has carrier and its learned destination is known.
    // While fresh, unicast to it must not leak onto unrelated segments.
    EXPECT(t.b.macTable.count(a)&&t.b.macTable.at(a).port==t.port(t.b,0));
    unsigned stray=0,control=0;
    auto watch=t.cables[1]->observe;
    t.cables[1]->observe=[&,watch](const FrameSight& s){
        watch(s);
        auto h=EthHdr::parse(*s.frame);
        if(!h||s.dir||h->src!=t.y.nic()->mac)return;
        if(h->dst==t.x.nic()->mac)++stray;
        if(h->dst==t.z.nic()->mac)++control;
    };
    auto sendTo=[&](Endpoint& dst){
        t.y.sendFrame(t.e,*t.y.nic(),makeFrame(dst.nic()->mac,t.y.nic()->mac,0x88b5,{5,3}));t.advance(MS);
    };
    sendTo(t.x);sendTo(t.z);
    EXPECT(!stray&&control==1&&t.b.macTable.count(a));
    // The FDB lookup between two housekeeping ticks also uses Forward Delay.
    t.advance(2698*MS);sendTo(t.x);
    EXPECT(stray==1&&!t.b.macTable.count(a));
    extra.sendFrame(t.e,*extra.nic(),makeFrame(t.y.nic()->mac,extra.nic()->mac,0x88b5,{5,3}));t.advance(MS);
    EXPECT(!t.a.macTable.count(b));
    t.advance(1299*MS);
    EXPECT(!t.a.macTable.count(b));
    t.advance(1800*MS);send(t.x);send(extra);
    // Learning admits source addresses but cannot deliver known unicast yet.
    EXPECT(t.b.portState(t.port(t.b,2),1)==StpPortState::Learning);
    EXPECT(t.b.macTable.count(a)&&t.b.macTable.at(a).port==t.port(t.b,2));
    auto before=stray;sendTo(t.x);
    EXPECT(stray==before&&t.b.macTable.count(a));
    t.advance(2149*MS);
    EXPECT(notification==2&&ack==2);
    EXPECT(t.a.macTable.count(a)&&t.a.macTable.count(z));
    t.advance(11600*MS);
    EXPECT(t.a.changedUntil<=t.e.now()&&t.b.changedUntil<=t.e.now());
    send(t.x);send(t.y);send(extra);
    t.advance(5500*MS);
    EXPECT(t.b.macTable.count(a)&&t.b.macTable.count(b));
    EXPECT(t.a.macTable.count(b)&&t.a.macTable.at(b).port==t.port(t.a,2));
    edge->signal=false;edge->flush();t.a.linksChanged();
    EXPECT(!t.a.macTable.count(z)&&t.a.macTable.count(a)&&t.a.macTable.count(b));
}
static void lostBranch(bool callback){
    // A(root)---B---C. There is no alternate port to start forwarding.
    Topology t(false,false);t.advance(70*SEC);
    t.z.sendFrame(t.e,*t.z.nic(),makeFrame(Mac::broadcast(),t.z.nic()->mac,0x88b5,{5,3}));t.advance(MS);
    auto z=t.a.macKey(1,t.z.nic()->mac);
    EXPECT(t.b.rootPort==t.port(t.b,0)&&t.a.changedUntil<=t.e.now());
    EXPECT(t.a.macTable.count(z)&&t.b.macTable.count(z));
    unsigned notifications=0,acks=0;
    t.cables[0]->observe=[&](const FrameSight& s){
        if(EthHdr::parse(*s.frame)->dst!=stpMulticast())return;
        auto p=s.frame->data()+17;
        if(s.dir==1&&p[3]==0x80)++notifications;
        if(s.dir==0&&p[3]==0&&(p[4]&0x81)==0x81)++acks;
    };
    auto lost=t.cables[1].get();
    if(callback)t.linkState(lost,false);
    else{lost->signal=false;lost->flush();t.advance(SEC);}
    EXPECT(!t.b.macTable.count(z));
    t.advance(100*MS);
    EXPECT(notifications==1&&acks==1&&!t.b.tcnPending);
    EXPECT(t.a.changedUntil>t.e.now()&&t.b.changedUntil>t.e.now());
    // z was learned just after t=70 s. It survives the t=85 s sweep
    // and expires on the next one (Forward Delay 15 s, normal age 300 s).
    t.advance(85*SEC-t.e.now());EXPECT(t.a.macTable.count(z));
    t.advance(SEC);EXPECT(!t.a.macTable.count(z));
    EXPECT(notifications==1&&acks==1);
}
static void rootLoss(){
    Topology t(false,false);t.advance(70*SEC);
    auto old=t.b.topologyCount;
    t.linkState(t.cables[0].get(),false);t.advance(100*MS);
    EXPECT(t.b.rootId==t.b.bridgeId()&&!t.b.rootPort&&!t.b.tcnPending);
    EXPECT(t.b.topologyCount==old+1&&t.b.changedUntil>t.e.now());
    EXPECT(t.c.rootId==t.b.bridgeId()&&t.c.changedUntil>t.e.now());
}
static void lossControls(){
    Topology t(false);t.advance(70*SEC);
    auto old=t.a.topologyCount;
    t.x.nic()->up=false;t.a.linksChanged();t.advance(2*SEC);
    EXPECT(t.a.topologyCount==old&&t.a.changedUntil<=t.e.now());
    EXPECT(t.c.portState(t.port(t.c,1),1)==StpPortState::Blocking);
    old=t.c.topologyCount;t.linkState(t.cables[1].get(),false);t.advance(2*SEC);
    EXPECT(t.c.topologyCount==old);
    Topology r(true,false);r.advance(8*SEC);
    old=r.b.topologyCount;r.linkState(r.cables[1].get(),false);r.advance(SEC);
    EXPECT(r.b.topologyCount==old&&r.b.changedUntil<=r.e.now());
}
static void bundleLoss(bool primary){
    Topology t(false,false);
    auto other=t.wire(t.port(t.b,2),t.port(t.c,2));
    for(auto sw:{&t.b,&t.c})for(auto id:{1,2}){
        auto p=t.port(*sw,id);auto cfg=sw->portCfg.at(p);
        cfg.group=1;cfg.channelMode="on";sw->setPortConfig(p,cfg);
    }
    t.advance(70*SEC);
    auto old=t.b.topologyCount,peer=t.c.topologyCount;
    EXPECT(t.b.logical(t.port(t.b,2))==t.port(t.b,1));
    auto first=t.cables[1].get();
    if(!primary)std::swap(first,other);
    t.linkState(first,false);t.advance(3*SEC);
    auto survivor=t.port(t.b,primary?2:1);
    EXPECT(t.b.logical(survivor)==survivor);
    EXPECT(t.b.topologyCount==old&&t.c.topologyCount==peer&&t.a.changedUntil<=t.e.now());
    t.broadcast();
    t.linkState(other,false);t.advance(SEC);
    EXPECT(t.b.topologyCount==old+1&&t.a.changedUntil>t.e.now());
}
static void vlanLoss(){
    // Both VLANs traverse A-B. Only VLAN 10 extends over the failed B-C link.
    Topology t(false,false);
    for(auto sw:{&t.a,&t.b,&t.c}){
        sw->vlanCreate(10);sw->vlanCreate(20);
        sw->setTrunk(t.port(*sw,0));sw->setAccess(t.port(*sw,1),10);
        sw->setAccess(t.port(*sw,3),10);sw->setTreeMode(false,true);
    }
    t.advance(70*SEC);
    auto ten=t.a.instance(10),twenty=t.a.instance(20);
    EXPECT(ten&&twenty&&t.b.instance(10)&&t.b.instance(10)->rootPort==t.port(t.b,0));
    if(!ten||!twenty)return;
    auto old=ten->topologyCount,other=twenty->topologyCount;
    unsigned notifications=0,acks=0;
    t.cables[0]->observe=[&](const FrameSight& s){
        auto h=EthHdr::parse(*s.frame);if(!h||h->dst!=l2::pvst)return;
        auto v=l2::parsePvst(*h,*s.frame);if(!v||v->origin!=10)return;
        if(s.dir==1&&v->size==4&&v->bpdu[3]==0x80)++notifications;
        if(s.dir==0&&v->size>=5&&v->bpdu[3]==0&&(v->bpdu[4]&0x81)==0x81)++acks;
    };
    t.port(t.b,1)->up=false;t.b.linksChanged();t.advance(SEC);
    EXPECT(notifications==1&&acks==1);
    EXPECT(ten->topologyCount==old+1&&ten->changedUntil>t.e.now());
    EXPECT(twenty->topologyCount==other&&twenty->changedUntil<=t.e.now());
}
static void edgeChanges(){
    Topology t(true);t.advance(10*SEC);
    auto learn=[&](Endpoint& src){
        src.sendFrame(t.e,*src.nic(),makeFrame(Mac::broadcast(),src.nic()->mac,0x88b5,{5,3}));t.advance(MS);
    };
    learn(t.x);learn(t.y);learn(t.z);
    auto x=t.a.macKey(1,t.x.nic()->mac),y=t.b.macKey(1,t.y.nic()->mac),z=t.c.macKey(1,t.z.nic()->mac);
    EXPECT(t.a.macTable.count(x)&&t.a.macTable.count(z)&&t.c.macTable.count(x));
    t.linkState(t.cables.at(2).get(),false);
    t.advance(100*MS);
    EXPECT(t.a.macTable.count(x)&&t.b.macTable.count(y)&&t.c.macTable.count(z));
    EXPECT(!t.a.macTable.count(z)&&!t.c.macTable.count(x));
    learn(t.z);learn(t.x);
    EXPECT(t.a.macTable.count(z)&&t.a.macTable.at(z).port==t.port(t.a,0));
    EXPECT(t.c.macTable.count(x)&&t.c.macTable.at(x).port==t.port(t.c,1));
    auto tc=t.a.topologyCount;
    t.x.nic()->up=false;t.a.linksChanged();
    EXPECT(!t.a.macTable.count(x)&&t.a.macTable.count(z));
    EXPECT(tc==t.a.topologyCount);
}
static void tcnRetry(){
    Topology t(false,false);t.advance(66*SEC+250*MS);
    std::vector<Ns> messages;
    t.cables[0]->observe=[&](const FrameSight& s){
        if(s.dir==1&&s.frame->size()>=21&&EthHdr::parse(*s.frame)->dst==stpMulticast()&&s.frame->data()[20]==0x80)
            messages.push_back(s.time);
    };
    // Drop the first notification. A regular configuration BPDU can cross
    // the retry timer, but cannot acknowledge a change without TCA.
    t.a.stpEnabled=false;t.b.topologyChanged(t.b);t.advance(100*MS);
    t.a.stpEnabled=true;t.b.announceTree();t.advance(1600*MS);
    EXPECT(t.b.tcnPending&&messages.size()==1);
    t.advance(400*MS);
    EXPECT(!t.b.tcnPending&&messages.size()==2);
    EXPECT(messages.size()==2&&messages[1]-messages[0]==2*SEC);
    t.advance(4*SEC);EXPECT(messages.size()==2);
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
    lostBranch(true);lostBranch(false);rootLoss();lossControls();bundleLoss(true);bundleLoss(false);vlanLoss();
    rapid();indirect();classic();tableChanges();edgeChanges();tcnRetry();expiry();filtering();
    std::cout<<"Bridge: "<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;
}
