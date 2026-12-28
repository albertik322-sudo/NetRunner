// An ordinary document assembled using only the invokable editor API.
// No direct access to the simulator, lesson factories or pre-filled tables.
#include "Bridge.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QDir>
#include <iostream>

namespace {
int checks=0,failures=0;
QString number(int n){return QString::number(n);}
QString gi(int i){return "Gi0/"+number(i);}
QString fa(int i){return "Fa0/"+number(i);}
QString prefix(int n){return "10.64."+number(n)+".";}
QString data(const QVariant& v){return QString::fromUtf8(QJsonDocument::fromVariant(v).toJson(QJsonDocument::Compact));}
#define EXPECT(expr) check(bool(expr),#expr,__LINE__)
struct Campus {
    Bridge b{nullptr,true};
    int edge=0,north=0,south=0,dc=0,fw=0,isp=0,publicWeb=0,core=0,hub=0,dns=0;
    int desk=0,phone=0,other=0,printer=0,sensor=0,camera=0,lab6=0;
    int mainWire=0,spareWire=0,wan=0,trunk=0,upA=0,upB=0,internet=0,serverWire=0,listenerWire=0;
    int sw[4]{},staffAP[4]{},guestAP[4]{};
    int problems=0;
    QList<int> staff,guests,desks;
    QString captures;
    const QString zone="A learn.campus.test 10.64.50.53 300\nA news.test 198.51.100.80 300\n"
                       "AAAA learn.campus.test 2001:db8:64:50::53 300\nAAAA news.test 2001:db8:51:100::80 300";
    void check(bool result,const char* statement,int line){
        ++checks;
        if(!result&&++failures<32)std::cerr<<"line "<<line<<"  @"<<b.seconds()<<"  "<<statement<<"\n";
    }
    Campus(){
        QObject::connect(&b,&Bridge::problem,[this](QString s){
            if(++problems<12)std::cerr<<"editor @"<<b.seconds()<<" "<<s.toStdString()<<"\n";
        });
        EXPECT(b.example(-1));b.play(false,1);
        config(0,{{"op","title"},{"title","Кампус · четыре корпуса и два маршрута"}});
    }
    void config(int id,Map m){
        bool ok=b.configure(id,m);
        if(!ok&&failures<16)std::cerr<<"device "<<id<<" "<<data(m).toStdString()<<"\n";
        EXPECT(ok);
    }
    int add(QString type,int x,int y,QString name=""){
        int n=b.add(type,x,y);EXPECT(n>0);
        if(!name.isEmpty())config(n,{{"op","name"},{"name",name}});
        return n;
    }
    int link(int a,QString pa,int c,QString pc="",int fixed=0){
        int n=b.connectPorts(a,pa,c,pc,"auto",fixed?fixed:5,fixed>0);EXPECT(n>0);return n;
    }
    void cli(int id,QString commands){
        b.clearOutput(id);
        b.execute(id,(b.prompt(id).contains(">")?"enable\n":"")+QString("conf t\n")+commands+"\nend");
        auto text=b.output(id);
        if(text.contains("%")){
            if(failures<10)std::cerr<<text.toStdString()<<"\n";
            EXPECT(false);
        }
    }
    void ipPort(int r,int i,QString ip,int bits=30){
        config(r,{{"op","port"},{"port",gi(i)},{"ip",ip},{"prefix",bits},{"up",true}});
    }
    void host(int h,QString ip,QString gw,QString ns="10.64.50.53"){
        config(h,{{"op","host"},{"ip",ip},{"prefix",24},{"gateway",gw},{"dns",ns}});
    }
    void card6(int id,int i,QString address,QString gw="",QString resolver=""){
        config(id,{{"op","ipv6"},{"action","interface"},{"mode",2},{"index",i},{"ip",address},
                   {"prefix",64},{"gateway",gw},{"dns",resolver}});
    }
    Map learned6(int id,QString prefix,QString type){
        for(auto raw:b.ipv6Info(id)["table"].toList()){
            auto m=raw.toMap();
            if(str(m,"network")==prefix&&str(m,"origin")==type)return m;
        }
        return {};
    }
    void port(int s,QString p,int vlan,bool leaf=true){
        config(s,{{"op","port"},{"port",p},{"up",true},{"trunk",!vlan},{"allowed","10,20,30,40"},
                  {"vlan",vlan?vlan:1},{"edge",leaf},{"nonegotiate",true}});
    }
    void pair(int x,QString a,int y,QString c,int& wire){
        port(x,a,0,false);port(y,c,0,false);wire=link(x,a,y,c);
    }
    void line(int wire,bool online){config(wire,{{"op","line"},{"enabled",online}});}
    void physical(int wire,int rate,int queue=128,int ber=0){
        config(wire,{{"op","physical"},{"checkReach",true},{"queueLimit",queue},{"speedMbps",rate},{"berExponent",ber}});
    }
    void elapse(Ns t){
        // Keep individual work slices close to the interactive use case.
        for(;t>0;){auto dt=std::min(t,500*MS);b.advance(dt);t-=dt;}
    }
    void capture(QString name,int wire=0){
        if(!captures.isEmpty())EXPECT(b.exportFile(QUrl::fromLocalFile(captures+"/"+name+".pcap"),0,wire));
    }
    QString addr(int id){return str(b.info(id),"ip");}
    bool ping(int src,int dst,Ns t=SEC){
        bool started=b.probe(src,dst);EXPECT(started);elapse(t);
        return started&&num(b.probeStatus(),"received")==1;
    }
    bool visit(int id,QString site,QString body,Ns wait=2*SEC){
        b.browse(id,site);elapse(wait);auto page=b.webStatus(id);
        return str(page,"state")=="ok"&&b.webPage(id).contains(body);
    }
    void access();
    void backbone();
    void services();
    void build();
    void verifyLeases(bool full);
    void exercise();
    void outside();
    void loadTest(const Map& original);
    void resilience();
    void experiment();
};
void Campus::backbone(){
    edge=add("router",-450,0,"Шлюз");north=add("router",-70,-180,"Север");
    south=add("router",-70,180,"Юг");dc=add("router",310,0,"ЦОД");
    fw=add("firewall",620,0,"Граница");isp=add("router",920,0,"Провайдер");
    publicWeb=add("server",1210,0,"Новости");
    mainWire=link(edge,gi(1),north,gi(0));link(north,gi(1),dc,gi(0));
    spareWire=link(edge,gi(2),south,gi(0));link(south,gi(1),dc,gi(1));
    wan=link(dc,gi(3),fw,gi(0));internet=link(fw,gi(1),isp,gi(0));link(isp,gi(1),publicWeb);
    physical(mainWire,1000);physical(spareWire,100);physical(internet,100);
    auto p=[](int n){return "10.255.0."+number(n);};
    ipPort(edge,1,p(1));ipPort(north,0,p(2));ipPort(north,1,p(5));ipPort(dc,0,p(6));
    ipPort(edge,2,p(9));ipPort(south,0,p(10));ipPort(south,1,p(13));ipPort(dc,1,p(14));
    ipPort(dc,2,prefix(50)+"1",24);ipPort(dc,3,p(17));ipPort(fw,0,p(18));
    ipPort(fw,1,"192.0.2.1");ipPort(isp,0,"192.0.2.2");ipPort(isp,1,"198.51.100.1",24);
    host(publicWeb,"198.51.100.80","198.51.100.1","");
    config(publicWeb,{{"op","services"},{"http",true},{"page","Выпуск новостей · учебная сеть провайдера"}});
    config(publicWeb,{{"op","apps"},{"action","settings"},{"https",true},{"names","news.test"}});
    cli(fw,"ip route 10.64.0.0 255.255.0.0 10.255.0.17\naccess-list 42 permit 10.64.0.0 0.0.255.255\n"
           "int Gi0/0\nip nat inside\nint Gi0/1\nip nat outside\nexit\nip nat inside source list 42 interface Gi0/1 overload\n"
           "router bgp 65001\nbgp router-id 192.0.2.1\nneighbor 192.0.2.2 remote-as 65051");
    cli(isp,"router bgp 65051\nbgp router-id 192.0.2.2\nneighbor 192.0.2.1 remote-as 65001\nnetwork 198.51.100.0 mask 255.255.255.0");
    // OSPF is limited to the campus. The provider sends only its information subnet.
    cli(dc,"ip route 198.51.100.0 255.255.255.0 10.255.0.18");
}
void Campus::access(){
    core=add("switch",-760,0,"Ядро");
    ipPort(edge,0,"",24);port(core,gi(1),0);trunk=link(edge,gi(0),core,gi(1));
    for(int v:{10,20,30,40}){
        config(edge,{{"op","dot1q"},{"port",gi(0)},{"up",true},{"prefix",24},{"suffix",v},{"vlan",v},{"ip",prefix(v)+"1"}});
        if(v==40)continue;
        auto net=prefix(v);
        cli(edge,"ip dhcp excluded-address "+net+"1 "+net+"19\nip dhcp pool VLAN"+number(v)+
             "\nnetwork "+net+"0 255.255.255.0\ndefault-router "+net+"1\ndns-server 10.64.50.53\nlease 0 0 4");
    }
    cli(edge,"access-list 130 permit udp any any eq 67\naccess-list 130 permit udp any host 10.64.50.53 eq 53\n"
             "access-list 130 permit tcp any host 10.64.50.53 eq 53\naccess-list 130 deny ip any 10.0.0.0 0.255.255.255\n"
             "access-list 130 permit ip any any\nint Gi0/0.30\nip access-group 130 in");
    for(int k=0;k<4;++k)sw[k]=add("switch",k<2?-1160:-2050,(k%2?1:-1)*260,"Корпус-"+number(k+1));
    for(int s:{core,sw[0],sw[1],sw[2],sw[3]}){
        for(int v:{10,20,30,40})config(s,{{"op","switching"},{"part","vlan"},{"vlan",v},{"name","LAN-"+number(v)}});
        cli(s,"spanning-tree mode rapid-pvst\nspanning-tree priority "+number(s==core?4096:32768));
    }
    pair(core,gi(2),sw[0],gi(1),upA);pair(core,fa(8),sw[1],gi(1),upB);
    int tie=0;
    pair(sw[0],gi(2),sw[1],gi(2),tie);
    for(int k=0;k<2;++k)pair(sw[k],fa(7),sw[k+2],gi(1),tie);
    const int low[]={1,6,11,1};
    for(int k=0;k<4;++k){
        int x=k<2?-1160:-2050,d=k%2?1:-1,y=d*260,s=sw[k];
        for(int j=0;j<4;++j){
            const int positions[]={-354,-71,71,354};
            int client=add("pc",x+positions[j],y+170*d,"ПК-"+number(k+1)+number(j+1));
            if(!desk)desk=client;
            port(s,fa(j+1),10);link(s,fa(j+1),client);
            config(client,{{"op","host"},{"dhcp",true}});desks<<client;
        }
        for(int n=0;n<2;++n){
            bool guest=n>0;
            int ax=x+(guest?1:-1)*213,ay=y+170*d;
            int ap=add("ap",ax,ay,(guest?"Гости-":"Кафедра-")+number(k+1));
            (guest?guestAP[k]:staffAP[k])=ap;
            port(s,fa(5+n),guest?30:20);link(s,fa(5+n),ap);
            Map radio{{"op","radio"},{"enabled",true},{"ssid",guest?"Campus-Guest":"Campus-Team"},
                      {"band",guest?24:50},{"channel",guest?low[k]:36+4*k},{"wifi6",true},{"width",20},{"auth","wpa2"},
                      {"measured",true},{"powerDbm",16},{"load",3},{"secure",true},{"key",guest?"campus-demo":"team-demo"}};
            config(ap,radio);
            // Signal paths to the outer seats cross a partition.
            EXPECT(b.wall({{"x",ax-115},{"x2",ax+115},{"y",ay+70*d},{"y2",ay+70*d},{"material","brick"}})>0);
            for(int j=0;j<4;++j){
                int laptop=add("laptop",ax+(j%2?84:-84),ay+d*(157+(j/2)*153));
                config(laptop,radio);config(laptop,{{"op","host"},{"dhcp",true}});
                (guest?guests:staff)<<laptop;
            }
        }
        auto type=QStringList{"phone","iot","printer","camera"}.at(k);
        int target=add(type,x-225,y-d*145);
        port(s,fa(8),40);link(s,fa(8),target);host(target,prefix(40)+number(10+k),prefix(40)+"1");
        switch(k){case 0:phone=target;break;case 1:sensor=target;break;case 2:printer=target;break;case 3:camera=target;break;}
    }
    // A real, trusted uplink with a dynamically learned client binding.
    config(sw[2],{{"op","protection"},{"mode","policy"},{"port",gi(1)},{"vlan",10},{"snooping",true},{"dhcpTrusted",true}});
    config(sw[2],{{"op","protection"},{"mode","policy"},{"port",fa(1)},{"vlan",10},{"snooping",true},{"source",true}});
}
void Campus::services(){
    hub=add("switch",310,300,"Сервисы");
    dns=add("server",150,490,"Учебный-портал");other=add("phone",465,490,"Приёмная");
    link(hub,gi(1),dc,gi(2));serverWire=link(hub,gi(2),dns);listenerWire=link(hub,fa(1),other);
    host(dns,prefix(50)+"53",prefix(50)+"1");host(other,prefix(50)+"42",prefix(50)+"1");
    config(dns,{{"op","services"},{"http",true},{"dnsOn",true},{"zone",zone},{"page","Библиотека кампуса · сеть сотрудников"},
                {"ntp",true},{"syslog",true},{"tftp",true},{"write",true}});
    config(dns,{{"op","apps"},{"action","settings"},{"https",true},{"names","learn.campus.test,2001:db8:64:50::53"},
                {"ftp",true},{"ssh",true},{"telnet",true}});
    // A separate IPv6 workstation. The same links carry both families.
    lab6=add("pc",-450,-300,"Практикум-IPv6");
    link(edge,gi(3),lab6);ipPort(edge,3,"",24);
    // The north and south paths carry OSPFv2 and OSPFv3 together.
    QString a="2001:db8:64:1::",z="2001:db8:64:50::",m="2001:db8:64:a::",n="2001:db8:64:b::";
    QString c="2001:db8:64:c::",d="2001:db8:64:d::",f="2001:db8:64:f::",w="2001:db8:51:ff::",s="2001:db8:51:100::";
    card6(edge,3,a+"1");card6(edge,1,m+"1");card6(north,0,m+"2");card6(north,1,n+"1");card6(dc,0,n+"2");
    card6(edge,2,c+"1");card6(south,0,c+"2");card6(south,1,d+"1");card6(dc,1,d+"2");
    card6(dc,2,z+"1");card6(dns,0,z+"53",z+"1");card6(lab6,0,a+"2",a+"1",z+"53");
    card6(dc,3,f+"1");card6(fw,0,f+"2");card6(fw,1,w+"1");card6(isp,0,w+"2");
    card6(isp,1,s+"1");card6(publicWeb,0,s+"80",s+"1");
    auto trunk6=[](int index,int cost,int area=0){
        return "\nint "+gi(index)+"\nipv6 ospf 6 area "+number(area)+"\nipv6 ospf network point-to-point\nipv6 ospf cost "+number(cost)+
                "\nipv6 ospf hello-interval 1\nipv6 ospf dead-interval 4";
    };
    for(int r:{edge,north,south,dc}){
        QString routes="router ospf 1\nrouter-id 10.254.0."+number(r)+"\nnetwork 10.255.0.0 0.0.0.15 area 0";
        if(r==edge||r==dc)routes+="\nredistribute connected subnets";
        if(r==dc)routes+="\nredistribute static subnets";
        QString dual="ipv6 router ospf 6\nrouter-id 10.254.0."+number(r)+"\nexit";
        for(int j=0;j<2;++j){
            int index=j+(r==edge?1:0);
            int cost=(r==south||((r==edge||r==dc)&&j==1))?30:10;
            routes+="\nint "+gi(index)+"\nip ospf network point-to-point\nip ospf cost "+number(cost)+
                    "\nip ospf hello-interval 1\nip ospf dead-interval 4";
            dual+=trunk6(index,cost);
        }
        if(r==dc)dual+=trunk6(3,4,10);
        if(r==dc||r==edge){
            auto lan=gi(r==dc?2:3);
            dual+="\nint "+lan+"\nipv6 ospf 6 area 0\nexit\nipv6 router ospf 6\npassive-interface "+lan;
        }
        cli(r,routes);cli(r,dual);
    }
    // One TCP session carries both families. The return route to the lab
    // must exist in the internal RIB before the firewall can advertise it.
    cli(fw,"ipv6 router ospf 6\nrouter-id 10.254.0.5\nredistribute bgp 65001 metric 35 metric-type 2 tag 65051\nexit"+trunk6(0,4,10));
    cli(fw,"router bgp 65001\naddress-family ipv6 unicast\nneighbor 192.0.2.2 activate\nnetwork 2001:db8:64:1::/64\nexit-address-family");
    cli(isp,"router bgp 65051\naddress-family ipv6 unicast\nneighbor 192.0.2.1 activate\nnetwork 2001:db8:51:100::/64\nexit-address-family");
}
void Campus::build(){
    backbone();access();services();
    EXPECT(b.annotate("Сотрудники · Campus-Team\nlearn.campus.test и news.test",-640,350,380,86)>0);
    EXPECT(b.annotate("Гости · Campus-Guest\nТолько news.test · список 130",-640,485,380,86)>0);
    EXPECT(b.annotate("OSPFv2 и OSPFv3 · два пути к ЦОД\nСевер 1 Гбит/с, юг 100 Мбит/с",-240,-470,380,86)>0);
    EXPECT(b.annotate("Провайдер · AS 65051\nСеть BGP 198.51.100.0/24",760,-290,340,86)>0);
}
void Campus::verifyLeases(bool full){
    QSet<QString> assigned;
    int bad=0;
    for(int v:{10,20,30}){
        auto& clients=v==10?desks:v==20?staff:guests;
        for(int client:clients){
            auto info=b.info(client);auto ip=str(info,"ip");
            bool ok=ip.startsWith(prefix(v))&&flag(info,"bound")&&str(info,"gateway")==prefix(v)+"1"&&str(info,"dns")==prefix(50)+"53";
            if(!ok&&++bad<5){
                auto radio=info["radio"].toMap();
                std::cerr<<client<<" ["<<ip.toStdString()<<"] AP "<<num(radio,"ap")<<" "<<str(radio,"state").toStdString()<<"\n";
            }
            EXPECT(ok);
            EXPECT(!assigned.contains(ip));assigned.insert(ip);
            if(v>10)EXPECT(num(info["radio"].toMap(),"ap")>0);
        }
    }
    std::cout<<"DHCP "<<assigned.size()<<" unique addresses, "<<bad<<" incomplete\n";
    for(int r:{edge,north,south,dc})EXPECT(b.routingInfo(r,"ospf",true)["neighbors"].toList().size()==2);
    EXPECT(!b.info(fw)["bgp"].toMap()["paths"].toList().empty());
    for(int id:{edge,north,south,dc,fw})EXPECT(num(b.ipv6Info(id)["ospf"].toMap(),"full")==int(id==dc?3:id==fw?1:2));
    EXPECT(num(learned6(edge,"2001:db8:64:50::","O"),"index")==1);
    EXPECT(num(learned6(edge,"2001:db8:51:100::","E2"),"index")==1);
    if(!full)return;
    for(int id:desks+staff)EXPECT(ping(id,dns,200*MS));
    for(int id:guests)EXPECT(ping(id,publicWeb,200*MS));
}
void Campus::exercise(){
    EXPECT(visit(desk,"https://learn.campus.test","Библиотека"));
    EXPECT(flag(b.webStatus(desk),"verified"));
    EXPECT(visit(lab6,"https://learn.campus.test","Библиотека"));
    EXPECT(str(b.webStatus(lab6),"family")=="IPv6");capture("campus-6",serverWire);
    // An IPv6 ingress policy must not affect the simultaneous IPv4 users.
    auto snapshot=b.snapshot();
    auto probe6=[&](){
        config(lab6,{{"op","ipv6"},{"action","ping"},{"target","2001:db8:64:50::53"},{"bytes",4200},{"destinationOptions",true}});
        elapse(100*MS);return flag(b.ipv6Info(lab6)["ping"].toMap(),"ok");
    };
    EXPECT(probe6());
    b.execute(edge,"enable\nconf t\nipv6 access-list LAB6\n10 deny icmp any any echo-request\n"
                   "20 permit ipv6 any any\nexit\nint Gi0/3\nipv6 traffic-filter LAB6 in\nend");
    EXPECT(!probe6());
    EXPECT(visit(lab6,"https://learn.campus.test","Библиотека"));
    EXPECT(ping(staff[1],dns,200*MS));
    auto rules=b.access6Info(edge,"LAB6")["entries"].toList();
    EXPECT(num(rules.value(0).toMap(),"hits")==1&&num(rules.value(1).toMap(),"hits")>0);
    b.execute(edge,"conf t\nno ipv6 access-list LAB6\nend");
    EXPECT(b.snapshot()==snapshot&&probe6());
    EXPECT(visit(staff[0],"https://news.test","новостей"));
    EXPECT(visit(guests[0],"https://news.test","новостей"));
    EXPECT(str(b.webStatus(guests[0]),"target")=="198.51.100.80");
    EXPECT(num(b.firewallInfo(fw),"answers")>0);capture("campus-provider",internet);
    EXPECT(!ping(guests[3],dns));EXPECT(!ping(guests.last(),staff.last()));
    b.execute(guests[0],"nslookup -vc learn.campus.test");elapse(SEC);
    EXPECT(b.output(guests[0]).contains("10.64.50.53")&&b.output(guests[0]).contains("TCP/53"));
    auto hits=num(b.applicationInfo(dns),"requests");
    EXPECT(!visit(guests.last(),"https://learn.campus.test","Библиотека"));
    EXPECT(num(b.applicationInfo(dns),"requests")==hits);
    EXPECT(visit(staff.last(),"https://learn.campus.test","Библиотека"));
    auto task=[&](int from,QString action,int to,QString value=""){
        config(from,{{"op","station"},{"action",action},{"target",addr(to)},{"value",value}});
    };
    task(phone,"call",other);task(staff[2],"watch",camera);task(desk,"print",printer,"Расписание занятий");
    task(staff[8],"measure",sensor);elapse(3*SEC);
    EXPECT(num(b.stationInfo(staff[2])["video"].toMap(),"frames")>=10);
    EXPECT(num(b.stationInfo(phone)["call"].toMap(),"received")>=100);
    EXPECT(num(b.stationInfo(other)["call"].toMap(),"received")>=100);
    EXPECT(!str(b.stationInfo(staff[8]),"response").isEmpty());
    EXPECT(!b.stationInfo(printer)["jobs"].toList().empty());
    capture("campus-voice",trunk);
    elapse(8*SEC);
    EXPECT(!flag(b.stationInfo(phone)["call"].toMap(),"active"));
    EXPECT(num(b.stationInfo(other)["call"].toMap()["quality"].toMap(),"reports")>0);
    int baseline=num(b.applicationInfo(dns),"requests");
    for(int client:desks+staff)b.browse(client,"https://learn.campus.test");
    elapse(9*SEC);
    for(int client:desks+staff)EXPECT(str(b.webStatus(client),"state")=="ok"&&flag(b.webStatus(client),"verified"));
    EXPECT(num(b.applicationInfo(dns),"requests")==baseline+desks.size()+staff.size());
    capture("campus-https",serverWire);
    // Three legitimate flows at once. The IPv6 and staff connections
    // terminate on separate stacks of the same portal. Guest access to
    // that portal must fail even while the public destination is reachable.
    for(int id:{dns,publicWeb})b.execute(id,"iperf3 -s");
    // A small ring can evict the greeting before the control socket
    // closes. Keep the start of all four simultaneous tests for PCAP.
    EXPECT(b.setTraceLimit(10000));
    b.clearEvents();
    b.execute(staff[1],"iperf3 -c 10.64.50.53 -u -t 1 -b 1M -l 1000 --dscp 46");
    b.execute(guests[1],"iperf3 -c 198.51.100.80 -n 64K -R");
    b.execute(lab6,"iperf3 -c 2001:db8:64:50::53 -n 64K");
    b.execute(guests[2],"iperf3 -c 10.64.50.53 -n 64K");
    for(int i=0;i<30;++i)b.advance(100*MS);
    for(int id:{staff[1],guests[1],lab6}){
        auto result=b.speedInfo(id);
        if(!flag(result,"complete"))std::cerr<<"iPerf3 "<<id<<" "<<b.output(id).right(350).toStdString()<<"\n";
        EXPECT(flag(result,"complete")&&result["rxMbps"].toDouble()>0);
        EXPECT(num(result,"received")==int(id==staff[1]?125000:65536));
        EXPECT(num(result,"family")==int(id==lab6?6:4));
    }
    EXPECT(str(b.speedInfo(publicWeb),"target")=="192.0.2.1");
    EXPECT(!b.events("iPerf3",trunk).empty()&&!b.events("iPerf3",internet).empty());
    std::cout<<"iPerf3 virtual frames "<<b.count()<<" evicted "<<b.overwritten()<<"\n";
    EXPECT(!b.overwritten());
    capture("campus-iperf",serverWire);capture("campus-iperf-nat",internet);
    elapse(5*SEC);
    EXPECT(flag(b.speedInfo(guests[2]),"failed"));
    for(int id:{dns,publicWeb})b.execute(id,"iperf3 --off");
}
void Campus::outside(){
    auto old=b.snapshot();
    auto web6=[&](){
        bool ok=visit(lab6,"https://news.test","новостей");
        return ok&&flag(b.webStatus(lab6),"verified")&&str(b.webStatus(lab6),"target")=="2001:db8:51:100::80";
    };
    auto announce=[&](bool on){
        cli(isp,"router bgp 65051\naddress-family ipv6 unicast\n"+QString(on?"":"no ")+"network 2001:db8:51:100::/64\nexit-address-family");
        elapse(2*SEC);
    };
    auto exit=[&](){return learned6(edge,"2001:db8:51:100::","E2");};
    EXPECT(num(exit(),"metric")==35&&num(exit(),"internal")==24&&str(exit(),"tag")=="65051");
    EXPECT(num(learned6(isp,"2001:db8:64:1::","B"),"distance")==20);
    EXPECT(num(learned6(fw,"2001:db8:51:100::","B"),"distance")==20);
    b.clearEvents();
    EXPECT(web6());
    announce(false);
    EXPECT(exit().isEmpty()&&learned6(fw,"2001:db8:51:100::","B").isEmpty());
    EXPECT(!web6());
    EXPECT(visit(guests[2],"https://news.test","новостей"));
    EXPECT(str(b.webStatus(guests[2]),"family")=="IPv4");
    EXPECT(visit(lab6,"https://learn.campus.test","Библиотека"));
    announce(true);
    EXPECT(num(exit(),"metric")==35&&web6());
    EXPECT(old==b.snapshot());
    EXPECT(!b.overwritten());
    capture("campus-bgp6",internet);capture("campus-abr6",mainWire);capture("campus-fw6",wan);
    bool withdraw=false,add=false,asbr=false;
    for(auto raw:b.events("OSPFv3",mainWire)){
        auto item=b.details(num(raw.toMap(),"serial"))["layers"].toList().value(2).toMap();
        auto fields=str(item,"fields");
        if(fields.contains("2001:db8:51:100::/64")&&fields.contains("65051")){
            if(fields.contains("Отзыв"))withdraw=true;else add=true;
        }
        if(fields.contains("К ASBR 10.254.0.5"))asbr=true;
    }
    EXPECT(withdraw&&add&&asbr);
}
void Campus::resilience(){
    auto connected=[&](int id){return num(b.info(id)["radio"].toMap(),"ap");};
    int roaming=staff[0];auto old=addr(roaming);
    auto previous=connected(roaming);EXPECT(previous==staffAP[0]);
    auto target=b.info(staffAP[1]);
    b.moveItems({Map{{"id",roaming},{"x",num(target,"x")-22},{"y",num(target,"y")+16}}});
    elapse(3*SEC);EXPECT(connected(roaming)==staffAP[1]&&addr(roaming)==old);
    EXPECT(ping(roaming,dns));
    line(mainWire,false);elapse(6*SEC);
    EXPECT(num(learned6(edge,"2001:db8:64:50::","O"),"index")==2);
    EXPECT(num(learned6(edge,"2001:db8:51:100::","E2"),"internal")==64);
    EXPECT(visit(lab6,"https://news.test","новостей"));
    EXPECT(visit(lab6,"https://learn.campus.test","Библиотека"));
    EXPECT(ping(desk,dns));EXPECT(visit(roaming,"https://news.test","новостей"));
    line(spareWire,false);elapse(7*SEC);
    EXPECT(learned6(edge,"2001:db8:64:50::","O").isEmpty()&&learned6(edge,"2001:db8:51:100::","E2").isEmpty());
    EXPECT(!visit(lab6,"https://news.test","новостей"));
    EXPECT(!ping(desk,dns));EXPECT(ping(desk,printer));
    line(mainWire,true);elapse(15*SEC);
    EXPECT(ping(desk,dns));line(spareWire,true);elapse(15*SEC);
    line(upA,false);elapse(250*MS);EXPECT(ping(desk,dns));EXPECT(ping(desks[8],dns));
    line(upA,true);elapse(3*SEC);EXPECT(ping(desk,dns));
    line(internet,false);elapse(3*SEC);EXPECT(!ping(desk,publicWeb));EXPECT(ping(desk,dns));
    EXPECT(learned6(edge,"2001:db8:51:100::","E2").isEmpty()&&visit(lab6,"https://learn.campus.test","Библиотека"));
    line(internet,true);elapse(35*SEC);EXPECT(ping(desk,publicWeb));
    verifyLeases(false);
}
// Make a call while a Wi-Fi client is sending faster than a contracted
// backup service. Compare the same two queues at two different failure times.
void Campus::loadTest(const Map& original){
    int missed[2][2]{},lost[2][2]{};
    for(int sustained:{0,1})for(int priority:{0,1}){
        EXPECT(b.load(original));b.play(false,1);elapse(36*SEC);
        EXPECT(b.setTraceLimit(50000));
        auto physical=b.info(spareWire)["physical"].toMap();
        physical["op"]="physical";
        physical["queueLimit"]=32;
        physical["qos"]=List{Map{{"priority",bool(priority)},{"kbps",1500},{"burst",3076}},Map{}};
        config(spareWire,physical);
        auto quality=[&](int id){return b.stationInfo(id)["call"].toMap()["quality"].toMap();};
        auto band=[&](int i){return b.info(spareWire)["traffic"].toList().value(0).toMap()["bands"].toList().value(i).toMap();};
        b.execute(dns,"iperf3 -s");
        b.clearEvents();
        config(phone,{{"op","station"},{"action","call"},{"target",addr(other)},{"seconds",8},{"buffer",60}});
        elapse(500*MS);
        EXPECT(flag(b.stationInfo(other)["call"].toMap(),"talk"));
        b.execute(staff[1],"iperf3 -c 10.64.50.53 -u -b 2M --dscp CS1 -t 6 -l 1000");
        // Three seconds of offered load after failover isolate playout
        // from the four-second OSPF dead interval. Keep the original
        // five-second overload as a separate test of control starvation.
        elapse((sustained?1:3)*SEC);
        EXPECT(flag(b.speedInfo(staff[1]),"active"));
        EXPECT(!b.events("RTP",mainWire).empty()&&b.events("RTP",spareWire).empty());
        line(mainWire,false);elapse(1200*MS);
        EXPECT(num(learned6(edge,"2001:db8:64:50::","O"),"index")==2);
        EXPECT(!b.events("iPerf3",spareWire).empty()&&!b.events("RTP",spareWire).empty());
        EXPECT(flag(b.speedInfo(staff[1]),"active")&&num(band(priority?3:2),"waiting")>=8);
        // IPv6 HTTPS shares the same bottleneck and must eventually finish.
        b.browse(lab6,"https://news.test");
        elapse(1800*MS);
        EXPECT(flag(b.stationInfo(phone)["call"].toMap(),"talk"));
        EXPECT(num(learned6(edge,"2001:db8:51:100::","E2"),"internal")==64);
        const auto probes=b.events("ARP",spareWire).size();
        EXPECT(probes>0);
        auto serverRoute=[&](){
            for(auto row:b.routingInfo(edge,"ospf",true)["learned"].toList())
                if(str(row.toMap(),"prefix")=="10.64.50.0/24")return true;
            return false;
        };
        EXPECT(serverRoute());
        line(mainWire,true);
        elapse(SEC);
        const bool starved=sustained&&!priority;
        EXPECT(serverRoute()==!starved);
        EXPECT(b.routingInfo(south,"ospf",true)["neighbors"].toList().size()==(starved?1:2));
        elapse(9*SEC);
        EXPECT(serverRoute());
        EXPECT(b.routingInfo(south,"ospf",true)["neighbors"].toList().size()==2);
        // Repairing the primary cable must not evict the unrelated next
        // hop on the backup while OSPF is still using it.
        EXPECT(b.events("ARP",spareWire).size()==probes);
        auto speaker=quality(phone),listener=quality(other);
        auto udp=b.speedInfo(staff[1]);
        auto& gaps=missed[sustained][priority];auto& drops=lost[sustained][priority];
        gaps=num(listener,"gaps");drops=num(udp,"loss");
        std::cout<<"backup "<<(sustained?5:3)<<"s priority "<<priority<<" voice played "<<num(listener,"played")
                 <<" late "<<num(listener,"late")<<" lost "<<num(listener,"lost")<<" gaps "<<gaps
                 <<" reverse gaps "<<num(speaker,"gaps")<<" UDP loss "<<drops
                 <<" max wait "<<band(priority?0:2)["maxNs"].toDouble()/1e6<<"ms"
                 <<" journal "<<b.count()<<" frames deleted "<<b.overwritten()<<"\n";
        EXPECT(num(listener,"played")+gaps==400);
        EXPECT(gaps==num(listener,"late")+num(listener,"lost"));
        EXPECT(num(speaker,"played")+num(speaker,"gaps")==400);
        EXPECT(flag(udp,"complete")&&drops>0);
        if(starved){
            EXPECT(num(speaker,"gaps")>=50&&gaps>200);
            EXPECT(num(udp,"received")>0&&num(udp,"received")<900000);
        }else{
            EXPECT(num(speaker,"gaps")<12);
            EXPECT(num(udp,"received")>900000);
        }
        EXPECT(num(band(priority?3:2),"lost")>0);
        EXPECT(num(learned6(edge,"2001:db8:64:50::","O"),"index")==1);
        EXPECT(!b.overwritten());
        EXPECT(str(b.webStatus(lab6),"state")=="ok"&&str(b.webStatus(lab6),"family")=="IPv6");
        if(priority){
            EXPECT(num(band(0),"frames")>=100&&!num(band(0),"lost"));
            EXPECT(num(band(0),"maxNs")<int(10*MS));
        }else EXPECT(num(band(2),"maxNs")>int(90*MS));
        const QString prefix=sustained?(priority?"campus-protected":"campus-starved"):
                                      (priority?"campus-qos":"campus-fifo");
        capture(prefix,serverWire);
        capture(prefix+"-voice",trunk);
        capture(prefix+"-listener",listenerWire);
        capture(prefix+"-backup",spareWire);
        EXPECT(ping(guests[2],publicWeb)&&!ping(guests[2],dns));
    }
    for(auto& row:missed)EXPECT(row[0]>80&&row[1]<12&&row[1]<row[0]);
    EXPECT(lost[0][0]<lost[0][1]&&lost[1][0]>lost[1][1]);
    EXPECT(b.setTraceLimit(2000));
}
void Campus::experiment(){
    for(int wire:{mainWire,upA}){
        auto before=b.snapshot();
        auto result=Network::failover(before,wire,desk,dns,45);
        if(!str(result,"error").isEmpty())std::cerr<<str(result,"error").toStdString()<<"\n";
        auto paths=result["paths"].toList();
        auto initial=paths.value(num(result,"initial",-1)).toList();
        auto backup=paths.value(num(result,"alternate",-1)).toList();
        auto finalPath=paths.value(num(result,"restored",-1)).toList();
        auto outage=result["stats"].toList().value(1).toMap();
        std::cout<<"failure "<<wire<<" lost "<<num(outage,"lost")<<"/"<<num(outage,"sent")
                 <<" (0.5 s per probe), restored "<<(initial==finalPath)<<"\n";
        EXPECT(flag(result,"used")&&initial.contains(wire));
        EXPECT(!backup.isEmpty()&&!backup.contains(wire)&&backup.contains(wire==mainWire?spareWire:upB));
        EXPECT(num(outage,"received")>=80&&outage["stable"].toDouble()>=0);
        EXPECT(initial==finalPath&&before==b.snapshot());
    }
}
} // namespace
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);QTemporaryDir tmp;if(!tmp.isValid())return 2;
    QElapsedTimer clock;clock.start();Campus campus;auto& b=campus.b;
    auto args=app.arguments();
    auto directory=tmp.path();
    if(args.size()==3&&args[1]=="--export"&&QDir(args[2]).exists()){
        directory=QDir(args[2]).absolutePath();campus.captures=directory;
    }
    campus.build();auto start=b.snapshot();
    auto file=QUrl::fromLocalFile(directory+"/Campus.ntt");
    if(failures)return 1;
    campus.check(b.save(file),"save campus",__LINE__);
    campus.elapse(80*SEC);campus.verifyLeases(true);
    campus.exercise();campus.outside();
    campus.check(start==b.snapshot(),"configuration independent of transient traffic",__LINE__);
    if(failures){
        for(int id:{campus.edge,campus.dc,campus.fw}){
            b.clearOutput(id);b.execute(id,"show ip route");std::cerr<<b.output(id).toStdString()<<"\n";
        }
    }
    campus.experiment();campus.resilience();
    campus.loadTest(start);
    campus.check(b.open(file),"reload from disk",__LINE__);
    campus.check(start==b.snapshot(),"stored layout and protocols",__LINE__);
    campus.elapse(18*SEC);
    campus.check(campus.visit(campus.staff[0],"https://learn.campus.test","Библиотека"),"staff at 18 seconds",__LINE__);
    campus.check(campus.visit(campus.guests[0],"https://news.test","новостей"),"guest at 20 seconds",__LINE__);
    campus.elapse(68*SEC);campus.verifyLeases(false);
    campus.check(campus.ping(campus.desk,campus.publicWeb),"full path after reload",__LINE__);
    campus.check(campus.visit(campus.lab6,"https://learn.campus.test","Библиотека"),"IPv6 after reload",__LINE__);
    // Prevent the editable copy shipped with the application from silently
    // drifting away from this reproducible blank-workspace scenario.
    campus.check(b.openPreset("27-campus"),"bundled campus opens",__LINE__);
    campus.check(b.snapshot()==start,"bundled and built campus agree",__LINE__);
    campus.check(!campus.problems,"no editor errors",__LINE__);
    std::cout<<checks<<" campus checks, "<<failures<<" failures, "<<b.devices().size()<<" devices, "<<b.links().size()
             <<" links, elapsed "<<clock.elapsed()<<" ms\n";
    return failures?1:0;
}
