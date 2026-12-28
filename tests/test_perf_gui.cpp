// A regular edited project, not a lesson. Use the same commands and
// configuration paths as the terminal and the tools panel.
#include "Bridge.h"
#include <QCoreApplication>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    auto step=[&](Ns span){while(span>0){auto dt=std::min<Ns>(span,100*MS);b.advance(dt);span-=dt;}};
    auto info=[&](int id=1){return b.speedInfo(id);};
    auto start=[&](QString ip){
        return b.configure(1,{{"op","iperf"},{"action","start"},{"target",ip},{"bytes",131072}});
    };
    auto complete=[&](bool udp,int family,double bytes){
        for(int i:{1,2}){
            auto m=info(i);
            if(!flag(m,"complete"))std::cerr<<"#"<<i<<" "<<str(m,"message").toStdString()<<"\n";
            EXPECT(flag(m,"complete")&&!flag(m,"active")&&flag(m,"udp")==udp);
            EXPECT(num(m,"family")==family&&flag(m,"client")==bool(i==1));
            EXPECT(m["received"].toDouble()==bytes&&m["sent"].toDouble()==bytes);
            EXPECT(m["mbps"].toDouble()>0&&m["progress"].toDouble()==1);
            double sum=0,last=0;
            for(auto raw:m["samples"].toList()){
                auto part=raw.toMap();
                auto t=part["time"].toDouble();
                if(t<=last||part["mbps"].toDouble()<0)sum=-1e9;
                last=t;sum+=part["bytes"].toDouble();
            }
            EXPECT(sum==bytes);
        }
        EXPECT(info()["rxMbps"]==info(2)["rxMbps"]);
    };
    EXPECT(b.example(-1));
    b.add("pc",0,0);b.add("server",400,0);b.add("router",200,0);
    QString ip="10.0.2.2";
    int firstWire=0;
    for(int id:{1,2}){
        QString net="10.0."+QString::number(id)+".";
        EXPECT(b.configure(id,{{"op","host"},{"ip",net+"2"},{"prefix",24},{"gateway",net+"1"}}));
        int wire=b.connectPorts(id,"",3,"Gi0/"+QString::number(id-1),"auto",4);
        EXPECT(wire>0);if(id==1)firstWire=wire;
    }
    b.execute(3,"enable\nconf t\nipv6 unicast-routing\ninterface Gi0/0\nip address 10.0.1.1 255.255.255.0\nipv6 address 2001:db8:1::1/64\nno shutdown\nexit\ninterface Gi0/1\nip address 10.0.2.1 255.255.255.0\nipv6 address 2001:db8:2::1/64\nno shutdown\nend");
    step(SEC);
    for(auto invalid:{"10.0.1.2","127.0.0.1","0.0.0.0","ff02::1","224.0.0.1","abc","2001:db8:1::1"})EXPECT(!start(invalid));
    EXPECT(!b.configure(3,{{"op","iperf"},{"action","listen"},{"enabled",true}}));
    EXPECT(start(ip));step(SEC);
    EXPECT(flag(info(),"failed")&&b.output(1).contains("5201"));
    b.execute(2,"iperf3 -s");
    EXPECT(flag(info(2),"enabled")&&flag(b.info(2),"iperf"));
    EXPECT(b.commandList(1,"iperf3").size()>=3);
    b.execute(1,"iperf3 --help");
    EXPECT(b.output(1).contains("--dscp")&&b.output(1).contains("cubic"));
    auto base=b.snapshot();
    EXPECT(start(ip));EXPECT(!start(ip));step(SEC);complete(false,4,131072);
    EXPECT(base==b.snapshot());
    EXPECT(b.output(1).contains("Мбит/с")&&b.output(2).contains("RTT"));
    EXPECT(str(info(),"algorithm")=="CUBIC"&&num(info(),"peakWindow")>=num(info(),"cwnd")&&num(info(),"cwnd")>0);
    EXPECT(b.output(1).contains("CUBIC")&&b.output(1).contains("cwnd"));
    b.execute(1,"iperf3 -4 -c 10.0.2.2 -R -n 1M -C reno");step(2*SEC);complete(false,4,1048576);
    EXPECT(flag(info(),"reverse")&&!flag(info(),"sender"));
    EXPECT(str(info(2),"algorithm")=="NewReno"&&num(info(2),"peakWindow")==num(info(),"peakWindow"));
    EXPECT(num(info(2),"cwnd")&&b.output(2).contains("NewReno"));
    b.execute(1,"iperf3 -c 10.0.2.2 --dscp af41 -n 128K");step(SEC);complete(false,4,131072);
    EXPECT(num(info(),"dscp")==34&&num(info(2),"dscp")==34);
    EXPECT(b.load(base));step(SEC);
    EXPECT(!flag(info(),"visible")&&flag(info(2),"enabled"));
    b.execute(1,"iperf3 -c 10.0.2.2 -u -b 2M --dscp 46 -l 1000 -t 1");
    step(500*MS);
    EXPECT(flag(info(),"active")&&info()["progress"].toDouble()>.3&&info()["progress"].toDouble()<.7);
    b.execute(1,"iperf3 --status");step(900*MS);complete(true,4,250000);
    EXPECT(num(info(),"packets")==250&&num(info(),"loss")==0&&num(info(2),"dscp")==46);
    EXPECT(b.output(1).contains("джиттер"));
    bool count=false,params=false,report=false;
    for(auto raw:b.events("iPerf3",firstWire)){
        auto item=b.details(raw.toMap()["serial"].toULongLong())["layers"].toList().last().toMap();
        auto fields=str(item,"fields");
        count|=fields.contains("UDP №250");params|=fields.contains("DSCP 46");report|=fields.contains("Итоги");
    }
    EXPECT(count&&params&&report);
    for(auto bad:{"-c 10.0.2.2 --dscp 64","-c 10.0.2.2 --dscp af51","-c 10.0.2.2 -C unknown","-c 10.0.2.2 -C reno --congestion cubic","-c 10.0.2.2 -u -C reno","-c 10.0.2.2 -6","-c 10.0.2.2 -t 0","-s -R","-c 10.0.2.2 -n 1G","-c 10.0.2.2 -u -n 10K",
                  "-c 10.0.2.2 -t 6 -t 3","-c 10.0.2.2 -u -b 0","-c 10.0.2.2 -u -b 99M -t 10"}){
        b.execute(1,QString("iperf3 ")+bad);EXPECT(!flag(info(),"active"));
    }
    for(int id:{1,2})EXPECT(b.configure(id,{{"op","ipv6"},{"action","interface"},{"index",0},{"mode",1}}));
    step(7*SEC);
    auto addr=str(b.ipv6Info(2)["ports"].toList().value(0).toMap(),"address");
    EXPECT(addr.startsWith("2001:db8:2:"));
    b.execute(1,"iperf3 -6 -c "+addr+" -R -n 256K --congestion cubic");
    step(SEC);complete(false,6,262144);
    EXPECT(str(info(),"target")==addr);
    EXPECT(b.configure(1,{{"op","iperf"},{"action","start"},{"target",addr},{"udp",true},{"seconds",1},{"block",1250}}));
    step(2*SEC);complete(true,6,125000);
    auto both=b.snapshot();
    b.execute(1,"iperf3 -6 -c "+addr+" -R -u -b 2M");step(200*MS);
    EXPECT(flag(info(2),"active"));b.execute(2,"iperf3 --stop");step(SEC);
    EXPECT(!flag(info(2),"active")&&!flag(info(),"active")&&flag(info(2),"enabled"));
    b.execute(1,"iperf3 -c 10.0.2.2 -t 2 -b 3M");step(100*MS);
    EXPECT(flag(info(2),"active"));
    EXPECT(b.configure(2,{{"op","power"}}));step(15*SEC);
    EXPECT(!flag(info(),"active")&&!flag(info(2),"visible"));
    EXPECT(b.configure(2,{{"op","power"}}));step(7*SEC);
    EXPECT(start(ip));step(SEC);complete(false,4,131072);
    EXPECT(start(addr));step(SEC);complete(false,6,131072);
    EXPECT(b.load(both));step(7*SEC);
    auto dup=b.duplicate({2});EXPECT(dup.size()==1&&flag(info(dup.value(0).toInt()),"enabled"));
    b.execute(3,"enable\nconf t\nip access-list extended SPEED\n deny udp any any eq 5201\n permit ip any any\nexit\nint Gi0/0\nip access-group SPEED in\nend");
    b.execute(1,"iperf3 -c 10.0.2.2 -u -b 1M -t 1");step(9*SEC);
    EXPECT(flag(info(),"failed")&&str(info(),"message").contains("UDP"));
    EXPECT(start(ip));step(SEC);complete(false,4,131072);
    b.execute(2,"iperf3 --off");EXPECT(!flag(info(2),"enabled"));
    EXPECT(start(addr));step(SEC);EXPECT(flag(info(),"failed"));
    if(failures)for(int id:{1,2,3})std::cerr<<b.output(id).right(1500).toStdString()<<'\n';
    std::cout<<checks<<" iPerf3 desktop checks, "<<failures<<" failures\n";return failures?1:0;
}
