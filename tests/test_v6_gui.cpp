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
    bool sawNonce=false;
    for(auto raw:b.events("NDP",0)){
        for(auto layer:b.details(raw.toMap()["serial"].toULongLong())["layers"].toList()){
            if(str(layer.toMap(),"fields").contains("Nonce")){
                sawNonce=true;
                EXPECT(str(layer.toMap(),"why").contains("метк"));
            }
        }
    }
    EXPECT(sawNonce);
    bool sawOffer=false,sawRequest=false;
    for(auto raw:b.events("DHCPv6",0)){
        for(auto layer:b.details(raw.toMap()["serial"].toULongLong())["layers"].toList()){
            const auto part=layer.toMap();
            if(!str(part,"name").contains("DHCPv6"))continue;
            auto fields=str(part,"fields");
            EXPECT(fields.contains("IA_NA")&&!fields.contains("IA_PD"));
            EXPECT(!fields.contains("Статус")&&!fields.contains("отозван"));
            if(fields.contains("Advertise")||fields.contains("Reply")){
                sawOffer=true;
                EXPECT(fields.contains("T1 ")&&fields.contains("T2 ")&&fields.contains("Адрес действует"));
            }else if(fields.contains("Request")){
                sawRequest=true;
                EXPECT(!fields.contains("Адрес действует")&&!fields.contains("T1 "));
            }
        }
    }
    EXPECT(sawOffer&&sawRequest);
    b.execute(1,"ping -6 "+addr(2));b.advance(SEC);EXPECT(flag(status(1),"ok"));
    b.execute(1,"ping -6 -Q 0xB8 "+addr(2));b.advance(SEC);
    EXPECT(flag(status(1),"ok")&&num(status(1),"traffic",-1)==184);
    b.execute(1,"ping -6 -Q 256 "+addr(2));EXPECT(b.output(1).contains("0..255"));
    b.execute(1,"ping -6 "+addr(2));b.advance(SEC);
    EXPECT(flag(status(1),"ok")&&num(status(1),"traffic",-1)==0);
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
    b.execute(3,"conf t\nint Gi0/1\nipv6 mtu 1280\nipv6 nd router-preference high\nipv6 nd ra lifetime 900\nend");
    b.advance(8*SEC);
    EXPECT(num(port(3,1),"mtu")==1280&&num(port(3,1),"preference")==1&&num(port(3,1),"routerLife")==900);
    EXPECT(num(port(2),"activeMtu")==1280&&num(port(1),"activeMtu")==1500);
    b.execute(1,"ping -6 -l 1400 "+addr(2));b.advance(SEC);
    EXPECT(!flag(status(1),"ok")&&b.output(1).contains("Packet Too Big"));
    b.execute(1,"show ipv6 mtu");EXPECT(b.output(1).contains("PMTU 1280"));
    b.execute(1,"ping -6 -l 1400 "+addr(2));b.advance(SEC);
    EXPECT(flag(status(1),"ok")&&num(b.ipv6Info(1),"fragmented")==1&&num(b.ipv6Info(2),"reassembled")==1);
    bool fragment=false;
    for(auto raw:b.events("IPv6",0)){
        for(auto layer:b.details(raw.toMap()["serial"].toULongLong())["layers"].toList())
            if(str(layer.toMap(),"name").contains("IPv6 Fragment"))fragment=true;
    }
    EXPECT(fragment);
    b.clearOutput(1);b.clearEvents();
    b.execute(1,"ping -6 --dstopt -l 1224 "+addr(2));b.advance(SEC);
    EXPECT(flag(status(1),"ok")&&num(b.ipv6Info(1),"fragmented")==1);
    bool sawOptions=false;
    for(auto raw:b.events("ICMPv6",0)){
        for(auto layer:b.details(raw.toMap()["serial"].toULongLong())["layers"].toList())
            if(str(layer.toMap(),"name").contains("Destination Options"))sawOptions=true;
    }
    EXPECT(sawOptions);
    EXPECT(apply(1,{{"action","ping"},{"target",addr(2)},{"bytes",1225},{"destinationOptions",true}}));
    b.advance(SEC);
    EXPECT(flag(status(1),"ok")&&num(b.ipv6Info(1),"fragmented")==2);
    b.execute(2,"show ipv6 traffic");EXPECT(b.output(2).contains("С расширениями"));
    b.execute(1,"ping -6 --dstopt -l 65520 "+addr(2));EXPECT(b.output(1).contains("65 519"));
    EXPECT(apply(1,{{"action","flush"},{"index",0}}));
    EXPECT(port(1)["neighbors"].toList().isEmpty());
    auto bad=[&](int id,Map m){auto s=b.snapshot();EXPECT(!apply(id,m));EXPECT(s==b.snapshot());};
    auto mtu=automatic;
    for(int value:{-1,0,1279,1501}){mtu["mtu"]=value;bad(1,mtu);}
    bad(1,{{"action","ping"},{"target",addr(2)},{"bytes",65528}});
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
    // Ordinary workspace. No DHCPv4 and no default gateway. Test the
    // browser, terminal and inspector with the same two public APIs as QML.
    EXPECT(b.example(-1));b.add("pc",0,0);b.add("server",240,0);
    auto cable=b.connectPorts(1,"",2,"","auto",8);EXPECT(cable>0);
    manual["ip"]="2001:db8:14::3";EXPECT(apply(2,manual));
    manual["ip"]="2001:db8:14::2";manual["dns"]="2001:db8:14::3";EXPECT(apply(1,manual));
    QString body="<p>v6home</p>"+QString(12500,'W');
    QString zone="AAAA campus.test 2001:db8:14::3 600\nA campus.test 10.1.0.2\nA second.test 10.1.0.2\n"
                 "AAAA second.test 2001:db8:14::99\nAAAA missing.test 2001:db8:14::99\n"
                 "SRV _sip._tcp.campus.test 10 5 5060 campus.test 300\n"
                 "PTR 3.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.4.1.0.0.8.b.d.0.1.0.0.2.ip6.arpa campus.test";
    EXPECT(b.configure(2,{{"op","services"},{"dnsOn",true},{"zone",zone},{"page",body},{"http",true}}));
    EXPECT(b.configure(2,{{"op","apps"},{"action","settings"},{"https",true},{"names","campus.test,second.test,2001:db8:14::3"}}));
    b.advance(5*SEC);
    auto visit=[&](QString site,Ns wait=SEC){
        b.browse(1,site);b.advance(wait);auto result=b.webStatus(1);
        if(str(result,"state")!="ok")std::cerr<<site.toStdString()<<"  "<<b.webPage(1).left(200).toStdString()<<"\n";
        return result;
    };
    auto dig=[&](QString cmd){
        b.execute(1,"cls\n"+cmd);b.advance(SEC);return b.output(1);
    };
    auto hasPacket=[&](QString proto,QString family){
        for(auto event:b.events(proto,0))
            for(auto layer:b.details(event.toMap()["serial"].toULongLong())["layers"].toList())
                if(str(layer.toMap(),"name").contains(family))return true;
        return false;
    };
    b.execute(1,"ping -6 2001:db8:14::3");b.advance(7*SEC);
    bool validating=false,compactReply=false;
    for(auto raw:b.events("NDP",0)){
        for(auto layer:b.details(raw.toMap()["serial"].toULongLong())["layers"].toList()){
            const auto part=layer.toMap();
            validating|=str(part,"fields").contains("NS · проверка соседа")&&str(part,"why").contains("MAC уже известен");
            compactReply|=str(part,"fields").contains("NA · ответ соседа")&&str(part,"why").contains("MAC уже был");
        }
    }
    EXPECT(validating&&compactReply);
    auto firstPage=visit("http://[2001:db8:14::3]/");
    EXPECT(str(firstPage,"family")=="IPv6"&&str(firstPage,"status")=="200"&&b.webPage(1)==body);
    EXPECT(hasPacket("HTTP","IPv6"));
    EXPECT(str(visit("http://campus.test/"),"status")=="200");EXPECT(hasPacket("DNS","IPv6"));
    auto again=visit("campus.test");
    EXPECT(flag(again,"reused")&&flag(again,"cached")&&str(again,"status")=="304"&&b.webPage(1)==body);
    auto secure=visit("https://campus.test");
    EXPECT(flag(secure,"verified")&&str(secure,"family")=="IPv6"&&b.webPage(1)==body);
    EXPECT(hasPacket("TLS","IPv6"));
    EXPECT(flag(visit("https://[2001:db8:14::3]/"),"verified"));
    EXPECT(dig("ipconfig /displaydns").contains("AAAA  2001:db8:14::3"));
    EXPECT(!dig("ipconfig /flushdns\nipconfig /displaydns").contains("AAAA  2001:db8:14::3"));
    auto answer=dig("nslookup -6 -vc -type=A campus.test 2001:db8:14::3");
    EXPECT(answer.contains("TCP/53")&&answer.contains("10.1.0.2"));
    EXPECT(dig("nslookup -6 2001:db8:14::3").contains("campus.test"));
    EXPECT(dig("nslookup -6 -vc -type=SRV _sip._tcp.campus.test").contains("10 5 5060 campus.test"));
    EXPECT(dig("nslookup campus.test").contains("AAAA   2001:db8:14::3"));
    EXPECT(dig("curl -6 -r 0-12 http://campus.test").contains("<p>v6home</p>"));
    auto rangedHead=dig("curl -6 -I -r 0-12 http://campus.test");
    EXPECT(rangedHead.contains("HTTP/1.1 200")&&rangedHead.contains("Content-Length: "+QString::number(body.toUtf8().size())));
    EXPECT(!rangedHead.contains("Content-Range:")&&!rangedHead.contains("<p>v6home</p>"));
    EXPECT(dig("curl -6 -I https://campus.test").contains("HTTP/1.1 200"));
    EXPECT(dig("netstat -6").contains("IPv6   TCP"));
    EXPECT(dig("ping -6 campus.test").contains("→  2001:db8:14::3")&&flag(status(1),"ok"));
    EXPECT(dig("tracert campus.test").contains("2001:db8:14::3")&&flag(status(1),"trace"));
    EXPECT(dig("curl -6 http://[not-ip]/").contains("2001:db8::1"));
    EXPECT(dig("nslookup -6 -type=XYZ campus.test").contains("NS|MX"));
    before=b.snapshot();EXPECT(b.load(before));b.advance(5*SEC);EXPECT(before==b.snapshot());
    EXPECT(flag(visit("https://campus.test/"),"verified"));
    // Both families available. The first SYN to a silent on-link AAAA
    // must not stall IPv4, and the losing attempt must not send a request.
    EXPECT(b.configure(1,{{"op","host"},{"ip","10.1.0.1"},{"prefix",24},{"dns","10.1.0.2"}}));
    EXPECT(b.configure(2,{{"op","host"},{"ip","10.1.0.2"},{"prefix",24}}));b.advance(SEC);
    auto requests=[&]{return num(b.applicationInfo(2),"requests");};
    int count=requests();
    auto preferred=visit("https://campus.test");
    EXPECT(flag(preferred,"verified")&&str(preferred,"family")=="IPv6");
    EXPECT(requests()==count+1);
    b.browse(1,"https://second.test/");b.advance(210*MS);
    EXPECT(str(b.webStatus(1),"state")=="wait"&&requests()==count+1);
    b.advance(200*MS);auto backup=b.webStatus(1);
    EXPECT(str(backup,"state")=="ok"&&str(backup,"family")=="IPv4"&&flag(backup,"fallback"));
    EXPECT(b.webPage(1)==body&&flag(backup,"verified"));b.advance(15*SEC);
    EXPECT(requests()==count+2);
    EXPECT(str(visit("http://campus.test"),"family")=="IPv6");
    EXPECT(str(visit("http://second.test"),"family")=="IPv4");
    b.browse(1,"https://missing.test");b.advance(50*MS);
    EXPECT(flag(visit("https://campus.test"),"verified"));
    b.advance(15*SEC);EXPECT(b.webPage(1)==body&&str(b.webStatus(1),"target")=="2001:db8:14::3");
    manual["dns"]="";EXPECT(apply(1,manual));b.advance(3*SEC);
    EXPECT(dig("ping -6 campus.test").contains("→  2001:db8:14::3")&&flag(status(1),"ok"));
    EXPECT(str(visit("http://campus.test"),"family")=="IPv6");
    // Disabling a network card during DNS or TCP must retire its callbacks.
    b.browse(1,"http://[2001:db8:14::99]");b.advance(10*MS);
    EXPECT(apply(1,{{"action","interface"},{"index",0},{"mode",0}}));
    EXPECT(str(b.webStatus(1),"state")=="error");b.advance(90*SEC);
    EXPECT(str(visit("http://campus.test"),"family")=="IPv4");
    EXPECT(dig("netstat -6").contains("включите IPv6"));
    EXPECT(apply(1,manual));b.advance(4*SEC);b.browse(1,"https://second.test/");b.advance(90*MS);
    b.removeItems({1,2});b.advance(600*SEC);
    // A user-built network starting without a preset or any IPv4 addresses.
    EXPECT(b.example(-1));
    for(auto type:{"pc","server","router","router"})EXPECT(b.add(type,115*int(b.devices().size()),0)>0);
    EXPECT(b.connectPorts(1,"eth0",3,"Gi0/0","cross",9)>0);
    EXPECT(b.connectPorts(2,"eth0",4,"Gi0/0","cross",9)>0);
    EXPECT(b.connectPorts(3,"Gi0/1",4,"Gi0/1","cross",9)>0);
    for(int id:{3,4}){
        auto code=QString::number(id);
        b.execute(id,"enable\nconf t\nipv6 unicast-routing\nipv6 router ospf "+code+
                     "\nrouter-id 10.1.1."+code+"\nexit\nint Gi0/0\nno shutdown\nipv6 address 2001:db8:"+code+
                     "::1/64\nipv6 ospf "+code+" area 0\nexit\nint Gi0/1\nipv6 enable\nno shutdown\nipv6 ospf "+
                     code+" area 0.0.0.0 instance 2\nipv6 ospf network point-to-point\nipv6 ospf cost 9\n"
                     "ipv6 ospf hello-interval 1\nipv6 ospf dead-interval 4\nexit\nipv6 router ospf "+
                     code+"\npassive-interface Gi0/0\nend");
        if(b.output(id).contains("% "))std::cerr<<b.output(id).toStdString()<<"\n";
        EXPECT(!b.output(id).contains("% "));
        EXPECT(apply(id-2,automatic));
    }
    auto process=[&](int id){return b.ipv6Info(id)["ospf"].toMap();};
    auto lines=[&](int id){return process(id)["lines"].toList();};
    auto before6=b.snapshot();
    b.advance(12*SEC);
    for(int id:{3,4}){
        EXPECT(num(process(id),"process")==id&&num(process(id),"full")==1&&num(process(id),"paths")==1);
        EXPECT(flag(lines(id).value(0).toMap(),"passive")&&num(lines(id).value(1).toMap(),"instance")==2);
        b.execute(id,"show ipv6 ospf\nshow ipv6 ospf neighbor\nshow ipv6 ospf interface\nshow ipv6 ospf database\nshow ipv6 route ospf");
        EXPECT(b.output(id).contains("Full/P2P")&&b.output(id).contains("Intra-Area-Prefix")&&b.output(id).contains("[110/10]"));
        bad(id,{{"action","ospf"},{"scope","port"},{"index",1},{"area","5.5.5.5"},{"instance",32}});
        bad(id,{{"action","ospf"},{"scope","port"},{"index",1},{"area","4294967296"}});
        bad(id,{{"action","ospf"},{"scope","port"},{"index",1},{"area",0},{"dead",5},{"hello",6}});
        bad(id,{{"action","ospf"},{"scope","port"},{"index",1},{"area",0},{"cost",65536}});
        bad(id,{{"action","ospf"},{"scope","port"},{"index",3},{"area",0}});
        bad(id,{{"action","ospf"},{"scope","process"},{"routerId","0.0.0.0"}});
    }
    auto probe6=[&](){b.execute(1,"ping -6 "+addr(2));b.advance(SEC);return flag(status(1),"ok");};
    EXPECT(probe6());EXPECT(before6==b.snapshot());
    EXPECT(!b.events("OSPFv3",0).empty());
    bool hello6=false,prefix6=false;
    for(auto raw:b.events("OSPFv3",0)){
        auto item=b.details(num(raw.toMap(),"serial"))["layers"].toList().value(2).toMap();
        auto fields=str(item,"fields");
        EXPECT(str(item,"name").contains("OSPFv3")&&fields.contains("✓"));
        hello6|=fields.contains("Hello")&&fields.contains("Instance ID 2");
        prefix6|=fields.contains("Intra-Area-Prefix")&&fields.contains("2001:db8:4::/64");
    }
    EXPECT(hello6&&prefix6);
    // A user adds four independent sources, saves, and then clears them.
    // Malformed changes must leave the working process and its peers alone.
    for(Map m:{Map{{"bgp",Map{{"asn",0}}}},Map{{"static",Map{{"metric",16777215}}}},Map{{"default",Map{{"tag","4294967296"}}}},
               Map{{"connected",Map{{"type",3}}}},Map{{"bgp",Map{{"asn","65001"},{"always",true}}}},Map{{"other",Map{}}}})
        bad(4,{{"action","ospf"},{"scope","process"},{"exports",m}});
    b.clearOutput(4);
    b.execute(4,"conf t\nipv6 router ospf 4\nredistribute connected metric 9 metric-type 2 tag 0\n"
                "redistribute static metric 150\nredistribute bgp 4200000099 tag 25\n"
                "default-information originate always metric 3 metric-type 1 tag 4294967295\nend\nshow ipv6 ospf");b.advance(SEC);
    auto extConfig=b.snapshot();
    if(b.output(4).contains("% "))std::cerr<<b.output(4).toStdString()<<"\n";
    EXPECT(!b.output(4).contains("% ")&&b.output(4).contains("redistribute bgp 4200000099")&&b.output(4).contains("tag 0"));
    EXPECT(process(4)["exports"].toMap().size()==4);
    auto seeExternal=[&]{
        b.clearOutput(3);b.execute(3,"show ipv6 route ospf\nshow ipv6 ospf database external");
        auto text=b.output(3);
        EXPECT(text.contains("O E1  ::/0  [110/12]")&&text.contains("AS-External")&&text.contains("Tag 4294967295"));
        bool parsed=false;
        for(auto raw:b.events("OSPFv3",0)){
            auto item=b.details(num(raw.toMap(),"serial"))["layers"].toList().value(2).toMap();
            auto fields=str(item,"fields");
            parsed|=fields.contains("AS-External")&&fields.contains("Внешняя сеть ::/0")&&fields.contains("4294967295");
        }
        EXPECT(parsed);
    };
    seeExternal();
    b.execute(4,"conf t\nipv6 router ospf 4\nredistribute connected metric-type 3\n"
                "no redistribute bgp 550\nredistribute static metric 8 metric 3\nend");
    EXPECT(b.output(4).contains("% ")&&b.snapshot()==extConfig);
    EXPECT(b.load(extConfig));b.advance(10*SEC);EXPECT(b.snapshot()==extConfig);seeExternal();
    b.execute(4,"enable\nconf t\nipv6 router ospf 4\nno redistribute connected\nno redistribute static\nno redistribute bgp 4200000099\n"
                "no default-information originate\nend");b.advance(SEC);
    EXPECT(b.snapshot()==before6&&num(process(3),"paths")==1&&probe6());
    EXPECT(b.load(before6));b.advance(10*SEC);
    EXPECT(b.snapshot()==before6&&probe6());
    b.execute(4,"enable\nconf t\nint Gi0/1\nipv6 ospf instance 5\nend");b.advance(7*SEC);
    EXPECT(num(process(3),"full")==0&&str(lines(3).value(1).toMap(),"note").contains("Instance ID"));
    b.execute(4,"conf t\nint Gi0/1\nipv6 ospf instance 2\nend");b.advance(5*SEC);
    EXPECT(num(process(3),"full")==1);
    b.advance(2*SEC); // the new Router-LSA follows adjacency formation
    EXPECT(probe6());
    EXPECT(apply(4,{{"action","forward"},{"forward",false}}));b.advance(6*SEC);
    EXPECT(num(process(3),"full")==0&&num(process(4),"full")==0);
    EXPECT(apply(4,{{"action","forward"},{"forward",true}}));b.advance(7*SEC);
    EXPECT(probe6());
    b.execute(4,"conf t\nno ipv6 router ospf 4\nend");b.advance(6*SEC);
    EXPECT(num(process(4),"process")==0&&num(process(3),"paths")==0);
    EXPECT(b.load(before6));
    auto damaged=before6;auto nodes=damaged["devices"].toList();
    auto third=nodes[2].toMap();auto v=third["ipv6"].toMap();auto settings=v["ospf"].toMap();
    auto ospfLines=settings["lines"].toList();ospfLines<<ospfLines.value(0);settings["lines"]=ospfLines;
    v["ospf"]=settings;third["ipv6"]=v;nodes[2]=third;damaged["devices"]=nodes;
    EXPECT(!b.load(damaged));EXPECT(b.snapshot()==before6);
    b.removeItems({3,4});b.advance(240*SEC);
    EXPECT(b.openPreset("40-prefix"));if(b.presetKey()!="40-prefix")return 1;
    auto pdState=b.snapshot();b.advance(10*SEC);
    EXPECT(str(port(3,2),"pdName")=="HOME"&&str(port(3,2),"block")=="2001:db8:500::/56");
    EXPECT(str(port(3),"pdFrom")=="HOME"&&num(port(3),"pdIndex")==1);
    EXPECT(!apply(3,{{"action","release"},{"index",2}}));
    EXPECT(apply(3,{{"action","renew"},{"index",2}}));b.advance(SEC);
    EXPECT(num(port(3,2),"pdValid")>=88&&b.snapshot()==pdState);
    auto pdLan=port(3);pdLan["action"]="interface";pdLan["pdIndex"]=2;bad(3,pdLan);
    pdLan["pdIndex"]=-1;bad(3,pdLan);
    pdLan["pdIndex"]="17";EXPECT(apply(3,pdLan));b.advance(12*SEC);
    EXPECT(str(port(3),"subnet")=="2001:db8:500:11::/64"&&addr(1).startsWith("2001:db8:500:11:"));
    auto pdPool=port(4);pdPool["action"]="interface";pdPool["pdLength"]=65;bad(4,pdPool);
    pdPool["pdLength"]=56;
    for(auto invalid:{"::/64","2001:db8:500::1/48","2001:db8:10::/48","2001:db8:20::/48","2001:db8::/32","2001:db8:500::"}){
        pdPool["pdPool"]=invalid;bad(4,pdPool);
    }
    auto pdWan=port(3,2);pdWan["action"]="interface";pdWan["pdHint"]=65;bad(3,pdWan);
    pdWan["pdHint"]=60;bad(1,pdWan);pdWan["pdName"]="two spaces";bad(3,pdWan);
    EXPECT(b.load(pdState));
    b.execute(3,"enable\nconf t\nint Gi0/2\nno ipv6 dhcp client pd HOME\nipv6 dhcp client pd OFFICE\nipv6 dhcp client pd hint ::/58\nexit\nint Gi0/0\nipv6 address OFFICE ::a:0:0:0:1/64\nend");
    b.advance(12*SEC);
    EXPECT(str(port(3,2),"pdName")=="OFFICE"&&num(port(3,2),"pdHint")==58&&str(port(3,2),"block")=="2001:db8:500::/56");
    EXPECT(str(port(3),"pdFrom")=="OFFICE"&&num(port(3),"pdIndex")==10&&addr(1).startsWith("2001:db8:500:a:"));
    EXPECT(str(port(3,1),"subnet").isEmpty()&&addr(2).isEmpty());
    EXPECT(b.load(pdState));
    pdPool=port(4);pdPool["action"]="interface";pdPool.remove("pdPool");pdPool.remove("pdLength");
    pdPool["relay"]="2001:db8:20::7";EXPECT(apply(4,pdPool));
    Map remotePd{{"action","pool"},{"network","2001:db8:10::"},{"first",256},{"last",511},{"lifetime",90},
                 {"pdPool","2001:db8:700::/52"},{"pdLength",60}};
    EXPECT(apply(5,remotePd));auto relayedPd=b.snapshot();b.advance(15*SEC);
    EXPECT(str(port(3,2),"block")=="2001:db8:700::/60"&&num(b.ipv6Info(4),"relayReplies")>=2);
    EXPECT(num(b.ipv6Info(5)["pools"].toList().value(0).toMap(),"pdCount")==1&&num(port(4),"pdCount")==1);
    EXPECT(b.load(relayedPd)&&b.snapshot()==relayedPd);b.advance(10*SEC);
    b.execute(1,"ping -6 2001:db8:20::7");b.advance(SEC);EXPECT(flag(status(1),"ok")&&!num(port(4),"pdDrops"));
    EXPECT(b.openPreset("34-relay6"));if(b.presetKey()!="34-relay6")return 1;b.advance(7*SEC);
    auto relayState=b.snapshot();
    b.execute(3,"enable\nconf t\nint Gi0/0\nno ipv6 dhcp relay destination 2001:db8:30::2\nend");
    EXPECT(str(port(3),"relay").isEmpty());
    b.execute(3,"conf t\nint Gi0/0\nipv6 dhcp relay destination 2001:db8:30::2\nend\nshow ipv6 dhcp relay");
    EXPECT(str(port(3),"relay")=="2001:db8:30::2"&&b.output(3).contains("Переслано запросов"));
    EXPECT(b.snapshot()==relayState);
    EXPECT(str(port(3),"address")=="2001:db8:10::1"&&!port(3)["neighbors"].toList().empty());
    auto config=port(3);config["action"]="interface";
    for(auto invalid:{"fe80::a","::","127.0.0.1","ff02::1","2001:db8:10::1","2001:db8:20::1"}){
        config["relay"]=invalid;bad(3,config);
    }
    auto getPools=[&](){return b.ipv6Info(5)["pools"].toList();};
    auto pool=getPools().value(0).toMap();pool["action"]="pool";
    bad(1,pool);
    for(auto f:{"first","last","lifetime","dhcpPreference"}){
        auto invalid=pool;invalid[f]=-1;bad(5,invalid);
    }
    for(auto ip:{"fe80::","2001:db8:12::123","2001:db8::1/64","oops","ff02::"}){
        auto invalid=pool;invalid["network"]=ip;bad(5,invalid);
    }
    pool["lifetime"]=120;
    EXPECT(apply(5,pool)&&num(getPools().value(0).toMap(),"lifetime")==120);
    EXPECT(num(getPools().value(0).toMap(),"bound")==1);
    pool["remove"]=true;
    EXPECT(apply(5,pool)&&getPools().size()==1);
    b.execute(1,"ipconfig /renew6");b.advance(SEC);
    EXPECT(num(b.ipv6Info(5),"relayErrors")>0&&str(b.ipv6Info(5),"relayReason").contains("2001:db8:10::"));
    EXPECT(flag(port(2),"leased"));b.undo(false);EXPECT(getPools().size()==2);
    EXPECT(b.load(relayState));EXPECT(b.save(url)&&b.open(url));
    EXPECT(b.snapshot()==relayState);
    auto duplicate=relayState;auto list=duplicate["devices"].toList();
    auto last=list.last().toMap();auto conf=last["ipv6"].toMap();auto pools=conf["pools"].toList();
    if(pools.empty())return 1;
    pools.append(pools.value(0));conf["pools"]=pools;last["ipv6"]=conf;list.last()=last;duplicate["devices"]=list;
    EXPECT(!b.load(duplicate)&&b.snapshot()==relayState);
    b.advance(7*SEC);
    auto filter=[&](Map probe=Map{}){return b.access6Info(3,"LAN6",probe);};
    auto entries=[&](){return filter()["entries"].toList();};
    auto edit=[&](QString cmd,Map data){
        data["action"]="filter";data["name"]="LAN6";data["edit"]=cmd;return apply(3,data);
    };
    b.execute(3,"enable\nconf t\nipv6 access-list LAN6\n10 deny tcp any host 2001:db8:40::5 eq www log\n"
                "permit ipv6 any any sequence 90\nexit\nint Gi0/1\nipv6 traffic-filter LAN6 in\nend");
    EXPECT(entries().size()==2&&str(entries().value(0).toMap(),"text")=="deny tcp any host 2001:db8:40::5 eq 80 log");
    EXPECT(str(filter()["ports"].toList().value(1).toMap(),"in")=="LAN6");
    auto plan=b.snapshot();
    Map test{{"src","2001:db8:20::200"},{"dst","2001:db8:40::5"},{"next",6},{"dport",80}};
    EXPECT(!flag(filter(test),"permit")&&str(filter(test),"reason")=="Строка 10");
    test["next"]=58;EXPECT(flag(filter(test),"permit")&&str(filter(test),"reason")=="Строка 90");
    test["src"]="10.1.1.3";EXPECT(!str(filter(test),"error").isEmpty());
    EXPECT(num(entries().value(0).toMap(),"hits")==0&&b.snapshot()==plan);
    EXPECT(!edit("add",{{"line","10 deny ipv6 any any"}})&&!edit("replace",{{"line","1 deny ipv6 any any"}}));
    EXPECT(!edit("bind",{{"index",-1},{"in",true}})&&!edit("bind",{{"index",0},{"in",true},{"remove",true}}));
    EXPECT(!edit("bind",{{"index",1},{"in",3}})&&!edit("add",{{"line","deny tcp any any eq 67890"}}));
    EXPECT(plan==b.snapshot());
    EXPECT(apply(2,{{"action","ping"},{"target","2001:db8:40::5"},{"bytes",4200},{"destinationOptions",true}}));
    b.advance(SEC);EXPECT(flag(status(2),"ok")&&num(entries().value(1).toMap(),"hits")>0);
    b.browse(2,"http://[2001:db8:40::5]");b.advance(SEC);
    EXPECT(num(entries().value(0).toMap(),"hits")>0&&!b.webPage(2).contains("Сервер адресов"));
    b.execute(3,"show ipv6 access-list LAN6");EXPECT(b.output(3).contains("Gi0/1 in")&&b.output(3).contains("совп."));
    b.execute(3,"clear ipv6 access-list LAN6");
    EXPECT(!num(entries().value(0).toMap(),"hits")&&!num(entries().value(1).toMap(),"hits"));
    EXPECT(plan==b.snapshot()&&b.save(url)&&b.open(url));
    EXPECT(plan==b.snapshot()&&entries().size()==2);
    EXPECT(edit("replace",{{"line","10 permit tcp any any eq 80"}}));
    b.advance(8*SEC);b.browse(2,"http://[2001:db8:40::5]");b.advance(2*SEC);
    EXPECT(b.webPage(2).contains("Сервер адресов"));
    b.execute(3,"enable\nconf t\nipv6 access-list LAN6\nno 10\nexit\nint Gi0/1\nno ipv6 traffic-filter LAN6 in\nend");
    EXPECT(entries().size()==1&&str(filter()["ports"].toList().value(1).toMap(),"in").isEmpty());
    EXPECT(edit("drop",{})&&filter()["name"].toString().isEmpty());
    EXPECT(b.snapshot()==relayState);
    for(auto line:{"10 permit ip any any","10 deny ipv6 any any","deny ipv6 any any"}){
        auto invalid=plan;auto ds=invalid["devices"].toList();auto rt=ds.value(2).toMap();auto v6=rt["ipv6"].toMap();
        auto sets=v6["filters"].toList();auto set=sets.value(0).toMap();auto ls=set["entries"].toList();
        ls<<QString(line);set["entries"]=ls;sets=List{set};v6["filters"]=sets;rt["ipv6"]=v6;ds[2]=rt;invalid["devices"]=ds;
        EXPECT(!b.load(invalid));EXPECT(b.snapshot()==relayState);
    }
    // Area 10 has R3 (branch) and R4 (border). R4's other links stay
    // normal, so the synthetic ::/0 must not appear in areas 0 and 20.
    EXPECT(b.openPreset("31-ospf6"));
    auto branchState=b.snapshot();b.advance(15*SEC);
    auto areas=[&](int id){return process(id)["stubs"].toMap();};
    auto areaConfig=[&](int id,const Map& stubs){
        return apply(id,{{"action","ospf"},{"scope","process"},{"stubs",stubs}});
    };
    auto branchCost=[&](int id){
        for(auto raw:table(id)){
            auto route=raw.toMap();
            if(str(route,"origin")=="I"&&num(route,"prefix")==0)return num(route,"metric");
        }
        return -1;
    };
    for(Map malformed:{Map{{"0",1}},Map{{"10",0}},Map{{"10",16777215}},Map{{"4294967296",10}},Map{{"10","?"}}}){
        EXPECT(!areaConfig(4,malformed));EXPECT(b.snapshot()==branchState);
    }
    EXPECT(areaConfig(4,{{"10",17}}));
    b.advance(12*SEC);
    EXPECT(num(process(3),"full")==0&&branchCost(3)<0);
    b.execute(3,"enable\nconf t\nipv6 router ospf 1\narea 10 stub\nend");
    auto stubState=b.snapshot();
    EXPECT(num(areas(4),"10")==17&&num(areas(3),"10")==1);
    // A branch with active redistribution must retain a non-stub area.
    // Edits from the IPv6 and OSPF pages must enforce the same rule.
    EXPECT(apply(3,{{"action","ospf"},{"scope","port"},{"index",1},{"area","0"}}));
    b.execute(3,"conf t\nipv6 router ospf 1\ndefault-information originate always\nend");
    EXPECT(flag(process(3)["exports"].toMap()["default"].toMap(),"always"));
    bad(3,{{"action","interface"},{"index",1},{"mode",0}});
    bad(3,{{"action","ospf"},{"scope","port"},{"index",1},{"remove",true}});
    bad(3,{{"action","ospf"},{"scope","port"},{"index",1},{"area","10"}});
    EXPECT(b.load(stubState));
    EXPECT(b.save(url)&&b.open(url)&&b.snapshot()==stubState);
    b.advance(25*SEC);
    EXPECT(num(process(3),"full")==1&&branchCost(3)==19);
    EXPECT(branchCost(5)<0&&branchCost(6)<0);
    bool stubHello=false,normalHello=false,stubDefault=false;
    for(auto raw:b.events("OSPFv3",0)){
        for(auto layer:b.details(num(raw.toMap(),"serial"))["layers"].toList()){
            auto text=str(layer.toMap(),"fields");
            if(text.contains("Hello")&&text.contains("Область 10 "))stubHello|=text.contains("E = 0");
            if(text.contains("Hello")&&text.contains("Область 0 "))normalHello|=text.contains("E = 1");
            if(text.contains("Inter-Area-Prefix")&&text.contains("::/0   Стоимость 17"))stubDefault=true;
        }
    }
    EXPECT(stubHello&&normalHello&&stubDefault);
    b.execute(4,"enable\nconf t\nipv6 router ospf 1\narea 10 default-cost 41\nend");
    b.advance(9*SEC);EXPECT(branchCost(3)==43);
    EXPECT(areaConfig(3,{}));EXPECT(areaConfig(4,{}));
    b.advance(20*SEC);EXPECT(branchCost(3)<0&&num(process(3),"full")==1);
    EXPECT(b.snapshot()==branchState);
    std::cout<<checks<<" dual stack checks, "<<failures<<" failures\n";
    return failures?1:0;
}
