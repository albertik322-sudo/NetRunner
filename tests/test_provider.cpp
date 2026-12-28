#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    auto op=[&](int id,Map values){values["op"]="mpls";return b.configure(id,values);};
    auto info=[&](int id){return b.providerInfo(id);};
    auto port=[&](int d,int p,int mode,QString vrf=""){
        return op(d,{{"action","port"},{"port","Gi0/"+QString::number(p)},{"mode",mode},{"vrf",vrf}});
    };
    EXPECT(b.example(-1));b.add("router",0,0);
    for(auto invalid:{"","global","default","Моя сеть","-1234567890123456789012345","bad.dot"})
        EXPECT(!op(1,{{"action","domain"},{"vrf",invalid}}));
    EXPECT(op(1,{{"action","domain"},{"vrf","Research"}}));
    EXPECT(!port(1,0,1,"Research"));EXPECT(port(1,0,0,"Research"));
    EXPECT(!port(1,1,0,"Other"));
    EXPECT(op(1,{{"action","domain"},{"vrf","Service"}}));EXPECT(port(1,1,0,"Service"));
    for(int i:{0,1})EXPECT(b.configure(1,{{"op","port"},{"port","Gi0/"+QString::number(i)},{"ip","10.9.9.1"},{"prefix",24},{"up",true}}));
    EXPECT(!port(1,0,0,"Service"));
    EXPECT(!b.configure(1,{{"op","port"},{"port","Gi0/0"},{"ip","10.9.9.1"},{"prefix",24},{"up",true},{"nat",1}}));
    EXPECT(!op(1,{{"action","domain"},{"vrf","Service"},{"remove",true}}));
    EXPECT(port(1,2,1));
    Map route{{"action","route"},{"vrf","Service"},{"network","10.0.0.0"},{"prefix",24},{"hop","10.9.9.6"}};
    EXPECT(op(1,route));
    for(auto labels:{"a","1","1048576","3","0,100","101,","16,19,21,23,25,26,27,28,30","16,,19"}){
        route["labels"]=labels;EXPECT(!op(1,route));
    }
    route["labels"]="20, 200";
    EXPECT(op(1,route));
    EXPECT(str(info(1)["routes"].toList().value(0).toMap(),"labels")=="20,200");
    b.undo(false);EXPECT(str(info(1)["routes"].toList().value(0).toMap(),"labels").isEmpty());
    b.undo(true);EXPECT(str(info(1)["routes"].toList().value(0).toMap(),"labels")=="20,200");
    Map binding{{"action","binding"},{"operation","deliver"},{"input",16},{"vrf","Research"}};
    EXPECT(op(1,binding));binding["input"]=15;EXPECT(!op(1,binding));
    binding["operation"]="swap";binding["input"]=19;binding["hop"]="10.77.0.1";binding["output"]=20;EXPECT(op(1,binding));
    auto snap=b.snapshot();QTemporaryDir tmp;auto url=QUrl::fromLocalFile(tmp.filePath("labels.ntt"));
    EXPECT(b.save(url));EXPECT(b.open(url));EXPECT(snap==b.snapshot());
    EXPECT(info(1)["bindings"].toList().size()==2);
    b.execute(1,"enable\nconf t\nno mpls label 19\nend\nshow vrf\nshow mpls forwarding-table");
    EXPECT(info(1)["bindings"].toList().size()==1);EXPECT(b.output(1).contains("Push 20,200"));
    b.execute(1,"enable\nconf t\ninterface Gi0/0\nip nat inside\nip helper-address 10.77.0.1\nend");
    EXPECT(b.output(1).contains("Для NAT")&&b.output(1).contains("Для DHCP Relay"));
    auto problem=[&](QString part){
        for(auto item:b.diagnose()){
            auto m=item.toMap();
            if(str(m,"protocol")=="mpls"&&str(m,"part")==part)return m;
        }
        return Map{};
    };
    EXPECT(b.openPreset("20-labels"));b.advance(4*SEC);
    EXPECT(b.diagnose().isEmpty());
    EXPECT(port(4,0,1));b.advance(SEC);
    auto issue=problem("port");
    EXPECT(num(issue,"id")==4&&str(issue,"port")=="Gi0/0"&&str(issue,"extra")=="2");
    EXPECT(port(4,0,2));b.advance(5*SEC);EXPECT(num(info(4),"established")==2);
    EXPECT(!info(4)["mappings"].toList().isEmpty());
    EXPECT(!op(4,{{"action","identifier"},{"ip","224.0.0.1"}}));
    EXPECT(!op(4,{{"action","identifier"},{"ip","192.0.2.2"},{"hold",1}}));
    EXPECT(op(4,{{"action","identifier"},{"ip","192.0.2.2"},{"period",2},{"hold",7},{"keep",9}}));b.advance(10*SEC);
    EXPECT(num(info(4),"period")==2&&num(info(4),"hold")==7&&num(info(4),"keep")==9);
    EXPECT(num(info(4),"established")==2);EXPECT(str(info(4),"identifier")=="192.0.2.2");
    EXPECT(b.configure(4,{{"op","apps"},{"action","settings"},{"ssh",true}}));b.advance(10*SEC);
    EXPECT(num(info(4),"established")==2);
    EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
    auto events=b.events("MPLS",0);
    EXPECT(events.size()==4&&!b.events("LDP",0).empty());
    for(auto e:events){
        auto layers=b.details(num(e.toMap(),"serial"))["layers"].toList();
        EXPECT(layers.size()>=4);EXPECT(str(layers.value(1).toMap(),"name").contains("MPLS"));
        EXPECT(str(layers.value(3).toMap(),"name").contains("ICMP"));
    }
    auto control=b.events("LDP",0);
    if(!control.isEmpty())EXPECT(b.details(num(control.last().toMap(),"serial"))["layers"].toList().size()==4);
    EXPECT(b.configure(5,{{"op","power"}}));b.advance(4*SEC);EXPECT(num(info(4),"established")==1);
    EXPECT(b.configure(5,{{"op","power"}}));b.advance(6*SEC);EXPECT(num(info(4),"established")==2);
    EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(!b.events("MPLS",0).empty());
    snap=b.snapshot();EXPECT(b.save(url));EXPECT(b.open(url));b.advance(8*SEC);
    EXPECT(num(info(4),"established")==2);EXPECT(snap==b.snapshot());
    EXPECT(b.openPreset("21-vrf"));
    EXPECT(b.diagnose().isEmpty());
    EXPECT(port(7,1,0));EXPECT(num(problem("port"),"id")==7);
    EXPECT(port(7,1,1));EXPECT(b.diagnose().isEmpty());
    EXPECT(op(7,{{"action","binding"},{"operation","swap"},{"input",102},{"output",101},{"hop","192.0.3.1"}}));
    EXPECT(str(problem("binding"),"title").contains("замкнутый"));
    EXPECT(op(7,{{"action","binding"},{"operation","pop"},{"input",102},{"hop","192.0.4.2"}}));
    EXPECT(b.diagnose().isEmpty());
    b.browse(1,"10.2.0.8");b.advance(SEC);
    EXPECT(b.webPage(1).contains("Luna"));EXPECT(!b.webPage(1).contains("Atlas"));
    bool swap=false,pop=false,push=false;
    for(auto e:b.events("MPLS",0)){
        auto n=num(e.toMap(),"serial");int before=num(b.hop(n),"parent");
        if(before){
            auto why=str(b.compareFrames(before,n),"reason");
            swap|=why.startsWith("Swap");pop|=why.startsWith("Pop");push|=why.startsWith("Push");
        }
    }
    EXPECT(swap&&pop&&push);
    EXPECT(op(8,{{"action","binding"},{"input",204},{"remove",true}}));
    auto missing=problem("binding");EXPECT(num(missing,"id")==8&&str(missing,"extra")=="204");
    b.browse(3,"10.2.0.8");b.advance(SEC);
    EXPECT(b.webPage(3).contains("Atlas"));EXPECT(!b.webPage(3).contains("Luna"));
    std::cout<<checks<<" provider checks, "<<failures<<" failures\n";
    return failures?1:0;
}
