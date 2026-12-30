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
static void clocks(){
    NetworkClock c;
    EXPECT(c.timestamp(0)=="2026-01-01T00:00:00.000000Z");
    EXPECT(c.timestamp(123456*US)=="2026-01-01T00:00:00.123456Z");
    int64_t afterWrap=4100ll*86400*int64_t(SEC)+32;
    EXPECT(NetworkClock::read(NetworkClock::stamp(afterWrap))==afterWrap);
    c.observe(10*SEC,100*MS,10*MS,3,2000,30*MS);
    EXPECT(c.now(10*SEC)==int64_t(10100*MS)&&c.stratum==4);
    c.observe(11*SEC,80*MS,200*MS,3,2000,90*MS);
    EXPECT(c.rootDelay==int64_t(40*MS)); // The older, faster peer sample still wins.
    EXPECT(c.jitter==double(80*MS)&&c.offset==int64_t(100*MS));
    EXPECT(c.selected==10*SEC&&c.now(11*SEC)==int64_t(11100*MS));
    c.observe(12*SEC,-1000000,4*MS,2,2000);
    EXPECT(c.rootDelay==int64_t(4*MS));
    EXPECT(c.selected==12*SEC&&c.stratum==3&&c.offset==-1000000);
    EXPECT(c.now(13*SEC)==int64_t(13100*MS-500*US));
    EXPECT(c.now(15*SEC)==int64_t(15099*MS));
    c.changeDrift(16*SEC,-40);
    EXPECT(c.now(36*SEC)-c.now(16*SEC)==int64_t(20*SEC-800*US));
    for(unsigned n=0;n<12;++n)c.observe((40+n)*SEC,0,50*MS,2,2000);
    EXPECT(c.samples.size()==8&&c.selected==51*SEC);
    {
        Topology t;
        NetworkClock& time=t.a.services.clock;
        t.server.services.configureTime(2,{});
        EXPECT(hostCommand(t.a,"time drift 20").find("20 ppm")!=std::string::npos);
        t.run(30*SEC);EXPECT(time.now(t.engine.now())-int64_t(t.engine.now())==600000);
        hostCommand(t.a,"ntp 10.0.1.2");t.run(SEC);
        EXPECT(time.reach==1&&time.stratum==3&&time.accepted==1);
        t.run(7*64*SEC);EXPECT(time.reach==255&&time.accepted==8);
        EXPECT(hostCommand(t.a,"time peers").find("377")!=std::string::npos);
        t.server.services.configureTime(0,{});
        t.run(7*64*SEC+5*SEC);EXPECT(time.reach==128&&time.stratum==3);
        t.run(64*SEC);EXPECT(time.missed==8&&time.reach==0&&time.stratum==16);
        t.server.services.configureTime(2,{});t.run(64*SEC);
        EXPECT(time.reach==1&&time.stratum==3&&time.accepted==9);
    }
    {
        Topology t;t.server.services.configureTime(2,{});
        auto original=t.server.udp.output;int requests=0;
        t.server.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& p){
            if(p.size()<56)return;
            ++requests;
            for(unsigned index=0;index<7;++index){
                std::vector<uint8_t> b(p.begin()+8,p.end());
                if(index==0)b[0]|=0xc0;
                if(index==1)b[1]=0;
                if(index==2)b[24]^=1;
                if(index==3)NetworkClock::put(b.data()+40,0);
                if(index==4)wr32(b.data()+4,32u<<16);
                if(index==5){wr32(b.data()+4,2u<<16);wr32(b.data()+8,15u<<16);}
                if(index==6)wr32(b.data()+8,0x80000000u);
                original(from,to,Router::udpPacket(from,to,123,rd16(p.data()+2),b));
            }
            t.engine.schedule(12*MS,[=](){original(from,to,p);});
        };
        t.a.services.configureTime(0,t.server.ip);t.run();
        auto& time=t.a.services.clock;
        EXPECT(requests==1&&time.rejected==7&&time.accepted==1&&time.stratum==3);
        // Only the return path had an extra 12 ms. NTP attributes half to
        // clock offset. The asymmetry is visible instead of auto-corrected.
        EXPECT(std::abs(time.delay-12000000)<200000&&std::abs(time.offset+6000000)<150000);
        t.r.services.configureTime(0,t.a.ip);t.run();
        EXPECT(t.r.services.clock.stratum==4);
    }
}
static void ntpAssociations(){
    {
        Topology t;t.server.services.configureTime(2,{});
        auto original=t.server.udp.output;std::vector<uint16_t> ports;
        t.server.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& p){
            if(p.size()==56&&(p[8]&7)==4){
                ports.push_back(rd16(p.data()+2));
                // A plausible reply on the service socket must not satisfy
                // a client request that belongs to a different local port.
                std::vector<uint8_t> b(p.begin()+8,p.end());
                b[1]=7;
                original(from,to,Router::udpPacket(from,to,123,123,b));
            }
            original(from,to,p);
        };
        t.a.services.configureTime(0,t.server.ip);t.run(133*SEC);
        const auto& c=t.a.services.clock;
        EXPECT(c.accepted==3&&c.stratum==3&&c.rejected==3&&!c.missed);
        EXPECT(ports.size()==3&&ports[0]!=ports[1]&&ports[1]!=ports[2]);
        for(auto port:ports)EXPECT(port>=ClientPorts::first&&!t.a.udp.socks.count(port));
        EXPECT(t.a.udp.socks.count(123));
    }
    {
        Topology t;t.server.services.configureTime(2,{});
        auto tx=t.a.udp.output;uint16_t active=0;
        t.a.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& p){
            if(p.size()==56&&(p[8]&7)==3){active=rd16(p.data());return;}
            tx(from,to,p);
        };
        t.a.services.configureTime(0,t.server.ip);t.run(SEC);
        auto first=active;EXPECT(first>=ClientPorts::first&&t.a.udp.socks.count(first));
        t.a.services.configureTime(0,t.server.ip);t.run(3200*MS);
        EXPECT(active!=first&&!t.a.udp.socks.count(first)&&t.a.udp.socks.count(active));
        EXPECT(!t.a.services.clock.missed);
        t.run(SEC);
        EXPECT(t.a.services.clock.missed==1&&!t.a.udp.socks.count(active));
        t.a.services.configureTime(0,t.server.ip);t.run(SEC);
        EXPECT(t.a.udp.socks.count(active));
        t.a.services.configureTime(0,{});t.run(5*SEC);
        EXPECT(!t.a.udp.socks.count(123)&&!t.a.udp.socks.count(active)&&t.a.services.clock.missed==1);
        t.a.services.configureTime(0,t.server.ip);t.run(SEC);
        t.a.services.reset();t.run(5*SEC);
        EXPECT(!t.a.udp.socks.count(active)&&!t.a.services.clock.missed);
    }
    {
        Topology t;t.server.services.configureTime(2,{});
        auto source=t.server.udp.output;auto relay=t.a.udp.output;
        uint32_t advertised=0;
        t.server.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& p){
            std::vector<uint8_t> b(p.begin()+8,p.end());
            wr32(b.data()+4,4096); // 62.5 ms accumulated upstream, in NTP 16.16.
            source(from,to,Router::udpPacket(from,to,123,rd16(p.data()+2),b));
        };
        t.a.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& p){
            if(p.size()==56&&(p[8]&7)==4)advertised=rd32(p.data()+12);
            relay(from,to,p);
        };
        t.a.services.configureTime(0,t.server.ip);t.run();
        t.r.services.configureTime(0,t.a.ip);t.run();
        auto delay=t.a.services.clock.delay;
        EXPECT(delay>0&&delay<int64_t(MS));
        EXPECT(std::abs(int64_t(advertised)-4096-int64_t(delay*65536/SEC))<=1);
        EXPECT(t.r.services.clock.stratum==4);
    }
}
static void logging(){
    auto parse=[](const std::string& line){return LogEntry::decode(reinterpret_cast<const uint8_t*>(line.data()),line.size());};
    for(auto line:{"<192>x","<-1>x","<05>text","<19>1 - test",">0<","<1>1 - pc - - - [foo","<1>2 - pc sys - - - x"})
        EXPECT(!parse(line));
    auto legacy=parse("<34>Oct 11 22:14:15 network.plug interface up");
    EXPECT(legacy&&legacy->facility()==4&&legacy->severity()==2&&!legacy->modern);
    auto sample=parse("<165>1 2026-01-01T00:10:00Z host app 12 - [example@42 x=\"abc\\]d\"][other] link down");
    EXPECT(sample&&sample->device=="host"&&sample->message=="link down"&&sample->modern&&sample->priority==165);
    Topology t;t.server.services.collect(true);
    t.a.hostname="Ð";t.a.services.syslog(t.server.ip,"Канал восстановлен",4,20);t.run();
    auto& svc=t.server.services;
    EXPECT(svc.logCounts[4]==1&&svc.messages.size()==1);
    auto& msg=svc.messages.front();
    EXPECT(msg.device=="-"&&msg.app=="NetRunner"&&msg.stamp=="2026-01-01T00:00:00.000000Z");
    EXPECT(msg.message=="Канал восстановлен"&&msg.priority==164);
    auto before=svc.logText();svc.clock.correction=int64_t(20*SEC);
    EXPECT(before==svc.logText()&&before.find("Warning")!=std::string::npos);
}
static void transfers(){
    for(bool upload:{false,true})for(unsigned block:{8u,128u,512u,1428u,4096u,65464u}){
        Topology t;auto& client=t.a.services;auto& server=t.server.services;
        server.serveFiles(true,true);
        auto& sender=upload?client:server;auto& receiver=upload?server:client;
        for(unsigned size:{0u,block-1,block,block+1,std::min(block*10+3,65536u)}){
            std::string body(size,'+');for(unsigned i=0;i<size;++i)body[i]=char(i%251);
            EXPECT(sender.disk.write("test",body));auto blocks=sender.tftpBlocks;auto acks=receiver.tftpAcks;
            receiver.disk.files.clear();
            auto cmd="tftp 10.0.1.2 "+std::string(upload?"put":"get")+" test blksize "+std::to_string(block)+" windowsize 4 timeout 1 tsize";
            hostCommand(t.a,cmd);t.run(4*SEC);
            EXPECT(!sender.transferCount()&&!receiver.transferCount());
            EXPECT(receiver.disk.files.count("test")&&receiver.disk.files["test"]==body);
            auto count=1+size/block;
            EXPECT(sender.tftpBlocks-blocks==count);
            EXPECT(receiver.tftpAcks-acks==(count+3)/4+(!upload?1:0));
        }
        EXPECT(server.tftpOacks==5&&client.tftpOacks==5&&!client.tftpRetries&&!server.tftpRetries);
        EXPECT(!t.server.fragments.pending()&&!t.a.fragments.pending());
        if(block>1468){
            // A reassembly stack has one shared expiry event, even after
            // successful delivery. It must not retain data or re-arm itself.
            auto steps=t.engine.steps();t.run(61*SEC);EXPECT(t.engine.steps()-steps<=1);
        }
        EXPECT(!t.engine.pending());
    }
    {
        Topology t;t.server.services.serveFiles(true,true);
        auto& sender=t.server.services;auto& receiver=t.a.services;
        std::string data(4096,'w');sender.disk.write("test",data);
        auto delegate=t.server.udp.output;int lost=0;
        t.server.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& frame){
            if(rd16(frame.data()+8)==3&&rd16(frame.data()+10)==3&&!lost){++lost;return;}
            delegate(from,to,frame);
        };
        auto old=t.a.udp.output;int dropped=0;
        t.a.udp.output=[&](Ipv4 a,Ipv4 b,const std::vector<uint8_t>& frame){
            if(rd16(frame.data()+8)==4&&rd16(frame.data()+10)==9&&!dropped){++dropped;return;}
            old(a,b,frame);
        };
        receiver.transfer(t.server.ip,"test",false,512,4,1,true);
        t.run(30*MS);
        EXPECT(lost==1&&dropped==1&&receiver.disk.files["test"]==data&&sender.transferCount()==1);
        auto rev=receiver.disk.revision;
        t.run(4100*MS);
        EXPECT(sender.tftpRetries==1&&receiver.disk.revision==rev);
        EXPECT(!sender.transferCount()&&!receiver.transferCount());
        // The server learned the gateway from an ARP request. Only its
        // five-second DELAY probe may outlive this completed transfer.
        auto gateway=t.server.gateway;
        EXPECT(t.server.arpCache.count(gateway)&&t.server.arpCache.at(gateway).state==ArpEntry::Delay);
        EXPECT(t.engine.queued()==1&&t.engine.nextTime()>=5*SEC&&t.engine.nextTime()<5*SEC+MS);
        t.run(2*SEC);
        EXPECT(t.server.arpCache.count(gateway)&&t.server.arpCache.at(gateway).state==ArpEntry::Reachable);
        EXPECT(!t.engine.pending()&&sender.tftpRetries==1&&receiver.disk.revision==rev);
    }
    {
        Topology t;t.server.services.serveFiles(true,true);t.server.services.acceptFileOptions=false;
        t.server.services.disk.write("legacy",std::string(4096,'a'));
        hostCommand(t.a,"tftp 10.0.1.2 get legacy blksize 1428 windowsize 6 tsize");t.run(4*SEC);
        EXPECT(t.a.services.disk.files["legacy"].size()==4096);
        EXPECT(!t.a.services.tftpOacks&&t.server.services.tftpBlocks==9);
        hostCommand(t.a,"tftp 10.0.1.2 put legacy blksize 128 timeout 2 tsize");t.run(4*SEC);
        EXPECT(!t.a.services.tftpOacks&&t.a.services.tftpBlocks==9);
        EXPECT(!t.a.services.transferCount()&&!t.server.services.transferCount());
        auto fixed="tftp 10.0.1.2 get legacy local-port 50000";
        EXPECT(hostCommand(t.a,fixed).find("загрузка")!=std::string::npos);
        EXPECT(t.a.udp.socks.count(50000)==1&&hostCommand(t.a,fixed).find("занят")!=std::string::npos);
        t.run(4*SEC);EXPECT(!t.a.udp.socks.count(50000)&&!t.a.services.transferCount());
        EXPECT(hostCommand(t.a,"tftp 10.0.1.2 put legacy local-port 65535 timeout 2").find("отправка")!=std::string::npos);
        t.run(6*SEC);EXPECT(!t.a.udp.socks.count(65535)&&!t.server.services.transferCount());
        for(auto opt:{"local-port 1023","local-port 65536","local-port 0","local-port 2000 local-port 2000","blksize 7","timeout 256","timeout 0","windowsize 65536","tsize tsize","windowsize -1","blksize 512 blksize 128"})
            EXPECT(hostCommand(t.a,std::string("tftp 10.0.1.2 get legacy ")+opt).find("get|put")!=std::string::npos);
    }
    {
        Topology t;t.server.services.serveFiles(true,true);t.server.services.disk.write("file","new");
        t.a.services.disk.write("file","prior");auto old=t.server.udp.output;int missing=0;
        t.server.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& bytes){
            if(rd16(bytes.data()+8)==6&&!missing){++missing;return;}
            old(from,to,bytes);
        };
        t.a.services.transfer(t.server.ip,"file",false,128,64,1,true);t.run(500*MS);
        EXPECT(t.a.services.disk.files["file"]=="prior"&&missing==1);
        t.run(4*SEC);
        EXPECT(t.a.services.disk.files["file"]=="new"&&t.a.services.tftpRetries==1);
        EXPECT(!t.a.services.transferCount()&&!t.server.services.transferCount());
    }
}
static void transferLoss(){
    // A real tftp-hpa download with one missing ACK 1 or DATA 2. Compare
    // both recovery sequences and exercise the reverse path in the model.
    for(bool upload:{false,true})for(bool lostAck:{false,true}){
        Topology t;t.server.services.serveFiles(true,true);
        auto& sender=upload?t.a:t.server;auto& receiver=upload?t.server:t.a;
        const auto text=std::string(511,'A')+"\n"+std::string(510,'Z')+"\r";
        EXPECT(sender.services.disk.write("notes",text));
        std::vector<std::string> events;
        bool lost=false;
        auto tx=sender.udp.output,rx=receiver.udp.output;
        sender.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& frame){
            if(rd16(frame.data()+8)==3){
                auto block=rd16(frame.data()+10);
                events.push_back("D"+std::to_string(block));
                if(!lostAck&&!lost&&block==2){lost=true;return;}
            }
            tx(from,to,frame);
        };
        receiver.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& frame){
            if(rd16(frame.data()+8)==4){
                auto block=rd16(frame.data()+10);
                if(block)events.push_back("A"+std::to_string(block));
                if(lostAck&&!lost&&block==1){lost=true;return;}
            }
            rx(from,to,frame);
        };
        hostCommand(t.a,std::string("tftp 10.0.1.2 ")+(upload?"put":"get")+" notes mode netascii");
        t.run(900*MS);
        EXPECT(lost&&!receiver.services.disk.files.count("notes"));
        t.run(5*SEC);
        const std::vector<std::string> ackLoss{"D1","A1","D1","A1","D2","A2","D3","A3"};
        const std::vector<std::string> dataLoss{"D1","A1","D2","D2","A2","D3","A3"};
        EXPECT(events==(lostAck?ackLoss:dataLoss));
        EXPECT(sender.services.tftpRetries==1&&receiver.services.tftpRetries==0);
        EXPECT(receiver.services.disk.files.count("notes")&&receiver.services.disk.files.at("notes")==text);
        EXPECT(!sender.services.transferCount()&&!receiver.services.transferCount());
    }
}
static void netasciiTransfers(){
    // RFC 1350 / RFC 764. The virtual disk stores LF line endings. On the
    // wire CR LF and CR NUL can each straddle a DATA boundary.
    for(bool upload:{false,true})for(bool exact:{false,true}){
        Topology t;t.server.services.serveFiles(true,true);
        auto& sender=upload?t.a:t.server;auto& receiver=upload?t.server:t.a;
        std::string text=exact?"1234567\n12345\r":"1234567\nABCDEF\r";
        std::string wire=exact?"1234567\r\n12345\r":"1234567\r\nABCDEF\r";
        wire.push_back(0);
        EXPECT(sender.services.disk.write("notes",text));
        EXPECT(receiver.services.disk.write("notes","previous"));
        auto revision=receiver.services.disk.revision;
        int lost=0,terminal=0;std::string options;
        auto tx=sender.udp.output,rx=receiver.udp.output;
        sender.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& frame){
            auto op=rd16(frame.data()+8);
            if(op==6)options.assign(frame.begin()+10,frame.end());
            if(op==3){
                unsigned block=rd16(frame.data()+10);
                EXPECT(block>=1&&block<=3);
                if(block>=1&&block<=3)
                    EXPECT(std::string(frame.begin()+12,frame.end())==wire.substr((block-1)*8,8));
                if(block==3)++terminal;
                if(!exact&&block==2&&!lost){++lost;return;}
            }
            tx(from,to,frame);
        };
        receiver.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& frame){
            auto op=rd16(frame.data()+8);
            if(op==6)options.assign(frame.begin()+10,frame.end());
            if(exact&&op==4&&rd16(frame.data()+10)==3&&!lost){++lost;return;}
            rx(from,to,frame);
        };
        auto cmd=std::string("tftp 10.0.1.2 ")+(upload?"put":"get")+" notes mode NetAscii blksize 8 tsize";
        hostCommand(t.a,cmd);t.run(100*MS);
        EXPECT(lost==1&&receiver.services.disk.files.at("notes")==(exact?text:"previous"));
        EXPECT(options.find(std::string("blksize\0008\0",10))!=std::string::npos);
        if(upload)EXPECT(options.find(std::string("tsize\0",6)+std::to_string(wire.size())+'\0')!=std::string::npos);
        else EXPECT(options.find("tsize")==std::string::npos);
        t.run(5*SEC);
        EXPECT(receiver.services.disk.files.at("notes")==text&&receiver.services.disk.revision==revision+1);
        EXPECT(terminal==(exact?2:1)&&sender.services.tftpRetries==1);
        EXPECT(!sender.services.transferCount()&&!receiver.services.transferCount());
    }
    for(bool upload:{false,true}){
        Topology t;t.server.services.serveFiles(true,true);
        auto& sender=upload?t.a.services:t.server.services;auto& receiver=upload?t.server.services:t.a.services;
        const std::string full(VirtualFiles::maxSize,'\n');
        EXPECT(sender.disk.write("text",full));
        auto cmd=std::string("tftp 10.0.1.2 ")+(upload?"put":"get")+" text mode netascii blksize 1024 windowsize 4 tsize";
        hostCommand(t.a,cmd);t.run(5*SEC);
        EXPECT(receiver.disk.files.count("text")&&receiver.disk.files.at("text")==full);
        EXPECT(sender.tftpBlocks==129&&!sender.transferCount()&&!receiver.transferCount());
    }
    {
        Topology t;t.server.services.serveFiles(true,true);
        EXPECT(t.a.services.disk.write("notes","x\n"));
        EXPECT(t.server.services.disk.write("notes","old"));
        // Announced wire length 3. Shorten it to the local length of 2.
        // The rejected upload must not overwrite an existing file.
        auto tx=t.a.udp.output;bool shortened=false;
        t.a.udp.output=[&](Ipv4 from,Ipv4 to,const std::vector<uint8_t>& frame){
            if(rd16(frame.data()+8)!=3){tx(from,to,frame);return;}
            shortened=true;
            const std::vector<uint8_t> body{0,3,0,1,'x','y'};
            tx(from,to,Router::udpPacket(from,to,rd16(frame.data()),rd16(frame.data()+2),body));
        };
        hostCommand(t.a,"tftp 10.0.1.2 put notes mode netascii tsize");t.run(4*SEC);
        EXPECT(shortened&&t.server.services.disk.files.at("notes")=="old");
        EXPECT(!t.a.services.transferCount()&&!t.server.services.transferCount());
    }
    Topology t;
    for(auto opt:{"mode","mode mail","mode netascii mode octet","mode octet mode octet"})
        EXPECT(hostCommand(t.a,std::string("tftp 10.0.1.2 get notes ")+opt).find("mode octet|netascii")!=std::string::npos);
    EXPECT(!t.a.services.transferCount());
}
int main(){
    clocks();ntpAssociations();logging();transfers();netasciiTransfers();transferLoss();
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
        t.server.services.configureTime(0,{});t.run(520*SEC);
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
