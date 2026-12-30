#include "Bridge.h"
#include <QCoreApplication>
#include <QFile>
#include <QSet>
#include <iostream>
#include <limits>

static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL #"<<id<<" line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)

#include "ChoicePhysics.inc"

// Every built-in task must accept an independent solution. Assertions inspect
// the isolated grader, not an instructor transcript or a "completed" flag.
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    Bridge b(nullptr,true);
    int id=0;
    QSet<int> covered;
    auto start=[&](int code){id=code;EXPECT(b.example(id));EXPECT(b.practiceId()==id);};
    auto pass=[&](){
        auto before=b.snapshot();
        auto result=b.grade();
        if(result.empty()||result.contains(false))std::cerr<<"Exercise "<<id<<" "<<QJsonDocument::fromVariant(result).toJson(QJsonDocument::Compact).toStdString()<<"\n";
        EXPECT(!result.empty()&&!result.contains(false));EXPECT(b.snapshot()==before);
        EXPECT(num(b.rating(result),"stars")==3);
        if(!covered.contains(id))checkPhysical(id,before,result);
        covered.insert(id);
    };
    auto fail=[&](int row=-1){
        auto result=b.grade();
        EXPECT(!result.empty()&&result.contains(false));
        if(row>=0)EXPECT(row<result.size()&&!result[row].toBool());
    };
    auto host=[&](int n,QString ip,int bits=24,QString gw="",QString dns="",QString nic=""){
        EXPECT(b.configure(n,{{"op","host"},{"ip",ip},{"prefix",bits},{"gateway",gw},{"dns",dns},{"port",nic}}));
    };
    auto port=[&](int n,int which,QString ip,int bits=24){
        EXPECT(b.configure(n,{{"op","port"},{"port",QString("Gi0/%1").arg(which)},{"ip",ip},{"prefix",bits},{"up",true}}));
    };
    auto wire=[&](int a,int c,QString pa="",QString pc=""){EXPECT(b.connectPorts(a,pa,c,pc,"auto",6)>0);};
    auto move=[&](int pc,int sw,QString newPort){
        for(auto item:b.links()){
            auto line=item.toMap();int a=num(line,"a"),c=num(line,"b");
            if((a==pc&&c==sw)||(a==sw&&c==pc)){
                b.removeItems({num(line,"id")});wire(pc,sw,"",newPort);return;
            }
        }
        EXPECT(false);
    };
    auto pair=[&](){host(2,"172.21.15.17",23);host(1,"172.21.14.250",23);};
    auto dns=[&](int n,QString zone){EXPECT(b.configure(n,{{"op","services"},{"dnsOn",true},{"zone",zone},{"http",true},{"page","Site"}}));};
    auto pool=[&](int n,QString lo,QString hi,int bits){
        EXPECT(b.configure(n,{{"op","services"},{"dhcp",true},{"from",lo},{"to",hi},{"prefix",bits},{"http",true},{"page","Site"}}));
    };
    auto radio=[&](int n,int channel,QString ssid="LabRoom"){
        auto opts=b.info(n)["radio"].toMap();
        opts.insert({{"op","radio"},{"enabled",true},{"ssid",ssid},{"key","different-pass"},{"secure",true},{"auth","wpa2"},{"channel",channel}});
        EXPECT(b.configure(n,opts));
    };
    auto cli=[&](int n,QString commands){b.execute(n,"enable\nconf t\n"+commands+"\nend");};
    auto listen=[&](){b.advance(2*SEC);for(auto frame:b.events("",0))b.inspectPacket(num(frame.toMap(),"serial"));};
    auto twoLans=[&](){
        port(3,0,"172.19.11.94",27);port(4,1,"10.88.2.254",23);
        host(1,"172.19.11.65",27,"172.19.11.94");host(2,"10.88.3.4",23,"10.88.2.254");
    };
    auto direct=[&](){
        cli(3,"ip route 0.0.0.0 0.0.0.0 10.0.1.2");
        cli(4,"ip route 172.19.11.65 255.255.255.255 10.0.1.1");
    };
    start(1);pair();wire(2,1);pass();
    for(int code:{2,25}){
        start(code);pair();pass();
        host(1,"172.21.15.17",23);fail(0);
        host(1,"172.21.14.1",24);fail();
        host(1,"172.21.15.1",24);fail(); // can ping, but masks disagree
        host(1,"10.10.1.21",30);host(2,"10.10.1.22",30);pass();
        host(1,"192.168.10.87",25);host(2,"192.168.10.88",25);pass();
    }
    start(3);pair();wire(3,1,"Fa0/4");wire(2,3,"","Fa0/7");pass();
    start(4);pair();fail(0);move(1,3,"Fa0/6");move(2,3,"Fa0/7");
    cli(3,"int fa0/6\nswitchport access vlan 213\nint fa0/7\nswitchport access vlan 99");fail(1);
    cli(3,"int fa0/7\nswitchport access vlan 213");pass();
    start(5);
    host(1,"172.30.3.26",28,"172.30.3.30");host(2,"10.24.20.68",26,"10.24.20.126");
    port(3,1,"10.24.20.126",26);port(3,0,"172.30.3.30",28);pass();
    host(1,"172.30.3.26",28,"172.30.3.29");fail(0);
    start(6);host(2,"172.24.6.1",28);pool(2,"172.24.6.4","172.24.6.11",28);
    host(1,"172.24.6.5",28);fail(0);EXPECT(b.configure(1,{{"op","host"},{"dhcp",true}}));pass();
    for(int code:{7,8,28,31}){
        start(code);
        if(id==28){
            port(3,0,"172.30.9.1",26);port(3,1,"172.30.8.65",26);
            host(1,"172.30.9.15",26,"172.30.9.1","172.30.8.67");host(2,"172.30.8.67",26,"172.30.8.65");
        }else{host(1,"172.30.8.119",26,"","172.30.8.67");host(2,"172.30.8.67",26);}
        dns(2,"A custom.test 172.30.8.68");fail();
        dns(2,"A lab.local 172.30.8.68\nA custom.test 172.30.8.67");
        if(id==28||id==8){
            b.browse(1,"custom.test");listen();
            auto trace=b.lessonExchange(false);
            EXPECT(str(trace,"site")=="custom.test"&&trace["frames"].toList().size()==(id==8?2:7));
            EXPECT(b.lessonExchange(true)["frames"].toList().size()==(id==8?2:7));
        }
        pass();
    }
    start(9);twoLans();direct();pass();
    for(int code:{10,11}){
        start(code);twoLans();direct();fail(0);fail(1);
        start(code);twoLans();
        for(int n:{4,3})cli(n,id==11?"router ospf 71\nnetwork 0.0.0.0 255.255.255.255 area 0":
            "router rip\nversion 2\nno auto-summary\nnetwork 10.0.0.0\nnetwork 172.19.0.0");
        pass();
    }
    start(12);
    host(1,"10.52.9.25",26,"10.52.9.62");port(3,0,"10.52.9.62",26);
    cli(3,"access-list 42 permit 10.52.9.0 0.0.0.63\nint Gi0/0\nip nat inside\nint Gi0/1\nip nat outside\nexit\nip nat inside source list 42 interface Gi0/1 overload");
    pass();
    start(13);radio(3,11);radio(1,11);pass();
    start(14);b.moveItems({Map{{"id",3},{"x",171},{"y",-81}}});pass();
    b.moveItems({Map{{"id",1},{"x",229},{"y",-135}}});pass();
    b.moveItems({Map{{"id",1},{"x",10},{"y",10}}});fail(0);
    start(15);radio(4,1,"Other");radio(3,11);radio(1,11);pass();radio(4,10,"Other");fail(1);
    // A silent or far-away AP stops contributing interference, but that
    // does not change the occupied frequency bands in the channel-plan lab.
    start(15);
    auto other=b.info(4)["radio"].toMap();
    other["op"]="radio";other["load"]=0;EXPECT(b.configure(4,other));fail(1);
    other["load"]=55;EXPECT(b.configure(4,other));
    b.moveItems({Map{{"id",4},{"x",10500},{"y",100}}});fail(1);
    other["channel"]=13;EXPECT(b.configure(4,other));pass();
    other["width"]=40;EXPECT(b.configure(4,other));fail(1);
    start(16);
    for(int n:{3,4,5})cli(n,"spanning-tree mode rapid-pvst\nspanning-tree priority "+QString::number((7-n)*4096));
    pass();
    for(int winner:{3,4}){
        start(16);
        for(int n:{3,4,5})cli(n,"spanning-tree mode rapid-pvst");
        fail(0);
        cli(winner,"spanning-tree priority 8192");pass();
    }
    start(17);for(int n:{4,3})cli(n,"interface range Gi0/1 - 2\nchannel-group 6 mode active");pass();
    start(18);cli(3,"vlan 63\nname hall\ninterface Fa0/1\nswitchport access vlan 63");
    cli(4,"interface Fa0/1\nswitchport access vlan 63\ninterface Gi0/1\nswitchport mode dynamic desirable");pass();
    start(19);pair();
    EXPECT(b.configure(2,{{"op","services"},{"ntp",true},{"syslog",true},{"tftp",true}}));
    EXPECT(b.configure(2,{{"op","file"},{"name","room.txt"},{"text","Room map"}}));fail(2);
    b.execute(1,"tftp 172.21.15.17 get room.txt");b.advance(SEC);pass();
    host(1,"172.19.2.1",24);fail(2);
    pair();pass();
    EXPECT(b.configure(2,{{"op","file"},{"name","room.txt"},{"text","New map"}}));fail(2);
    start(20);
    host(2,"10.30.0.59",24,"10.30.0.1");
    cli(3,"access-list 118 deny icmp any host 10.30.0.59\naccess-list 118 permit ip any any\nint Gi0/0\nip access-group 118 in");pass();
    start(21);
    host(1,"172.19.11.65",27,"172.19.11.94");host(2,"10.88.3.4",23,"10.88.2.254");
    cli(3,"int Fa0/1\nswitchport access vlan 76\nint Fa0/2\nswitchport access vlan 96\nint Gi0/1\nswitchport mode trunk");
    cli(4,"int Gi0/0\nno sh\nint Gi0/0.8\nencapsulation dot1q 76\nip address 172.19.11.94 255.255.255.224\nint Gi0/0.9\nencapsulation dot1q 96\nip address 10.88.2.254 255.255.254.0");pass();
    start(22);host(2,"10.0.1.80",24,"10.0.1.1");
    EXPECT(b.configure(2,{{"op","services"},{"dhcp",true},{"from","10.0.0.15"},{"to","10.0.0.95"},{"prefix",24},
        {"gateway","10.0.0.1"},{"dns","10.0.1.80"},{"dnsOn",true},{"zone","A new.test 10.0.1.80"}}));
    cli(3,"int Gi0/0\nip helper-address 10.0.1.80");pass();
    start(23);
    for(auto raw:b.lesson()["rules"].toList()){
        auto m=raw.toMap();
        if(str(m,"type")!="ping")b.execute(str(m,"type")=="aclDrop"?3:num(m,"id"),str(m,"hint").section('\n',1).replace("area 1","area 37"));
    }
    pass();
    start(24);pair();EXPECT(b.configure(2,{{"op","power"}}));pass();
    start(26);pair();b.execute(1,"ping 172.21.15.17");listen();pass();
    start(27);port(3,0,"172.19.11.94",27);host(1,"172.19.11.81",27,"172.19.11.94");pass();
    start(29);
    host(3,"172.18.6.94",27);pool(3,"10.8.0.100","10.8.0.101",24);fail(2);
    pool(3,"172.18.6.77","172.18.6.77",27);fail();
    pool(3,"172.18.6.75","172.18.6.76",27);pass();
    host(1,"172.18.6.79",27);fail(0);
    start(30);
    host(1,"172.31.22.141",27,"172.31.22.158");fail(1);
    port(2,0,"172.31.22.158",27);pass();
    host(1,"172.31.22.141",26,"172.31.22.158");port(2,0,"172.31.22.158",26);fail(0);
    start(32);
    b.add("pc",500,500);int sw=b.add("switch",44,10),first=b.add("pc",65,166),second=b.add("laptop",170,32);
    wire(sw,second,"Fa0/6");wire(first,sw,"","Fa0/4");
    host(first,"172.17.14.126",26);host(second,"172.17.14.66",26);pass();
    start(33);wire(3,1,"Fa0/8");radio(4,11);radio(2,11);
    port(5,0,"10.66.2.254",23);port(5,1,"10.77.1.254");
    host(1,"10.66.2.18",23,"10.66.2.254","10.77.1.48");host(2,"10.66.3.101",23,"10.66.2.254","10.77.1.48");
    host(6,"10.77.1.48",24,"10.77.1.254");dns(6,"A school.example 10.77.1.48");pass();
    start(34);
    for(int n:{0,1})for(int node:{3,4}){
        auto iface=n?"Gi0/1":"Gi0/0";auto vip=n?"10.16.1.254":"10.16.0.254";
        EXPECT(b.configure(node,{{"op","protocol"},{"kind","hsrp"},{"group",7},{"port",iface},{"vip",vip},{"priority",node==3?123:94}}));
        host(1+n,n?"10.16.1.60":"10.16.0.66",24,vip);
    }
    pass();
    // Independent fast HSRPv2 group numbers and an asymmetric return path.
    for(int n:{0,1})for(int node:{3,4}){
        auto iface=n?"Gi0/1":"Gi0/0";auto vip=n?"10.16.1.254":"10.16.0.254";
        EXPECT(b.configure(node,{{"op","protocol"},{"kind","hsrp"},{"group",7},{"port",iface},{"remove",true}}));
        EXPECT(b.configure(node,{{"op","protocol"},{"kind","hsrp"},{"version",2},{"group",n?4095:3210},{"port",iface},
            {"vip",vip},{"priority",node==3?123:94},{"helloMs",n?1000:250},{"holdMs",n?8000:900}}));
    }
    pass();
    cli(4,"int Gi0/0\nno standby 3210\nstandby 3211 ip 10.16.0.254\nstandby 3211 priority 95");
    fail(0);
    start(35);host(1,"10.33.0.147",24,"10.33.0.1");
    EXPECT(b.configure(3,{{"op","protocol"},{"kind","nat"},{"mode","tcp"},{"inside","Gi0/0"},{"outside","Gi0/1"},{"local","10.33.0.147"},{"internal",80},{"global","198.51.100.1"},{"external",9001}}));
    pass();host(1,"10.33.0.150",24,"10.33.0.1");fail(0);
    start(36);
    EXPECT(b.configure(3,{{"op","power"}}));EXPECT(b.configure(3,{{"op","module"}}));EXPECT(b.configure(3,{{"op","module"}}));EXPECT(b.configure(3,{{"op","power"}}));
    wire(3,2,"eth2");host(2,"172.19.20.59",29);host(3,"172.19.20.57",29,"","","eth2");pass();
    // Swapping the cables and addresses is equivalent. Verify that the
    // grader follows the cable instead of assuming PC2 is on eth1.
    start(36);
    EXPECT(b.configure(3,{{"op","power"}}));EXPECT(b.configure(3,{{"op","module"}}));EXPECT(b.configure(3,{{"op","power"}}));
    move(1,3,"eth1");wire(3,2,"eth0");fail(0);
    host(3,"10.35.2.5",24,"","","eth0");host(3,"10.35.1.5",24,"","","eth1");pass();
    host(2,"10.35.1.37");fail(0);
    start(37);
    host(2,"10.37.2.65",24,"10.37.2.1");host(1,"172.31.20.9",25,"172.31.20.1");port(3,0,"172.31.20.1",25);
    for(auto v:{Map{{"mode","process"},{"asn","65001"}},Map{{"mode","neighbor"},{"address","192.0.2.2"},{"asn","64550"}},Map{{"mode","network"},{"ip","172.31.20.0"},{"prefix",25}}}){
        v.insert({{"op","protocol"},{"kind","bgp"}});EXPECT(b.configure(3,v));
    }
    pass();
    start(38);host(2,"10.38.2.115",24,"10.38.2.1");
    auto settings=b.tunnelSuggestion(3,5);
    settings.insert({{"op","protocol"},{"kind","tunnel"},{"protocol",vpn::wireAvailable?"wireguard":"gre"},{"id",8},{"mirror",true},{"peerId",5}});
    EXPECT(b.configure(3,settings));pass();
    start(39);host(2,"10.38.2.210",24,"10.38.2.1");fail(2);
    cli(5,"int Gi0/1\nip unreachables");pass();cli(5,"int Gi0/1\nno ip unreachables");fail(2);
    auto profile=b.info(3)["tunnels"].toMap()["profiles"].toList().value(0).toMap();
    profile.insert({{"op","protocol"},{"kind","tunnel"},{"clamp",true}});
    EXPECT(b.configure(3,profile));pass();
    start(40);host(2,"192.168.58.94",27);pool(2,"192.168.58.71","192.168.58.88",27);
    move(3,4,"Fa0/6");move(2,4,"Fa0/7");
    EXPECT(b.configure(4,{{"op","protection"},{"mode","policy"},{"port","Fa0/7"},{"vlan",1},{"snooping",true},{"dhcpTrusted",true}}));pass();
    EXPECT(b.configure(3,{{"op","power"}}));fail(0);
    start(41);move(1,3,"Fa0/5");
    EXPECT(b.configure(3,{{"op","protection"},{"mode","policy"},{"port","Fa0/5"},{"vlan",1},{"dai",true},{"source",true}}));
    EXPECT(b.configure(3,{{"op","protection"},{"mode","binding"},{"port","Fa0/2"},{"vlan",1},{"mac",b.info(2)["mac"]},{"ip","10.41.0.2"}}));pass();
    start(42);move(1,3,"Fa0/7");
    for(int rate:{8,20,24}){
        EXPECT(b.configure(3,{{"op","protection"},{"mode","policy"},{"port","Fa0/7"},{"vlan",1},{"rate",rate},{"bpdu",true}}));
        if(rate>20)fail(0);else pass();
    }
    start(43);
    for(int n:{3,4,5,6})cli(n,QString("no router eigrp %1").arg(n==5?210:120)+"\nrouter eigrp 259\nnetwork 10.43.0.0 0.0.255.255");
    pass();
    start(44);
    host(3,"10.44.0.64",24,"10.44.0.1");host(6,"10.44.0.65",24,"10.44.0.1");
    dns(6,"A booking.test 10.44.1.5");
    cli(5,"ip dhcp excluded-address 10.44.0.2 10.44.0.10\nip dhcp pool LAB\nnetwork 10.44.0.0 255.255.255.0\ndefault-router 10.44.0.1\ndns-server 10.44.0.65");
    fail(0);cli(5,"ip dhcp excluded-address 10.44.0.64 10.44.0.65");pass();
