// Load a connected network like an .ntt file. The same QTimer as the editor
// must pace a burst that exceeds a single UI frame's work budget.
#include "Bridge.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTemporaryDir>
#include <iostream>

namespace {
int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)&&++failures<16)std::cerr<<"line "<<__LINE__<<" "<<#expr<<"\n";}while(false)
struct Lab {
    QList<int> pcs,routers;
    QStringList addresses;
    Map build(int groups){
        Network n;n.title=QString("Магистраль OSPF · %1 × 64 ПК").arg(groups);
        int middle=(groups/8-1)*1280;
        auto num=[](int x){return QString::number(x);};
        auto link=[&](int a,QString pa,int b,QString pb,int metres){
            int id=n.link(a,pa,b,pb,"auto",0,metres,true);
            if(id<=0&&failures<4)std::cerr<<n.error.toStdString()<<" "<<a<<" "<<pa.toStdString()<<" "<<b<<" "<<pb.toStdString()<<"\n";
            EXPECT(id>0);
        };
        auto fa=[&](int p){return "Fa0/"+num(p);};
        QList<int> core;
        for(int bank=0;bank<groups/8;++bank){
            int id=n.add("switch",0,bank*2560-630-middle);
            if(bank)link(core.last(),"Gi0/2",id,"Gi0/1",45);
            core<<id;
        }
        for(int i=1;i<=groups;++i){
            int x=(2*((i-1)%8)-7)*1140;
            int y=(i-1)/8*2560-middle;
            auto prefix="10.77."+num(i)+".";
            int r=n.add("router",x,y-280),dist=n.add("switch",x,y);
            routers<<r;
            auto error=Network::configure(*n.get(r),
                "interface Gi0/0\nip address 10.77.0."+num(i)+" 255.255.255.0\nno shutdown\nexit\n"
                "interface Gi0/1\nip address "+prefix+"1 255.255.255.0\nno shutdown\nexit\n"
                "router ospf 1\nnetwork 10.77.0.0 0.0.255.255 area 0\npassive-interface Gi0/1\nend");
            if(!error.isEmpty())std::cerr<<error.toStdString()<<"\n";
            EXPECT(error.isEmpty());
            link(core[(i-1)/8],fa((i-1)%8+1),r,"Gi0/0",60+i);link(r,"Gi0/1",dist,"Gi0/1",3);
            for(int j=0;j<8;++j){
                int column=x+(2*(j%4)-3)*275;
                int row=y+480+790*(j/4);
                int access=n.add("switch",column,row);
                link(dist,fa(j+1),access,"Gi0/1",15+j);
                for(int k=0;k<8;++k){
                    auto ip=prefix+num(10+8*j+k);
                    static const int dx[8]={-215,-86,86,215,215,86,-86,-215};
                    static const int dy[8]={-94,-234,-234,-94,94,234,234,94};
                    int pc=n.add("pc",column+dx[k],row+dy[k]);
                    EXPECT(n.get(pc)->configureHost({{"ip",ip},{"gateway",prefix+"1"},{"prefix",24}},false).isEmpty());
                    link(access,fa(k+1),pc,"",10+k);pcs<<pc;addresses<<ip;
                }
            }
        }
        return n.snapshot();
    }
    void run(Bridge& b,int offset,double rate){
        int total=int(pcs.size());
        for(int i=0;i<total;++i){
            b.clearOutput(pcs[i]);
            EXPECT(b.probe(pcs[i],pcs[(i+offset)%total]));
        }
        QElapsedTimer clock;clock.start();
        QEventLoop loop;QTimer poll;
        int heartbeats=0;
        auto target=b.seconds()+2.1;
        QObject::connect(&poll,&QTimer::timeout,&loop,[&](){
            ++heartbeats;
            if(!b.running()||b.seconds()>=target)loop.quit();
        });
        poll.start(10);
        QTimer::singleShot(30000,&loop,&QEventLoop::quit);
        b.play(true,rate);loop.exec();EXPECT(b.running());b.play(false,1);
        EXPECT(b.seconds()>=target);
        int answered=0;
        for(int i=0;i<total;++i){
            auto log=b.output(pcs[i]);
            if(log.contains("Ответ от "+addresses[(i+offset)%total]+":")&&log.count("TTL=")==1)++answered;
            else if(i<2)std::cerr<<log.toStdString()<<"\n";
        }
        EXPECT(answered==total);
        std::cout<<"ICMP through two routers "<<answered<<"/"<<total<<" @ "<<rate<<"x, "
                 <<clock.elapsed()<<" ms, "<<heartbeats<<" Qt pulses, t="<<b.seconds()<<"\n";
    }
};
}

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);QTemporaryDir tmp;
    if(!tmp.isValid())return 2;
    int groups=app.arguments().contains("--large")?24:8;
    Lab lab;auto doc=lab.build(groups);if(failures)return 1;
    Bridge b(nullptr,false,tmp.path());b.play(false,1);
    int issues=0,bursts=0;
    QObject::connect(&b,&Bridge::workloadChanged,[&](){if(b.catchingUp())++bursts;});
    QObject::connect(&b,&Bridge::problem,[&](QString text){
        if(++issues<5)std::cerr<<"editor @"<<b.seconds()<<" "<<text.toStdString()<<"\n";
    });
    if(!b.load(doc))return 2;
    b.play(false,1);
    EXPECT(b.devices().size()==groups*74+groups/8);EXPECT(b.links().size()==groups*74+groups/8-1);
    EXPECT(b.snapshot()==doc);
    auto args=app.arguments();const int exportFile=args.indexOf("--export");
    if(exportFile>0){
        if(exportFile+1>=args.size())return 2;
        auto file=QUrl::fromLocalFile(args[exportFile+1]);
        EXPECT(b.save(file));EXPECT(b.open(file));EXPECT(b.snapshot()==doc);
        b.play(false,1);
    }
    for(int i=0;i<70;++i)b.advance(SEC);
    for(int id:lab.routers){
        b.execute(id,"show ip route");auto output=b.output(id);
        EXPECT(output.count("10.77.")>=groups);
    }
    std::cout<<b.devices().size()<<" devices, "<<b.links().size()<<" links, "<<groups<<" OSPF routers\n";
    lab.run(b,64,5);
    if(!issues)lab.run(b,groups*64-91,20);
    EXPECT(issues==0);EXPECT(bursts>0);EXPECT(!b.catchingUp());EXPECT(b.snapshot()==doc);
    std::cout<<checks<<" scale checks, "<<failures<<" failures\n";
    return failures?1:0;
}
