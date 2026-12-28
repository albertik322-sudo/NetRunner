#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    for(int id:{1,6,8,28}){
        EXPECT(b.example(id));
        EXPECT(!b.lessonExchange(false).contains("frames"));
        EXPECT(b.events("",0).isEmpty());
        if(id==1){EXPECT(!b.lessonExchange(true).contains("frames"));continue;}
        if(id==6){
            EXPECT(!b.lessonExchange(true).contains("frames"));
            EXPECT(!b.info(1)["ports"].toList()[0].toMap()["dhcp"].toBool());
            EXPECT(b.configure(1,{{"op","host"},{"dhcp",true}}));
        }else{
            if(id==8){
                EXPECT(!b.lessonExchange(true).contains("frames"));
                auto svc=b.info(2)["services"].toMap();
                svc["http"]=true;svc["op"]="services";
                EXPECT(b.configure(2,svc));
            }
            b.browse(1,"lab.local");
        }
        b.advance(SEC);
        if(id==6){
            auto checking=b.lessonExchange(false);
            EXPECT(str(checking,"error").contains("ARP")&&!checking.contains("frames"));
            b.advance(7*SEC);
        }
        QStringList types=id==6?QStringList{"discover","offer","request","grant"}:
            id==8?QStringList{"get","ok"}:QStringList{"ask","answer","syn","synAck","ack","get","ok"};
        auto start=b.events("",0).size();
        int last=0;
        for(bool repeat:{false,true}){
            auto trace=b.lessonExchange(repeat);
            auto frames=trace["frames"].toList();
            EXPECT(frames.size()==types.size());
            if(!repeat){
                EXPECT(b.events("",0).size()==start);
                EXPECT(b.lesson()["inspected"].toList().isEmpty());
            }
            if(frames.size()!=types.size()){
                for(auto v:b.events("",0))std::cerr<<str(v.toMap(),"summary").toStdString()<<"\n";
                continue;
            }
            for(int i=0;i<types.size();++i){
                auto row=frames.at(i).toMap();
                EXPECT(str(row,"kind")==types[i]);
                if(types[i]=="syn")EXPECT(str(row,"summary").contains("ECE, CWR"));
                if(types[i]=="synAck")EXPECT(str(row,"summary").contains("ECE")&&!str(row,"summary").contains("CWR"));
                auto serial=num(row,"serial");
                EXPECT(serial>last);
                last=serial;
                EXPECT(b.hop(serial)["received"].toBool());
                EXPECT(num(b.hop(serial),"a")==1||num(b.hop(serial),"b")==1);
                EXPECT(str(row,"proto")==str(b.hop(serial),"proto"));
                b.inspectPacket(serial);
                if(id==28&&!repeat)EXPECT(b.lesson()["inspected"].toList().size()==(i<2?1:i<5?2:3));
            }
        }
        EXPECT(str(b.lessonExchange(false),"ip").startsWith("192.168.20."));
        EXPECT(b.configure(2,{{"op","power"}}));
        EXPECT(!b.lessonExchange(true).contains("frames"));
    }
    EXPECT(b.example(33));
    auto studioPort=[&]{
        for(auto raw:b.info(3)["ports"].toList()){
            auto port=raw.toMap();
            if(str(port,"name")=="Fa0/4")return str(port,"state");
        }
        return QString{};
    };

    EXPECT(studioPort()=="forwarding");
    EXPECT(b.connectPorts(1,"",3,"Fa0/7","auto",5));
    b.advance(3*SEC);
    EXPECT(b.configure(2,{{"op","radio"},{"enabled",true},{"secure",true},{"ssid","Studio"},{"key","campus-lab"}}));
    b.advance(SEC);
    for(int id:{1,2})EXPECT(b.configure(id,{{"op","host"},{"ip",id==1?"10.7.0.11":"10.7.0.12"},{"gateway","10.7.0.1"},{"dns","10.7.1.10"},{"prefix",24}}));
    EXPECT(b.probe(2,6));
    b.advance(SEC);

    EXPECT(num(b.probeStatus(),"received")>0);
    b.advance(35*SEC);
    EXPECT(b.probe(2,6));b.advance(SEC);

    EXPECT(num(b.probeStatus(),"received")>0);
    EXPECT(b.example(23));
    Map source{{"op","protocol"},{"kind","nat"},{"mode","pat"},{"routed",true},{"sourceNetwork","10.0.0.0"},{"sourcePrefix",24},{"inside","Gi0/0"},{"outside","Gi0/1"}};
    for(auto invalid:QStringList{"not-an-address","10.0.0.10","203.0.113.0","127.0.0.0","224.1.1.0"}){
        auto bad=source;bad["sourceNetwork"]=invalid;
        EXPECT(!b.configure(5,bad));
        EXPECT(str(b.info(5)["nat"].toMap(),"dynamic").isEmpty());
    }
    for(int bits:{-1,0,33}){
        auto bad=source;bad["sourcePrefix"]=bits;EXPECT(!b.configure(5,bad));
    }
    auto rules=b.lesson()["rules"].toList();
    for(int i:{0,1,2,4})b.execute(i==4?3:3+i,str(rules.at(i).toMap(),"hint").section('\n',1));
    EXPECT(b.configure(5,source));
    auto all=b.grade();EXPECT(all.size()==6);EXPECT(!all.contains(false));
    b.undo(false);EXPECT(str(b.info(5)["nat"].toMap(),"dynamic").isEmpty());
    b.undo(true);EXPECT(!b.grade().contains(false));
    std::cout<<checks<<" guided network story checks, "<<failures<<" failures\n";
    return failures?1:0;
}
