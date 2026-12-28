#include "Host.h"
#include <iostream>

using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
struct Lab {
    Engine engine;
    Host a,p{Node::Kind::Server},b{Node::Kind::Server};
    std::unique_ptr<Link> front,back;
    proxy::Profile server,client;
    Lab(){
        a.eng=p.eng=b.eng=&engine;
        p.addAdapter();
        a.ip=Ipv4::bytes(10,82,3,111);p.ip=Ipv4::bytes(10,82,3,5);
        p.adapter(1).ip=Ipv4::bytes(10,91,9,1);b.ip=Ipv4::bytes(10,91,9,21);
        a.nic().mac=Mac{{2,1,2,3,1,1}};p.nic().mac=Mac{{2,1,2,3,2,2}};
        p.nic(1).mac=Mac{{2,1,2,3,2,3}};b.nic().mac=Mac{{2,1,2,3,3,3}};
        front=connect(&a.nic(),&p.nic());back=connect(&p.nic(1),&b.nic());
        a.wireStacks();p.wireStacks();b.wireStacks();
        server.mode=proxy::Mode::Server;
        server.user=proxy::parseUser("31163ca1-f4be-4c57-ba42-45f093c1d69f").value();
        client=server;client.mode=proxy::Mode::Client;client.relay=p.ip;
        p.webProxy.apply(p.tcp,server);
        b.httpServerOn=true;b.httpServer.pages["/"]=std::string(32000,'Q');
    }
    void run(Ns d){EXPECT(engine.runUntil(engine.now()+d,250000));}
    void request(bool success, std::string text,uint16_t port=80,Ipv4 target={}){
        int count=0;
        a.webGet(target.v?target:b.ip,"site.local","/",[&](bool ok,const std::string& data){
            ++count;EXPECT(ok==success);EXPECT(data.find(text)!=std::string::npos);
        },port);
        run(11*SEC);EXPECT(count==1);
    }
};
static void encoding(){
    EXPECT(!proxy::parseUser("00000000-0000-0000-0000-000000000000"));
    EXPECT(!proxy::parseUser("31163ca1-f4be-4c57-ba42-45f093c1dg9f"));
    auto u=*proxy::parseUser("31163ca1-F4BE-4c57-ba42-45f093c1d69f");
    EXPECT(proxy::userString(u)=="31163ca1-f4be-4c57-ba42-45f093c1d69f");
    auto ip=Ipv4::bytes(192,168,24,80);
    auto bytes=proxy::request({u,ip,8080});
    EXPECT(bytes.size()==26&&bytes[1]==0x31&&bytes[16]==0x9f&&bytes[18]==1&&bytes[19]==0x1f&&bytes[20]==0x90&&bytes[21]==1&&bytes[22]==192);
    auto parsed=proxy::parse(bytes.data(),bytes.size());
    EXPECT(parsed&&parsed->user==u&&parsed->ip==ip&&parsed->port==8080);
    for(size_t n=0;n<bytes.size();++n)EXPECT(!proxy::parse(bytes.data(),n));
    for(auto offset:{0,17,18,21}){
        auto bad=bytes;bad[offset]=3;EXPECT(!proxy::parse(bad.data(),bad.size()));
    }
}
static void exchange(){
    Lab l;
    l.request(false,"Нет пути");
    l.a.webProxy.apply(l.a.tcp,l.client);
    l.a.nic().speed=512000;
    l.request(true,std::string(32000,'Q'));
    EXPECT(l.p.webProxy.completed==1&&l.p.webProxy.uploaded>0&&l.p.webProxy.downloaded>32000);
    EXPECT(l.p.webProxy.relays.empty());
    EXPECT(l.p.webProxy.status.find("10.91.9.1")!=std::string::npos);
    l.request(false,"Прокси",81);
    EXPECT(l.p.webProxy.rejected==1);
    l.p.httpServerOn=true;l.p.httpServer.pages["/"]="local";
    l.client.rules={{l.p.ip,32,proxy::Path::Direct},{l.b.ip,24,proxy::Path::Deny},{Ipv4(),0,proxy::Path::Via}};
    l.a.webProxy.apply(l.a.tcp,l.client);
    l.request(true,"local",80,l.p.ip);
    l.request(false,"блокирует");
    EXPECT(l.p.webProxy.completed==1);
    l.client.rules.clear();l.client.user[0]++;
    l.a.webProxy.apply(l.a.tcp,l.client);
    l.request(false,"UUID");
    EXPECT(l.p.webProxy.rejected==2&&l.p.webProxy.status.find("UUID")!=std::string::npos);
    l.client.user[0]--;l.a.webProxy.apply(l.a.tcp,l.client);
    l.server.rules={{Ipv4(),0,proxy::Path::Deny}};
    l.p.webProxy.apply(l.p.tcp,l.server);
    l.request(false,"Прокси");
    EXPECT(l.p.webProxy.rejected==1&&l.p.webProxy.status.find("запрещён")!=std::string::npos);
    l.p.webProxy.apply(l.p.tcp,{});
    l.request(false,"8443");
    l.run(180*SEC);EXPECT(l.a.tcp.conns.empty()&&l.p.tcp.conns.empty()&&l.b.tcp.conns.empty());
}
static void fragmented(){
    Lab l;
    auto id=l.a.tcp.connect(l.a.ip,l.p.ip,8443);l.run(10*MS);
    auto bytes=proxy::request({l.client.user,l.b.ip,80});
    for(auto b:bytes){EXPECT(l.a.tcp.send(id,&b,1));l.run(5*MS);}
    std::string req="GET / HTTP/1.1\r\nHost: site.local\r\nConnection: close\r\n\r\n";
    EXPECT(l.a.tcp.send(id,(const uint8_t*)req.data(),req.size()));
    l.run(SEC);
    auto reply=l.a.tcp.recv(id,65536);
    EXPECT(reply.size()>32000&&reply[0]==0&&reply[1]==0&&reply[2]=='H'&&reply.back()=='Q');
    EXPECT(l.p.webProxy.completed==1);
    l.a.tcp.closeConn(id);
    id=l.a.tcp.connect(l.a.ip,l.p.ip,8443);l.run(59*SEC);
    EXPECT(l.p.webProxy.relays.size()==1);l.run(2*SEC);
    EXPECT(l.p.webProxy.relays.empty()&&l.p.webProxy.rejected==1);
    l.run(180*SEC);EXPECT(l.a.tcp.conns.empty()&&l.p.tcp.conns.empty());
}
static void idleAndHalfClose(){
    for(bool goodbye:{false,true}){
        Lab l;
        EXPECT(l.b.tcp.listen(8100));
        auto id=l.a.tcp.connect(l.a.ip,l.p.ip,8443);l.run(30*SEC);
        auto bytes=proxy::request({l.client.user,l.b.ip,8100});
        EXPECT(l.a.tcp.send(id,bytes.data(),bytes.size()));l.run(SEC);
        auto server=l.b.tcp.accept(8100);EXPECT(server.has_value());if(!server)return;
        EXPECT(l.a.tcp.recv(id,20)==proxy::Bytes({0,0}));
        for(int i=0;i<3;++i){
            l.run(280*SEC);EXPECT(l.p.webProxy.relays.size()==1);
            uint8_t ch=uint8_t(i+1);
            auto& from=i%2?l.b.tcp:l.a.tcp;auto& to=i%2?l.a.tcp:l.b.tcp;
            EXPECT(from.send(i%2?*server:id,&ch,1));l.run(SEC);
            EXPECT(to.recv(i%2?id:*server,20)==proxy::Bytes({ch}));
        }
        if(goodbye){
            l.a.tcp.closeConn(id);l.run(100*MS);
            EXPECT(l.b.tcp.conns.at(*server).state==TcpState::CloseWait);
            uint8_t ok=42;EXPECT(l.b.tcp.send(*server,&ok,1));l.b.tcp.closeConn(*server);l.run(50*MS);
            EXPECT(l.a.tcp.recv(id,1)==proxy::Bytes({42}));EXPECT(l.p.webProxy.completed==1);
        }else{
            l.run(298*SEC);EXPECT(l.p.webProxy.relays.size()==1);l.run(2*SEC);
            EXPECT(l.p.webProxy.rejected==1);
        }
        EXPECT(l.p.webProxy.relays.empty());
    }
}
int main(){
    encoding();exchange();fragmented();idleAndHalfClose();
    std::cout<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
