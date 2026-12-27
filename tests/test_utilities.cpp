#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    EXPECT(b.example(0));
    QString server="192.168.20.10";
    auto task=[&](int id,QString action,QString dest="",QString data="",Map opts=Map{}){
        opts["op"]="utility";opts["task"]=action;opts["target"]=dest;opts["value"]=data;
        return b.configure(id,opts);
    };
    auto opts=b.info(6)["services"].toMap();
    opts["op"]="services";opts["ntp"]=true;opts["syslog"]=true;opts["tftp"]=true;opts["write"]=true;
    EXPECT(b.configure(6,opts));b.advance(SEC);
    EXPECT(task(1,"ntp",server));EXPECT(task(4,"ntp",server));
    EXPECT(task(4,"collector",server));EXPECT(task(1,"log",server,"Город"));
    EXPECT(task(4,"log",server,"Порт 1"));
    EXPECT(!task(4,"log",server,"Too big",{{"severity",9}}));
    EXPECT(!task(1,"log",server,""));
    EXPECT(!task(1,"log","0.0.0.0","Bad"));
    EXPECT(!task(6,"ntp","192.168.10.11"));
    EXPECT(!task(4,"dns",server,"lab.local"));
    EXPECT(task(1,"dns","","lab.local"));
    EXPECT(!task(1,"dns","","lab.local\nping 1.1.1.1"));
    EXPECT(!task(1,"ntp","127.0.0.1"));
    b.advance(5*SEC);
    EXPECT(b.logText(6).contains("Город"));EXPECT(b.logText(6).contains("Порт 1"));
    EXPECT(b.config(4).contains("ntp server "+server)&&b.config(4).contains("logging host "+server));
    EXPECT(b.info(1)["utilities"].toMap()["peer"]==server);
    for(auto proto:{"NTP","Syslog","DNS"})EXPECT(!b.events(proto,0).empty());
    for(QString op:{"ipconfig","routes","route","trace","ping","arp"}){
        auto before=b.output(1);EXPECT(task(1,op,server));b.advance(2*SEC);EXPECT(b.output(1)!=before);
    }
    EXPECT(task(4,"ping",server));b.advance(SEC);
    EXPECT(b.configure(6,{{"op","file"},{"name","course.txt"},{"text","Проверка передачи."}}));
    EXPECT(task(1,"get",server,"course.txt"));b.advance(SEC);
    EXPECT(str(b.fileData(1,"course.txt"),"text")=="Проверка передачи.");
    EXPECT(!task(1,"get",server,"course.txt"));
    EXPECT(task(1,"get",server,"course.txt",{{"overwrite",true}}));b.advance(SEC);
    EXPECT(!task(4,"backup",server,"../random"));
    EXPECT(!task(1,"backup",server,"test.cfg"));
    EXPECT(task(4,"backup",server,"router.cfg"));b.advance(SEC);
    EXPECT(str(b.fileData(6,"router.cfg"),"text").contains("ntp server"));
    EXPECT(!task(4,"backup",server,"router.cfg"));
    EXPECT(!task(1,"put",server,"missing.txt"));
    EXPECT(b.configure(1,{{"op","file"},{"name","notes.txt"},{"text","Узел 1"}}));
    EXPECT(task(1,"put",server,"notes.txt"));b.advance(SEC);
    EXPECT(str(b.fileData(6,"notes.txt"),"text")=="Узел 1");
    QTemporaryDir tmp;auto url=QUrl::fromLocalFile(tmp.filePath("tools.ntt"));
    auto saved=b.snapshot();EXPECT(b.save(url));EXPECT(b.open(url));b.advance(2*SEC);EXPECT(b.snapshot()==saved);
    EXPECT(b.info(1)["utilities"].toMap()["peer"]==server);
    EXPECT(b.info(4)["utilities"].toMap()["collector"]==server);
    EXPECT(task(4,"log-off"));EXPECT(!b.config(4).contains("logging host"));
    EXPECT(!task(4,"master","","",{{"level","16"}}));
    EXPECT(task(4,"master","","",{{"level","3"}}));EXPECT(b.config(4).contains("ntp master 3"));
    EXPECT(task(1,"ntp-off"));EXPECT(task(4,"ntp-off"));
    EXPECT(!b.config(4).contains("ntp master"));EXPECT(!b.info(1).contains("ntpPeer"));
    EXPECT(b.example(19));EXPECT(b.configure(2,{{"op","services"},{"ntp",true},{"syslog",true},{"tftp",true}}));
    EXPECT(task(1,"get","10.3.0.20","plan.txt"));b.advance(SEC);
    EXPECT(!b.grade().contains(false));
    std::cout<<checks<<" utility checks, "<<failures<<" failures\n";
    return failures?1:0;
}
