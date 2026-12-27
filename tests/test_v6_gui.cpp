#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    EXPECT(b.example(-1));
    b.add("pc",-2,0);b.add("server",1,0);b.add("router",0,0);
    for(int id:{1,2})EXPECT(b.connectPorts(id,"",3,"Gi0/"+QString::number(id-1),"auto",4)>0);
    b.execute(3,"enable\nconf t\nipv6 unicast-routing\ninterface Gi0/0\nipv6 address 2001:db8:10::1/64\nno shutdown\nexit\ninterface Gi0/1\nipv6 address 2001:db8:20::1/64\nipv6 nd managed-config-flag\nno shutdown\nend");
    auto port=[&](int id,int i=0){return b.ipv6Info(id)["ports"].toList().value(i).toMap();};
    auto addr=[&](int id){return str(port(id),"address");};
    auto table=[&](int id){return b.ipv6Info(id)["table"].toList();};
    auto status=[&](int id){return b.ipv6Info(id)["ping"].toMap();};
    auto apply=[&](int id,Map options){options["op"]="ipv6";return b.configure(id,options);};
    Map automatic{{"action","interface"},{"index",0},{"mode",1}};
    for(int id:{1,2})EXPECT(apply(id,automatic));
    EXPECT(num(port(3),"advertise")==1);EXPECT(num(port(3,1),"advertise")==2);
    auto before=b.snapshot();
    b.advance(8*SEC);
    EXPECT(str(port(3),"address")=="2001:db8:10::1"&&str(port(3,1),"address")=="2001:db8:20::1");
    EXPECT(addr(1).startsWith("2001:db8:10:")&&addr(2)=="2001:db8:20::100");
    EXPECT(flag(port(2),"leased")&&!flag(port(1),"leased"));
    EXPECT(str(port(2),"gatewayActive").startsWith("fe80::"));
    EXPECT(!port(3,1)["leases"].toList().isEmpty());
    EXPECT(before==b.snapshot());
    EXPECT(!b.events("NDP",0).isEmpty()&&!b.events("DHCPv6",0).isEmpty());
    b.execute(1,"ping -6 "+addr(2));b.advance(SEC);EXPECT(flag(status(1),"ok"));
    b.execute(1,"ipconfig /6\nroute print -6\nnetsh interface ipv6 show neighbors\ntracert -6 "+addr(2));
    b.advance(SEC);EXPECT(flag(status(1),"trace")&&flag(status(1),"ok"));
    EXPECT(b.output(1).contains("SLAAC")&&b.output(1).contains("fe80::")&&b.output(1).contains("Hop Limit"));
    b.execute(3,"show ipv6 route\nshow ipv6 dhcp binding\nshow ipv6 neighbors\nshow ipv6 interface brief");
    EXPECT(b.output(3).contains("2001:db8:20::100")&&b.output(3).contains("2001:db8:10::/64"));
    for(QString filter:{"NDP","ICMPv6","DHCPv6"}){
        auto list=b.events(filter,0);EXPECT(!list.isEmpty());
        auto event=list.value(0).toMap();
        auto rows=b.details(event["serial"].toULongLong())["layers"].toList();
        EXPECT(rows.size()>=3&&str(rows.value(1).toMap(),"name").contains("IPv6"));
        EXPECT(str(rows.last().toMap(),"name").contains(filter));
    }
    EXPECT(apply(1,{{"action","flush"},{"index",0}}));
    EXPECT(port(1)["neighbors"].toList().isEmpty());
    auto bad=[&](int id,Map m){auto s=b.snapshot();EXPECT(!apply(id,m));EXPECT(s==b.snapshot());};
    Map manual{{"action","interface"},{"mode",2},{"index",0},{"ip","fe80::2"},{"prefix",64}};
    bad(1,manual);manual["ip"]="2001::a::1";bad(1,manual);manual["ip"]="2001:db8:20::abc";bad(3,manual);
    manual["gateway"]="2001:db8:1::1";bad(1,manual);manual["gateway"]="";manual["advertise"]=2;manual["first"]=1;manual["last"]=0;bad(3,manual);
    manual["index"]=562;bad(3,manual);bad(3,automatic);
    Map route{{"action","route"},{"network","2001:db8::"},{"prefix",32},{"hop","2001:db8:10::1"},{"index",0},{"distance",40}};
    EXPECT(apply(1,route));EXPECT(!table(1).isEmpty());
    route["prefix"]=129;bad(1,route);
    QTemporaryDir path;auto url=QUrl::fromLocalFile(path.filePath("IPv6.ntt"));
    before=b.snapshot();EXPECT(b.save(url));EXPECT(b.open(url));EXPECT(before==b.snapshot());
    EXPECT(addr(1).isEmpty()&&addr(2).isEmpty());
    b.advance(8*SEC);EXPECT(!addr(1).isEmpty()&&!addr(2).isEmpty());
    b.execute(2,"ipconfig /release6");b.advance(SEC);
    EXPECT(!flag(port(2),"leased")&&addr(2).isEmpty());
    b.execute(2,"ipconfig /renew6");b.advance(4*SEC);EXPECT(flag(port(2),"leased"));
    EXPECT(apply(1,{{"action","ping"},{"target",addr(2)}}));b.advance(SEC);EXPECT(flag(status(1),"ok"));
    EXPECT(b.configure(2,{{"op","power"}}));EXPECT(!flag(port(2),"online")&&addr(2).isEmpty());
    EXPECT(b.configure(2,{{"op","power"}}));b.advance(10*SEC);EXPECT(flag(port(2),"leased"));
    EXPECT(b.configure(3,{{"op","firewall"},{"defaults",true}}));
    EXPECT(apply(1,{{"action","ping"},{"target",addr(2)}}));b.advance(SEC);EXPECT(flag(status(1),"ok"));
    EXPECT(apply(2,{{"action","ping"},{"target",addr(1)}}));b.advance(4*SEC);EXPECT(!flag(status(2),"ok")&&num(b.firewallInfo(3),"blocked")==1);
    auto broken=b.snapshot();auto devices=broken["devices"].toList();
    auto pc=devices[0].toMap();pc["ipv6"]=Map{{"ports",List{manual}}};devices[0]=pc;broken["devices"]=devices;
    before=b.snapshot();EXPECT(!b.load(broken));EXPECT(before==b.snapshot());
    b.removeItems({1,3});b.advance(600*SEC);
    EXPECT(b.example(-1));b.add("pc",0,0);b.add("pc",300,0);EXPECT(b.connectPorts(1,"",2,"","auto",7)>0);
    manual={{"action","interface"},{"index",0},{"mode",2},{"prefix",64},{"ip","2001:db8:14::2"}};
    EXPECT(apply(1,manual));b.advance(2*SEC);EXPECT(apply(2,manual));b.advance(2*SEC);
    auto issues=b.diagnose();EXPECT(issues.size()==1&&str(issues.value(0).toMap(),"section")=="ipv6");
    EXPECT(num(issues.value(0).toMap(),"id")==2&&str(issues.value(0).toMap(),"port")=="eth0");
    manual["ip"]="2001:db8:14::3";EXPECT(apply(2,manual));b.advance(2*SEC);
    EXPECT(b.diagnose().isEmpty()&&str(b.devices().value(1).toMap(),"ip6")=="2001:db8:14::3");
    std::cout<<checks<<" dual stack checks, "<<failures<<" failures\n";
    return failures?1:0;
}
