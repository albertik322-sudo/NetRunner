#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDataStream>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <iostream>

static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
static void followTransfer(){
    using Bytes=std::vector<uint8_t>;
    TftpTrace tracker;
    Ipv4Hdr request;request.src=Ipv4(0xc0000201);request.dst=Ipv4(0xc6336405);
    auto answer=request;std::swap(answer.src,answer.dst);
    auto read=Bytes{0,1,'p',0,'o','c','t','e','t',0};
    auto data=Bytes{0,3,0,1,1,2,3},ack=Bytes{0,4,0,1};
    auto see=[&](bool reverse,int a,int b,const Bytes& payload,int link=9,int vlan=22,Ns now=SEC){
        return tracker.observe(link,vlan,now,reverse?answer:request,a,b,payload.data(),payload.size());
    };
    EXPECT(!see(true,52000,50001,data));   // arbitrary UDP payload
    EXPECT(see(false,1024,69,read));
    EXPECT(!see(true,52000,1024,data,8)&&!see(true,52000,1024,data,9,23));
    EXPECT(!see(true,52000,1024,Bytes{0,4,0,0})&&!see(true,52000,1024,Bytes{0,3,0,2,1}));
    EXPECT(see(true,52000,1024,data)&&see(false,1024,52000,ack));
    EXPECT(!see(true,52001,1024,data)&&!see(false,1024,52000,data));
    EXPECT(!see(true,52000,1024,data,9,22,302*SEC));
    read[1]=2;
    EXPECT(see(false,50000,69,read)&&see(true,51000,50000,Bytes{0,4,0,0}));
    EXPECT(see(false,50000,51000,data)&&see(true,51000,50000,ack));
    tracker.clear();EXPECT(!see(true,51000,50000,ack));
}
int main(int argc,char** argv){
    followTransfer();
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
    for(QString key:{"01-campus","02-coverage","03-reserve","04-lacp","05-assistant","07-cities","08-sites","09-incident","10-standby","11-proxy","12-home","13-dual","14-echo","16-screen","17-dualstack","18-access","19-watch","20-labels","21-vrf","22-ipsec","23-reflector","24-areas","25-natt","26-air","15-office","28-hidden","29-peering","30-vpnv4","31-ospf6","32-speed","33-pvst","34-relay6","35-filter6","36-half","37-nssa","38-mp6","39-zones","40-prefix","41-shares","42-cells","43-rip","44-quick","45-circuit","46-ports","47-call","48-gre","49-provider","50-native","51-room"}){
        if((key=="22-ipsec"||key=="25-natt")&&!vpn::wireAvailable)continue;
        auto demo=b.previewPreset(key);
        if(demo.isEmpty()){
            QFile source(":/presets/"+key+".ntt");Network check;
            if(source.open(QFile::ReadOnly)&&!check.restore(QJsonDocument::fromJson(source.readAll()).object().toVariantMap()))
                std::cerr<<key.toStdString()<<" "<<check.error.toStdString()<<"\n";
        }
        EXPECT(!demo.isEmpty());
        EXPECT(b.openPreset(key));EXPECT(b.presetKey()==key);
        EXPECT(b.devices().size()==demo.value("devices").toList().size());
        EXPECT(b.links().size()==demo.value("links").toList().size());
        EXPECT(str(demo,"title")==b.title());
        EXPECT(!b.dirty()&&b.path().isEmpty()&&b.practiceId()==0);
        if(key=="12-home"){
            b.browse(2,"cinema.test");b.advance(SEC);
            EXPECT(str(b.webStatus(2),"state")=="wait");b.advance(8*SEC);
            EXPECT(str(b.webStatus(2),"status")=="200");
            EXPECT(b.openPreset(key));b.browse(2,"cinema.test");
            b.browse(2,"cinema.test/missing");b.advance(9*SEC);
            EXPECT(str(b.webStatus(2),"status")=="404");
        }
        auto n=b.add("pc",950,400);EXPECT(n>0&&b.dirty());
        b.undo(false);EXPECT(b.presetKey()==key&&!b.dirty());
        if(key=="48-gre")EXPECT(b.setTraceLimit(10000));
        b.advance(42*SEC);
        if(key=="13-dual"||key=="03-reserve"||key=="04-lacp"||key=="08-sites"||key=="10-standby"||key=="07-cities"){
            EXPECT(b.probe(1,2,""));b.advance(SEC);
            if(num(b.probeStatus(),"received")!=1)std::cerr<<"No reply "<<key.toStdString()<<"\n";
            EXPECT(num(b.probeStatus(),"received")==1);
        }
        if(key=="07-cities"){
            auto doc=b.snapshot();
            EXPECT(num(b.info(7),"transitNs")==2000000&&num(b.info(8),"transitNs")==4500000);
            b.browse(1,"10.37.2.10");b.advance(SEC);
            EXPECT(str(b.webStatus(1),"status")=="200"&&b.webPage(1).contains("Казани"));
            auto warm=[&](){
                EXPECT(b.probe(1,2));b.advance(100*MS);
                auto p=b.probeStatus();EXPECT(num(p,"received")==1&&!num(p,"arpNs"));
                return p["rttNs"].toULongLong();
            };
            auto rtt=warm();
            EXPECT(rtt>12*MS&&rtt<13*MS);
            auto settings=b.info(8)["physical"].toMap(),via=settings["transit"].toMap();
            via["fiberKm"]=510;settings["transit"]=via;settings["op"]="physical";
            EXPECT(b.configure(8,settings));EXPECT(warm()==rtt+2*MS);
            via["fiberKm"]=306;settings["transit"]=via;
            EXPECT(b.configure(8,settings)&&b.snapshot()==doc&&warm()==rtt);
            std::cout<<"Intercity BGP RTT: "<<rtt<<" / "<<rtt+2*MS<<" ns\n";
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
        if(key=="21-vrf"||key=="30-vpnv4"){
            for(int id:{1,3}){
                b.browse(id,"10.2.0.8");b.advance(SEC);
                EXPECT(b.webPage(id).contains(id==1?"Luna":"Atlas"));
                EXPECT(!b.webPage(id).contains(id==1?"Atlas":"Luna"));
            }
            EXPECT(!b.events("MPLS",0).empty());
            EXPECT(b.providerInfo(8)["domains"].toList().size()==2);
        }
        if(key=="30-vpnv4"){
            auto vpn=[&](int id){return b.providerInfo(id);};
            auto paths=[&](){int count=0;for(auto entry:vpn(5)["routes"].toList())count+=flag(entry.toMap(),"vpn");return count;};
            auto change=[&](QString rd,QString rt){
                return b.configure(5,{{"op","mpls"},{"action","vpn"},{"vrf","Luna"},{"rd",rd},{"imports",rt},{"exports","65000:100"}});
            };
            auto start=b.snapshot();
            EXPECT(num(vpn(5),"vpnActive")==1&&num(vpn(8),"vpnTotal")==4&&paths()==2);
            EXPECT(num(vpn(6),"vpnTotal")==0&&num(vpn(7),"established")==2);
            EXPECT(!change("10.255.0.5:200","65000:100")&&!change("10.255.0.5:100","65000:7000000000"));
            EXPECT(b.connectPorts(5,"Loopback0",8,"Gi0/3","cross")<0);
            EXPECT(!b.configure(5,{{"op","port"},{"port","Loopback0"},{"ip","10.100.0.1"},{"prefix",24},{"up",true}}));
            EXPECT(b.snapshot()==start);
            EXPECT(change("10.255.0.5:100","65000:999"));b.advance(SEC);
            EXPECT(paths()==1&&num(vpn(5),"vpnTotal")==4);
            EXPECT(b.probe(1,2));b.advance(2*SEC);EXPECT(num(b.probeStatus(),"received")==0);
            EXPECT(b.probe(3,4));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
            EXPECT(change("10.255.0.5:100","65000:100"));b.advance(SEC);
            EXPECT(start==b.snapshot()&&paths()==2);
            EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
            EXPECT(b.configure(9,{{"op","line"},{"enabled",false}}));b.advance(3*SEC);
            EXPECT(num(vpn(8),"vpnTotal")==3);
            EXPECT(b.configure(9,{{"op","line"},{"enabled",true}}));b.advance(2*SEC);
            EXPECT(num(vpn(8),"vpnTotal")==4);
            capture("vpnv4-restore");
            EXPECT(b.load(start));b.advance(19*SEC);
            EXPECT(paths()==2&&start==b.snapshot());
            EXPECT(b.configure(5,{{"op","loopback"},{"number",1}}));
            EXPECT(b.configure(5,{{"op","port"},{"port","Loopback1"},{"ip","10.255.1.5"},{"prefix",32},{"up",true}}));
            auto edited=b.snapshot();EXPECT(b.load(edited));b.advance(18*SEC);
            EXPECT(edited==b.snapshot()&&paths()==2);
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
            // The browser closes its pooled connection after 5 s. The FIN/ACK
            // also refresh the NAT mapping, so the 20 s idle timer starts there.
            b.advance(23*SEC);EXPECT(b.events("NAT-T",8).empty()&&!num(state(3),"natSent"));
            b.advance(4*SEC);
            EXPECT(b.events("NAT-T",8).size()==1&&num(state(3),"natSent")==1&&num(state(5),"natReceived")==1);
            EXPECT(b.snapshot()==baseline&&!b.dirty());
            EXPECT(b.probe(2,1));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
            auto config=state(3);config.insert({{"op","protocol"},{"kind","tunnel"},{"publicIp","not-an-ip"}});
            EXPECT(!b.configure(3,config));config["publicIp"]="198.51.100.1";config["mtu"]=1439;
            EXPECT(!b.configure(3,config));config["mtu"]=1438;
            EXPECT(b.configure(3,config));
        }
        if(key=="28-hidden"){
            EXPECT(b.info(1)["radio"].toMap()["hiddenPeers"].toList().size()==2);
            EXPECT(b.probe(2,4));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
            EXPECT(b.probe(3,4));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
        }
        if(key=="39-zones"){
            auto counters=[&](){return b.info(2)["dnsStats"].toMap();};
            auto status=[&](QString metric){return num(counters(),metric);};
            auto svc=[&](int id){return b.info(id)["services"].toMap();};
            auto snap=b.snapshot();
            EXPECT(str(svc(3),"dnsOrigin")=="."&&str(svc(2),"dnsMode")=="recursive");
            auto invalid=[&](int id,QString k,QString value){
                auto x=svc(id);x["op"]="services";x[k]=value;
                EXPECT(!b.configure(id,x));EXPECT(snap==b.snapshot());
            };
            invalid(4,"zone","A store.local 192.0.2.33");
            invalid(3,"dnsOrigin","a...z");
            for(QString bad:{"","192.0.2.281","fe80::a","ff02::1","224.10.3.8","--help"})invalid(2,"dnsRoots",bad);
            auto cmd=[&](int id,QString text){b.execute(id,text);b.advance(200*MS);};
            cmd(1,"nslookup portal.office.test");
            EXPECT(b.output(1).contains("192.0.2.16")&&status("steps")==3&&status("redirects")==2);
            EXPECT(counters()["trace"].toStringList().join(" ").contains("2001:db8:3::14"));
            cmd(1,"nslookup -norecurse portal.office.test 192.0.2.13");
            EXPECT(b.output(1).contains("REFERRAL")&&b.output(1).contains("ns.test"));
            cmd(1,"nslookup portal.office.test");
            EXPECT(status("hits")==1&&status("steps")==3);
            cmd(1,"nslookup -vc www.office.test");
            EXPECT(b.output(1).contains("TCP/53")&&b.output(1).contains("CNAME")&&status("steps")==4);
            cmd(2,"dnsstat");EXPECT(b.output(2).contains("portal.office.test"));
            b.browse(1,"portal.office.test");b.advance(SEC);
            EXPECT(str(b.webStatus(1),"status")=="200"&&b.webPage(1).contains("Портал офиса"));
            EXPECT(b.snapshot()==snap);
            cmd(2,"dnsstat -flush");EXPECT(counters()["trace"].toStringList().isEmpty());
            cmd(1,"nslookup missing.office.test");EXPECT(b.output(1).contains("NXDOMAIN")&&status("steps")==7);
            auto old=svc(2);old["op"]="services";old["dnsMinimise"]=false;
            EXPECT(b.configure(2,old));b.advance(SEC);
            cmd(1,"nslookup portal.office.test");
            EXPECT(status("steps")==3&&!status("hits"));
            EXPECT(counters()["trace"].toStringList().join(" ").count("portal.office.test")==4);
            EXPECT(!b.events("DNS",9).empty());
        }
        if(key=="38-mp6"){
            auto state=[&](){return b.routingInfo(3,"bgp/6/0",true);};
            auto paths=[&](){return state()["paths6"].toList();};
            auto peer=[&](){return state()["peers"].toList().value(0).toMap();};
            bool cached[2]={};
            auto http=[&](bool ipv6){
                b.browse(1,ipv6?"http://[2001:db8:62::10]":"10.62.0.10");b.advance(2*SEC);
                auto status=b.webStatus(1);
                EXPECT(b.webPage(1).contains("Портал партнёра")&&str(status,"state")=="ok");
                EXPECT(str(status,"family")==QString(ipv6?"IPv6":"IPv4")&&str(status,"status")==QString(cached[ipv6]?"304":"200"));
                EXPECT(flag(status,"cached")==cached[ipv6]);cached[ipv6]=true;
            };
            auto update=[&](Map fields){fields["op"]="protocol";fields["kind"]="bgp";return b.configure(4,fields);};
            auto k=paths().value(0).toMap();
            EXPECT(flag(peer(),"family6")&&num(peer(),"received")==1&&num(peer(),"received6")==1);
            EXPECT(str(k,"network")=="2001:db8:62::/64"&&str(k,"asPath")=="65062");
            EXPECT(str(k,"next")=="2001:db8:31::2"&&str(k,"linkLocal").startsWith("fe80:")&&flag(k,"selected"));
            auto time=num(peer(),"uptime");
            http(true);http(false);
            EXPECT(update({{"mode","prefix-list"},{"name","PORTAL6"},{"ipv6",true},{"body","deny 2001:db8:62::/64"}}));
            b.advance(SEC);
            EXPECT(paths().isEmpty()&&num(peer(),"received")==1&&num(peer(),"uptime")>time);
            http(false);
            EXPECT(update({{"mode","prefix-list"},{"name","PORTAL6"},{"ipv6",true},{"body","permit 2001:db8:62::/64"}}));
            b.advance(SEC);EXPECT(paths().size()==1);
            EXPECT(update({{"mode","neighbor"},{"address","10.31.0.1"},{"asn","65061"},{"self",true},{"self6",false}}));
            b.advance(SEC);
            k=paths().value(0).toMap();
            EXPECT(str(k,"next")=="2001:db8:45::2"&&str(k,"linkLocal").isEmpty()&&!flag(k,"resolved"));
            EXPECT(str(k,"explanation").contains("next-hop-self")&&!flag(k,"selected"));
            bool issue=false;
            for(auto d:b.diagnose())if(str(d.toMap(),"part")=="paths6"&&str(d.toMap(),"title").contains("NEXT_HOP"))issue=true;
            EXPECT(issue);
            EXPECT(update({{"mode","neighbor"},{"address","10.31.0.1"},{"asn","65061"},{"self",true},{"self6",true}}));
            b.advance(SEC);http(true);
            EXPECT(b.configure(3,{{"op","protocol"},{"kind","bgp"},{"mode","refresh"},{"address","10.31.0.2"}}));
            b.advance(SEC);
            bool seen=false,reply=false,withdraw=false,offered=false;
            for(auto raw:b.events("BGP",7)){
                auto hop=b.details(num(raw.toMap(),"serial"));
                for(auto layer:hop["layers"].toList()){
                    auto fields=str(layer.toMap(),"fields");
                    seen|=fields.contains("ROUTE-REFRESH")&&fields.contains("AFI 2 / SAFI 1");
                    offered|=fields.contains("OPEN")&&fields.contains("IPv6 unicast");
                    reply|=fields.contains("MP_REACH_NLRI")&&fields.contains("2001:db8:62::/64")&&fields.contains("Link-local fe80:");
                    withdraw|=fields.contains("MP_UNREACH_NLRI")&&fields.contains("2001:db8:62::/64");
                }
            }
            EXPECT(seen&&reply&&withdraw&&offered);
        }
        if(key=="37-nssa"){
            auto translator=[&](int id){return b.routingInfo(id,"ospf",true)["translators"].toList().value(0).toMap();};
            auto route=[&](int id){
                for(auto raw:b.routingInfo(id,"ospf",true)["learned"].toList())
                    if(str(raw.toMap(),"prefix")=="10.62.0.0/24")return raw.toMap();
                return Map{};
            };
            auto hasLsa=[&](int id,QString filter,QString src){
                for(auto raw:b.routingInfo(id,"ospf-db/"+filter)["records"].toList()){
                    auto row=raw.toMap();
                    if(str(row,"source")==src&&str(row,"detail").contains("10.255.0.5"))return true;
                }
                return false;
            };
            auto link=[&](int id,bool up){
                EXPECT(b.configure(id,{{"op","line"},{"enabled",up}}));b.advance(7*SEC);
            };
            auto page=[&](){b.browse(1,"10.62.0.10");b.advance(SEC);EXPECT(b.webPage(1).contains("Склад филиала"));};
            b.advance(8*SEC);
            EXPECT(!flag(translator(4),"active")&&flag(translator(6),"active"));
            EXPECT(str(route(4),"code")=="O N2"&&str(route(3),"code")=="O E2");
            EXPECT(str(route(3),"next")=="10.60.1.2"&&hasLsa(3,"5/0/0","10.0.0.6"));
            EXPECT(hasLsa(4,"7/0/10","10.0.0.5")&&!hasLsa(4,"5/0/10","10.0.0.6"));
            page();
            link(9,false);
            EXPECT(str(route(3),"next")=="10.63.1.2");page();
            link(9,true);
            EXPECT(str(route(3),"next")=="10.60.1.2");
            link(12,false);
            EXPECT(flag(translator(4),"active")&&hasLsa(3,"5/0/0","10.0.0.4"));page();
            link(12,true);b.advance(48*SEC);
            EXPECT(!flag(translator(4),"active")&&hasLsa(3,"5/0/0","10.0.0.6"));
            page();
        }
        if(key=="36-half"){
            auto lab=[&](int mode){
                EXPECT(b.openPreset(key));b.advance(SEC);
                auto spec=b.info(3)["physical"].toMap();
                EXPECT(num(spec,"duplex")==1&&flag(b.speedInfo(2),"enabled"));
                spec["op"]="physical";spec["duplex"]=mode;
                EXPECT(b.configure(3,spec));
                b.advance(100*MS);b.clearEvents();
                b.execute(1,"iperf3 -c 192.0.2.20 -n 128K");
                for(int i=0;i<120&&flag(b.speedInfo(1),"active");++i)b.advance(100*MS);
                b.advance(100*MS);
                auto m=b.speedInfo(1),line=b.info(3);
                auto stats=line["collisionStats"].toList();
                int collisions=0;
                for(auto row:stats)collisions+=num(row.toMap(),"collisions");
                if(mode==1){
                    EXPECT(collisions>0&&num(stats.first().toMap(),"collisions")==num(stats.last().toMap(),"collisions"));
                    EXPECT(num(stats.first().toMap(),"retries")==num(stats.first().toMap(),"collisions"));
                    EXPECT(num(stats.last().toMap(),"retries")==num(stats.last().toMap(),"collisions"));
                }
                if(mode<2){
                    EXPECT(flag(m,"complete")&&num(m,"received")==131072);
                    EXPECT(num(line,"errors")==0&&!num(line,"discarded"));
                }else EXPECT(num(line,"errors")>0&&collisions>0);
            };
            for(int mode:{0,2,3,1})lab(mode);
        }
        if(key=="35-filter6"){
            auto filter=[&](){return b.access6Info(3,"GUEST6")["entries"].toList();};
            EXPECT(filter().size()==2);
            EXPECT(b.configure(2,{{"op","ipv6"},{"action","ping"},{"target","2001:db8:40::5"}}));
            b.advance(SEC);EXPECT(flag(b.ipv6Info(2)["ping"].toMap(),"ok"));
            for(int i:{1,2})b.browse(i,"http://[2001:db8:40::5]");
            b.advance(2*SEC);
            EXPECT(b.webPage(1).contains("Портал офиса")&&!b.webPage(2).contains("Портал офиса"));
            EXPECT(num(filter().value(0).toMap(),"hits")>0&&num(filter().value(1).toMap(),"hits")>0);
            capture("filter6-block");
            EXPECT(b.configure(3,{{"op","ipv6"},{"action","filter"},{"edit","bind"},{"index",1},{"in",true},{"name","GUEST6"},{"remove",true}}));
            b.advance(2*SEC);b.browse(2,"http://[2001:db8:40::5]");b.advance(4*SEC);
            EXPECT(b.webPage(2).contains("Портал офиса"));
        }
        if(key=="50-native"){
            auto doc=b.snapshot();
            const QString primary="2001:db8:50:34::4",backup="2001:db8:50:35::5";
            auto bgp=[&](int id){return b.routingInfo(id,"bgp/6/0",true);};
            auto paths=[&](){return bgp(3)["paths6"].toList();};
            auto choose=[&](){
                for(auto row:paths())if(flag(row.toMap(),"selected"))return str(row.toMap(),"from");
                return QString{};
            };
            auto update=[&](int id,Map v){v["op"]="protocol";v["kind"]="bgp";return b.configure(id,v);};
            auto pref=[&](int id,QString address,int value){
                EXPECT(update(id,{{"mode","neighbor"},{"address",address},{"asn","65004"},{"pref",value}}));
                b.advance(SEC);
            };
            for(int id:{3,4,5,6}){
                const auto state=bgp(id);
                EXPECT(flag(state,"noV4")&&flag(state,"nativeOnly")&&str(state,"chosen")=="192.0.2."+QString::number(id));
                EXPECT(state["peers"].toList().size()==2&&num(state,"total")==0);
                for(auto row:state["peers"].toList()){
                    const auto peer=row.toMap();
                    EXPECT(flag(peer,"native6")&&flag(peer,"family6")&&str(peer,"state")=="Established");
                    EXPECT(!flag(peer,"missingIn")&&!flag(peer,"missingOut")&&!flag(peer,"missing6"));
                    EXPECT(num(peer,"sent6")==1&&num(peer,"received6")==1&&num(peer,"sent")==0);
                    EXPECT(str(peer,"source").startsWith("2001:db8:50:"));
                }
            }
            for(const auto& item:b.diagnose()){
                auto label=str(item.toMap(),"title");
                if(label.startsWith("BGP"))std::cerr<<label.toStdString()<<" "<<str(item.toMap(),"fix").toStdString()<<"\n";
                EXPECT(!label.startsWith("BGP"));
            }
            EXPECT(paths().size()==2&&choose()==primary);
            EXPECT(!update(3,{{"mode","neighbor"},{"address","fe80::4"},{"asn","65004"}}));
            EXPECT(!update(3,{{"mode","neighbor"},{"address","2001:db8:50:34::3"},{"asn","65004"}}));
            EXPECT(!update(3,{{"mode","neighbor"},{"address",primary},{"asn","65003"},{"vpnv4",true}}));
            EXPECT(!b.dirty()&&b.snapshot()==doc);
            auto ping=[&](int family=0){
                EXPECT(family?b.probe(1,2,"",family):b.probe(1,2));b.advance(SEC);auto x=b.probeStatus();
                EXPECT(num(x,"received")==1&&num(x,"family")==6&&str(x,"ip")=="2001:db8:50:2::80");
                return x["rttNs"].toULongLong();
            };
            auto web=[&]{
                b.browse(1,"http://[2001:db8:50:2::80]");b.advance(3*SEC);
                EXPECT(b.webPage(1).contains("Архив редакции")&&str(b.webStatus(1),"family")=="IPv6");
            };
            web();
            auto slow=ping();EXPECT(slow>8000000&&slow<8200000);
            EXPECT(update(3,{{"mode","refresh"},{"address",primary}}));b.advance(SEC);
            pref(3,primary,90);
            EXPECT(choose()==backup);
            web();
            auto asym=ping(6);
            pref(6,"2001:db8:50:46::4",90);
            web();
            auto fast=ping();
            std::cout<<"Native BGP IPv6 RTT "<<slow<<" -> "<<asym<<" -> "<<fast<<" ns\n";
            EXPECT(slow==asym+3000000&&asym==fast+3000000);
            pref(3,primary,180);pref(6,"2001:db8:50:46::4",180);
            EXPECT(choose()==primary&&ping()==slow);
            auto allow=[&](bool open){
                EXPECT(update(6,{{"mode","prefix-list"},{"name","LOCAL6"},{"ipv6",true},
                    {"body",open?"permit 2001:db8:50:2::/64":"deny 2001:db8:50:2::/64"}}));
                b.advance(SEC);
            };
            allow(false);EXPECT(paths().isEmpty());
            EXPECT(b.probe(1,2,"",6));b.advance(SEC);EXPECT(!num(b.probeStatus(),"received"));
            allow(true);EXPECT(choose()==primary&&ping()==slow);
            bool seen=false,reply=false,withdraw=false,offered=false;
            for(auto raw:b.events("BGP",8)){
                auto hop=b.details(num(raw.toMap(),"serial"));
                for(auto layer:hop["layers"].toList()){
                    auto fields=str(layer.toMap(),"fields");
                    seen|=fields.contains("ROUTE-REFRESH")&&fields.contains("AFI 2 / SAFI 1");
                    if(fields.contains("OPEN")&&fields.contains("IPv6 unicast")){
                        offered=true;EXPECT(!fields.contains("IPv4 unicast")&&!fields.contains("VPNv4"));
                    }
                    reply|=fields.contains("MP_REACH_NLRI")&&fields.contains("2001:db8:50:2::/64")&&fields.contains("Link-local fe80:");
                    withdraw|=fields.contains("MP_UNREACH_NLRI")&&fields.contains("2001:db8:50:2::/64");
                }
            }
            EXPECT(seen&&reply&&withdraw&&offered);
            EXPECT(b.events("ARP",0).empty()&&b.events("ICMP",0).empty());
        }
        if(key=="49-provider"){
            auto doc=b.snapshot();
            auto wan=[&]{return b.info(2)["ports"].toList().value(1).toMap();};
            auto renew=[&](bool on){return b.configure(2,{{"op","wanLease"},{"port","Gi0/1"},{"renew",on}});};
            EXPECT(str(b.info(1),"ip")=="10.49.0.10"&&str(wan(),"ip")=="192.0.2.2");
            EXPECT(str(wan(),"dhcpRoutes")=="0.0.0.0/0 192.0.2.1\n198.51.100.0/24 192.0.2.9");
            EXPECT(b.diagnose().isEmpty());
            auto visit=[&](QString expected){
                b.browse(1,"203.0.113.80");b.advance(SEC);
                EXPECT(str(b.webStatus(1),"status")==expected&&b.webPage(1).contains("витрин",Qt::CaseInsensitive));
                b.browse(1,"198.51.100.80");b.advance(SEC);
                EXPECT(str(b.webStatus(1),"status")==expected&&b.webPage(1).contains("склад",Qt::CaseInsensitive));
            };
            visit("200");
            EXPECT(!b.events("HTTP",12).empty()&&!b.events("HTTP",13).empty());
            auto expiry=wan()["leaseExpiry"].toDouble();
            EXPECT(renew(true));b.advance(SEC);
            EXPECT(num(wan(),"dhcpStage")==4&&wan()["leaseExpiry"].toDouble()>expiry);
            EXPECT(renew(false));b.advance(SEC);
            EXPECT(str(wan(),"ip").isEmpty()&&!str(b.info(2),"table").contains("DHCP"));
            EXPECT(!num(b.info(2)["nat"].toMap(),"count")&&b.snapshot()==doc);
            EXPECT(renew(true));b.advance(8*SEC);
            EXPECT(str(wan(),"ip")=="192.0.2.2");
            for(int site:{6,7}){
                EXPECT(b.probe(1,site));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
            }
            // The clients are still closing their original TCP sockets.
            // Reacquiring the same address must not restore old bindings
            // or open new ones on a standalone FIN.
            auto pat=[&]{return b.info(2)["nat"].toMap();};
            EXPECT(num(pat(),"orphaned")>=2&&!num(pat(),"filtered")&&!num(pat(),"dropped"));
            for(auto raw:pat()["table"].toList())EXPECT(str(raw.toMap(),"protocol")=="ICMP");
            auto bindings=num(pat(),"created");
            visit("304");
            EXPECT(num(pat(),"created")==bindings+2);
            EXPECT(!b.dirty()&&b.snapshot()==doc);
        }
        if(key=="48-gre"){
            auto doc=b.snapshot();
            auto tunnel=[&](int id,int slot){
                return b.info(id)["tunnels"].toMap()["profiles"].toList().value(slot).toMap();
            };
            auto cost=[&](){
                for(auto raw:b.ipv6Info(3)["table"].toList()){
                    auto row=raw.toMap();
                    if(str(row,"network")=="2001:db8:48:2::"&&str(row,"origin")=="O")return num(row,"metric");
                }
                return -1;
            };
            bool fresh=true;
            auto check=[&](int k){
                EXPECT(cost()==(k==1?6:31));
                bool match=false;
                for(auto item:b.routingInfo(3,"ospf",true)["learned"].toList()){
                    auto route=item.toMap();
                    if(str(route,"prefix")=="10.48.2.0/24")match=str(route,"next")=="10.48.5"+QString::number(k)+".2";
                }
                EXPECT(match);
                auto stats=tunnel(3,k-1);
                EXPECT(str(stats,"ospfPeer")=="Full"&&num(stats,"ospfCost")== (k==1?5:30));
                EXPECT(flag(stats,"line")&&flag(stats,"ready")&&flag(stats,"routed")&&num(stats,"tx6")>0&&num(stats,"rx6")>0);
                EXPECT(b.probe(1,2,""));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
                for(auto host:{"10.48.2.10","http://[2001:db8:48:2::10]"}){
                    b.browse(1,host);b.advance(SEC);
                    auto outcome=b.webStatus(1);
                    std::cout<<"Archive via Tunnel"<<k<<" "<<host<<" status "<<str(outcome,"status").toStdString()
                             <<" "<<str(outcome,"state").toStdString()<<" page "<<b.webPage(1).left(90).toStdString()<<"\n";
                    EXPECT(b.webPage(1).contains("Архив доступен")&&str(outcome,"status")==(fresh?"200":"304"));
                }
                fresh=false;
                bool v4=false,v6=false,probe=false,reply=false,gre4=false,gre6=false;
                for(auto raw:b.events("GRE",k==1?8:9)){
                    auto entry=raw.toMap();int number=num(entry,"serial");auto meta=b.hop(number);
                    auto brief=str(meta,"summary");
                    if(num(meta,"greKey")!=480+k||str(meta,"source").isEmpty()||str(meta,"destination").isEmpty())continue;
                    probe|=brief.startsWith("Keepalive · проверка");reply|=brief.startsWith("Keepalive · ответ");
                    gre4|=brief.startsWith("OSPF · ");gre6|=brief.startsWith("OSPFv3 · ");
                    if(!v4&&brief.startsWith("TCP · "))v4=b.details(number)["layers"].toList().size()>=5;
                    if(!v6&&brief.contains("внутри GRE")&&brief.contains("HTTP"))v6=b.details(number)["layers"].toList().size()>=5;
                }
                EXPECT(v4&&v6);EXPECT(probe&&reply);EXPECT(gre4&&gre6);
                EXPECT(b.events("OSPF",8).isEmpty()&&b.events("OSPFv3",9).isEmpty());
            };
            auto gate=[&](bool off){
                return b.configure(4,{{"op","protocol"},{"kind","acl"},{"action","bind"},{"name","BREAK-GRE"},
                    {"direction","in"},{"port","Gi0/0"},{"off",off}});
            };
            EXPECT(num(b.ipv6Info(3)["ospf"].toMap(),"full")==2);
            check(1);
            EXPECT(gate(false));b.advance(6*SEC);
            auto first=tunnel(3,0);
            EXPECT(!flag(first,"line")&&flag(first,"path")&&num(first,"outages")==1);
            EXPECT(num(b.ipv6Info(3)["ospf"].toMap(),"full")==1);
            EXPECT(!b.diagnose().isEmpty());
            check(2);
            EXPECT(gate(true));b.advance(10*SEC);
            EXPECT(num(b.ipv6Info(3)["ospf"].toMap(),"full")==2);
            EXPECT(b.snapshot()==doc);check(1);
        }
        if(key=="47-call"){
            EXPECT(b.setTraceLimit(10000));
            auto quality=[&](int id){return b.stationInfo(id)["call"].toMap()["quality"].toMap();};
            auto lane=[&](int i){return b.info(11)["traffic"].toList().value(0).toMap()["bands"].toList().value(i).toMap();};
            auto params=b.info(11)["physical"].toMap();
            auto raw=params["qos"].toList().value(0).toMap();
            EXPECT(flag(b.speedInfo(2),"enabled")&&num(raw,"kbps")==1500&&!flag(raw,"priority"));
            auto experiment=[&](bool priority,bool adapt){
                raw["priority"]=priority;
                params["qos"]=List{raw,Map{}};params["op"]="physical";
                EXPECT(b.configure(11,params));
                auto save=b.snapshot();EXPECT(b.load(save));b.advance(7*SEC);
                EXPECT(b.snapshot()==save);
                b.clearEvents();
                EXPECT(b.configure(4,{{"op","station"},{"action","call"},{"target","10.47.0.13"},{"seconds",6},{"buffer",60},{"adaptive",adapt}}));
                b.advance(SEC);
                EXPECT(flag(b.stationInfo(4)["call"].toMap(),"talk"));
                b.execute(1,"iperf3 -c 10.47.0.12 -u -b 2M --dscp CS1 -t 3");
                b.advance(2600*MS);
                auto q=quality(4);auto sound=str(q,"sound");
                EXPECT(sound.size()==50&&flag(q,"adaptive")==adapt&&num(q,"played")>15);
                EXPECT(flag(b.speedInfo(1),"active")&&num(lane(priority?3:2),"waiting")>=16);
                EXPECT(!num(quality(3),"lost")&&!num(quality(3),"late")&&!num(quality(3),"gaps"));
                if(priority)EXPECT(sound==QString(50,'1'));
                else if(!adapt)EXPECT(sound.contains('3')&&num(q,"late")>20);
                b.advance(3*SEC);
                q=quality(4);
                std::cout<<"1.5 Mbps priority "<<priority<<" adapt "<<adapt<<" voice "<<num(q,"played")
                         <<" lost "<<num(q,"lost")<<" late "<<num(q,"late")<<" missed "<<num(q,"gaps")
                         <<" peak "<<num(q,"peak")<<" ms max wait "<<lane(priority?0:2)["maxNs"].toDouble()/1e6
                         <<" ms UDP Mbps "<<b.speedInfo(1)["mbps"].toDouble()<<"\n";
                EXPECT(flag(b.speedInfo(1),"complete")&&num(b.speedInfo(1),"loss")>0&&b.speedInfo(1)["mbps"].toDouble()>1.);
                EXPECT(num(q,"played")+num(q,"gaps")==300&&num(q,"gaps")==num(q,"lost")+num(q,"late"));
                // The first RTCP report can be lost to congestion alongside
                // the stream. The peer's final response to BYE arrives after
                // the local receiver has closed. Never fill in missing XR.
                EXPECT(flag(q,"remoteXr")==bool(num(q,"reports")));
                if(flag(q,"remoteXr"))EXPECT(num(q,"remoteBuffer")==60);
                if(priority)EXPECT(flag(q,"remoteXr"));
                EXPECT(flag(quality(3),"remoteXr")&&flag(quality(3),"remoteAuto")==adapt);
                EXPECT(!num(quality(3),"gaps")&&num(quality(3),"played")==300);
                if(priority){
                    EXPECT(num(lane(0),"frames")>=300&&!num(lane(0),"lost")&&num(lane(0),"maxNs")<int(9*MS));
                    EXPECT(!num(q,"lost")&&!num(q,"late")&&!num(q,"gaps")&&num(lane(3),"lost")>0);
                }else{
                    EXPECT(num(lane(2),"lost")>0&&num(lane(2),"maxNs")>int(100*MS));
                    EXPECT(num(q,"gaps")>0);
                }
                EXPECT(!b.overwritten()&&b.count()>3000);
                if(!priority)capture(adapt?"shaped-adaptive":"shaped-fifo");
                EXPECT(b.snapshot()==save);
                return num(q,"late");
            };
            auto fifo=experiment(false,false);
            auto better=experiment(false,true);EXPECT(better<fifo);
            EXPECT(!experiment(true,false));
        }
        if(key=="46-ports"){
            auto nat=[&](){return b.info(3)["nat"].toMap();};
            auto screen=[&](){return b.firewallInfo(3);};
            auto update=[&](Map params){
                params["op"]="protocol";params["kind"]="nat";if(!params.contains("mode"))params["mode"]="policy";
                return b.configure(3,params);
            };
            auto hasFile=[&](int id){
                for(auto row:b.info(id)["files"].toList())if(str(row.toMap(),"name")=="plan.txt"&&num(row.toMap(),"size")>30)return true;
                return false;
            };
            auto get=[&](int id){b.execute(id,"tftp 198.51.100.70 get plan.txt local-port 50000");b.advance(600*MS);};
            auto doc=b.snapshot();
            EXPECT(flag(nat(),"preserve")&&num(nat(),"filter")==1&&nat()["services"].toList().size()==1);
            EXPECT(num(screen()["timers"].toMap(),"udp")==30);
            EXPECT(!hasFile(1)&&hasFile(2));get(1);EXPECT(hasFile(1)&&num(screen(),"transfers")==1);
            EXPECT(num(screen(),"total")==2&&num(nat(),"count")==1&&num(nat(),"flows")==2);
            auto first=nat()["table"].toList().value(0).toMap();
            EXPECT(num(first,"count")==2&&first["peers"].toList().size()==2&&num(first,"seconds")==300);
            EXPECT(str(first,"source").section(':',1)=="50000");
            EXPECT(str(first,"source").section(':',1)==str(first,"global").section(':',1));
            b.execute(3,"enable\nshow zone security\nshow policy-map type inspect zone-pair sessions\nshow ip nat translations verbose");
            EXPECT(b.output(3).contains("TFTP")&&b.output(3).contains("198.51.100.70:69")&&b.output(3).contains("address-dependent"));
            get(5);EXPECT(hasFile(5)&&num(screen(),"transfers")==2);
            EXPECT(num(nat(),"count")==2&&num(nat(),"flows")==4);
            auto second=nat()["table"].toList().value(1).toMap();
            EXPECT(str(first,"source").section(':',1)==str(second,"source").section(':',1));
            EXPECT(str(first,"global")!=str(second,"global"));
            for(int wire:{8,9}){
                const auto frames=b.events("TFTP",wire);
                EXPECT(frames.size()==6);
                for(const auto& row:frames){
                    auto view=b.details(num(row.toMap(),"serial"))["layers"].toList();
                    EXPECT(!view.empty()&&str(view.value(view.size()-1).toMap(),"name")=="7 · TFTP");
                }
            }
            for(int id:{1,5})b.browse(id,"198.51.100.70");
            b.advance(SEC);for(int id:{1,5})EXPECT(b.webPage(id).contains("Поставка 27"));
            EXPECT(!num(screen(),"blocked"));capture("pat-tftp");
            b.advance(59*SEC);
            EXPECT(num(screen(),"total")==2&&num(nat(),"ended")==2);
            b.advance(62*SEC);EXPECT(!num(screen(),"total")&&num(screen(),"expired")>=6);
            b.advance(180*SEC);EXPECT(!num(nat(),"count")&&num(nat(),"expired")>=4);
            EXPECT(b.load(doc));
            for(auto bad:{Map{{"filter",3}},Map{{"maximum",0}},Map{{"filter",0},{"timers",Map{{"udp-timeout",0}}}},
                          Map{{"timers",Map{{"unknown",1}}}},Map{{"mode","service"},{"proto",1},{"port",70},{"seconds",100}}})
                EXPECT(!update(bad)&&b.snapshot()==doc);
            EXPECT(update({{"filter",2},{"parity",true},{"maximum",9},{"timers",Map{{"udp-timeout",150}}}}));
            auto strict=b.snapshot();EXPECT(b.load(strict)&&b.snapshot()==strict);
            get(1);EXPECT(!hasFile(1)&&num(nat(),"filtered")>=1&&num(screen(),"transfers")==0);
            EXPECT(update({{"filter",1}}));b.advance(10*SEC);EXPECT(hasFile(1)&&num(screen(),"transfers")==1);
            EXPECT(num(nat()["timers"].toMap(),"udp-timeout")==150&&flag(nat(),"parity")&&num(nat(),"maximum")==9);
            EXPECT(update({{"mode","service"},{"proto",17},{"port",69},{"remove",true}}));EXPECT(nat()["services"].toList().empty());
            EXPECT(update({{"mode","service"},{"proto",17},{"port",53},{"seconds",45}}));
            EXPECT(num(nat()["services"].toList().value(0).toMap(),"seconds")==45);
            EXPECT(b.load(doc));
            auto profile=screen();auto rules=profile["rules"].toList();auto read=rules.value(0).toMap();read["tftp"]=false;
            if(rules.empty())return 2;
            rules[0]=read;
            EXPECT(b.configure(3,{{"op","firewall"},{"enabled",true},{"rules",rules},{"zones",profile["zones"]}}));
            get(1);EXPECT(!hasFile(1)&&!num(nat(),"filtered")&&num(screen(),"blocked")>=1);
            EXPECT(b.load(doc));get(1);EXPECT(hasFile(1));
        }
        // Group by transaction from every vantage point including the inner
        // reply of a nested relay. Counts also checked on the exported PCAP.
        if(key=="45-circuit"||key=="34-relay6"||key=="40-prefix"){
            const bool four=key=="45-circuit";
            const QString proto=four?"DHCP":"DHCPv6";
            auto all=b.events(proto,0);
            QMap<QString,List> groups;
            for(const auto& row:all){
                auto label=str(b.details(num(row.toMap(),"serial")),"exchangeLabel");
                EXPECT(label.startsWith(proto+" ")&&label.contains("xid"));
                groups[label]<<row;
            }
            QList<int> sizes;
            for(const auto& group:groups){
                sizes<<int(group.size());
                for(const auto& row:group){
                    EXPECT(b.setTraceMask({{"exchange",num(row.toMap(),"serial")}}).isEmpty());
                    EXPECT(b.tracePage(0)["rows"].toList()==group);
                }
            }
            EXPECT(b.setTraceMask({}).isEmpty()&&b.events(proto,0)==all);
            std::sort(sizes.begin(),sizes.end());
            // At 42 s both DHCPv6 labs have also completed Renew (T1 at
            // about 39 s). Their later reloads start new, shorter captures.
            const auto expected=four?QList<int>{6,6,12,12}:key=="34-relay6"?QList<int>{6,6,6,6,6,6}:QList<int>{2,2,2};
            EXPECT(sizes==expected);
            if(!four){
                int renewals=0;
                for(auto row:all)renewals+=str(row.toMap(),"summary").contains("Renew",Qt::CaseInsensitive);
                EXPECT(renewals==(key=="34-relay6"?6:1));
            }
        }
        if(key=="45-circuit"){
            // The first client line sees DORA followed by a direct T1 renewal.
            int flags=0,subnet=0,early=0;
            for(const auto& row:b.events("DHCP",7)){
                auto layers=b.details(num(row.toMap(),"serial"))["layers"].toList();
                auto dhcp=layers.value(layers.size()-1).toMap();
                auto fields=str(dhcp,"fields");
                flags+=fields.contains("BROADCAST");
                subnet+=fields.contains("(28)")&&fields.contains("10.45.37.255");
                early+=str(dhcp,"why").contains("MAC");
            }
            EXPECT(flags==3&&subnet==3&&early==2);
            auto status=[&](){return b.info(3)["protection"].toMap();};
            auto port=[&](int id,int n=0){return b.info(id)["ports"].toList().value(n).toMap();};
            auto rule=[&](Map v){
                v["op"]="protection";v["mode"]="policy";v["port"]="Fa0/1";v["vlan"]=37;return b.configure(3,v);
            };
            auto live=[&](){
                EXPECT(num(status(),"total")==2);
                for(int id:{1,2}){
                    EXPECT(flag(port(id),"bound")&&str(port(id),"ip").startsWith("10.45.37.1"));
                    EXPECT(str(port(id),"gateway")=="10.45.37.1");
                    EXPECT(b.probe(id,6,""));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
                }
                b.browse(2,"10.45.80.9");b.advance(SEC);EXPECT(b.webPage(2).contains("74 коробки"));
            };
            live();EXPECT(num(status(),"stamps")==4&&num(status(),"returns")==4&&num(status(),"skips")==0);
            EXPECT(num(status(),"validation")==3&&flag(status(),"circuit")&&num(status(),"interval")==30);
            EXPECT(num(port(3),"dhcpLimit")==8&&num(port(3),"arpLimit")==15&&num(port(3,8),"arpLimit")==0);
            for(int i:{1,2}){
                const auto lease=port(i)["leaseExpiry"].toDouble();
                EXPECT(lease>=90.0&&lease<90.1);
                EXPECT(std::abs(lease-port(i)["t1"].toDouble()-30.0)<1e-6);
            }
            EXPECT(str(port(1),"ip")!=str(port(2),"ip"));
            capture("circuit-renew");
            auto saved=b.snapshot();
            EXPECT(!rule({{"validation",7},{"daiLimit",2049},{"circuit",false}}));
            EXPECT(!rule({{"validation",7},{"interval",29},{"circuit",false}}));
            EXPECT(!rule({{"dhcpLimit",2049}}));
            EXPECT(!rule({{"dhcpLimit",1},{"recovery",QStringList{"wrong"}}}));
            EXPECT(saved==b.snapshot());
            auto force=[&](){
                b.execute(1,"ipconfig /release");b.advance(100*MS);
                b.execute(1,"ipconfig /renew");b.advance(100*MS);
            };
            // A DHCPRELEASE and a new Discover share the same one-second window.
            EXPECT(rule({{"dhcpLimit",1},{"recovery",QStringList{"dhcp-rate-limit"}}}));
            auto limiting=b.snapshot();
            force();
            EXPECT(str(port(3),"fault")=="dhcp-rate-limit"&&flag(port(3),"admin")&&!flag(port(3),"up"));
            EXPECT(num(port(3),"retry")==30&&num(status(),"total")==1&&!flag(port(1),"bound"));
            EXPECT(flag(port(2),"bound")&&num(port(3),"faultVlan")==37);
            EXPECT(limiting==b.snapshot());
            bool hint=false;
            for(auto issue:b.diagnose()){
                auto item=issue.toMap();
                if(str(item,"section")=="protection"&&str(item,"port")=="Fa0/1"&&str(item,"fix").contains("DHCP"))hint=true;
            }
            EXPECT(hint);
            EXPECT(rule({{"dhcpLimit",8},{"daiLimit",16},{"validation",3}}));
            b.advance(29*SEC);EXPECT(!flag(port(3),"up"));b.advance(9*SEC);live();
            EXPECT(!port(3).contains("fault")&&num(port(3),"arpLimit")==16);
            auto copy=b.snapshot();EXPECT(b.load(copy));b.advance(8*SEC);
            EXPECT(copy==b.snapshot()&&num(port(3),"daiLimit")==16);live();
            EXPECT(rule({{"dhcpLimit",1},{"recovery",QStringList{}}}));force();
            EXPECT(!num(port(3),"retry")&&!flag(port(3),"up"));
            EXPECT(rule({{"dhcpLimit",8}}));
            Map reenable={{"op","protection"},{"mode","recover"},{"port","Fa0/1"}};
            EXPECT(b.configure(3,reenable));EXPECT(!b.configure(3,reenable));b.advance(9*SEC);live();
            EXPECT(b.load(saved));b.advance(42*SEC);live();EXPECT(saved==b.snapshot());
        }
        if(key=="44-quick"){
            auto role=[&](int id,int i=0){return b.info(id)["standby"].toList().value(i).toMap();};
            auto status=[&](int primary,int reserve){
                for(int i:{0,1}){
                    auto a=role(primary,i),s=role(reserve,i);
                    EXPECT(num(a,"group")==3210+i&&num(s,"version")==2&&str(s,"role")=="Standby");
                    EXPECT(str(a,"role")=="Active"&&str(a,"vmac")==str(s,"vmac"));
                    EXPECT(num(s,"leftMs")>0&&num(s,"leftMs")<=946&&num(s,"periodMs")==250);
                    EXPECT(str(s,"activeId")==str(a,"activeId")&&!str(s,"activeId").isEmpty());
                    EXPECT(s["tracks"].toList().size()==1&&s["tracks"].toList().first().toMap()["up"].toBool());
                }
            };
            auto order=[&](){
                EXPECT(b.probe(1,2,""));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
                b.browse(1,"10.74.1.10");b.advance(SEC);EXPECT(b.webPage(1).contains("721"));
            };
            status(3,4);order();
            const auto saved=b.snapshot();
            // The upstream failure is visible on the LAN before the silent
            // peer on the other side can time out.
            EXPECT(b.configure(11,{{"op","line"},{"enabled",false}}));b.advance(150*MS);
            EXPECT(num(role(3),"effective")==80&&str(role(4),"role")=="Active");
            EXPECT(str(role(4,1),"role")=="Standby");
            b.advance(SEC);EXPECT(str(role(4,1),"role")=="Active");order();
            EXPECT(b.configure(11,{{"op","line"},{"enabled",true}}));b.advance(500*MS);
            EXPECT(str(role(4),"role")=="Active"&&num(role(3),"delayLeft")>0);
            b.advance(7*SEC);status(3,4);order();
            b.execute(3,"enable\nshow standby");EXPECT(b.output(3).contains("hello 250 ms, hold 900 ms"));
            EXPECT(b.events("HSRP",11).size()>4);
            capture("hsrp-fast");
            EXPECT(b.configure(3,{{"op","power"}}));b.advance(350*MS);
            EXPECT(str(role(4),"role")=="Standby");
            b.advance(660*MS);EXPECT(str(role(4),"role")=="Active");order();
            EXPECT(b.load(saved));b.advance(12*SEC);status(3,4);
            auto config=[&](int id,Map p){
                p["op"]="protocol";p["kind"]="hsrp";p["group"]=3210;p["port"]="Gi0/0";
                p["vip"]="10.74.0.1";p["priority"]=id==3?120:100;p["preempt"]=true;
                return b.configure(id,p);
            };
            EXPECT(!config(3,{{"version",1}})&&!config(3,{{"helloMs",1},{"holdMs",12}}));
            auto tracks=List{Map{{"port","Gi0/1"},{"decrement",40}},Map{{"port","Gi0/2"},{"decrement",30}}};
            EXPECT(!config(3,{{"tracks",List{tracks.first(),tracks.first()}}}));
            EXPECT(saved==b.snapshot());
            EXPECT(config(3,{{"tracks",tracks},{"helloMs",300},{"holdMs",950}}));
            EXPECT(num(role(3),"effective")==90&&role(3)["tracks"].toList().size()==2);
            b.advance(4*SEC);EXPECT(str(role(4),"role")=="Active");
            auto multi=b.snapshot();EXPECT(b.load(multi));b.advance(7*SEC);
            EXPECT(b.snapshot()==multi&&num(role(3),"effective")==90);
            EXPECT(str(role(4),"role")=="Active");order();
        }
        if(key=="43-rip"){
            const auto doc=b.snapshot();b.advance(8*SEC);
            auto count=[&](QString prefix,bool gone=false){
                int n=0;
                for(auto raw:b.routingInfo(3,"rip",true)["database"].toList()){
                    auto row=raw.toMap();
                    if(str(row,"prefix")!=prefix||flag(row,"gone")!=gone)continue;
                    EXPECT(num(row,"seconds")>0&&num(row,"seconds")<=(gone?18:24));
                    EXPECT(num(row,"metric")== (gone?16:2));++n;
                }
                return n;
            };
            auto archive=[&](){
                EXPECT(b.probe(1,2,""));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
                b.browse(1,"172.24.20.10");b.advance(2*SEC);EXPECT(b.webPage(1).contains("Архив редакции"));
            };
            QString prefix="172.24.20.0/24";
            EXPECT(count(prefix)==2&&b.routingInfo(3,"rip",true)["sources"].toList().size()==2);
            archive();b.execute(3,"enable\nshow ip rip database");
            EXPECT(b.output(3).contains("via 10.77.3.2")&&b.output(3).contains("via 10.77.4.2"));
            EXPECT(b.snapshot()==doc&&b.events("RIP",8).size()>=2);
            capture("rip-balanced");
            EXPECT(b.configure(8,{{"op","line"},{"enabled",false}}));b.advance(6*SEC);
            EXPECT(count(prefix)==1&&count(prefix,true)==0);archive();
            EXPECT(b.configure(9,{{"op","line"},{"enabled",false}}));b.advance(SEC);
            EXPECT(count(prefix)==0&&count(prefix,true)==1);
            b.advance(18*SEC);EXPECT(count(prefix,true)==0);
            for(int wire:{8,9})EXPECT(b.configure(wire,{{"op","line"},{"enabled",true}}));
            b.advance(14*SEC);EXPECT(count(prefix)==2);archive();
            auto edit=[&](int id,Map p){
                p["op"]="protocol";p["kind"]="rip";p["action"]="policy";
                return b.configure(id,p);
            };
            EXPECT(!edit(3,{{"paths",0}})&&!edit(3,{{"flush",24}}));
            EXPECT(edit(3,{{"paths",1}}));b.advance(2*SEC);EXPECT(count(prefix)==1);
            EXPECT(edit(3,{{"paths",4}}));b.advance(10*SEC);EXPECT(count(prefix)==2);
            EXPECT(edit(6,{{"summary",true}}));b.advance(9*SEC);
            EXPECT(count(prefix)==0&&count("172.24.0.0/16")==2);archive();
            EXPECT(edit(4,{{"originate",true}}));b.advance(7*SEC);
            bool defaultRoute=false;
            for(auto raw:b.routingInfo(3,"rip",true)["learned"].toList())
                if(str(raw.toMap(),"prefix")=="0.0.0.0/0"&&str(raw.toMap(),"next")=="10.77.3.2")defaultRoute=true;
            EXPECT(defaultRoute);
            auto saved=b.snapshot();
            EXPECT(b.load(saved));b.advance(10*SEC);
            EXPECT(saved==b.snapshot()&&count("172.24.0.0/16")==2&&flag(b.routingInfo(4,"rip"),"originate"));
            archive();
        }
        if(key=="42-cells"){
            b.advance(SEC);auto doc=b.snapshot();
            auto rows=b.compareCells(1,2,3,149,false);
            auto first=rows["current"].toMap(),second=rows["trial"].toMap();
            EXPECT(num(first,"channel")==36&&num(first,"losses")>0&&num(first,"hear")==0);
            EXPECT(num(second,"channel")==149&&num(second,"losses")==0&&num(second,"total")==128);
            auto down=b.compareCells(1,2,3,149,true)["current"].toMap();
            EXPECT(num(down,"hear")==2&&num(down,"deferred")>0);
            b.execute(2,"ping -n 2 -l 1400 10.50.0.4");
            b.execute(3,"ping -n 2 -l 1400 10.51.0.8");b.advance(3*SEC);
            EXPECT(b.events("ICMP",5).size()>=4&&b.events("ICMP",9).size()>=4);
            EXPECT(b.snapshot()==doc&&flag(b.info(1)["radio"].toMap(),"sharedAir"));
        }
        if(key=="41-shares"){
            auto doc=b.snapshot();
            auto routes=[&](){
                for(auto row:b.routingInfo(3,"eigrp",true)["alternatives"].toList())
                    if(str(row.toMap(),"prefix")=="10.43.2.0/24")return row.toMap();
                return Map{};
            };
            auto r=routes();
            EXPECT(num(r,"shares")==3&&num(r,"fd")==112*256);
            EXPECT(num(r["paths"].toList().value(0).toMap(),"share")==2&&num(r["paths"].toList().value(1).toMap(),"share")==1);
            auto checked=[&](int source,int wire){
                auto count=[&](){return b.events("ICMP",wire).size();};
                auto before=count();
                EXPECT(b.probe(source,2,""));b.advance(SEC);
                EXPECT(num(b.probeStatus(),"received")==1&&count()>before);
            };
            checked(1,9);checked(16,8);checked(17,8);checked(1,9);
            b.execute(4,"show ip eigrp neighbors");b.execute(3,"show ip eigrp topology");
            EXPECT(b.output(4).contains("stub")&&b.output(3).contains("installed"));
            EXPECT(b.snapshot()==doc);
            // A branch must not receive transit queries after loss of another customer's LAN.
            EXPECT(b.configure(20,{{"op","line"},{"enabled",false}}));b.advance(SEC);
            EXPECT(num(b.routingInfo(3,"eigrp",true),"queries")>=2);
            EXPECT(b.configure(20,{{"op","line"},{"enabled",true}}));b.advance(8*SEC);
            checked(1,9);
            EXPECT(b.configure(6,{{"op","protocol"},{"kind","eigrp"},{"action","policy"},{"paths",4},{"variance",1},
                {"role",0},{"activeMinutes",3},{"minimum",false}}));b.advance(6*SEC);
            bool bye=false;
            for(auto raw:b.events("EIGRP",10))if(str(raw.toMap(),"summary").contains("GOODBYE"))bye=true;
            EXPECT(bye);capture("eigrp-path");
            EXPECT(b.load(doc));b.advance(12*SEC);EXPECT(b.snapshot()==doc&&num(routes(),"shares")==3);
        }
        if(key=="40-prefix"){
            auto port=[&](int id,int n=0){return b.ipv6Info(id)["ports"].toList().value(n).toMap();};
            auto doc=b.snapshot();
            EXPECT(str(port(3,2),"block")=="2001:db8:500::/56"&&str(port(3,2),"address")=="2001:db8:10::100");
            EXPECT(str(port(3),"subnet")=="2001:db8:500:1::/64"&&str(port(3,1),"subnet")=="2001:db8:500:2::/64");
            EXPECT(str(port(1),"address").startsWith("2001:db8:500:1:")&&str(port(2),"address").startsWith("2001:db8:500:2:"));
            EXPECT(str(port(4),"pdPool")=="2001:db8:500::/48"&&num(port(4),"pdLength")==56&&flag(port(4),"pdGuard"));
            auto entries=port(4)["pdLeases"].toList();
            EXPECT(entries.size()==1&&str(entries.value(0).toMap(),"hop")==str(port(3,2),"linkLocal"));
            EXPECT(num(entries.value(0).toMap(),"seconds")>75);
            bool hint=false,granted=false;
            for(auto raw:b.events("DHCPv6",8)){
                auto data=b.details(num(raw.toMap(),"serial"));auto fields=QJsonDocument::fromVariant(data).toJson();
                if(fields.contains("IA_PD")&&fields.contains("::/60"))hint=true;
                if(fields.contains("2001:db8:500::/56")&&fields.contains("IA Prefix")&&fields.contains("T1"))granted=true;
            }
            EXPECT(hint&&granted);
            b.execute(4,"show ipv6 route\nshow ipv6 dhcp binding\nshow ipv6 dhcp interface");
            EXPECT(b.output(4).contains("P  2001:db8:500::/56")&&b.output(4).contains("IA_PD"));
            b.execute(3,"show ipv6 general-prefix\nshow ipv6 dhcp interface");
            EXPECT(b.output(3).contains("2001:db8:500:1::/64")&&b.output(3).contains("HOME")&&b.output(3).contains("T2"));
            b.browse(2,"http://[2001:db8:20::7]");b.advance(SEC);
            EXPECT(b.webPage(2).contains("Страница провайдера")&&!num(port(4),"pdDrops"));
            b.execute(5,"ping -6 "+str(port(1),"address"));b.advance(SEC);
            EXPECT(flag(b.ipv6Info(5)["ping"].toMap(),"ok"));
            EXPECT(doc==b.snapshot());capture("pd-path");
            EXPECT(b.load(doc));EXPECT(str(port(3,2),"block").isEmpty()&&str(port(1),"address").isEmpty());
            b.advance(12*SEC);EXPECT(str(port(3,2),"block")=="2001:db8:500::/56"&&b.snapshot()==doc);
        }
        if(key=="34-relay6"){
            auto port=[&](int id,int n=0){return b.ipv6Info(id)["ports"].toList().value(n).toMap();};
            auto pools=[&](){return b.ipv6Info(5)["pools"].toList();};
            EXPECT(str(port(1),"address")=="2001:db8:10::100"&&flag(port(1),"leased"));
            EXPECT(str(port(2),"address")=="2001:db8:20::200"&&flag(port(2),"leased"));
            EXPECT(str(port(3),"relay")=="2001:db8:30::2"&&str(port(3,1),"relay")=="2001:db8:40::5");
            EXPECT(num(b.ipv6Info(3),"relayRequests")==6&&num(b.ipv6Info(4),"relayReplies")==3);
            EXPECT(pools().size()==2&&num(pools().at(0).toMap(),"bound")==1&&num(pools().at(1).toMap(),"answers")==3);
            bool both=false,single=false;
            for(auto raw:b.events("DHCPv6",9)){
                auto data=b.details(num(raw.toMap(),"serial"));auto fields=QJsonDocument::fromVariant(data).toJson();
                if(fields.contains("Interface-Id")&&fields.contains("DUID")){
                    if(fields.contains("2001:db8:10::1")&&fields.count("Link-address")>=2)both=true;
                    if(fields.contains("2001:db8:20::1")&&fields.count("Link-address")==1)single=true;
                }
            }
            EXPECT(both&&single);
            b.browse(2,"http://[2001:db8:40::5]");b.advance(SEC);
            EXPECT(b.webPage(2).contains("Сервер адресов"));
            b.execute(5,"show ipv6 dhcp binding\nshow ipv6 dhcp pool");
            EXPECT(b.output(5).contains("2001:db8:10::100")&&b.output(5).contains("2001:db8:20::/64"));
            auto doc=b.snapshot();
            b.execute(2,"ipconfig /release6");b.advance(SEC);
            EXPECT(!flag(port(2),"leased")&&num(pools().value(1).toMap(),"bound")==0);
            b.execute(2,"ipconfig /renew6");b.advance(5*SEC);
            EXPECT(flag(port(2),"leased")&&str(port(2),"address")=="2001:db8:20::200");
            EXPECT(doc==b.snapshot());capture("relay6-renew");
            EXPECT(b.load(doc));b.advance(8*SEC);
            EXPECT(pools().size()==2&&flag(port(1),"leased")&&flag(port(2),"leased"));
            EXPECT(b.snapshot()==doc);
        }
        if(key=="33-pvst"){
            auto role=[&](int vlan){return str(b.treeInfo(7,vlan),"path");};
            auto probe=[&](int id,int dest){
                if(!b.probe(id,dest))return false;
                b.advance(200*MS);
                return num(b.probeStatus(),"received")==1;
            };
            auto start=b.snapshot();
            EXPECT(flag(b.treeInfo(5,10),"isRoot")&&flag(b.treeInfo(6,20),"isRoot"));
            EXPECT(flag(b.treeInfo(7,1),"isRoot")&&b.treeInfo(7,99).empty());
            EXPECT(role(10)=="Gi0/1"&&role(20)=="Gi0/2");
            EXPECT(probe(1,3)&&probe(2,4));
            auto active=b.events("Rapid PVST+",13);
            EXPECT(!active.empty());
            EXPECT(b.configure(13,{{"op","line"},{"enabled",false}}));b.advance(SEC);
            EXPECT(role(10)=="Gi0/2"&&role(20)=="Gi0/2");
            EXPECT(probe(1,3)&&probe(2,4));
            EXPECT(b.configure(13,{{"op","line"},{"enabled",true}}));b.advance(6*SEC);
            EXPECT(role(10)=="Gi0/1"&&role(20)=="Gi0/2");
            EXPECT(start==b.snapshot());
            b.browse(1,"10.33.10.80");b.browse(2,"10.33.20.80");b.advance(SEC);
            EXPECT(b.webPage(1).contains("VLAN 10")&&b.webPage(2).contains("VLAN 20"));
            capture("pvst-restore");
            auto setRoot=[&](int id,int vlan,int value,bool inherit=false){
                return b.configure(id,{{"op","switching"},{"part","stp"},{"rapid",true},
                    {"perVlan",true},{"vlan",vlan},{"priority",value},{"inherit",inherit}});
            };
            EXPECT(!setRoot(7,99,0)&&!setRoot(7,10,7));
            EXPECT(setRoot(7,10,0));b.advance(5*SEC);
            EXPECT(flag(b.treeInfo(7,10),"isRoot")&&role(20)=="Gi0/2");
            auto edited=b.snapshot();
            EXPECT(edited!=start&&b.load(edited));b.advance(8*SEC);
            EXPECT(b.snapshot()==edited&&flag(b.treeInfo(7,10),"custom")&&flag(b.treeInfo(7,10),"isRoot"));
            EXPECT(setRoot(7,10,0,true));b.advance(6*SEC);
            EXPECT(!flag(b.treeInfo(7,10),"custom"));EXPECT(start==b.snapshot());EXPECT(role(10)=="Gi0/1");
            EXPECT(probe(1,3)&&probe(2,4));
        }
        if(key=="32-speed"){
            EXPECT(flag(b.speedInfo(6),"enabled"));
            auto speed=[&](int id){return b.speedInfo(id);};
            auto probeSpeed=[&](int id,QString options){
                b.execute(id,"iperf3 -c 198.51.100.80 "+options);
                for(int i=0;i<60&&flag(speed(id),"active");++i)b.advance(100*MS);
                b.advance(100*MS);
                if(!flag(speed(id),"complete"))std::cerr<<b.output(id).right(350).toStdString()<<'\n';
                EXPECT(flag(speed(id),"complete")&&flag(speed(6),"complete"));
                EXPECT(str(speed(6),"target")=="198.51.100.2");
            };
            probeSpeed(1,"-n 1M");
            auto m=speed(1);
            EXPECT(num(m,"received")==1048576&&m["mbps"].toDouble()>8&&m["mbps"].toDouble()<10);
            EXPECT(flag(m,"ecn")&&num(m,"marks")>0&&num(m,"reductions")>0);
            probeSpeed(1,"-u -b 15M -t 1");
            EXPECT(num(speed(1),"loss")>400&&speed(1)["mbps"].toDouble()<10);
            EXPECT(str(m,"algorithm")=="CUBIC"&&num(m,"peakWindow")>=num(m,"cwnd"));
            probeSpeed(2,"-n 256K -R -C reno");
            EXPECT(str(speed(6),"algorithm")=="NewReno"&&num(speed(6),"peakWindow")==num(speed(2),"peakWindow"));
            EXPECT(num(speed(2),"received")==262144&&flag(speed(2),"reverse"));
            // Retain a complete trace of both transports across PAT.
            b.clearEvents();
            probeSpeed(1,"-n 64K");
            EXPECT(num(speed(1),"received")==65536);
            probeSpeed(2,"-u -b 1M -t 1 -l 1000 -R --dscp 46");
            EXPECT(num(speed(2),"received")==125000&&num(speed(2),"loss")==0);
            EXPECT(!b.events("iPerf3",10).empty());
        }
        if(key=="31-ospf6"){
            auto proc=[&](int id){return b.ipv6Info(id)["ospf"].toMap();};
            auto cost=[&](int id){
                for(auto raw:b.ipv6Info(id)["table"].toList()){
                    auto row=raw.toMap();
                    if(str(row,"network")=="2001:db8:20::"&&str(row,"origin")=="I")return num(row,"metric");
                }
                return -1;
            };
            auto page=[&](){
                b.browse(1,"http://[2001:db8:20::80]");b.advance(SEC);
                return str(b.webStatus(1),"family")=="IPv6"&&b.webPage(1).contains("Атлас маршрутов");
            };
            auto start=b.snapshot();
            EXPECT(num(proc(3),"full")==1&&num(proc(4),"full")==3&&num(proc(7),"full")==2);
            EXPECT(cost(3)==10&&cost(4)==8);
            EXPECT(b.diagnose().isEmpty());
            EXPECT(page()&&!b.events("HTTP",0).empty());
            EXPECT(!b.events("OSPFv3",0).empty());
            b.execute(1,"tracert -6 2001:db8:20::80");b.advance(SEC);
            auto first=b.ipv6Info(1)["ping"].toMap();
            EXPECT(flag(first,"ok")&&flag(first,"trace"));
            EXPECT(b.configure(10,{{"op","line"},{"enabled",false}}));b.advance(SEC);
            EXPECT(cost(3)==21&&cost(4)==19&&num(proc(4),"full")==2);
            EXPECT(page());
            b.execute(1,"tracert -6 2001:db8:20::80");b.advance(SEC);
            auto via=b.ipv6Info(1)["ping"].toMap();
            EXPECT(flag(via,"ok")&&via["lines"].toStringList().size()==first["lines"].toStringList().size()+1);
            EXPECT(b.configure(10,{{"op","line"},{"enabled",true}}));b.advance(8*SEC);
            EXPECT(cost(3)==10&&cost(4)==8&&page());
            EXPECT(start==b.snapshot());
            capture("ospf6-restore");EXPECT(b.load(start));b.advance(10*SEC);
            EXPECT(start==b.snapshot()&&cost(3)==10&&page());
        }
        if(key=="29-peering"){
            auto state=[&](int id){return b.info(id)["bgp"].toMap()["peers"].toList().value(0).toMap();};
            auto neighbor=[&](int id,Map fields){
                auto p=state(id);
                fields.insert({{"op","protocol"},{"kind","bgp"},{"mode","neighbor"},{"address",p["address"]},{"asn",p["asn"]}});
                return b.configure(id,fields);
            };
            auto start=b.snapshot();
            EXPECT(flag(b.info(3)["bgp"].toMap(),"requirePolicy")&&num(state(3),"multihop")==2);
            EXPECT(num(state(3),"received")==1&&flag(state(5),"initiated")&&!flag(state(3),"initiated"));
            EXPECT(num(state(3),"collisions")+num(state(5),"collisions")>=1);
            b.browse(1,"10.62.0.10");b.advance(SEC);EXPECT(str(b.webStatus(1),"status")=="200");
            EXPECT(!neighbor(3,{{"gtsm",2}}));EXPECT(!neighbor(3,{{"multihop",256}}));
            EXPECT(!neighbor(3,{{"multihop",-1}}));EXPECT(start==b.snapshot());
            EXPECT(neighbor(3,{{"inList",""}}));b.advance(SEC);
            EXPECT(str(state(3),"state")=="Established"&&flag(state(3),"missingIn")&&num(state(3),"filtered")==1);
            EXPECT(b.probe(1,2));b.advance(2*SEC);EXPECT(num(b.probeStatus(),"received")==0);
            EXPECT(neighbor(3,{{"inList","FROM-PEER"}}));b.advance(SEC);
            EXPECT(start==b.snapshot());
            for(int id:{3,5})EXPECT(neighbor(id,{{"multihop",0},{"gtsm",2},{"passive",id==3}}));
            b.advance(12*SEC);
            EXPECT(num(state(3),"minTtl")==254&&str(state(3),"state")=="Established"&&flag(state(3),"passive"));
            EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
            auto copy=b.snapshot();capture("remote-bgp");EXPECT(b.load(copy));b.advance(8*SEC);
            EXPECT(copy==b.snapshot()&&num(state(5),"gtsm")==2&&num(state(3),"received")==1);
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
        if(key=="51-room"){
            EXPECT(b.walls().size()==22&&b.devices().size()==6);
            const auto home=b.measure(-5,50,1).value(0).toMap();
            const auto office=b.measure(-3,-49,2).value(0).toMap();
            EXPECT(flag(home,"available")&&flag(office,"available"));
            EXPECT(num(home,"frequency")==2437&&num(office,"frequency")==5190);
            EXPECT(!home["echoes"].toList().isEmpty()&&!office["echoes"].toList().isEmpty());
            EXPECT(b.probe(3,4));b.advance(2*SEC);
            EXPECT(num(b.probeStatus(),"received")==1);
            EXPECT(b.probe(5,6));b.advance(2*SEC);
            EXPECT(num(b.probeStatus(),"received")==1);
        }
        if(key=="26-air"){
            EXPECT(b.walls().size()==3&&num(b.walls().first().toMap(),"id")==6);
            auto first=b.measure(68,5,2).value(0).toMap();
            EXPECT(flag(first,"available")&&flag(first,"measured")&&num(first,"channel")==6);
            EXPECT(std::abs(first["sinr"].toDouble()-8.19)<.05);
            const auto paths=first["echoes"].toList();
            EXPECT(first["hits"].toList().size()==1&&paths.size()==2);
            auto bounce=paths.value(1).toMap();
            EXPECT(num(bounce,"id")==7&&num(bounce,"secondId")==8);
            // Unfold y = -124 then y = 130 from (-211,32) to (68,5).
            EXPECT(std::abs(bounce["metres"].toDouble()-std::hypot(27.9,53.5))<1e-6);
            Map noise{{"4",Map{{"dbm",23}}}};
            auto loud=b.previewRadio(68,5,2,noise,b.walls());
            EXPECT(!flag(loud,"available")&&std::abs(loud["sinr"].toDouble()+7.81)<.05);
            EXPECT(std::abs(first["sinr"].toDouble()-loud["sinr"].toDouble()-16.)<.02);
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
            // On a mixed medium a wired ACK can be captured while a radio
            // packet that started earlier is still occupying the channel.
            double prev=1e20;bool ordered=true,resolved=true;
            for(const auto& e:b.events("",0)){
                auto row=e.toMap();int serial=num(row,"serial");
                auto event=b.details(serial);auto t=str(event,"time").toDouble();
                ordered&=t<=prev;prev=t;
                resolved&=num(event,"serial")==serial&&str(row,"proto")==str(event,"proto");
            }
            EXPECT(ordered&&resolved&&prev<1e20);
            QTemporaryDir tmp;EXPECT(tmp.isValid());
            QFile file(tmp.filePath("merged.pcap"));
            EXPECT(b.exportFile(QUrl::fromLocalFile(file.fileName()),0,0)&&file.open(QIODevice::ReadOnly));
            QDataStream reader(&file);reader.setByteOrder(QDataStream::LittleEndian);
            quint64 last=0;int seen=0;ordered=reader.skipRawData(24)==24;
            while(!reader.atEnd()&&reader.status()==QDataStream::Ok){
                quint32 sec=0,ns=0,n=0,size=0;reader>>sec>>ns>>n>>size;
                auto start=quint64(sec)*SEC+ns;
                ordered&=start>=last&&ns<SEC&&n==size&&reader.skipRawData(n)==n;
                last=start;++seen;
            }
            EXPECT(ordered&&seen>=b.events("",0).size()&&reader.status()==QDataStream::Ok);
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
        // Shrinking a live ring discards the connection opening. Check that
        // separately, after exporting the complete iPerf3 exchange.
        if(key=="47-call")EXPECT(b.setTraceLimit(2000)&&b.count()==2000&&b.overwritten()>0);
    }
    // A cold, then a warm ping after each policy edit. Six per-wire
    // captures can reconstruct both the visible waits and the actual
    // first-bit to last-bit interval independently from the Qt trace.
    EXPECT(b.openPreset("50-native"));b.advance(42*SEC);b.clearEvents();
    for(int k=0;k<3;++k){
        if(k){
            auto address=k==1?"2001:db8:50:34::4":"2001:db8:50:46::4";
            EXPECT(b.configure(k==1?3:6,{{"op","protocol"},{"kind","bgp"},{"mode","neighbor"},
                      {"address",address},{"asn","65004"},{"pref",90}}));
            b.advance(100*MS);
        }
        for(bool repeat:{false,true}){
            EXPECT(b.probe(1,2));b.advance(30*MS);
            auto result=b.probeStatus(),timing=result["pathTiming"].toMap();
            auto rows=timing["hops"].toList();
            const auto optical=(k?1:4)*int(MS),reverse=(k==2?1:4)*int(MS);
            int waits[4]={0,0,0,0};
            if(!repeat){
                if(!k)waits[0]=waits[3]=15876;
                if(k<2)waits[1]=waits[2]=optical+1822;
            }
            const auto resolution=waits[0]+waits[1]+waits[2]+waits[3];
            const auto rtt=optical+reverse+38212+resolution;
            EXPECT(num(result,"received")==1&&flag(result,"canInspectPath")&&num(result,"rttNs")==rtt);
            EXPECT(num(timing,"lookupNs")==resolution&&num(timing,"ndNs")==resolution);
            EXPECT(num(timing,"wireNs")==rtt-waits[0]&&num(timing,"accessNs")==0);
            EXPECT(num(timing,"outNs")==optical+19106+resolution&&num(timing,"backNs")==reverse+19106);
            EXPECT(rows.size()==8&&num(timing,"outCount")==4);
            for(int i=0;i<8;++i){
                auto row=rows.value(i).toMap();
                auto wait=i<4?waits[i]:0;
                EXPECT(num(row,"lookupNs")==wait);
                if(wait){
                    auto lookup=b.hop(num(row,"resolvedBy"));
                    EXPECT(num(lookup,"b")==num(row,"a")&&str(lookup,"proto")=="NDP");
                }
            }
        }
    }
    capture("cold-route");
    // A common reference wire. Each pair starts with an empty neighbour
    // table and keeps the address for the second exchange. Observe the
    // exact same probe operation that is used by the cable inspector.
    EXPECT(b.example(-1));
    for(int id:{1,2}){
        EXPECT(b.add("pc",id*100,0)==id);
        EXPECT(b.configure(id,{{"op","host"},{"ip","192.0.2."+QString::number(id)},{"prefix",24}}));
        EXPECT(b.configure(id,{{"op","ipv6"},{"action","interface"},{"mode",2},{"index",0},
              {"ip","2001:db8:14::"+QString::number(id)},{"prefix",64}}));
    }
    EXPECT(b.connectPorts(1,"eth0",2,"eth0","auto")==3);
    EXPECT(b.configure(3,{{"op","physical"},{"checkReach",true},{"queueLimit",12},{"speedMbps",100},{"berExponent",0},
                          {"transit",Map{{"fiberKm",2040},{"delayAB",210},{"delayBA",370}}}}));
    b.advance(6*SEC);b.clearEvents();
    for(int family:{4,6})for(bool cold:{true,false}){
        EXPECT(b.probe(1,2,"eth0",family,"eth0"));
        b.advance(2*SEC);
        auto p=b.probeStatus();
        EXPECT(num(p,"received")==1&&num(p,"family")==family);
        Ns echo=600*MS+(family==6?17060:13860),discovery=cold?(600*MS+(family==6?15780:11620)):0;
        EXPECT(p.value(family==6?"ndNs":"arpNs").toULongLong()==discovery&&
               p.value("echoNs").toULongLong()==echo&&p.value("rttNs").toULongLong()==echo+discovery);
    }
    for(auto name:{"ICMP","ICMPv6","ARP","NDP"}){
        auto rows=b.events(name,3);
        EXPECT(rows.size()==(QString(name).startsWith("ICMP")?4:2));
        for(auto row:rows){
            EXPECT(b.setTraceMask({{"exchange",num(row.toMap(),"serial")}}).isEmpty());
            auto subset=b.tracePage(0)["rows"].toList();
            EXPECT(subset.size()==2&&subset.contains(row)&&str(subset.value(0).toMap(),"proto")==name);
        }
    }
    EXPECT(b.setTraceMask({}).isEmpty());
    capture("dual-rtt");
    // Ordinary editor operations. A real broadcast LAN elects one DR and a
    // backup. DROthers keep a 2-Way entry for each other.
    EXPECT(b.example(-1));EXPECT(b.add("switch",0,0)==1);
    for(int id:{2,3,4,5})EXPECT(b.add("router",id*80,110)==id);
    for(int id:{2,3,4,5}){
        EXPECT(b.connectPorts(id,"Gi0/0",1,"Fa0/"+QString::number(id-1),"auto",9)>0);
        b.execute(id,"enable\nconf t\nint Gi0/0\nno shutdown\nipv6 address 2001:db8:40::"+QString::number(id)+
                     "/64\nipv6 nd ra suppress\nipv6 ospf 1 area 0\nipv6 ospf hello-interval 1\nipv6 ospf dead-interval 4\nend");
    }
    b.advance(55*SEC);
    for(int id:{2,3,4,5}){
        auto view=b.ipv6Info(id)["ospf"].toMap();
        EXPECT(num(view,"full")==((id==4||id==5)?3:2));
        EXPECT(view["neighbors"].toList().size()==3);
    }
    capture("ospf6-lan");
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
