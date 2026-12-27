#include "Bridge.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    EXPECT(b.example(26));
    auto original=b.info(1);
    auto before=b.events("",0).size();
    for(bool remote:{false,true}){
        auto data=b.arpWalk(remote);
        auto frames=data["frames"].toList();
        QStringList kinds{"ask","reply","ping","pong","ping","pong"};
        EXPECT(frames.size()==kinds.size());
        for(int i=0;i<kinds.size();++i){
            auto f=frames.value(i).toMap();
            EXPECT(f["kind"]==kinds[i]);
            EXPECT(f["forward"].toBool()==(i%2==0));
            EXPECT(num(f,"attempt")==1+(i>=4));
            EXPECT(num(f,"bytes")>=42);
            if(i==0){
                EXPECT(str(f,"destMac").toLower()=="ff:ff:ff:ff:ff:ff");
                EXPECT(f["target"]==data["neighbor"]);
            }else{
                EXPECT(data["mac"].toString().size()==17);
                EXPECT(data["mac"]==f[i%2?"sourceMac":"destMac"]);
                if(i==1)EXPECT(f["source"]==data["neighbor"]);
                else EXPECT(f[i%2?"source":"target"]==data["destination"]);
            }
        }
        EXPECT((data["neighbor"]!=data["destination"])==remote);
        EXPECT(b.info(1)==original);
        EXPECT(b.events("",0).size()==before);
    }
    auto start=b.snapshot();
    auto first=b.arpPractice(false);
    EXPECT(!first.contains("error"));EXPECT(first["ip"]=="10.0.0.20");
    EXPECT(first["source"]=="10.0.0.10");
    auto rows=first["frames"].toList();
    EXPECT(rows.size()==4);EXPECT(b.count()==4);
    EXPECT(b.lesson()["inspected"].toList().isEmpty());
    QStringList kinds{"ask","reply","ping","pong"};
    for(int i=0;i<4;++i){
        auto f=rows.value(i).toMap();
        EXPECT(f["kind"]==kinds[i]);
        EXPECT(f["forward"].toBool()==(i%2==0));
        EXPECT(f["proto"]==(i<2?"ARP":"ICMP"));
        auto serial=num(f,"serial");
        auto hop=b.hop(serial);
        EXPECT(hop["proto"]==f["proto"]&&flag(hop,"received"));
        EXPECT(num(hop,"a")==1+(i%2));
        EXPECT(i?first["mac"]==f[i%2?"sourceMac":"destMac"]:str(f,"destMac").toLower()=="ff:ff:ff:ff:ff:ff");
        if(i==0||i==2)EXPECT(b.inspectPacket(serial));
        else EXPECT(!b.inspectPacket(serial));
    }
    EXPECT(b.lesson()["inspected"].toList().size()==2);
    auto second=b.arpPractice(true);
    EXPECT(second["mac"]==first["mac"]);
    EXPECT(second["frames"].toList().size()==2);
    EXPECT(b.count()==6);
    EXPECT(b.events("ARP",0).size()==2);
    EXPECT(b.events("ICMP",0).size()==4);
    EXPECT(!b.assess().contains(false));
    EXPECT(num(b.bestResult(),"stars")==3);
    b.clearEvents();
    EXPECT(b.arpPractice(false)["frames"].toList().size()==4);
    EXPECT(num(b.bestResult(),"stars")==3);
    EXPECT(b.configure(2,{{"op","host"},{"ip","10.0.0.78"},{"prefix",24}}));
    EXPECT(b.configure(2,{{"op","name"},{"name","Лена"}}));
    auto other=b.arpPractice(false);
    EXPECT(other["ip"]=="10.0.0.78"&&other["peer"]=="Лена");
    EXPECT(other["frames"].toList().size()==4);
    EXPECT(b.configure(2,{{"op","power"}}));
    EXPECT(b.arpPractice(false).contains("error"));
    EXPECT(b.example(1));
    EXPECT(b.arpPractice(false).contains("error"));EXPECT(b.count()==0);
    // A real 0.9.2 draft. Preserve both the learner's topology and its
    // old assignment identity while presenting the updated instructions.
    auto legacy=QJsonDocument::fromJson(R"old({"code":26,"goal":"Отправьте ping с ПК1 и откройте в журнале кадры ARP и ICMP. Сравните их адреса и назначение.","hintPrice":0,"level":1,"rules":[{"hint":"Отправьте ping 10.0.0.20 из терминала ПК1. В симуляции нажмите на строку ARP. Если адрес уже в кэше, начните задание заново.","id":1,"label":"Откройте кадр ARP возле ПК1","port":"","type":"inspect","value":"ARP"},{"hint":"В режиме симуляции нажимайте «Шаг» до появления ICMP. Откройте запись и найдите тип сообщения.","id":1,"label":"Откройте запрос или ответ ICMP","port":"","type":"inspect","value":"ICMP"},{"hint":"Проверьте оба направления. В терминале отправителя введите ping и IPv4 получателя.","id":1,"label":"Доставьте ping от узла 1 к узлу 2","port":"","type":"ping","value":"2"}],"starter":{"cables":[{"a":1,"b":2,"id":3,"kind":"cross","length":5,"pa":"eth0","pb":"eth0"}],"devices":[{"dhcp":false,"dns":"","gateway":"","id":1,"ip":"10.0.0.10","modules":0,"name":"ПК1","power":true,"prefix":24,"services":{},"type":"pc","x":0,"y":0},{"dhcp":false,"dns":"","gateway":"","id":2,"ip":"10.0.0.20","modules":0,"name":"ПК2","power":true,"prefix":24,"services":{},"type":"pc","x":370,"y":0}],"format":"nettracer","lesson":{},"notes":[],"title":"Что происходит при ping","version":1,"walls":[]},"theory":"Первый запрос ARP получают все соседи. Узел с нужным IP возвращает свой MAC. Теперь можно отправить ему кадр с IP-пакетом и эхо-запросом ICMP. Получатель меняет роли адресов в ответе."})old").toVariant().toMap();
    legacy["used"]=List{0};legacy["inspected"]=List{0};
    start["lesson"]=legacy;
    EXPECT(b.load(start));EXPECT(b.practiceId()==26);
    EXPECT(b.lesson()["goal"]!=legacy["goal"]);
    EXPECT(b.snapshot()["lesson"].toMap()["goal"]==legacy["goal"]);
    EXPECT(b.lesson()["used"].toList().size()==1&&b.lesson()["inspected"].toList().size()==1);
    EXPECT(b.configure(2,{{"op","host"},{"ip","10.0.0.99"},{"prefix",24}}));
    EXPECT(b.checkpointLesson());EXPECT(b.example(1));EXPECT(b.resumeLesson(26));
    EXPECT(b.info(2)["ip"]=="10.0.0.99");
    EXPECT(b.lesson()["inspected"].toList().size()==1);
    EXPECT(b.arpPractice(false)["frames"].toList().size()==4);
    legacy["theory"]="Условие преподавателя";start["lesson"]=legacy;
    EXPECT(b.load(start));EXPECT(b.practiceId()==0);
    EXPECT(b.lesson()["goal"]==legacy["goal"]);
    EXPECT(b.arpPractice(false).contains("error"));
    std::cout<<checks<<" walk checks, "<<failures<<" failures\n";
    return failures?1:0;
}
