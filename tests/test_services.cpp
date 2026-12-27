#include "Cli.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
struct Topology {
    Engine engine;
    Host a,server{Node::Kind::Server};Router r;
    std::unique_ptr<Link> l1,l2;
    Topology(){
        a.eng=server.eng=r.eng=&engine;
        r.addIface("Gi0/0");r.addIface("Gi0/1");
        a.hostname="PC1";r.hostname="R2";server.hostname="Server";
        a.nic().mac=Mac{{2,1,1,1,1,1}};server.nic().mac=Mac{{2,1,1,1,1,4}};
        r.ports[0]->mac=Mac{{2,1,1,1,1,2}};r.ports[1]->mac=Mac{{2,1,1,1,1,3}};
        a.ip=Ipv4::bytes(10,0,0,2);server.ip=Ipv4::bytes(10,0,1,2);
        a.gateway=Ipv4::bytes(10,0,0,1);server.gateway=Ipv4::bytes(10,0,1,1);
        r.setIp(0,a.gateway,24);r.setIp(1,server.gateway,24);
        l1=connect(&a.nic(),r.ports[0].get());l2=connect(r.ports[1].get(),&server.nic());
        a.wireStacks();server.wireStacks();r.wireServices();
    }
    void run(Ns time=SEC){EXPECT(engine.runUntil(engine.now()+time,50000));}
};
int main(){
    for(int64_t t:{-34567891234LL,-234567LL,0LL,1LL,1234567LL,1000000000LL,15153152345123LL})
        EXPECT(NetworkClock::read(NetworkClock::stamp(t))==t);
    {
        Topology t;
        t.server.services.configureTime(2,{});
        t.a.services.clock.correction=-1500000000;
        hostCommand(t.a,"ntp 10.0.1.2");t.run();
        EXPECT(t.a.services.clock.stratum==3);EXPECT(t.a.services.clock.delay>0);
        EXPECT(std::abs(t.a.services.clock.correction)<int64_t(MS));
        auto sample=t.a.services.clock.sample;t.run(65*SEC);
        EXPECT(t.a.services.clock.sample>sample);
        t.server.services.configureTime(0,{});t.run(260*SEC);
        EXPECT(t.a.services.clock.stratum==16);
    }
    {
        Topology t;
        t.server.services.collect(true);
        hostCommand(t.a,"syslog 10.0.1.2 Привет из сети");t.run();
        EXPECT(t.server.services.messages.size()==1);
        if(t.server.services.messages.size()){
            auto item=t.server.services.messages.front();
            EXPECT(item.priority==133&&item.from==t.a.ip);
            EXPECT(item.message.find("Привет из сети")!=std::string::npos);
        }
        t.server.services.collect(false);hostCommand(t.a,"syslog 10.0.1.2 lost");t.run();
        EXPECT(t.server.services.messages.size()==1);
    }
    {
        Topology t;auto& client=t.a.services;auto& service=t.server.services;
        service.serveFiles(true,true);
        for(int size:{0,1,511,512,513,1024,1801,65536}){
            std::string name="test"+std::to_string(size)+".txt";std::string text(size,'A');
            for(size_t i=0;i<text.size();++i)text[i]=char(i&255);
            EXPECT(service.disk.write(name,text));hostCommand(t.a,"tftp 10.0.1.2 get "+name);
            t.run(4*SEC);EXPECT(client.disk.files.count(name));EXPECT(client.disk.files.at(name)==text);
            EXPECT(client.transferCount()==0&&service.transferCount()==0);
            std::string copy="sent"+name;
            EXPECT(client.disk.write(copy,text));
            hostCommand(t.a,"tftp 10.0.1.2 put "+copy);t.run(4*SEC);
            EXPECT(service.disk.files.count(copy)&&service.disk.files.at(copy)==text);
        }
        service.serveFiles(true,false);EXPECT(client.disk.write("locked.txt","content"));
        hostCommand(t.a,"tftp 10.0.1.2 put locked.txt");t.run();
        EXPECT(!service.disk.files.count("locked.txt"));EXPECT(!client.transferCount());
        hostCommand(t.a,"tftp 10.0.1.2 get missing.txt");t.run();EXPECT(!client.transferCount());
        EXPECT(!client.disk.write("../config.txt","Bad name"));EXPECT(!client.disk.write("x",std::string(65537,'Z')));
    }
    {
        Topology t;auto& server=t.server.services;
        server.serveFiles(true);server.disk.write("repeat.txt",std::string(1024,'x'));
        auto original=t.server.udp.output;int drops=1;
        t.server.udp.output=[&](Ipv4 a,Ipv4 b,const std::vector<uint8_t>& p){
            if(p.size()>12&&rd16(p.data()+8)==3&&drops){--drops;return;}
            original(a,b,p);
        };
        t.a.services.transfer(t.server.ip,"repeat.txt",false);
        t.run(200*MS);EXPECT(!t.a.services.disk.files.count("repeat.txt"));
        t.run(2*SEC);EXPECT(t.a.services.disk.files["repeat.txt"].size()==1024);
        t.run(4*SEC);EXPECT(!server.transferCount());
    }
    {
        Topology t;Cli cli;setupRouterCli(cli,t.r);
        t.server.services.serveFiles(true,true);t.server.services.collect(true);t.server.services.configureTime(2,{});
        cli.execute("en");cli.execute("conf t");
        EXPECT(cli.execute("ntp server 10.0.1.2").empty());
        EXPECT(cli.execute("logging host 10.0.1.2").empty());
        cli.execute("int gi0/0");cli.execute("shutdown");cli.execute("no sh");cli.execute("end");t.run();
        EXPECT(t.server.services.messages.size()==2);EXPECT(t.r.services.clock.stratum==3);
        cli.execute("copy running-config tftp 10.0.1.2 router.cfg");t.run();
        EXPECT(t.server.services.disk.files["router.cfg"]==cli.running());
    }
    std::cout<<checks<<" service checks, "<<failures<<" failed\n";return failures?1:0;
}
