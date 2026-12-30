#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <iostream>
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    Bridge b(nullptr,true);QString last;
    QObject::connect(&b,&Bridge::problem,[&](QString s){last=s;});
    QTemporaryDir tmp;
    auto url=[&](QString f){return QUrl::fromLocalFile(tmp.filePath(f));};
    EXPECT(tmp.isValid());
    {
        Bridge setup(nullptr,true),loaded(nullptr,true);
        EXPECT(setup.example(-1));
        int target=setup.add("server",80,90);
        int source=setup.add("pc",230,90);
        EXPECT(target>0&&source>0);
        EXPECT(setup.info(target)["ipv4Ttl"].toInt()==64&&setup.info(source)["ipv4Ttl"].toInt()==128);
        EXPECT(setup.complete(target,"netsh")=="netsh ");
        const auto suggestions=setup.commandList(source,"ping -Q");
        EXPECT(suggestions.size()==1&&suggestions.front().toMap().value("insert")=="ping -Q 0xB8 ");
        setup.execute(target,"ip neigh show");
        EXPECT(setup.output(target).contains("Таблица соседей пуста"));
        const auto initial=setup.snapshot();
        setup.execute(target,"netsh interface ipv4 set global defaultcurhoplimit=39");
        EXPECT(setup.info(target)["ipv4Ttl"].toInt()==39);
        setup.undo(false);
        EXPECT(setup.snapshot()==initial);
        setup.undo(true);
        EXPECT(setup.info(target)["ipv4Ttl"].toInt()==39);
        const auto file=url("TTL сервера.ntt");
        EXPECT(setup.save(file)&&loaded.open(file));
        EXPECT(loaded.info(target)["ipv4Ttl"].toInt()==39&&loaded.info(source)["ipv4Ttl"].toInt()==128);
        loaded.execute(target,"netsh interface ipv4 set global defaultcurhoplimit=64");
        EXPECT(loaded.snapshot()==initial);
        auto ecnMode=[&](){return loaded.info(target).value("tcpOptions").toMap().value("ecn").toInt();};
        EXPECT(ecnMode()==2&&loaded.complete(target,"sysc")=="sysctl "&&loaded.complete(source,"sysc")=="sysc");
        loaded.execute(target,"sysctl -w net.ipv4.tcp_ecn=0");
        EXPECT(ecnMode()==0);
        loaded.undo(false);EXPECT(ecnMode()==2&&loaded.snapshot()==initial);
        loaded.undo(true);EXPECT(ecnMode()==0);
        EXPECT(loaded.configure(target,{{"op","power"}})&&loaded.configure(target,{{"op","power"}}));
        EXPECT(ecnMode()==0);
        auto tcpFile=url("TCP у сервера.ntt");
        EXPECT(loaded.save(tcpFile)&&setup.open(tcpFile));
        EXPECT(setup.info(target).value("tcpOptions").toMap().value("ecn").toInt()==0);
        // A copy gets a new identity and no static address, but the
        // administrator's host policy and time source travel with it.
        EXPECT(setup.configure(target,{{"op","host"},{"ip","192.0.2.11"},{"prefix",24},{"metric",41}}));
        EXPECT(setup.configure(target,{{"op","utility"},{"task","ntp"},{"target","192.0.2.20"}}));
        setup.execute(target,"sysctl -w net.ipv4.ip_default_ttl=39");
        setup.execute(target,"sysctl -w net.ipv4.tcp_timestamps=2");
        setup.execute(target,"sysctl -w net.ipv4.tcp_window_scaling=0");
        setup.execute(target,"sysctl -w net.ipv4.tcp_sack=0");
        setup.execute(source,"netsh interface ipv4 set global defaultcurhoplimit=55");
        const auto policies=setup.info(target).value("tcpOptions").toMap();
        EXPECT((policies==Map{{"ecn",0},{"timestamps",2},{"window_scaling",0},{"sack",0}}));
        auto checkCopy=[&](const List& ids){
            EXPECT(ids.size()==2);
            if(ids.size()!=2)return;
            auto server=setup.info(ids.front().toInt());
            EXPECT(str(server,"type")=="server"&&str(server,"ip").isEmpty());
            EXPECT(num(server,"metric")==41);
            EXPECT(num(server,"ipv4Ttl")==39);
            EXPECT(server.value("tcpOptions").toMap()==policies);
            EXPECT(str(server,"ntpPeer")=="192.0.2.20");
            auto pc=setup.info(ids.back().toInt());
            EXPECT(str(pc,"type")=="pc"&&num(pc,"ipv4Ttl")==55&&!pc.contains("tcpOptions"));
        };
        auto beforeCopy=setup.snapshot();
        auto copies=setup.duplicate({target,source});
        checkCopy(copies);
        EXPECT(str(setup.info(target),"ip")=="192.0.2.11");
        setup.undo(false);EXPECT(setup.snapshot()==beforeCopy);
        setup.undo(true);checkCopy(copies);
        EXPECT(setup.copySelection({target,source})&&setup.example(-1));
        checkCopy(setup.pasteSelection());
        // A terminal command must never make the next save unreadable.
        EXPECT(setup.configure(source,{{"op","host"},{"ip","192.0.2.12"},{"prefix",24}}));
        setup.execute(source,"ntp 192.0.2.20");
        EXPECT(str(setup.info(source),"ntpPeer")=="192.0.2.20");
        const auto client=setup.snapshot();
        for(const auto *command:{"ntp 127.0.0.1","ntp 0.1.2.3","ntp 192.0.2.22 extra"}){
            setup.execute(source,command);
            Network replay;
            EXPECT(setup.snapshot()==client);
            EXPECT(replay.restore(setup.snapshot()));
        }
        EXPECT(setup.configure(target,{{"op","host"},{"ip","192.0.2.11"},{"prefix",24}}));
        EXPECT(setup.configure(target,{{"op","services"},{"ntp",true}}));
        auto master=setup.snapshot();
        setup.execute(target,"ntp 192.0.2.20");
        EXPECT(setup.snapshot()==master&&!setup.info(target).contains("ntpPeer"));
        Network roundTrip;
        EXPECT(roundTrip.restore(setup.snapshot()));
        for(auto bad:{Map{{"ecn",3}},Map{{"sack",2}},Map{{"timestamps",1.5}},Map{{"tcp_autotune",1}},Map{{"ecn","1"}}}){
            auto doc=initial;
            auto devices=doc["devices"].toList();
            auto server=devices.front().toMap();server["tcpOptions"]=bad;
            devices[0]=server;doc["devices"]=devices;
            Network invalid;
            EXPECT(!invalid.restore(doc));
        }
        for(QVariant bad:{QVariant(0),QVariant(256),QVariant("64"),QVariant(1.5)}){
            auto doc=initial;
            auto devices=doc["devices"].toList();
            auto server=devices.front().toMap();server["ipv4Ttl"]=bad;
            devices[0]=server;doc["devices"]=devices;
            Network invalid;
            EXPECT(!invalid.restore(doc));
        }
    }
    {
        // The campus demo, gallery walk-through and a saved user copy can
        // contain the exact same network. Only the entry point differs.
        Bridge campus(nullptr,true);
        const auto copy=url("Копия учебного центра.ntt");
        EXPECT(campus.example(0)&&campus.presetKey()=="demo");
        const auto network=campus.snapshot();
        EXPECT(!campus.openPreset("demo")&&campus.presetKey()=="demo");
        EXPECT(campus.add("pc",860,330)>0);
        campus.undo(false);
        EXPECT(campus.presetKey()=="demo"&&campus.snapshot()==network);
        EXPECT(campus.save(copy)&&campus.open(copy));
        EXPECT(campus.presetKey().isEmpty()&&campus.snapshot()==network);
        EXPECT(campus.openPreset("01-campus")&&campus.presetKey()=="01-campus");
        EXPECT(campus.example(1)&&campus.presetKey().isEmpty()&&campus.practiceId()==1);
        EXPECT(campus.example(-1)&&campus.presetKey().isEmpty());
    }
    {
        auto parse=[](QVariant v){return num(Map{{"bytes",v}},"bytes",-2);};
        EXPECT(parse(1e6)==1000000&&parse(1e8)==100000000&&parse(-1e7)==-10000000);
        EXPECT(parse(0.125)==-2&&parse(10.00000000001)==-2&&parse(true)==-2);
        EXPECT(parse(qQNaN())==-2&&parse(qInf())==-2&&parse(2147483648.)==-2);
        EXPECT(parse(2147483647.)==2147483647&&parse(-2147483648.)==(-2147483647-1));
        EXPECT(parse("1e6")==-2&&parse("1000000")==1000000&&parse("  +10 ")==10);
    }
    {
        Bridge first(nullptr,false,tmp.path());
        EXPECT(first.example(-1));EXPECT(first.add("pc",10,40)>0);first.autosave();
        EXPECT(QDir(tmp.path()).entryList({"recovery*.ntt"}).size()==1);
        {
            Bridge second(nullptr,false,tmp.path());
            EXPECT(second.recovery().isEmpty());EXPECT(second.example(-1));
            second.add("router",40,60);second.add("server",70,90);second.autosave();
            EXPECT(QDir(tmp.path()).entryList({"recovery*.ntt"}).size()==2);
        }
        Bridge recovered(nullptr,false,tmp.path());
        EXPECT(!recovered.recovery().isEmpty());EXPECT(recovered.resolveRecovery(true));
        EXPECT(recovered.path().isEmpty()&&recovered.dirty()&&recovered.devices().size()==2);
        EXPECT(recovered.save(url("восстановлено.ntt")));
        EXPECT(QDir(tmp.path()).entryList({"recovery*.ntt"}).size()==1);
    }
    {
        Bridge restart(nullptr,false,tmp.path());EXPECT(!restart.recovery().isEmpty());
        EXPECT(restart.example(0));EXPECT(restart.save(url("демо.ntt")));
        EXPECT(QDir(tmp.path()).entryList({"recovery*.ntt"}).size()==1);
        EXPECT(restart.resolveRecovery(true));EXPECT(restart.devices().size()==1);
        restart.discardRecovery();
        EXPECT(QDir(tmp.path()).entryList({"recovery*.ntt"}).empty());
    }
    {
        const auto network=url("Два окна.ntt");
        Bridge local(nullptr,false,tmp.path()),peer(nullptr,false,tmp.path()),check(nullptr,true);
        EXPECT(local.example(-1));EXPECT(local.add("pc",10,10)>0);EXPECT(local.save(network));
        EXPECT(peer.open(network));
        EXPECT(local.add("server",160,20)>0);EXPECT(local.save({}));
        auto first=local.snapshot();
        EXPECT(peer.add("router",280,80)>0);auto other=peer.snapshot();
        peer.autosave();
        EXPECT(!peer.save({}));EXPECT(peer.dirty()&&peer.snapshot()==other);
        EXPECT(check.open(network)&&check.snapshot()==first);
        EXPECT(QDir(tmp.path()).entryList({"recovery*.ntt"}).size()==1);
        EXPECT(!peer.save(network));
        EXPECT(peer.save(url("Другая копия.ntt")));
        EXPECT(check.open(url("Другая копия.ntt"))&&check.snapshot()==other);
        EXPECT(check.open(network)&&check.snapshot()==first);
        EXPECT(QDir(tmp.path()).entryList({"recovery*.ntt"}).empty());
        QStringList residual=QDir(tmp.path()).entryList({"*.lock"},QDir::Files|QDir::Hidden);
        EXPECT(!residual.contains("Два окна.ntt.lock"));
        EXPECT(local.add("router",240,150)>0);EXPECT(local.save({}));
        EXPECT(peer.open(network));EXPECT(peer.add("laptop",240,190)>0);EXPECT(peer.save({}));
        EXPECT(check.open(network)&&check.snapshot()==peer.snapshot());
        peer.discardRecovery();local.discardRecovery();
    }
    EXPECT(b.library().size()==54);
    for(int i=0;i<b.library().size();++i){
        EXPECT(b.example(i));auto doc=b.snapshot();EXPECT(b.save(url("Сеть.ntt")));
        EXPECT(b.open(url("Сеть.ntt")));EXPECT(doc==b.snapshot());EXPECT(!b.dirty());
        if(!i)continue;
        auto initial=b.grade();EXPECT(initial.contains(false));
        if(flag(b.lesson(),"exam")){
            EXPECT(b.practiceId()==i&&!initial.contains(true)&&initial.size()==5);
            EXPECT(!b.revealHint(0)); // Solutions and fault injection are in test_exam.
            continue;
        }
        auto hint=[&](int row){auto m=b.lesson()["rules"].toList().at(row).toMap();b.execute(num(m,"id"),str(m,"hint").section('\n',1));};
        switch(i){
            case 1:b.connectPorts(1,"",2,"","auto",5);break;
            case 2:for(int n:{1,2})b.configure(n,{{"op","host"},{"ip",n==1?"192.168.1.10":"192.168.1.20"},{"prefix",24}});break;
            case 3:for(int n:{1,2})b.connectPorts(n,"",3,"","auto",5);break;
            case 4:b.execute(3,"en\nconf t\nint fa0/1\nswitchport access vlan 20\nint fa0/2\nswitchport access vlan 20\nend");break;
            case 5:for(int n:{0,1})EXPECT(b.configure(3,{{"op","port"},{"port",n?"Gi0/1":"Gi0/0"},{"ip",n?"10.0.1.1":"10.0.0.1"},{"prefix",24},{"up",true}}));break;
            case 6:b.configure(1,{{"op","host"},{"dhcp",true}});break;
            case 7:case 8:b.configure(2,{{"op","services"},{"dnsOn",true},{"zone","A lab.local 192.168.20.10"},{"http",true},{"page","test"}});break;
            case 9:b.execute(3,"en\nconf t\nip route 10.0.2.0 255.255.255.0 10.0.1.2");b.execute(4,"en\nconf t\nip route 10.0.0.0 255.255.255.0 10.0.1.1");break;
            case 10:case 11:for(int n:{3,4})b.execute(n,str(b.lesson()["rules"].toList().front().toMap(),"hint").section('\n',1));break;
            case 12:hint(0);break;
            case 13:EXPECT(b.configure(1,{{"op","radio"},{"enabled",true},{"secure",true},{"ssid","Campus"},{"key","campus-lab"}}));break;
            case 14:b.moveItems({Map{{"id",3},{"x",155},{"y",-80}}});break;
            case 15:{
                auto settings=b.info(3)["radio"].toMap();settings["op"]="radio";settings["channel"]=1;
                EXPECT(b.configure(3,settings));break;
            }
            case 16:hint(0);for(int node:{3,4,5})b.execute(node,"enable\nconf t\nspanning-tree mode rapid-pvst\nend");break;
            case 17:hint(0);hint(1);break;
            case 18:b.execute(4,"en\nconf t\nint Gi0/1\nswitchport mode dynamic auto");break;
            case 19:b.configure(2,{{"op","services"},{"ntp",true},{"syslog",true},{"tftp",true}});b.execute(1,"tftp 10.3.0.20 get plan.txt");b.advance(SEC);break;
            case 20:b.execute(3,"en\nconf t\nint Gi0/0\nshutdown\nend");EXPECT(!b.grade()[0].toBool());b.execute(3,"conf t\nint Gi0/0\nno shutdown\nend");b.execute(3,"conf t\naccess-list 101 deny icmp host 10.20.0.10 host 10.30.0.10\naccess-list 101 permit ip any any\nint Gi0/0\nip access-group 101 in\nend");break;
            case 21:b.execute(3,"en\nconf t\nint Gi0/1\nswitchport mode trunk\nend");hint(1);hint(2);break;
            case 22:b.execute(3,"en\nconf t\nint Gi0/0\nip helper-address 10.0.1.10");break;
            case 23:hint(0);hint(1);hint(2);hint(3);b.execute(3,str(b.lesson()["rules"].toList()[4].toMap(),"hint").section('\n',1));break;
            case 24:EXPECT(b.configure(2,{{"op","power"}}));break;
            case 25:EXPECT(b.configure(1,{{"op","host"},{"ip","192.168.7.10"},{"prefix",24}}));break;
            case 26:case 28:{
                if(i==26)b.execute(1,"ping 10.0.0.20");
                else b.browse(1,"lab.local");
                b.advance(2*SEC);
                EXPECT(!b.inspectPacket(0));EXPECT(!b.grade()[0].toBool());
                for(const auto& item:b.events("",0)){
                    int serial=num(item.toMap(),"serial");
                    b.inspectPacket(serial);
                    EXPECT(!b.inspectPacket(serial));
                }
                EXPECT(b.practiceId()==i);
                EXPECT(b.exportTask(url("inspection.ntt")));
                EXPECT(b.save(url("observed.ntt")));EXPECT(b.open(url("inspection.ntt")));
                EXPECT(b.lesson()["inspected"].toList().isEmpty());EXPECT(!b.grade()[0].toBool());
                EXPECT(b.open(url("observed.ntt")));EXPECT(b.practiceId()==i);
                break;
            }
            case 27:EXPECT(b.configure(1,{{"op","host"},{"ip","10.5.0.10"},{"gateway","10.5.0.1"},{"prefix",24}}));break;
            case 29:EXPECT(b.configure(3,{{"op","services"},{"dhcp",true},{"from","10.8.0.104"},{"to","10.8.0.109"},{"prefix",24}}));break;
            case 30:EXPECT(b.configure(1,{{"op","host"},{"ip","192.168.9.28"},{"gateway","192.168.9.1"},{"prefix",27}}));break;
            case 31:EXPECT(b.configure(1,{{"op","host"},{"ip","192.168.20.20"},{"dns","192.168.20.10"},{"prefix",24}}));break;
            case 32:{
                int x=b.add("switch",110,90),a=b.add("laptop",20,90),c=b.add("pc",270,100);
                EXPECT(b.connectPorts(x,"Fa0/4",a,"","auto",8));
                EXPECT(b.connectPorts(c,"",x,"Fa0/7","auto",8));
                EXPECT(!b.grade().first().toBool());
                EXPECT(b.configure(a,{{"op","host"},{"ip","172.18.11.18"},{"prefix",27}}));
                EXPECT(b.configure(c,{{"op","host"},{"ip","172.18.11.1"},{"prefix",27}}));
                break;
            }
            case 33:{
                EXPECT(b.connectPorts(1,"",3,"Fa0/5","auto",5));
                EXPECT(b.configure(2,{{"op","radio"},{"enabled",true},{"secure",true},{"ssid","Studio"},{"key","campus-lab"}}));
                for(int id:{1,2})EXPECT(b.configure(id,{{"op","host"},{"ip",id==1?"10.7.0.25":"10.7.0.44"},{"gateway","10.7.0.1"},{"dns","10.7.1.10"},{"prefix",24}}));
                EXPECT(b.configure(6,{{"op","services"},{"dnsOn",true},{"zone","A portal.test 10.7.1.10"},{"http",true},{"page","Welcome"}}));
                break;
            }
            case 34:{
                EXPECT(!b.configure(4,{{"op","protocol"},{"kind","hsrp"},{"group",7},{"port","Gi0/0"},{"vip","10.16.0.3"}}));
                EXPECT(b.configure(4,{{"op","protocol"},{"kind","hsrp"},{"group",7},{"port","Gi0/0"},{"vip","10.16.0.1"},{"priority",99}}));
                EXPECT(!b.grade().last().toBool());
                EXPECT(b.configure(4,{{"op","protocol"},{"kind","hsrp"},{"group",7},{"port","Gi0/1"},{"vip","10.16.1.1"},{"priority",85}}));
                break;
            }
            case 35:{
                Map params{{"op","protocol"},{"kind","nat"},{"mode","tcp"},{"inside","Gi0/0"},{"outside","Gi0/1"},{"local","10.33.0.10"},{"internal",80},{"global","198.51.100.1"},{"external",8080}};
                EXPECT(b.configure(3,params));b.browse(2,"198.51.100.1:8080");b.advance(SEC);EXPECT(b.webPage(2).contains("Портал бюро"));
                b.execute(2,"curl -I -r 2-4 http://198.51.100.1:8080/");b.advance(SEC);
                EXPECT(b.output(2).contains("HTTP/1.1 200 OK")&&!b.output(2).contains("Content-Range:"));
                bool outsideHead=false,insideHead=false,explained=false;
                for(const auto& event:b.events("HTTP",0)){
                    QString tcp;
                    for(const auto& item:b.details(event.toMap()["serial"].toULongLong())["layers"].toList()){
                        auto layer=item.toMap();
                        auto fields=str(layer,"fields");
                        if(str(layer,"name").contains("TCP"))tcp=fields.section('\n',0,0);
                        if(fields.startsWith("HEAD / HTTP/")&&fields.contains("Range: bytes=2-4")){
                            outsideHead|=tcp.endsWith(" → 8080");
                            insideHead|=tcp.endsWith(" → 80");
                            explained|=str(layer,"why").contains("Range");
                        }
                    }
                }
                EXPECT(outsideHead);EXPECT(insideHead);EXPECT(explained);
                params["external"]=8081;EXPECT(!b.configure(3,params));
                params["external"]=8080;params["remove"]=true;EXPECT(b.configure(3,params));EXPECT(b.grade().contains(false));
                b.undo(false);break;
            }
            case 40:{
                b.advance(8*SEC);EXPECT(b.info(1)["ip"].toString().startsWith("10.99."));
                EXPECT(b.configure(4,{{"op","protection"},{"mode","policy"},{"port","Fa0/2"},{"vlan",1},{"snooping",true},{"dhcpTrusted",true}}));
                b.execute(1,"ipconfig /renew");b.advance(2*SEC);
                EXPECT(b.info(1)["ip"].toString().startsWith("10.99."));
                b.execute(1,"ipconfig /release");b.advance(100*MS);
                b.execute(1,"ipconfig /renew");b.advance(8*SEC);
                EXPECT(b.info(1)["ip"].toString().startsWith("10.40."));
                auto protection=b.info(4)["protection"].toMap();
                EXPECT(!protection["events"].toList().empty()&&!protection["entries"].toList().empty());
                break;
            }
            case 41:{
                EXPECT(b.configure(3,{{"op","protection"},{"mode","policy"},{"port","Fa0/1"},{"vlan",1},{"dai",true},{"source",true}}));
                EXPECT(b.grade().contains(false));
                EXPECT(b.configure(3,{{"op","protection"},{"mode","binding"},{"port","Fa0/2"},{"vlan",1},{"mac",b.info(2)["mac"]},{"ip","10.41.0.2"}}));
                auto prior=b.snapshot();auto findings=b.guardTest(3,"Fa0/1");EXPECT(prior==b.snapshot());
                EXPECT(findings.size()==5&&findings[1].toMap()["stopped"].toBool()&&findings[2].toMap()["stopped"].toBool());
                break;
            }
            case 44:{
                b.execute(5,"en\nconf t\nip dhcp excluded-address 10.44.0.2 10.44.0.20\nip dhcp pool SPACE\nnetwork 10.44.0.0 255.255.255.0\ndefault-router 10.44.0.1\ndns-server 10.44.0.10\nlease 0 2\nend");
                break;
            }
            case 43:{
                EXPECT(!b.grade().value(2).toBool()&&b.grade().value(3).toBool());
                auto v=Map{{"op","protocol"},{"kind","eigrp"},{"action","port"},{"port","Gi0/0"},{"process",120}};
                EXPECT(b.configure(5,v));
                auto initial=b.snapshot();EXPECT(!b.grade().contains(false));EXPECT(initial==b.snapshot());
                // Another solution can choose its own AS and the opposite primary link.
                for(int id:{3,4,5,6})b.execute(id,"en\nconf t\nno router eigrp 120\nrouter eigrp 345\nnetwork 10.43.0.0 0.0.255.255\nend");
                for(int id:{3,6})b.execute(id,"conf t\nint gi0/1\ndelay 100\nend");
                b.advance(10*SEC);
                EXPECT(num(b.routingInfo(5,"eigrp"),"process")==345);
                EXPECT(num(b.routingInfo(3,"eigrp",true),"count")>=3);
                break;
            }
            case 42:{
                EXPECT(b.configure(3,{{"op","protection"},{"mode","policy"},{"port","Fa0/1"},{"vlan",1},{"rate",12},{"bpdu",true}}));
                EXPECT(b.guardTest(3,"Fa0/1").value(3).toMap()["passed"].toInt()==12);
                break;
            }
            case 38:{
                auto settings=b.tunnelSuggestion(3,5);
                EXPECT(!settings.contains("reason"));
                EXPECT(b.tunnelSuggestion(3,4).contains("reason"));
                settings.insert({{"op","protocol"},{"kind","tunnel"},{"protocol",vpn::wireAvailable?"wireguard":"gre"},{"id",1},{"mirror",true},{"peerId",5}});
                auto wrong=settings;wrong["peerId"]=4;auto before=b.snapshot();
                EXPECT(!b.configure(3,wrong));EXPECT(b.snapshot()==before);
                EXPECT(b.configure(3,settings));EXPECT(b.info(5)["tunnels"].toMap()["profiles"].toList().size()==1);
                b.probe(1,2);b.advance(2*SEC);EXPECT(!b.events(vpn::wireAvailable?"WireGuard":"GRE",0).empty());
                b.undo(false);EXPECT(b.snapshot()==before);EXPECT(b.grade().contains(false));b.undo(true);
                break;
            }
            case 39:{
                auto settings=b.info(3)["tunnels"].toMap()["profiles"].toList().value(0).toMap();
                settings["op"]="protocol";settings["kind"]="tunnel";settings["clamp"]=true;
                EXPECT(b.configure(3,settings));
                break;
            }
            case 37:{
                auto update=[&](Map m){m["op"]="protocol";m["kind"]="bgp";return b.configure(3,m);};
                EXPECT(!update({{"mode","process"},{"asn","4294967296"}}));
                EXPECT(update({{"mode","process"},{"asn","65001"}}));
                EXPECT(!update({{"mode","neighbor"},{"address","192.0.2.1"},{"asn","64550"}}));
                EXPECT(update({{"mode","neighbor"},{"address","192.0.2.2"},{"asn","64550"}}));
                EXPECT(!update({{"mode","network"},{"ip","10.37.1.1"},{"prefix",24}}));
                EXPECT(update({{"mode","network"},{"ip","10.37.1.0"},{"prefix",24}}));
                b.advance(3*SEC);
                auto events=b.events("BGP",0);EXPECT(events.size()>=6);
                bool path=false;
                for(auto& raw:events)for(auto field:b.details(num(raw.toMap(),"serial"))["layers"].toList())
                    if(str(field.toMap(),"fields").contains("64550 65002"))path=true;
                EXPECT(path);
                break;
            }
            case 45:b.moveItems({Map{{"id",3},{"x",-80},{"y",160}}});break;
            case 46:{
                EXPECT(b.observeWave("pulse",3,120,0,1.5,1,false));
                EXPECT(b.observeWave("paths",3,120,0,1.5,1,false));
                EXPECT(b.observeWave("slice",3,120,0,.4,1,false));
                EXPECT(b.observeWave("slice",3,120,0,2.1,1,false));
                break;
            }
            case 47:case 48:{
                auto ap=b.info(3)["radio"].toMap();
                ap["op"]="radio";
                if(i==47){ap["band"]=50;ap["width"]=80;ap["channel"]=36;}
                else ap["channel"]=1;
                EXPECT(b.configure(3,ap));
                break;
            }
            case 49:{
                auto ap=b.info(3)["radio"].toMap();ap["op"]="radio";ap["powerDbm"]=16;
                EXPECT(b.configure(3,ap));
                b.moveItems({Map{{"id",3},{"x",0},{"y",180}}});break;
            }
            case 50:b.moveItems({Map{{"id",3},{"x",-120},{"y",-110}}});break;
            case 36:{
                EXPECT(b.configure(3,{{"op","power"}}));EXPECT(b.configure(3,{{"op","module"}}));
                EXPECT(b.configure(3,{{"op","power"}}));EXPECT(b.connectPorts(2,"eth0",3,"eth1","auto",10)>0);
                EXPECT(b.configure(3,{{"op","host"},{"port","eth1"},{"ip","10.35.2.5"},{"prefix",24}}));break;
            }
        }
        auto result=b.grade();
        if(result.empty()||result.contains(false))for(int j=0;j<result.size();++j)if(!result[j].toBool())std::cerr<<"failed step "<<j+1<<" ";
        if(result.empty()||result.contains(false))std::cerr<<"lesson "<<i<<" "<<last.toStdString()<<" "<<b.output(3).toStdString()<<"\n";
        EXPECT(!result.empty()&&!result.contains(false));EXPECT(b.save(url("lab.ntt")));EXPECT(b.open(url("lab.ntt")));EXPECT(b.grade()==result);
    }
    EXPECT(b.example(2));EXPECT(b.revealHint(0));EXPECT(b.revealHint(0));EXPECT(b.lesson()["used"].toList().size()==1);
    EXPECT(!b.revealHint(100));EXPECT(b.configure(1,{{"op","host"},{"ip","192.168.1.10"},{"prefix",24}}));
    EXPECT(b.save(url("working.ntt")));EXPECT(b.exportTask(url("student.ntt")));
    EXPECT(b.open(url("student.ntt")));EXPECT(b.info(1)["ip"].toString().isEmpty());EXPECT(b.lesson()["used"].toList().isEmpty());
    auto inferred=b.inferChecks(url("working.ntt"));EXPECT(inferred.size()==1&&inferred.at(0).toMap()["type"]=="ip");
    EXPECT(b.open(url("working.ntt")));EXPECT(b.lesson()["used"].toList().size()==1);
    EXPECT(b.example(-2));EXPECT(b.info(1)["ip"].toString().isEmpty());EXPECT(b.lesson()["used"].toList().isEmpty());
    EXPECT(b.example(0));EXPECT(b.diagnose().isEmpty());b.play(false,1);b.execute(1,"ping 192.168.20.10");
    EXPECT(b.count()==0);b.step();EXPECT(b.count()==1);b.advance(7*SEC);
    EXPECT(b.output(1).contains("получено = 4"));EXPECT(!b.events("ICMP",0).empty());
    bool causal=false;
    for(auto raw:b.events("ICMP",0)){
        auto m=b.details(num(raw.toMap(),"serial"));if(num(m,"parent"))causal=true;
        EXPECT(m["layers"].toList().size()==3);
    }
    EXPECT(causal);
    bool changedTtl=false,updatedMac=false,echoReply=false;
    for(auto raw:b.events("ICMP",0)){
        int output=num(raw.toMap(),"serial"),input=num(b.hop(output),"parent");
        if(!input)continue;
        auto delta=b.compareFrames(input,output);
        if(str(delta,"node")=="R4"&&str(delta,"reason").contains("TTL")){
            int macs=0;
            for(auto item:delta["rows"].toList()){
                auto field=item.toMap();
                if(str(field,"name")=="TTL")changedTtl=str(field,"before")=="128"&&str(field,"after")=="127";
                if(str(field,"name").startsWith("MAC ")&&flag(field,"changed"))macs++;
                if(str(field,"name").startsWith("IPv4 "))EXPECT(!flag(field,"changed"));
            }
            updatedMac=macs==2;
        }
        if(str(delta,"reason").contains("эхо-ответ"))echoReply=true;
    }
    EXPECT(changedTtl&&updatedMac&&echoReply);EXPECT(b.compareFrames(0,-1).isEmpty());
    EXPECT(b.exportFile(url("traffic.pcap"),0,0));QFile cap(tmp.filePath("traffic.pcap"));EXPECT(cap.open(QIODevice::ReadOnly));EXPECT(cap.read(4).toHex()=="4d3cb2a1");
    b.browse(1,"www.lab.local");b.advance(4*SEC);EXPECT(b.webPage(1).contains("Учебная сеть"));
    EXPECT(b.example(0));b.play(false,1);b.setPaced(true);
    b.captureFilter("ICMP",0);
    EXPECT(!b.probe(1,1));EXPECT(!b.probe(1,3));EXPECT(b.probe(2,7));
    b.step();EXPECT(b.events("ICMP",0).size()==1);EXPECT(!b.events("ARP",0).empty());
    b.advance(5*SEC);
    EXPECT(b.probeStatus()["received"]==1);EXPECT(b.probeStatus()["rtt"].toDouble()>0.);
    EXPECT(b.example(0));EXPECT(b.configure(7,{{"op","power"}}));
    EXPECT(b.probe(2,7));b.advance(5*SEC);EXPECT(b.probeStatus()["received"]==0&&!flag(b.probeStatus(),"running"));
    EXPECT(b.example(0));
    auto before=b.snapshot();auto bad=before;bad["version"]=2;EXPECT(!b.load(bad));EXPECT(before==b.snapshot());
    for(auto key:{"x","power","name","prefix","services","ip","id","type","modules"}){
        bad=before;auto list=bad["devices"].toList();auto m=list[0].toMap();m[key]=List{1,2};
        list[0]=m;bad["devices"]=list;
        EXPECT(!b.load(bad));EXPECT(before==b.snapshot());
    }
    for(auto key:{"lesson","notes","title","devices","cables","format","version"}){
        bad=before;bad[key]=true;
        EXPECT(!b.load(bad));EXPECT(before==b.snapshot());
    }
    EXPECT(!b.configure(1,{{"op","host"},{"ip","256.0.0.1"},{"prefix",24}}));EXPECT(b.snapshot()==before);
    EXPECT(!b.configure(4,{{"op","config"},{"text","ping 1.2.3.4"}}));EXPECT(b.snapshot()==before);
    b.execute(1,"ping lab.local");b.advance(MS);b.browse(1,"lab.local");b.removeItems({1,3,6});b.advance(20*SEC);
    EXPECT(b.devices().size()==4);b.undo(false);EXPECT(b.snapshot()==before);b.undo(true);EXPECT(b.devices().size()==4);
    EXPECT(b.example(-1));EXPECT(b.add("pc",1,2)==1);EXPECT(b.add("pc",3,4)==2);EXPECT(b.connectPorts(1,"",2,"","straight",5)<0);
    EXPECT(b.connectPorts(1,"",2,"","cross",5)>0);EXPECT(b.duplicate({1,2}).size()==2);EXPECT(b.links().size()==2);
    EXPECT(b.copySelection({1,2}));EXPECT(b.example(-1));EXPECT(b.pasteSelection().size()==2);
    EXPECT(b.links().size()==1&&b.devices().size()==2);b.undo(false);EXPECT(b.devices().isEmpty());
    b.undo(true);EXPECT(b.devices().size()==2&&b.links().size()==1);
    EXPECT(b.assign({{"goal","Линия"},{"rules",List{Map{{"type","link"},{"id",1},{"value","2"},{"label","Кабель"}}}}}));EXPECT(b.grade().value(0).toBool());
    EXPECT(b.calculate("192.168.1.8","255.255.255.0")["hosts"]=="254");EXPECT(b.calculate("10.0.0.0","31")["hosts"]=="2");
    EXPECT(b.example(0));
    EXPECT(b.configure(6,{{"op","services"},{"ntp",true},{"syslog",true},{"tftp",true}}));
    EXPECT(b.configure(6,{{"op","file"},{"name","abc.txt"},{"text","Привет!"}}));
    EXPECT(b.save(url("службы.ntt")));EXPECT(b.open(url("службы.ntt")));
    EXPECT(str(b.fileData(6,"abc.txt"),"text")=="Привет!");
    b.execute(1,"ntp 192.168.20.10\nsyslog 192.168.20.10 test\ntftp 192.168.20.10 get abc.txt");
    b.advance(5*SEC);EXPECT(b.dirty());EXPECT(str(b.fileData(1,"abc.txt"),"text")=="Привет!");
    EXPECT(b.logText(6).contains("test"));EXPECT(b.clockText(1).contains("stratum 3"));
    for(QString filter:{"Syslog","NTP","TFTP"})EXPECT(!b.events(filter,0).empty());
    auto packetWith=[&](const QString& protocol,const QString& marker){
        for(const auto& event:b.events(protocol,0))
            for(const auto& item:b.details(event.toMap()["serial"].toULongLong())["layers"].toList()){
                auto layer=item.toMap();
                if(str(layer,"fields").contains(marker))return layer;
            }
        return Map{};
    };
    EXPECT(b.clockText(1).contains("Root Delay"));
    EXPECT(str(packetWith("NTP","Ответ · NTP"),"fields").contains("Root Delay"));
    EXPECT(str(packetWith("NTP","Запрос · NTP"),"why").contains("временный порт"));
    EXPECT(str(packetWith("TFTP","RRQ"),"fields").contains("octet"));
    Map requestFile{{"op","utility"},{"task","get"},{"target","192.168.20.10"},{"value","abc.txt"},
                    {"block","8"},{"window","4"},{"wait","1"},{"tsize",true},{"overwrite",true}};
    EXPECT(b.configure(1,requestFile));b.advance(5*SEC);
    EXPECT(str(b.fileData(1,"abc.txt"),"text")=="Привет!"&&b.output(1).contains("окно 4"));
    requestFile["block"]=7;EXPECT(!b.configure(1,requestFile));
    EXPECT(b.configure(1,{{"op","utility"},{"task","log"},{"target","192.168.20.10"},{"value","office"},{"severity",3}}));
    b.advance(SEC);EXPECT(b.logText(6).contains("Error")&&b.logText(6).contains("office"));
    EXPECT(b.configure(6,{{"op","services"},{"dnsOn",true},{"zone","AAAA box.test 2001:db8:20::10"}}));
    EXPECT(b.configure(1,{{"op","utility"},{"task","dns"},{"value","box.test"},{"record","AAAA"},{"tcp",true}}));
    b.advance(SEC);EXPECT(b.output(1).contains("TCP/53")&&b.output(1).contains("2001:db8:20::10"));
    Map services{{"op","services"},{"dnsOn",true},
        {"zone","A voice.test 192.168.20.10\nSRV _sip._tcp.test 10 5 5060 voice.test 300"}};
    EXPECT(b.configure(6,services));
    auto phoneZone=b.snapshot();
    for(QString invalid:{"SRV _sip._tcp.test 0 0 voice.test","SRV _sip._tcp.test 0 0 65600 voice.test",
                         "SRV _sip._tcp.test -5 0 5060 voice.test","SRV _sip._tcp.test 0 0 5060 voice.test 60 60"}){
        services["zone"]=invalid;
        EXPECT(!b.configure(6,services)&&b.snapshot()==phoneZone);
    }
    b.execute(1,"nslookup -type=SRV _sip._tcp.test");b.advance(SEC);
    EXPECT(b.output(1).contains("10 5 5060 voice.test"));
    auto srv=packetWith("DNS","10 5 5060 voice.test");
    EXPECT(str(srv,"fields").contains("192.168.20.10")&&str(srv,"why").contains("приоритет"));
    EXPECT(str(srv,"why").contains("вес")&&str(srv,"why").contains("порт"));
    const auto previous=b.output(1).size();
    EXPECT(b.configure(1,{{"op","utility"},{"task","dns"},{"value","_sip._tcp.test"},{"record","SRV"},{"tcp",true}}));
    b.advance(SEC);
    auto answer=b.output(1).mid(previous);
    EXPECT(answer.contains("TCP/53")&&answer.contains("10 5 5060 voice.test"));
    EXPECT(b.example(0));EXPECT(b.complete(4,"en")=="enable ");b.execute(4,"en");
    EXPECT(b.complete(4,"sh ip rou")=="show ip route ");EXPECT(b.complete(4,"conf t")=="configure terminal ");
    b.execute(4,"conf t\nint gi0/2\nip address 192.168.10.13 255.255.255.0");
    EXPECT(b.output(4).contains("пересекается"));EXPECT(b.history(4).size()==4);
    EXPECT(b.complete(4,"no sh")=="no shutdown ");
    EXPECT(b.example(-1));
    int ap=b.add("ap",0,0),notebook=b.add("laptop",180,0),pc=b.add("pc",-160,0);
    EXPECT(b.connectPorts(ap,"",pc,"","auto",10)>0);
    EXPECT(b.configure(pc,{{"op","host"},{"ip","10.0.0.1"},{"prefix",24}}));
    EXPECT(b.configure(notebook,{{"op","host"},{"ip","10.0.0.2"},{"prefix",24}}));
    Map profile{{"op","radio"},{"enabled",true},{"secure",true},{"ssid","Lab"},{"key","test-only"},{"channel",6},{"radius",300}};
    EXPECT(b.configure(ap,profile));EXPECT(b.survey(notebook).size()==1);
    auto wrong=profile;wrong["key"]="other-key";
    EXPECT(b.configure(notebook,wrong));b.advance(SEC);
    EXPECT(b.info(notebook)["radio"].toMap()["state"].toString().contains("Неверный"));
    EXPECT(b.probe(notebook,pc));b.advance(4*SEC);EXPECT(b.probeStatus()["received"]==0);
    EXPECT(b.configure(notebook,profile));b.advance(SEC);
    EXPECT(b.info(notebook)["radio"].toMap()["state"]=="Подключено");
    EXPECT(b.probe(notebook,pc));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
    EXPECT(b.save(url("радио.ntt")));EXPECT(b.open(url("радио.ntt")));b.advance(SEC);
    EXPECT(b.links().size()==2&&b.snapshot()["cables"].toList().size()==1);
    EXPECT(b.probe(pc,notebook));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
    b.moveItems({Map{{"id",notebook},{"x",500},{"y",0}}});EXPECT(b.links().size()==1);EXPECT(!b.diagnose().isEmpty());
    b.moveItems({Map{{"id",notebook},{"x",150},{"y",0}}});b.advance(SEC);EXPECT(b.links().size()==2);
    b.configure(ap,{{"op","power"}});EXPECT(b.links().size()==1);
    b.configure(ap,{{"op","power"}});b.advance(SEC);EXPECT(b.links().size()==2);
    b.removeItems({ap});b.advance(SEC);EXPECT(b.links().isEmpty());
    std::cout<<checks<<" checks; failures: "<<failures<<"\n";
    return failures?1:0;
}
