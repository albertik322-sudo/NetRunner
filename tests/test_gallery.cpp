#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDir>
#include <iostream>

static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    Bridge b(nullptr,true);
    // Optional interoperability fixtures from synthetic networks only.
    // No interface on the host machine is opened.
    const auto args=app.arguments();
    int out=args.indexOf("--pcaps");
    QDir directory;
    if(out>=0){
        auto path=args.value(out+1);
        if(path.isEmpty()||!QDir().mkpath(path))return 2;
        directory.setPath(path);
    }
    auto capture=[&](QString label){
        if(out<0||b.events("",0).isEmpty())return;
        auto path=directory.absoluteFilePath(label+".pcap");
        EXPECT(!QFile::exists(path)&&b.exportFile(QUrl::fromLocalFile(path),0,0));
        // A whole topology sees the same packet on multiple links. Export
        // each active cable too, so stateful analysis has one vantage point.
        EXPECT(directory.mkpath("wires"));
        for(auto raw:b.links()){
            int id=num(raw.toMap(),"id");
            if(id<=0||b.events("",id).empty())continue;
            auto wire=directory.absoluteFilePath("wires/"+label+"-"+QString::number(id)+".pcap");
            EXPECT(!QFile::exists(wire)&&b.exportFile(QUrl::fromLocalFile(wire),0,id));
        }
    };
    auto before=b.snapshot();
    EXPECT(!b.openPreset("../01-campus")&&!b.openPreset("00-other"));
    EXPECT(b.previewPreset("01-campus/../../11-proxy").isEmpty());
    EXPECT(before==b.snapshot());
    for(QString key:{"01-campus","02-coverage","03-reserve","04-lacp","05-assistant","07-cities","08-sites","09-incident","10-standby","11-proxy","12-home","13-dual","14-echo","16-screen","17-dualstack","18-access","19-watch","20-labels","21-vrf","22-ipsec","23-reflector","24-areas","25-natt","26-air","15-office"}){
        if((key=="22-ipsec"||key=="25-natt")&&!vpn::wireAvailable)continue;
        auto demo=b.previewPreset(key);
        EXPECT(!demo.isEmpty());
        EXPECT(b.openPreset(key));EXPECT(b.presetKey()==key);
        EXPECT(b.devices().size()==demo.value("devices").toList().size());
        EXPECT(b.links().size()==demo.value("links").toList().size());
        EXPECT(str(demo,"title")==b.title());
        EXPECT(!b.dirty()&&b.path().isEmpty()&&b.practiceId()==0);
        if(key=="12-home"){
            b.browse(2,"cinema.test");b.advance(SEC);
            EXPECT(str(b.webStatus(2),"status")=="200");
            EXPECT(b.openPreset(key));b.browse(2,"cinema.test");
            b.browse(2,"cinema.test/missing");b.advance(SEC);
            EXPECT(str(b.webStatus(2),"status")=="404");
        }
        auto n=b.add("pc",950,400);EXPECT(n>0&&b.dirty());
        b.undo(false);EXPECT(b.presetKey()==key&&!b.dirty());
        b.advance(42*SEC);
        if(key=="13-dual"||key=="03-reserve"||key=="04-lacp"||key=="08-sites"||key=="10-standby"||key=="07-cities"){
            EXPECT(b.probe(1,2,""));b.advance(SEC);
            if(num(b.probeStatus(),"received")!=1)std::cerr<<"No reply "<<key.toStdString()<<"\n";
            EXPECT(num(b.probeStatus(),"received")==1);
        }
        if(key=="08-sites"){
            b.browse(1,"10.38.2.10");b.advance(2*SEC);
            EXPECT(str(b.webStatus(1),"status")=="200");
        }
        if(key=="16-screen"){
            b.browse(1,"10.16.2.2");b.advance(SEC);
            EXPECT(num(b.firewallInfo(3),"answers")>0&&b.webPage(1).contains("Внешний сайт"));
            EXPECT(b.probe(2,1));b.advance(SEC);EXPECT(num(b.firewallInfo(3),"blocked")>0);
        }
        if(key=="17-dualstack"){
            auto ipv6=b.ipv6Info(2)["ports"].toList().value(0).toMap();
            EXPECT(flag(ipv6,"leased"));
            b.execute(1,"ping -6 "+str(ipv6,"address"));b.advance(SEC);
            EXPECT(flag(b.ipv6Info(1)["ping"].toMap(),"ok"));
        }
        if(key=="18-access"){
            b.browse(1,"https://portal.test");b.advance(SEC);
            EXPECT(flag(b.webStatus(1),"verified"));EXPECT(b.webPage(1).contains("Портал"));
            b.browse(1,"https://archive.test");b.advance(SEC);EXPECT(!flag(b.webStatus(1),"verified"));
            b.execute(1,"ssh student@10.18.2.2\n2406");b.advance(SEC);
            auto term=b.applicationInfo(1)["terminal"].toMap();EXPECT(flag(term,"ask"));
            EXPECT(str(term,"proof")==str(b.applicationInfo(2),"fingerprint"));
            b.execute(1,"yes");b.advance(SEC);b.execute(1,"ipconfig");b.advance(SEC);EXPECT(b.output(1).contains("10.18.2.2"));
        }
        if(key=="19-watch"){
            b.advance(3*SEC);
            EXPECT(b.configure(1,{{"op","snmp"},{"action","start"},{"address","10.19.0.2"},{"index",2},{"interval",1},{"group","lab"}}));
            b.advance(1500*MS);
            EXPECT(flag(b.monitoringInfo(1)["latest"].toMap(),"ok"));
            EXPECT(b.configure(4,{{"op","station"},{"action","watch"},{"target","10.19.0.3"}}));b.advance(2*SEC);
            EXPECT(b.monitoringInfo(1)["latest"].toMap()["in"].toDouble()>100000);
            EXPECT(b.configure(6,{{"op","line"},{"enabled",false}}));b.advance(2*SEC);
            EXPECT(num(b.monitoringInfo(1)["notices"].toList().value(0).toMap(),"kind")==3);
        }
        if(key=="20-labels"){
            EXPECT(num(b.providerInfo(4),"established")==2);
            EXPECT(b.probe(1,2));b.advance(SEC);
            EXPECT(num(b.probeStatus(),"received")==1);
            EXPECT(b.events("MPLS",0).size()==4&&!b.events("LDP",0).empty());
        }
        if(key=="21-vrf"){
            for(int id:{1,3}){
                b.browse(id,"10.2.0.8");b.advance(SEC);
                EXPECT(b.webPage(id).contains(id==1?"Luna":"Atlas"));
                EXPECT(!b.webPage(id).contains(id==1?"Atlas":"Luna"));
            }
            EXPECT(!b.events("MPLS",0).empty());
            EXPECT(b.providerInfo(8)["domains"].toList().size()==2);
        }
        if(key=="22-ipsec"){
            if(vpn::wireAvailable){
                EXPECT(b.events("IKEv2",0).empty());
                b.browse(1,"10.22.2.10");b.advance(2*SEC);
                EXPECT(b.webPage(1).contains("собран"));EXPECT(b.events("IKEv2",0).size()==8);
                EXPECT(!b.events("ESP",0).empty()&&b.events("HTTP",7).empty());
            }
        }
        if(key=="25-natt"){
            auto state=[&](int id){return b.info(id)["tunnels"].toMap()["profiles"].toList().value(0).toMap();};
            auto baseline=b.snapshot();
            EXPECT(str(state(3),"publicIp")=="198.51.100.1"&&!flag(state(3),"ready"));
            EXPECT(str(state(5),"endpoint")=="198.51.100.1");
            auto pick=b.tunnelSuggestion(3,5);
            EXPECT(str(pick,"publicIp")=="198.51.100.1"&&str(pick,"source")=="192.0.2.10");
            b.browse(1,"10.22.2.10");b.advance(SEC);
            EXPECT(b.webPage(1).contains("собран")&&b.events("HTTP",8).empty());
            bool detection=false,auth=false;
            for(auto raw:b.events("IKEv2",8)){
                auto data=b.details(num(raw.toMap(),"serial"))["layers"].toList();
                for(auto layer:data){
                    auto fields=str(layer.toMap(),"fields");
                    detection|=fields.contains("NAT_DETECTION_SOURCE_IP");
                    auth|=fields.contains("Маркер IKE");
                }
            }
            EXPECT(detection&&auth);
            EXPECT(flag(state(3),"localNat")&&flag(state(5),"remoteNat")&&num(state(3),"overhead")==62);
            EXPECT(num(state(5),"actualPort")>=1024&&!b.events("ESP",8).empty());
            for(auto raw:b.events("ESP",8)){
                auto data=b.details(num(raw.toMap(),"serial"))["layers"].toList();
                EXPECT(data.size()==5&&str(data.value(2).toMap(),"name").contains("UDP")&&
                    str(data.value(3).toMap(),"name").contains("NAT-T")&&str(data.value(4).toMap(),"name").contains("ESP"));
            }
            for(auto issue:b.diagnose())EXPECT(str(issue.toMap(),"protocol")!="tunnel");
            EXPECT(b.events("NAT-T",8).empty());
            b.advance(23*SEC);
            EXPECT(b.events("NAT-T",8).size()==1&&num(state(3),"natSent")==1&&num(state(5),"natReceived")==1);
            EXPECT(b.snapshot()==baseline&&!b.dirty());
            EXPECT(b.probe(2,1));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
            auto config=state(3);config.insert({{"op","protocol"},{"kind","tunnel"},{"publicIp","not-an-ip"}});
            EXPECT(!b.configure(3,config));config["publicIp"]="198.51.100.1";config["mtu"]=1439;
            EXPECT(!b.configure(3,config));config["mtu"]=1438;
            EXPECT(b.configure(3,config));
        }
        if(key=="23-reflector"){
            auto state=b.info(3)["bgp"].toMap();
            auto path=state["paths"].toList().value(0).toMap();
            EXPECT(str(path,"originator")=="10.0.0.5"&&str(path,"clusters")=="10.0.0.40");
            EXPECT(str(path,"tags")=="65023:62"&&flag(path,"selected"));
            EXPECT(str(path,"next")=="10.60.2.2"&&str(path,"from")=="10.60.1.2");
            auto update=[&](Map fields){fields["op"]="protocol";fields["kind"]="bgp";return b.configure(4,fields);};
            EXPECT(!update({{"mode","prefix-list"},{"name","ARCHIVE"},{"body","deny 10.62.0.1/24"}}));
            EXPECT(!update({{"mode","prefix-list"},{"name","ARCHIVE"},{"remove",true}}));
            EXPECT(!update({{"mode","neighbor"},{"address","10.60.2.2"},{"asn","65023"},{"maximum",4097}}));
            EXPECT(!update({{"mode","neighbor"},{"address","10.60.2.2"},{"asn","65024"},{"client",true}}));
            EXPECT(!update({{"mode","neighbor"},{"address","10.60.2.2"},{"asn","65023"},{"tag","no-tag"}}));
            EXPECT(update({{"mode","prefix-list"},{"name","ARCHIVE"},{"body","deny 10.62.0.0/24"}}));
            b.advance(SEC);EXPECT(b.info(3)["bgp"].toMap()["paths"].toList().empty());
            EXPECT(update({{"mode","prefix-list"},{"name","ARCHIVE"},{"body","permit 10.62.0.0/24"}}));
            b.advance(SEC);EXPECT(b.info(3)["bgp"].toMap()["paths"].toList().size()==1);
            EXPECT(b.configure(3,{{"op","protocol"},{"kind","bgp"},{"mode","refresh"},{"address","10.60.1.2"}}));
            b.advance(SEC);
            bool seen=false,source=false;
            for(auto raw:b.events("BGP",0)){
                auto hop=b.details(num(raw.toMap(),"serial"));
                for(auto layer:hop["layers"].toList()){
                    auto fields=str(layer.toMap(),"fields");
                    seen|=fields.contains("ROUTE-REFRESH");
                    source|=fields.contains("ORIGINATOR_ID")&&fields.contains("CLUSTER_LIST")&&fields.contains("65023:62");
                }
            }
            EXPECT(seen&&source);
        }
        if(key=="24-areas"){
            b.execute(3,"show ip route");EXPECT(b.output(3).contains("10.62.0.0/16"));
            EXPECT(b.routingInfo(4,"ospf",true)["neighbors"].toList().size()==2);
            EXPECT(!b.events("OSPF",0).isEmpty());
        }
        if(key=="24-areas"||key=="23-reflector"){
            b.browse(1,"10.62.0.10");b.advance(SEC);EXPECT(b.webPage(1).contains("Книга"));
        }
        if(key=="15-office"){
            EXPECT(b.configure(1,{{"op","station"},{"action","measure"},{"target","10.13.0.5"}}));
            b.advance(SEC);EXPECT(str(b.stationInfo(1),"response")=="22.0");
        }
        if(key=="26-air"){
            EXPECT(b.walls().size()==3&&num(b.walls().first().toMap(),"id")==6);
            auto first=b.measure(68,5,2).value(0).toMap();
            EXPECT(flag(first,"available")&&flag(first,"measured")&&num(first,"channel")==6);
            EXPECT(std::abs(first["sinr"].toDouble()-8.3)<.1);
            EXPECT(first["hits"].toList().size()==1&&first["echoes"].toList().size()==1);
            Map noise{{"4",Map{{"dbm",23}}}};
            auto loud=b.previewRadio(68,5,2,noise,b.walls());
            EXPECT(!flag(loud,"available")&&std::abs(loud["sinr"].toDouble()+7.7)<.1);
            EXPECT(loud["totalLevel"]==first["totalLevel"]&&loud["background"]==first["background"]);
            EXPECT(!b.dirty()&&b.measure(68,5,2).value(0).toMap()==first);
#ifdef NETTRACER_WIREGUARD
            EXPECT(b.probe(3,1));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
#endif
            EXPECT(b.applyAirPlan(noise)&&!flag(b.measure(68,5,2).value(0).toMap(),"available"));
            EXPECT(b.applyAirPlan({{"4",Map{{"band",50},{"channel",36}}}}));
            auto clear=b.measure(68,5,2).value(0).toMap();
            EXPECT(flag(clear,"available")&&!flag(clear,"hasInterference")&&clear["sinr"].toDouble()>40);
            b.undo(false);EXPECT(!flag(b.measure(68,5,2).value(0).toMap(),"available"));
            b.undo(false);EXPECT(!b.dirty()&&b.measure(68,5,2).value(0).toMap()==first);
        }
        if(key=="14-echo"){
            EXPECT(b.walls().size()==3);
            auto paths=b.measure(125,45,2).value(0).toMap()["echoes"].toList();
            EXPECT(paths.size()==2&&num(paths.first().toMap(),"id")==5&&num(paths.last().toMap(),"id")==7);
#ifdef NETTRACER_WIREGUARD
            EXPECT(b.probe(3,1));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
#endif
        }
        if(key=="02-coverage"){
            for(int i:{3,4})EXPECT(str(b.info(i)["radio"].toMap(),"state")=="Подключено");
        }
        if(key=="12-home"){
            EXPECT(num(b.info(2)["radio"].toMap(),"frequency")==2437);
            for(int id:{1,2}){
                EXPECT(flag(b.info(id),"bound"));b.browse(id,"cinema.test");b.advance(2*SEC);
                EXPECT(b.webPage(id).contains("Домашний кинотеатр"));
            }
            EXPECT(!b.events("HTTP",0).empty());
        }
        if(key=="11-proxy"){
            b.browse(1,"shelf.test");b.advance(SEC);
            EXPECT(str(b.webStatus(1),"status")=="200"&&!b.events("VLESS",0).empty());
        }
        if(key=="09-incident")EXPECT(str(b.info(1),"ip").startsWith("10.99.0."));
        if(out>=0){
            if(key=="01-campus"){b.probe(1,6);b.advance(SEC);b.browse(1,"lab.local");b.advance(SEC);}
            capture(key);
        }
    }
    if(out>=0){
        EXPECT(b.example(17));
        for(int id:{3,4}){
            EXPECT(b.configure(id,{{"op","switching"},{"part","lacp"},{"mode",id==3?"desirable":"auto"},
                                   {"group",5},{"ports",QStringList{"Gi0/1","Gi0/2"}}}));
        }
        b.advance(12*SEC);
        EXPECT(!b.events("PAgP",0).empty());
        capture("pagp");
        EXPECT(b.example(18));
        EXPECT(b.configure(4,{{"op","port"},{"port","Gi0/1"},{"up",true},{"vlan",1},{"dynamic","auto"}}));
        b.advance(32*SEC);
        EXPECT(!b.events("DTP",0).empty()&&!b.events("VTP",0).empty());
        capture("vlan-advertisements");

        // Synthetic files, PINs and phone audio stay inside the simulation.
        EXPECT(b.example(-1));
        for(auto type:{"pc","server","phone","phone","printer","switch"})b.add(type,0,0);
        auto ip=[](int n){return "192.0.2."+QString::number(n);};
        for(int id=1;id<=5;++id){
            EXPECT(b.configure(id,{{"op","host"},{"ip",ip(id)},{"prefix",24}}));
            EXPECT(b.connectPorts(id,"",6,"","auto",8)>0);
        }
        b.advance(35*SEC);b.clearEvents();
        EXPECT(b.configure(2,{{"op","apps"},{"action","settings"},{"ftp",true},{"telnet",true}}));
        EXPECT(b.configure(2,{{"op","file"},{"name","example.txt"},{"text","Packet lab"}}));
        b.execute(1,"telnet student@"+ip(2));b.execute(1,"2406");b.advance(SEC);
        b.execute(1,"ipconfig");b.advance(SEC);b.execute(1,"exit");b.advance(SEC);
        EXPECT(b.configure(1,{{"op","apps"},{"action","get"},{"address",ip(2)},{"username","student"},
                              {"pin","2406"},{"file","example.txt"}}));
        b.advance(2*SEC);
        EXPECT(str(b.fileData(1,"example.txt"),"text")=="Packet lab");
        EXPECT(!b.events("Telnet",0).empty()&&!b.events("FTP-DATA",0).empty());
        capture("terminal-files");b.clearEvents();
        EXPECT(b.configure(1,{{"op","station"},{"action","print"},{"target",ip(5)},{"value","Packet lab"}}));
        b.advance(SEC);
        EXPECT(b.configure(3,{{"op","station"},{"action","call"},{"target",ip(4)}}));
        b.advance(SEC);
        EXPECT(b.configure(4,{{"op","station"},{"action","end"}}));b.advance(SEC);
        EXPECT(!b.events("IPP",0).empty()&&!b.events("SIP",0).empty()&&!b.events("RTP",0).empty());
        capture("print-call");
        for(int code:{10,11,19,21,39,43}){
            EXPECT(b.example(code));
            if(code==10||code==11){
                for(int n:{4,3})b.execute(n,QString("enable\nconf t\n")+
                    (code==11?"router ospf 8\nnetwork 0.0.0.0 255.255.255.255 area 0":
                              "router rip\nversion 2\nno auto-summary\nnetwork 10.0.0.0\nnetwork 192.168.10.0\nnetwork 192.168.20.0")+"\nend");
            }
            if(code==21){
                EXPECT(b.configure(1,{{"op","host"},{"ip","172.19.11.65"},{"prefix",27},{"gateway","172.19.11.94"}}));
                EXPECT(b.configure(2,{{"op","host"},{"ip","10.88.3.4"},{"prefix",23},{"gateway","10.88.2.254"}}));
                b.execute(3,"enable\nconf t\nint Fa0/1\nswitchport access vlan 76\nint Fa0/2\nswitchport access vlan 96\nint Gi0/1\nswitchport mode trunk\nend");
                b.execute(4,"enable\nconf t\nint Gi0/0\nno sh\nint Gi0/0.8\nencapsulation dot1q 76\nip address 172.19.11.94 255.255.255.224\nint Gi0/0.9\nencapsulation dot1q 96\nip address 10.88.2.254 255.255.254.0\nend");
                EXPECT(!b.grade().contains(false));
            }
            if(code==19){
                EXPECT(b.configure(2,{{"op","services"},{"ntp",true},{"syslog",true},{"tftp",true}}));
                b.execute(1,"tftp 10.3.0.20 get plan.txt");
                b.execute(1,"ntp 10.3.0.20");
                b.execute(1,"syslog 10.3.0.20 interop");
            }
            b.advance(44*SEC);
            b.probe(1,2);b.advance(2*SEC);
            capture("lesson-"+QString::number(code));
        }
    }
    EXPECT(b.example(-1)&&b.presetKey().isEmpty());
    std::cout<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
