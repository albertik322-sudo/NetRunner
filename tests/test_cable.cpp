// End-to-end cable geometry and delay. These probes are simulated only.
#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>

static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
namespace {
Map point(int id,double x,double y=0){return {{"id",id},{"x",x},{"y",y}};}
void pair(Bridge& b){
    EXPECT(b.example(-1));
    EXPECT(b.add("pc",0,0)==1&&b.add("pc",100,0)==2);
    for(int id:{1,2})EXPECT(b.configure(id,{{"op","host"},{"ip","192.0.2."+QString::number(id)},{"prefix",24}}));
}
Ns probe(Bridge& b){
    EXPECT(b.probe(1,2));b.advance(20*MS);
    auto job=b.probeStatus();
    EXPECT(num(job,"received")==1);
    auto ns=job["rttNs"].toULongLong();
    EXPECT(std::abs(job["rtt"].toDouble()*MS-ns)<.001);
    return ns;
}
int latest(Bridge& b,int line){
    auto events=b.events("ICMP",line);int id=0;
    for(const auto& item:events)id=qMax(id,num(item.toMap(),"serial"));
    EXPECT(id>0);return id;
}
void direct(){
    Bridge b(nullptr,true);pair(b);
    int line=b.connectPorts(1,"",2,"","auto");
    EXPECT(line>0&&!flag(b.info(line),"fixed"));
    EXPECT(num(b.info(line),"length")==10&&num(b.info(line),"propagationNs")==50);
    auto cold=probe(b);auto first=b.probeStatus();auto near=probe(b);
    EXPECT(first["arpNs"].toULongLong()==cold-near&&first["echoNs"].toULongLong()==near);
    EXPECT(num(b.probeStatus(),"arpNs")==0&&b.probeStatus()["previousNs"].toULongLong()==near);
    EXPECT(cold>near);
    int old=latest(b,line);auto hop=b.hop(old);
    // Each ICMP frame has 74 bytes on capture plus 8 for preamble/SFD and 4 for FCS.
    int bitsNs=86*8*1000/num(b.info(line),"speed");
    EXPECT(near==Ns(2*(bitsNs+50)));
    EXPECT(num(hop,"serializationNs")==bitsNs&&num(hop,"propagationNs")==50);
    EXPECT(flag(hop,"received")&&num(hop,"queuedNs")==0);
    auto record=b.details(old)["timing"].toMap();
    EXPECT(num(record,"metres")==10&&num(record,"propagationNs")==50);
    b.moveItems({point(2,480,640)});
    EXPECT(num(b.info(line),"length")==80&&num(b.info(line),"propagationNs")==400);
    auto far=probe(b);EXPECT(far==near+700);
    EXPECT(b.probeStatus()["echoNs"].toULongLong()-b.probeStatus()["previousNs"].toULongLong()==700);
    auto later=b.hop(latest(b,line));
    EXPECT(num(later,"visualMs")>num(hop,"visualMs")+180);
    EXPECT(num(later,"metres")==80&&num(later,"serializationNs")==bitsNs);
    EXPECT(b.hop(old)==hop&&b.details(old)["timing"].toMap()==record);
    b.moveItems({point(1,-480,-640),point(2,0)});
    EXPECT(probe(b)==far);
    b.moveItems({point(1,-2000,0)});
    EXPECT(num(b.info(line),"length")==200&&probe(b)==near+1900);
    std::cout<<"Warm ping 10 m = "<<near<<" ns, 80 m = "<<far<<" ns, cold 10 m = "<<cold
             <<" ns; drawing "<<num(hop,"visualMs")<<" -> "<<num(later,"visualMs")<<" ms\n";
    int hundreds=num(b.hop(latest(b,line)),"visualMs");
    b.moveItems({point(1,-10000)});
    EXPECT(probe(b)==near+9900);
    int kilometre=num(b.hop(latest(b,line)),"visualMs");
    b.moveItems({point(1,-50000)});
    EXPECT(probe(b)==near+49900);
    EXPECT(kilometre>hundreds&&num(b.hop(latest(b,line)),"visualMs")>kilometre);
    b.moveItems({point(1,-2000)});
    b.execute(1,"ping 192.0.2.2");b.advance(7*SEC);
    EXPECT(b.output(1).contains(qs(durationRu(near+1900))));
    b.moveItems({point(1,-100)});
    // The request is already in transit when the layout changes.
    EXPECT(b.probe(1,2));b.advance(1);
    b.moveItems({point(1,-800)});b.advance(MS);
    EXPECT(b.probeStatus()["rttNs"].toULongLong()==near+350);
    EXPECT(probe(b)==far);
}
void persistence(){
    Bridge b(nullptr,true);pair(b);int line=b.connectPorts(1,"",2,"","auto",5);
    EXPECT(line>0);
    auto legacy=b.snapshot();auto lines=legacy["cables"].toList();
    EXPECT(num(lines[0].toMap(),"length")==5&&!lines[0].toMap().contains("fixed"));
    EXPECT(b.load(legacy)&&b.snapshot()==legacy&&num(b.info(line),"length")==10);
    EXPECT(!b.setCableLength(line,true,0)&&!b.setCableLength(line,true,101));
    EXPECT(!b.setCableLength(line,true,std::numeric_limits<double>::quiet_NaN()));
    EXPECT(!b.setCableLength(1,true,2)&&b.snapshot()==legacy);
    EXPECT(b.setCableLength(line,true,5));
    EXPECT(flag(b.info(line),"fixed")&&num(b.info(line),"length")==5);
    b.moveItems({point(2,390)});
    EXPECT(num(b.info(line),"length")==5);
    auto fixed=b.snapshot();EXPECT(b.load(fixed)&&flag(b.info(line),"fixed"));
    EXPECT(b.setCableLength(line,false));
    EXPECT(!flag(b.info(line),"fixed")&&num(b.info(line),"length")==39);
    b.undo(false);EXPECT(b.snapshot()==fixed&&num(b.info(line),"length")==5);
    b.undo(true);EXPECT(num(b.info(line),"length")==39&&!flag(b.info(line),"fixed"));
    b.moveItems({point(2,2000)});
    QTemporaryDir tmp;EXPECT(tmp.isValid());
    auto file=QUrl::fromLocalFile(tmp.filePath("link.ntt"));EXPECT(b.save(file));
    EXPECT(b.example(-1)&&b.open(file)&&!b.dirty());
    EXPECT(num(b.info(line),"length")==200&&!flag(b.info(line),"fixed"));
    EXPECT(b.duplicate({1,2}).size()==2&&b.links().size()==2);
    for(auto raw:b.links())EXPECT(num(raw.toMap(),"length")==200&&!flag(raw.toMap(),"fixed"));
    EXPECT(b.load(fixed));EXPECT(b.duplicate({1,2}).size()==2);
    for(auto raw:b.links())EXPECT(num(raw.toMap(),"length")==5&&flag(raw.toMap(),"fixed"));
    auto historical=lines[0].toMap();historical["length"]=31.5;legacy["cables"]=List{historical};
    EXPECT(b.load(legacy)&&flag(b.info(line),"fixed"));
    b.moveItems({point(2,40)});
    EXPECT(b.info(line)["length"].toDouble()==31.5);
    historical["fixed"]="bad";legacy["cables"]=List{historical};
    EXPECT(!b.load(legacy)&&b.info(line)["length"].toDouble()==31.5);
    pair(b);line=b.connectPorts(1,"",2,"","auto",5,true);
    EXPECT(line>0&&flag(b.info(line),"fixed")&&num(b.info(line),"length")==5);
}
void switched(){
    Bridge b(nullptr,true);pair(b);int sw=b.add("switch",50,0);
    int left=b.connectPorts(1,"",sw,"","auto"),right=b.connectPorts(2,"",sw,"","auto");
    EXPECT(left>0&&right>0);
    b.advance(45*SEC);probe(b);auto first=probe(b);
    b.moveItems({point(sw,50,120)});
    EXPECT(num(b.info(left),"length")==13&&num(b.info(right),"length")==13);
    EXPECT(probe(b)==first+160);
    EXPECT(b.setCableLength(left,true,13));
    b.moveItems({point(sw,50,0)});
    EXPECT(probe(b)==first+80);
    b.moveItems({point(2,50,0)});
    EXPECT(num(b.info(right),"length")==0&&probe(b)==first+30);
}
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    direct();persistence();switched();
    std::cout<<checks<<" cable checks, "<<failures<<" failures\n";
    return failures?1:0;
}
