#include "Host.h"
#include "Snmp.h"
#include <iostream>

using namespace net;
using namespace net::snmp;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
int main(){
    Engine engine;
    Host a,b;
    a.eng=b.eng=&engine;
    a.ip=Ipv4::bytes(10,12,11,101);b.ip=Ipv4::bytes(10,12,11,111);
    a.nic().mac=Mac{{2,1,2,3,1,1}};b.nic().mac=Mac{{2,1,2,3,2,2}};
    auto cable=net::connect(&a.nic(),&b.nic());
    a.wireStacks();b.wireStacks();
    auto run=[&](Ns d=50*MS){EXPECT(engine.runUntil(engine.now()+d,250000));};
    Service manager(a,engine,a.udp,[&](Ipv4){return a.ip;});
    Service agent(b,engine,b.udp,[&](Ipv4){return b.ip;});
    AgentOptions opts;opts.enabled=true;opts.inform=true;opts.target=a.ip;
    AgentOptions receiver;receiver.receiver=true;
    manager.configure(receiver);agent.configure(opts);
    auto route=a.udp.output;int acks=0;
    a.udp.output=[&](Ipv4 src,Ipv4 dst,const Bytes& wire){
        if(rd16(wire.data())==162&&rd16(wire.data()+2)==161){
            auto reply=Message::read(wire.data()+8,wire.size()-8);
            EXPECT(reply&&reply->type==Response&&reply->fields.size()>=2);
            if(!acks++)return;
        }
        route(src,dst,wire);
    };
    run(1200*MS);
    EXPECT(acks==1&&agent.confirmed==0&&manager.notices.size()==1&&manager.notices.front().inform);
    run(2*SEC);
    EXPECT(agent.confirmed==1&&manager.notices.size()==1&&agent.sent==1&&agent.noticeRetries==1&&acks==2);
    receiver.receiver=false;manager.configure(receiver);
    b.addAdapter();agent.linksChanged(); // a link that can go down separately
    Host c;c.eng=&engine;auto other=net::connect(&c.nic(),&b.nic(1));agent.linksChanged();
    run(8*SEC);
    EXPECT(agent.expired==1&&agent.noticeRetries==3);
    receiver.receiver=true;manager.configure(receiver);other->signal=false;agent.linksChanged();run();
    EXPECT(agent.confirmed==2&&manager.notices.front().index==2&&manager.notices.front().kind==3);
    EXPECT(agent.filtered==0);
    run(SEC);
    auto read=[&](std::string suffix){return agent.snapshot().at(oid("1.3.6.1.2.1."+suffix));};
    // The coldStart originated at the agent. Force a fresh ARP in the
    // reverse direction so that its receive broadcast counter is exercised.
    a.arpCache.clear();
    EXPECT(manager.query(b.ip,"lab",oid("1.3.6.1.2.1.1.5.0"),Get));run();
    auto& p=b.nic();
    EXPECT(p.rxBroadcast>=1&&p.rxUnicast>=1&&p.rxUnicast+p.rxMulticast+p.rxBroadcast==p.rxFrames);
    EXPECT(p.txUnicast+p.txMulticast+p.txBroadcast==p.txFrames);
    p.txMulticast=uint64_t(UINT32_MAX)+17;
    EXPECT(read("31.1.1.1.4.1").number==16&&read("31.1.1.1.12.1").number==p.txMulticast);
    p.rxErrors=42;p.txDrops=18;p.retryDrops=3;
    EXPECT(read("2.2.1.14.1").number==42&&read("2.2.1.19.1").number==18);
    agent.mtuOf=[](int i){return i?1500U:940U;};EXPECT(read("2.2.1.4.1").number==940);
    EXPECT(manager.start(b.ip,"lab",1,1));run();
    auto prev=manager.chart.back();
    EXPECT(prev.errors==42&&prev.discards==18&&prev.retriesFailed==3&&prev.broadcastIn>0&&prev.mtu==940);
    p.clearCounters(engine.now());p.txBytes=1000000000;p.rxBytes=90000000;run(SEC);
    EXPECT(manager.chart.back().valid&&manager.chart.back().discontinuity>0);
    EXPECT(manager.chart.back().inBps==0&&manager.chart.back().outBps==0);
    manager.stop();
    auto before=agent.accepted;
    EXPECT(manager.walk(b.ip,"lab",oid("1.3.6.1.2.1.31.1.1.1"),3));run(SEC);
    EXPECT(manager.good&&!manager.pending&&!manager.walking&&agent.accepted>before+5);
    EXPECT(manager.results.size()==32);
    for(size_t i=1;i<manager.results.size();++i)EXPECT(manager.results[i].name>manager.results[i-1].name);
    EXPECT(manager.walk(b.ip,"lab",oid("2.4000"),16));run();EXPECT(manager.good&&manager.results.empty());
    Message q;q.type=Bulk;q.status=1;q.index=3;
    q.fields={{oid("1.3.6.1.2.1.1.1"),{}},{oid("1.3.6.1.2.1.2.2.1.1"),{}},{oid("1.3.6.1.2.1.2.2.1.8"),{}}};
    auto out=agent.response(q);
    EXPECT(out.fields.size()==7&&label(out.fields[0].name)=="sysDescr");
    EXPECT(label(out.fields[1].name)=="ifIndex.1"&&label(out.fields[2].name)=="ifOperStatus.1"&&label(out.fields[4].name)=="ifOperStatus.2");
    q.type=Get;q.status=q.index=0;q.fields.assign(128,{oid("1.3.6.1.2.1.1.1.0"),{}});
    out=agent.response(q);EXPECT(out.status==1&&!out.index&&out.fields.empty());
    q.type=Set;out=agent.response(q);EXPECT(out.status==1&&!out.index&&out.fields.empty());
    q.fields.resize(1);out=agent.response(q);EXPECT(out.status==17&&out.index==1);
    std::cout<<checks<<" management checks, "<<failures<<" failures\n";
    return failures?1:0;
}
