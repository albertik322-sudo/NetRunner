#include "Host.h"
#include <iostream>

using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
struct Lab {
    Engine engine;
    Host a,b{Node::Kind::Server};
    std::unique_ptr<Link> cable;
    Lab(){
        a.eng=b.eng=&engine;
        a.ip=Ipv4::bytes(10,82,3,111);b.ip=Ipv4::bytes(10,82,3,5);
        a.nic().mac=Mac{{2,1,2,3,1,1}};b.nic().mac=Mac{{2,1,2,3,2,2}};
        cable=connect(&a.nic(),&b.nic());
        a.wireStacks();b.wireStacks();
    }
    void run(Ns d){EXPECT(engine.runUntil(engine.now()+d,250000));}
    void lease(){
        a.ip=Ipv4();
        b.dhcpServerOn=true;
        auto& server=b.dhcpServer;
        server.leaseTime=8*SEC;server.serverIp=b.ip;
        server.poolStart=Ipv4::bytes(10,82,3,40);
        server.poolEnd=Ipv4::bytes(10,82,3,55);
        server.mask=Ipv4(0xffffff00);server.prefixLen=24;server.dns=b.ip;
        a.dhcpStart();run(100*MS);
        EXPECT(a.dhcpClient.state==DhcpClient::State::Bound);
        EXPECT(a.ip==server.poolStart);
    }
};
static void idleAndDhcp(){
    {
        Lab l;l.a.ip={};l.a.dhcpStart();l.run(31*SEC);
        EXPECT(!l.a.ip.v&&l.a.dhcpClient.attempts==8);
        auto& pool=l.b.dhcpServer;pool.serverIp=l.b.ip;pool.poolStart=Ipv4::bytes(10,82,3,121);
        pool.poolEnd=Ipv4::bytes(10,82,3,124);pool.mask=Ipv4(maskBits(24));pool.prefixLen=24;
        l.b.dhcpServerOn=true;l.run(4*SEC);EXPECT(l.a.ip==pool.poolStart);
    }
    {
        Engine e;
        std::vector<std::unique_ptr<Host>> machines;
        for(int i=0;i<1200;++i){
            auto& host=machines.emplace_back(std::make_unique<Host>());
            host->eng=&e;host->wireStacks();
        }
        EXPECT(!e.pending());EXPECT(e.runUntil(10*3600*SEC,1));EXPECT(e.steps()==0);
    }
    {
        Lab l;l.lease();auto old=l.a.dhcpClient.leaseExpiry;
        auto expected=l.a.ip;l.run(4*SEC);
        EXPECT(l.a.dhcpClient.state==DhcpClient::State::Bound);
        EXPECT(l.a.ip==expected);EXPECT(l.a.dhcpClient.leaseExpiry>old);
        EXPECT(l.a.dnsServerAddr==l.b.ip);
        l.b.dhcpServerOn=false;
        l.run(4*SEC);EXPECT(l.a.dhcpClient.state==DhcpClient::State::Renewing);
        l.run(3*SEC);EXPECT(l.a.dhcpClient.state==DhcpClient::State::Rebinding);
        EXPECT(l.a.ip==expected);
        l.run(SEC);EXPECT(l.a.ip.isZero()&&l.a.dnsServerAddr.isZero());
        EXPECT(l.a.dhcpClient.state==DhcpClient::State::Selecting);
        l.b.dhcpServerOn=true;l.run(6*SEC);
        EXPECT(l.a.ip==expected&&l.a.dhcpClient.state==DhcpClient::State::Bound);
    }
    {
        Lab l;l.lease();l.b.dhcpServerOn=false;
        l.run(6500*MS);
        EXPECT(l.a.dhcpClient.state==DhcpClient::State::Renewing);
        l.b.dhcpServerOn=true;l.run(600*MS);
        EXPECT(l.a.dhcpClient.state==DhcpClient::State::Bound);
        EXPECT(l.a.dhcpClient.leaseExpiry>l.engine.now()+7*SEC);
    }
}
static void largeHttp(){
    Lab l;
    l.a.nic().speed=l.b.nic().speed=256000;
    auto& page=l.b.httpServer.pages["/large"];
    for(int i=0;i<32000;++i)page+=char('a'+i%23);
    l.b.httpServerOn=true;
    int success=0,called=0;
    HttpClient::get(l.a.tcp,&l.engine,l.a.ip,l.b.ip,"office.test","/large",[&](bool ok,const std::string& response){
        ++called;
        auto pos=response.find("\r\n\r\n");
        if(ok&&pos!=std::string::npos&&response.substr(pos+4)==page)++success;
    });
    l.run(9*SEC);EXPECT(success==1&&called==1);
    l.run(120*SEC);
    EXPECT(l.a.tcp.conns.empty());EXPECT(l.b.tcp.conns.empty());
    EXPECT(l.b.httpServer.conns.empty());EXPECT(!l.engine.pending());
}
static void webSessions(){
    Lab l;l.b.httpServerOn=true;
    int received=0;
    for(int i=0;i<180;++i){
        HttpClient::get(l.a.tcp,&l.engine,l.a.ip,l.b.ip,"office.test","/",[&](bool ok,const std::string& response){
            if(ok&&response.find("200 OK")!=std::string::npos)++received;
        });
        l.run(400*MS);
    }
    EXPECT(received==180);EXPECT(l.a.tcp.callbacks.empty());
    EXPECT(l.a.tcp.conns.size()<18);
    EXPECT(l.b.tcp.conns.size()<170);
    l.run(90*SEC);
    EXPECT(l.a.tcp.conns.empty());EXPECT(l.b.tcp.conns.empty());
    EXPECT(!l.engine.pending());
    l.b.httpServerOn=false;l.b.tcp.unlisten(80);
    int refused=0;
    HttpClient::get(l.a.tcp,&l.engine,l.a.ip,l.b.ip,"office.test","/",[&](bool ok,const std::string&){refused+=!ok;});
    l.run(10*SEC);EXPECT(refused==1);EXPECT(l.a.tcp.conns.empty());
}
static void closeInFlight(){
    Lab l;
    l.b.tcp.cfg.rxWindow=4096;
    EXPECT(l.b.tcp.listen(4455));
    auto source=l.a.tcp.connect(l.a.ip,l.b.ip,4455);
    l.run(10*MS);
    auto dest=l.b.tcp.accept(4455);EXPECT(dest);if(!dest)return;
    std::vector<uint8_t> data(196608);
    for(size_t i=0;i<data.size();++i)data[i]=uint8_t(i*17);
    EXPECT(l.a.tcp.send(source,data.data(),data.size()));
    l.a.tcp.closeConn(source);
    EXPECT(!l.a.tcp.send(source,data.data(),10));
    l.run(2*SEC);
    EXPECT(l.b.tcp.conns.at(*dest).recvBuf.size()==4096);
    std::vector<uint8_t> result;
    bool closed=false;
    for(int i=0;i<300&&!closed;++i){
        auto part=l.b.tcp.recv(*dest,1024);
        result.insert(result.end(),part.begin(),part.end());
        if(result.size()==data.size()&&l.b.tcp.conns.at(*dest).state==TcpState::CloseWait)closed=true;
        l.run(5*MS);
    }
    EXPECT(data==result);EXPECT(closed);
    l.b.tcp.closeConn(*dest);l.run(90*SEC);
    EXPECT(l.a.tcp.conns.empty());EXPECT(l.b.tcp.conns.empty());EXPECT(!l.engine.pending());
}
int main(){
    idleAndDhcp();largeHttp();webSessions();closeInFlight();
    {
        Lab l;l.b.httpServerOn=true;
        int replies=0;
        HttpClient::get(l.a.tcp,&l.engine,l.a.ip,l.b.ip,"office.test","/",[&](bool ok,const auto&){replies+=ok;});
        l.run(5*MS);EXPECT(replies==1);EXPECT(l.a.tcp.callbacks.empty());
        auto other=l.a.tcp.connect(l.a.ip,l.b.ip,80);
        l.run(100*MS);EXPECT(l.b.httpServer.conns.size()>=1);
        l.run(12*SEC);EXPECT(!l.a.tcp.conns.count(other));EXPECT(l.b.httpServer.conns.size()<=1);
        l.run(60*SEC);EXPECT(l.b.httpServer.conns.empty());
        l.a.tcp.nextEphemeral=65535;EXPECT(l.a.tcp.nextEphemeralPort()==65535);EXPECT(l.a.tcp.nextEphemeralPort()==49152);
    }
    {
        Lab l;l.cable->signal=false;
        int replies=0;
        HttpClient::get(l.a.tcp,&l.engine,l.a.ip,l.b.ip,"office.test","/",[&](bool ok,const auto&){replies+=!ok;});
        l.run(13*SEC);EXPECT(replies==1);EXPECT(l.a.tcp.conns.empty());EXPECT(l.a.tcp.callbacks.empty());
        EXPECT(l.engine.steps()<40);
    }
    {
        Lab l;
        for(int i=0;i<150;++i){l.a.ping(l.b.ip,1);l.a.traceroute(l.b.ip);l.run(10*MS);}
        l.run(5*SEC);
        EXPECT(l.a.traces.size()<49);
        EXPECT(l.a.pings.size()==150);
        l.a.ping(l.b.ip,1);l.run(4*SEC);EXPECT(l.a.pings.size()<=65);
        EXPECT(l.a.pings.rbegin()->second.received==1);
        EXPECT(!l.engine.pending());
    }
    std::cout<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
