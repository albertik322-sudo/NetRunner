#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    using namespace net::snmp;
    // Interoperability with a stand-alone BER-encoded SNMPv2c GetRequest.
    auto data=QByteArray::fromHex("302602010104067075626c6963a019020101020100020100300e300c06082b060102010101000500");
    auto decode=[](const QByteArray& m){return Message::read(reinterpret_cast<const uint8_t*>(m.data()),size_t(m.size()));};
    auto frame=decode(data);
    EXPECT(frame&&frame->type==Get&&frame->community=="public"&&frame->id==1);
    Message req;req.community="public";req.fields={{oid("1.3.6.1.2.1.1.1.0"),{}}};
    auto raw=req.encode();EXPECT(data==QByteArray(reinterpret_cast<const char*>(raw.data()),qsizetype(raw.size())));
    for(int i=0;i<data.size();++i)EXPECT(!decode(data.left(i)));
    data[1]=char(0x80);EXPECT(!decode(data));
    EXPECT(oid("1.45.0").empty()&&oid("3.1").empty()&&oid("1.3.").empty());
    EXPECT(dotted(oid(".2.4294967295.129"))=="2.4294967295.129");
    Message reply;
    reply.type=Response;reply.id=-12345678;
    reply.fields={{oid("1.3"),Value(Counter64,UINT64_MAX)},{oid("1.4"),Value(Counter,UINT32_MAX)},
        {oid("2.55555"),Value(Integer,uint32_t(-129))},{oid("2.999"),Value(std::string(4096,'w'))},
        {oid("1.39.0.1"),Value(oid("2.4294967295.128.1111111"))}};
    auto blob=reply.encode();auto decoded=Message::read(blob.data(),blob.size());
    EXPECT(decoded&&decoded->fields.size()==5&&decoded->id==reply.id);
    if(decoded)for(size_t i=0;i<reply.fields.size();++i){
        EXPECT(decoded->fields[i].name==reply.fields[i].name);
        EXPECT(decoded->fields[i].value.show()==reply.fields[i].value.show());
    }
    EXPECT(b.example(-1));b.add("pc",-160,0);b.add("switch",0,0);b.add("server",160,0);
    auto ip=[](int id){return "10.19.0."+QString::number(id);};
    auto snmp=[&](int id,Map m){m["op"]="snmp";return b.configure(id,m);};
    auto settings=[&](int id,Map m){m["action"]="settings";return snmp(id,m);};
    auto monitor=[&](int id=1){return b.monitoringInfo(id);};
    auto query=[&](QString obj,int type=0,int id=2,QString group="lab"){
        EXPECT(snmp(1,{{"action","query"},{"method",type},{"address",ip(id)},{"group",group},{"oid",obj}}));
        b.advance(2*SEC);return monitor()["results"].toList();
    };
    auto start=[&](int index,int target=2){
        EXPECT(snmp(1,{{"action","start"},{"address",ip(target)},{"group","lab"},{"index",index},{"interval",1}}));
        b.advance(3300*MS);
    };
    for(int id:{1,3})EXPECT(b.configure(id,{{"op","host"},{"ip",ip(id)},{"prefix",24}}));
    int control=b.connectPorts(1,"",2,"Fa0/1","auto",7);
    int line=b.connectPorts(3,"",2,"Fa0/2","auto",7);
    EXPECT(control>0&&line>0);b.advance(34*SEC);
    auto turn=[&](int cable,bool on){return b.configure(cable,{{"op","line"},{"enabled",on}});};
    auto notices=[&](){return monitor()["notices"].toList();};
    auto now=[&](){return monitor()["latest"].toMap();};
    EXPECT(!settings(2,{{"enabled",true},{"ip","10.19.0.255"}}));
    EXPECT(!settings(2,{{"enabled",true},{"ip",ip(2)},{"vlan",5}}));
    EXPECT(!settings(2,{{"community","bad word"}}));
    EXPECT(settings(1,{{"receiver",true}}));
    EXPECT(settings(2,{{"enabled",true},{"ip",ip(2)},{"vlan",1},{"prefix",24},{"location","Стойка 5"},{"traps",ip(1)}}));
    EXPECT(settings(3,{{"enabled",true},{"location","Склад"},{"allowed",ip(1)}}));
    b.advance(2*SEC);EXPECT(notices().size()==1&&num(notices().first().toMap(),"kind")==1);
    auto snap=b.snapshot();EXPECT(str(query("1.3.6.1.2.1.1.6.0").value(0).toMap(),"value")=="Стойка 5");
    EXPECT(str(query("1.3.6.1.2.1.1.6.0",0,3).value(0).toMap(),"value")=="Склад");
    auto first=query("1.3.6.1.2.1.1",1);EXPECT(first.size()==1&&str(first.first().toMap(),"name")=="sysDescr");
    auto rows=query("1.3.6.1.2.1.1",2);EXPECT(rows.size()==10&&str(rows.at(4).toMap(),"name")=="sysName");
    EXPECT(str(query("1.3.6.1.2.1.1.6.10").value(0).toMap(),"value").contains("экземпляра"));
    EXPECT(str(query("1.3.6.1.2.1.55").value(0).toMap(),"value").contains("объекта"));
    EXPECT(flag(query("2.88",2).value(0).toMap(),"end"));
    EXPECT(query("1.3.6.1.2.1.1.6.0",0,2,"wrong").empty());
    EXPECT(num(monitor(2),"filtered")==2&&!flag(monitor(),"good"));
    EXPECT(!b.events("SNMP",0).empty());EXPECT(b.snapshot()==snap);
    auto names=query("1.3.6.1.2.1.2.2.1.2",3);EXPECT(names.size()==10&&str(names.value(9).toMap(),"name")=="ifDescr.10");
    EXPECT(settings(2,{{"inform",true}}));
    start(2);EXPECT(flag(monitor(),"polling")&&flag(now(),"ok"));
    EXPECT(num(now(),"ports")==10&&num(now(),"oper")==1&&str(now(),"name")=="Fa0/2");
    auto rx=now()["rx"].toULongLong();EXPECT(b.probe(1,3));b.advance(SEC);
    EXPECT(now()["rx"].toULongLong()>rx&&now()["in"].toDouble()>0);
    EXPECT(turn(line,false));b.advance(2*SEC);
    EXPECT(num(now(),"oper")==2&&num(now(),"admin")==1);
    EXPECT(num(notices().value(0).toMap(),"kind")==3&&str(notices().value(0).toMap(),"port")=="Fa0/2");
    EXPECT(flag(notices().value(0).toMap(),"inform")&&num(monitor(2),"confirmed")>=1);
    EXPECT(turn(line,true));b.advance(2*SEC);EXPECT(num(notices().value(0).toMap(),"kind")==4);
    EXPECT(turn(control,false));b.advance(4*SEC);EXPECT(!flag(now(),"ok")&&num(monitor(),"lost")>0);
    EXPECT(turn(control,true));b.advance(40*SEC);EXPECT(flag(now(),"ok"));
    EXPECT(snmp(1,{{"action","stop"}}));auto size=monitor()["samples"].toList().size();
    b.advance(4*SEC);EXPECT(!flag(monitor(),"polling")&&size==monitor()["samples"].toList().size());
    EXPECT(snmp(1,{{"action","clear"}}));EXPECT(notices().empty());
    EXPECT(settings(2,{{"allowed","10.19.1.0/24"}}));
    EXPECT(query("1.3.6.1.2.1.1.6.0").empty());EXPECT(settings(2,{{"allowed","10.19.0.0/24"}}));
    start(11);EXPECT(!flag(now(),"ok")&&str(monitor(),"state").contains("10"));
    EXPECT(snmp(1,{{"action","stop"}}));
    b.execute(2,"enable\nconf t\nvlan 9\nname Staff\nexit\nend");
    EXPECT(settings(2,{{"vlan",9}}));EXPECT(query("1.3.6.1.2.1.1.6.0").empty());
    b.execute(2,"conf t\ninterface Fa0/1\nswitchport mode access\nswitchport access vlan 9\nend");
    b.advance(40*SEC);EXPECT(query("1.3.6.1.2.1.1.6.0").size()==1);
    QTemporaryDir tmp;auto url=QUrl::fromLocalFile(tmp.filePath("monitor.ntt"));
    snap=b.snapshot();EXPECT(b.save(url));EXPECT(b.open(url));EXPECT(snap==b.snapshot());b.advance(35*SEC);
    EXPECT(num(monitor(2),"vlan")==9&&flag(monitor(2),"inform"));start(1);EXPECT(flag(now(),"ok"));
    EXPECT(b.configure(2,{{"op","power"}}));b.advance(4*SEC);EXPECT(!flag(now(),"ok"));
    EXPECT(b.configure(2,{{"op","power"}}));b.advance(37*SEC);EXPECT(flag(now(),"ok"));
    EXPECT(b.example(-1));b.add("pc",0,0);b.add("router",160,0);
    EXPECT(b.configure(1,{{"op","host"},{"ip",ip(1)},{"prefix",24}}));
    EXPECT(b.configure(2,{{"op","port"},{"port","Gi0/0"},{"ip",ip(2)},{"prefix",24},{"up",true}}));
    EXPECT(b.connectPorts(1,"",2,"Gi0/0","auto",8)>0);
    EXPECT(settings(2,{{"enabled",true}}));start(1);
    EXPECT(flag(now(),"ok")&&str(now(),"name")=="Gi0/0");
    b.execute(2,"enable\nconf t\ninterface Gi0/0\nip mtu 1024\nend");b.advance(2*SEC);
    EXPECT(num(now(),"mtu")==1024);
    std::cout<<checks<<" SNMP and SVI checks, "<<failures<<" failures\n";
    return failures?1:0;
}
