#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    EXPECT(b.example(-1));
    for(auto type:{"server","server","firewall","server","pc"})b.add(type,0,0);
    for(int id:{1,2,4,5}){
        int n=id>3?id-1:id;
        QString prefix="10.16."+QString::number(n)+".",port="Gi0/"+QString::number(n-1);
        EXPECT(b.configure(id,{{"op","host"},{"ip",prefix+"2"},{"prefix",24},{"gateway",prefix+"1"}}));
        EXPECT(b.configure(3,{{"op","port"},{"port",port},{"ip",prefix+"1"},{"prefix",24},{"up",true}}));
        EXPECT(b.connectPorts(id,"",3,port,"auto",7)>0);
        if(id!=5)EXPECT(b.configure(id,{{"op","services"},{"http",true},{"page","server "+QString::number(id)},{"dnsOn",true},{"zone","A portal.net "+prefix+"2"}}));
    }
    auto live=[&](){return b.firewallInfo(3);};
    auto ping=[&](int from,int to){EXPECT(b.probe(from,to));b.advance(7*SEC);return num(b.probeStatus(),"received")==1;};
    auto active=[&](){return num(live(),"total");};
    auto send=[&](int from,QString target,int server){
        b.browse(from,target);b.advance(10*SEC);
        return b.webPage(from).contains("server "+QString::number(server));
    };
    EXPECT(flag(live(),"enabled")&&live()["rules"].toList().size()==3);
    EXPECT(ping(1,2));EXPECT(!active()&&num(live(),"answers")==1);
    EXPECT(!ping(2,1));EXPECT(num(live(),"blocked")>=1);
    EXPECT(ping(1,4));EXPECT(!ping(4,1));EXPECT(!ping(5,1));
    EXPECT(send(1,"10.16.2.2",2));EXPECT(active()>0);
    EXPECT(!send(2,"10.16.1.2",1));
    auto rules=live()["rules"].toList();
    Map model{{"op","firewall"},{"zones",live()["zones"]},{"rules",rules},{"enabled",true}};
    Map trial{{"from",fw::WAN+0},{"to",fw::DMZ+0},{"source","10.16.2.2"},{"target","10.16.3.2"},{"port",80},{"proto",6}};
    EXPECT(!flag(b.firewallTest(3,trial),"allowed"));
    auto publish=trial;publish["action"]=int(fw::Inspect);publish["source"]="";
    rules.prepend(publish);model["rules"]=rules;
    EXPECT(b.configure(3,model));
    EXPECT(!active()&&!num(live(),"allowed"));
    EXPECT(flag(b.firewallTest(3,trial),"allowed")&&flag(b.firewallTest(3,trial),"tracked"));
    EXPECT(!active()&&!num(live(),"allowed"));
    trial["port"]=81;EXPECT(!flag(b.firewallTest(3,trial),"allowed"));
    trial["port"]=80;trial["target"]="10.16.3.9";EXPECT(!flag(b.firewallTest(3,trial),"allowed"));
    EXPECT(send(2,"10.16.3.2",4));EXPECT(!ping(2,4));
    EXPECT(num(live()["rules"].toList().value(0).toMap(),"hits")>3);
    auto path=QTemporaryDir();auto u=QUrl::fromLocalFile(path.filePath("screen.ntt"));
    EXPECT(b.save(u));EXPECT(b.open(u));EXPECT(!active());EXPECT(send(2,"10.16.3.2",4));
    auto invalid=[&](QString key,QVariant value){
        auto old=b.snapshot(),data=model,rule=publish;rule[key]=value;data["rules"]=List{rule};
        EXPECT(!b.configure(3,data));EXPECT(old==b.snapshot());
    };
    invalid("from",42);invalid("to",0);invalid("port",65536);invalid("port",-1);
    invalid("proto",1);invalid("action",4);invalid("target","bad address");invalid("source",true);
    invalid("source","2001:db8::1");
    auto data=model;data["zones"]=Map{{"abc",2}};EXPECT(!b.configure(3,data));
    publish["action"]=int(fw::Drop);rules.prepend(publish);model["rules"]=rules;
    EXPECT(b.configure(3,model));EXPECT(!send(2,"10.16.3.2",4));EXPECT(num(live(),"blocked")>0);
    EXPECT(!live()["events"].toList().isEmpty());
    EXPECT(b.configure(3,{{"op","firewall"},{"clear",true}}));EXPECT(live()["events"].toList().isEmpty());
    b.undo(false);EXPECT(send(2,"10.16.3.2",4));
    b.advance(10000*SEC);EXPECT(!active());
    b.execute(3,"show ip route");EXPECT(!b.output(3).isEmpty());

    fw::Screen screen;screen.defaults();
    fw::Flow flow;flow.key={6,{fw::LAN,"10.0.0.1",50201},{fw::WAN,"192.0.2.1",443}};
    auto hit=[&](uint8_t flags,uint32_t seq=0,uint32_t ack=0){
        flow.flags=flags;flow.seq=seq;flow.ack=ack;
        auto r=screen.decide(flow,0);screen.commit(r,0);return r.allow;
    };
    EXPECT(!hit(TCP_ACK));EXPECT(hit(TCP_SYN,123));
    flow.key=flow.key.reverse();
    EXPECT(!hit(TCP_SYN));EXPECT(!hit(TCP_SYN|TCP_ACK,42,123));EXPECT(hit(TCP_SYN|TCP_ACK,42,124));
    flow.key=flow.key.reverse();EXPECT(!hit(TCP_ACK,124,44));EXPECT(hit(TCP_ACK,124,43));
    EXPECT(screen.sessions.begin()->second.state==fw::Open);EXPECT(hit(TCP_RST|TCP_ACK));EXPECT(screen.sessions.empty());
    flow.key.proto=17;EXPECT(hit(0));flow.key=flow.key.reverse();EXPECT(hit(0));++flow.key.src.port;
    EXPECT(!hit(0));screen.expire(301*SEC);EXPECT(screen.sessions.empty());--flow.key.src.port;EXPECT(!hit(0));
    flow.key={1,{fw::LAN,"10.0.0.1"},{fw::WAN,"192.0.2.1"},17};flow.type=8;EXPECT(hit(0));
    flow.key=flow.key.reverse();EXPECT(!hit(0));flow.type=0;flow.key.query=18;EXPECT(!hit(0));
    flow.key.query=17;EXPECT(hit(0));EXPECT(!hit(0));
    // A LAN segment and a server range, independent IPv6 policy and timers.
    const Map range4{{"from",1},{"to",2},{"proto",6},{"port",79},{"portEnd",82},{"action",0},
                   {"source","10.16.1.0/25"},{"target","10.16.2.0/28"}};
    const Map range6{{"from",1},{"to",2},{"proto",17},{"port",1025},{"portEnd",2047},{"action",0},
                   {"source","2001:db8:14::/64"},{"target","2001:db8:22::/48"}};
    Map limits{{"limit",21},{"handshake",3},{"open",12},{"closing",4},{"exchange",36},{"udp",7},{"icmp",9}};
    Map policy{{"op","firewall"},{"zones",live()["zones"]},{"rules",List{range4,range6}},{"timers",limits},{"enabled",true}};
    EXPECT(b.configure(3,policy));EXPECT(send(1,"10.16.2.2",2));
    EXPECT(active()==0&&num(live(),"expired")>0);
    auto verify=[&](QString src,QString dst,int port,int proto=6){
        Map r{{"from",1},{"to",2},{"source",src},{"target",dst},{"port",port},{"proto",proto}};
        return flag(b.firewallTest(3,r),"allowed");
    };
    EXPECT(verify("10.16.1.127","10.16.2.15",79));
    EXPECT(!verify("10.16.1.128","10.16.2.15",79));
    EXPECT(!verify("10.16.1.1","10.16.2.16",80));
    EXPECT(verify("10.16.1.17","10.16.2.4",82));
    EXPECT(!verify("10.16.1.17","10.16.2.4",83));
    EXPECT(verify("2001:db8:14::a","2001:db8:22:ff::a",1025,17));
    EXPECT(!verify("2001:db8:14:1::a","2001:db8:22:ff::a",1025,17));
    EXPECT(!verify("2001:db8:14::a","2001:db8:21:ff::a",1025,17));
    EXPECT(verify("2001:db8:14::a","2001:db8:22:fff::a",2047,17));
    EXPECT(!verify("2001:db8:14::a","2001:db8:22:fff::a",2048,17));
    const auto doc=b.snapshot();EXPECT(b.load(doc));EXPECT(b.snapshot()==doc);
    EXPECT(num(live()["timers"].toMap(),"open")==12&&num(live()["timers"].toMap(),"exchange")==36);
    invalid("source","10.0.0.1/24");invalid("target","2001:db8::1/48");
    invalid("portEnd",48);invalid("portEnd",65536);invalid("portEnd","non");invalid("tftp",true);
    for(Map change:{Map{{"limit",0}},Map{{"limit",4097}},Map{{"open",0.5}},Map{{"udp",604801}},Map{{"exchange",-1}}}){
        auto bad=policy;bad["timers"]=change;
        EXPECT(!b.configure(3,bad)&&b.snapshot()==doc);
    }
    auto v4=range4;v4["source"]="0.0.0.0/0";v4["target"]="";
    auto v6=range6;v6["source"]="::/0";v6["target"]="";
    policy["rules"]=List{v4,v6};EXPECT(b.configure(3,policy));
    EXPECT(verify("10.0.0.2","192.0.2.4",80)&&!verify("2001:db8::2","2001:db8::a",80));
    EXPECT(!verify("10.0.0.2","192.0.2.4",1100,17)&&verify("2001:db8::2","2001:db8::a",1100,17));
    std::cout<<checks<<" firewall checks, "<<failures<<" failures\n";
    return failures?1:0;
}
