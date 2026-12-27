#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
    QTemporaryDir tmp;if(!tmp.isValid())return 2;
    QElapsedTimer clock;clock.start();
    for(QString key:{"22-ipsec","23-reflector","24-areas","25-natt"}){
        if(!vpn::wireAvailable&&(key=="22-ipsec"||key=="25-natt"))continue;
        Bridge b(nullptr,true);
        const auto label=key.toStdString();
        int problems=0,connections=0,ok=0,rotations=0;
        QObject::connect(&b,&Bridge::problem,[&](QString text){
            if(++problems<4)std::cerr<<label<<" problem at "<<b.seconds()<<": "<<text.toStdString()<<"\n";
        });
#define EXPECT(expr) do{++checks;if(!(expr)&&++failures<30){std::cerr<<label<<" @"<<b.seconds()<<" line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
        EXPECT(b.openPreset(key));b.play(false,1);auto source=b.snapshot();
        const auto vpnTest=key=="22-ipsec"||key=="25-natt";
        auto state=[&](int id){return b.info(id)["tunnels"].toMap()["profiles"].toList().value(0).toMap();};
        auto ping=[&](int from,int to){
            ++connections;
            bool fired=b.probe(from,to);
            b.advance(SEC);
            bool arrived=fired&&num(b.probeStatus(),"received")==1;
            if(arrived)++ok;
            return arrived;
        };
        auto line=[&](bool on){return b.configure(8,{{"op","line"},{"enabled",on}});};
        auto start=[&](){b.advance(44*SEC);EXPECT(ping(1,2));EXPECT(ping(2,1));};
        start();
        auto spi=str(state(3),"spiIn");
        // Four virtual hours. Cross routing refresh timers and four IKE renewals.
        for(int i=1;i<=120;i++){
            b.advance(118*SEC);
            EXPECT(ping(1,2));EXPECT(ping(2,1));
            if(vpnTest){
                auto local=state(3),remote=state(5);
                EXPECT(flag(local,"ready")&&flag(remote,"ready"));
                EXPECT(str(local,"spiIn")==str(remote,"spiOut"));
                if(str(local,"spiIn")!=spi){++rotations;spi=str(local,"spiIn");}
            }
            if(key=="24-areas")EXPECT(b.routingInfo(4,"ospf",true)["neighbors"].toList().size()==2);
            if(key=="23-reflector")EXPECT(!b.info(3)["bgp"].toMap()["paths"].toList().isEmpty());
            EXPECT(b.snapshot()==source&&!b.dirty());
            EXPECT(b.count()<=2000&&b.count()>0);
        }
        if(vpnTest)EXPECT(rotations>=4);
        for(int i=1;i<=4;i++){
            EXPECT(line(false));b.advance(55*SEC);
            EXPECT(!ping(1,2));
            EXPECT(line(true));b.advance(62*SEC);
            EXPECT(ping(1,2));EXPECT(ping(2,1));
        }
        EXPECT(b.snapshot()==source&&!b.dirty());
        auto file=QUrl::fromLocalFile(tmp.filePath(key+" — проверка.ntt"));
        EXPECT(b.save(file));
        EXPECT(b.open(file));EXPECT(b.snapshot()==source&&b.count()==0);
        start();
        EXPECT(problems==0);
        EXPECT(connections==256&&ok==252);
        std::cout<<label<<" probes "<<ok<<"/"<<connections<<" including four intended outages, rotations "<<rotations<<" total failures "<<failures<<"\n";
    }
    std::cout<<"endurance checks "<<checks<<" failed "<<failures<<" in "<<clock.elapsed()<<" ms\n";
    return failures?1:0;
}
