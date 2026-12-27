#include "Bridge.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <iostream>

static int checks=0,failed=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failed;}}while(false)
static int wire(const Bridge& b,int a,int end){
    for(auto raw:b.links()){
        auto l=raw.toMap();
        if((num(l,"a")==a&&num(l,"b")==end)||(num(l,"a")==end&&num(l,"b")==a))return num(l,"id");
    }
    return 0;
}
static void linkStatus(){
    Bridge b(nullptr,true);b.example(0);
    int w=wire(b,3,4);EXPECT(w>0);
    EXPECT(b.probe(1,6));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
    auto original=b.snapshot();
    EXPECT(b.configure(w,{{"op","line"},{"enabled",false}}));
    EXPECT(b.links().size()==6&&b.info(w)["cut"]==true);
    EXPECT(b.info(w)["left"]=="down"&&b.info(w)["right"]=="down");
    EXPECT(b.info(4)["ports"].toList().front().toMap()["up"]==true);
    EXPECT(!b.diagnose().isEmpty());EXPECT(b.probe(1,6));b.advance(4*SEC);EXPECT(b.probeStatus()["received"]==0);
    auto broken=b.snapshot();EXPECT(broken!=original);
    b.undo(false);EXPECT(b.snapshot()==original);
    b.undo(true);EXPECT(b.snapshot()==broken);EXPECT(b.info(w)["left"]=="down");
    EXPECT(b.load(broken));EXPECT(b.info(w)["cut"]==true);
    EXPECT(b.configure(w,{{"op","line"},{"enabled",true}}));EXPECT(b.snapshot()==original);
    EXPECT(b.probe(1,6));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
    EXPECT(!b.configure(w,{{"op","line"},{"enabled","false"}}));
    EXPECT(!b.configure(2,{{"op","line"},{"enabled",false}}));
    b.execute(4,"en\nconf t\nint Gi0/0\nshutdown");
    EXPECT(b.info(w)["left"]=="down");b.execute(4,"no shutdown");EXPECT(b.info(w)["left"]=="forwarding");
}
static void experiment(){
    Bridge b(nullptr,true);b.example(0);
    auto current=b.snapshot();auto ts=b.seconds();
    auto w=wire(b,3,4);
    auto report=Network::failover(current,w,1,6,5);
    EXPECT(!report.contains("error"));EXPECT(report["used"]==true);
    EXPECT(num(report,"initial")>=0&&num(report,"alternate")==-1&&num(report,"restored")>=0);
    EXPECT(num(report,"lost")==10);
    auto readings=report["readings"].toList(),paths=report["paths"].toList();
    EXPECT(readings.size()==32);
    EXPECT(paths.value(num(report,"initial")).toList().size()==4);
    EXPECT(readings.value(5).toMap()["ok"]==true);EXPECT(readings.value(6).toMap()["ok"]==false);
    EXPECT(readings.value(6).toMap()["time"].toDouble()==0);
    EXPECT(!str(readings.value(6).toMap(),"reason").isEmpty());
    EXPECT(readings.value(16).toMap()["ok"]==true);
    EXPECT(b.count()==0&&b.snapshot()==current&&b.seconds()==ts);
    auto other=Network::failover(current,wire(b,2,3),1,6,5);
    EXPECT(other["used"]==false&&num(other,"lost")==0);
    EXPECT(Network::failover(current,999,1,6,5).contains("error"));
    EXPECT(Network::failover(current,w,6,6,5).contains("error"));
    EXPECT(Network::failover(current,w,6,1,999).contains("error"));
    EXPECT(Network::failover(current,w,6,1,6,std::make_shared<std::atomic_bool>(true)).empty());
    EXPECT(b.example(17));
    for(int id:{3,4})b.execute(id,"en\nconf t\ninterface range Gi0/1 - 2\nchannel-group 1 mode active\nend");
    auto lacp=Network::failover(b.snapshot(),wire(b,3,4),1,2,15);
    EXPECT(!lacp.contains("error"));
    EXPECT(num(lacp,"initial")>=0&&num(lacp,"alternate")>=0&&num(lacp,"restored")>=0);
    EXPECT(num(lacp,"lost")==0);
    EXPECT(b.example(16));
    for(int id:{3,4,5})b.execute(id,"en\nconf t\nspanning-tree mode rapid-pvst\nspanning-tree priority "+QString::number(id==5?4096:32768)+"\nend");
    auto stp=Network::failover(b.snapshot(),wire(b,3,5),1,2,45);
    EXPECT(!stp.contains("error"));EXPECT(flag(stp,"used"));
    EXPECT(num(stp,"alternate")>=0&&num(stp,"initial")!=num(stp,"alternate"));
    EXPECT(num(stp,"restored")==num(stp,"initial"));
    std::cout<<"STP lost "<<num(stp,"lost")<<"\n";
    QEventLoop loop;Map received;
    QObject::connect(&b,&Bridge::experimentReady,[&](Map r){received=r;loop.quit();});
    b.experiment(wire(b,3,5),1,2,45);EXPECT(b.analyzing());
    QTimer::singleShot(5000,&loop,&QEventLoop::quit);loop.exec();
    EXPECT(!b.analyzing()&&received==stp);
    b.experiment(wire(b,3,5),1,2,45);b.example(-1);EXPECT(!b.analyzing());
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);linkStatus();experiment();
    std::cout<<checks<<" checks, "<<failed<<" failures\n";return failed?1:0;
}