#include "ChoiceWaves.inc"
    EXPECT(covered.size()==50);
    for(int n=1;n<b.library().size();++n)
        EXPECT(covered.contains(n)!=flag(b.library()[n].toMap(),"exam")); // test_exam covers the other three.

    // Reusing a lesson code must not loosen a teacher's literal criteria.
    start(2);pair();auto doc=b.snapshot();auto custom=doc["lesson"].toMap();
    custom["goal"]="Назначьте адреса из заданного диапазона";doc["lesson"]=custom;
    EXPECT(b.load(doc));EXPECT(!b.practiceId());fail(0);fail(1);
    // Optionally check exported tasks from an older binary, without shipping
    // old diagrams or filenames in NetTracer.
    if(app.arguments().size()==3&&app.arguments().at(1)=="--previous"){
        QFile source(app.arguments().at(2));EXPECT(source.open(QIODevice::ReadOnly));
        auto rows=QJsonDocument::fromJson(source.readAll()).toVariant().toList();
        EXPECT(rows.size()==44||rows.size()==covered.size());
        QSet<int> checked;
        for(const auto& item:rows){
            start(num(item.toMap(),"code"));
            EXPECT(id>=1&&id<=rows.size()&&!checked.contains(id));checked.insert(id);
            auto doc=b.snapshot();auto lesson=item.toMap()["lesson"].toMap();
            lesson["used"]=List{0};doc["lesson"]=lesson;
            EXPECT(b.load(doc));EXPECT(b.practiceId()==id);EXPECT(num(b.lesson(),"edition")==2);EXPECT(b.lesson()["used"].toList()==List{0});
            if(id==2){pair();pass();}
        }
    }
    std::cout<<"Course physics "<<physicalWires<<" wires, "<<physicalRuns<<" changes, "<<brokenRuns<<" disconnections\n";
    EXPECT(brokenRuns==covered.size()&&physicalRuns==brokenRuns*3);
    std::cout<<checks<<" checks for "<<covered.size()<<" exercises, "<<failures<<" failures\n";
    return failures?1:0;
}
