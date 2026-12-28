// Generate distributable exercises and demonstrations using the production serializer.
#include "Bridge.h"
#include <QCoreApplication>
#include <QDir>
#include <QDebug>
#include <QTemporaryDir>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    QTemporaryDir scratch;
    QDir out(app.arguments().value(1,scratch.path()));
    if(!out.mkpath("."))return 2;
    Bridge b(nullptr,true);
    QObject::connect(&b,&Bridge::problem,[](auto reason){qCritical().noquote()<<reason;});
    auto write=[&](QString name,QString title){
        auto doc=b.snapshot();doc["lesson"]=Map{};doc["title"]=title;
        auto url=QUrl::fromLocalFile(out.absoluteFilePath(name+".ntt"));
        if(!b.load(doc)||!b.save(url))return false;
        auto before=b.snapshot();
        if(!b.open(url)||b.snapshot()!=before)return false;
        qInfo().noquote()<<name<<b.devices().size()<<"devices"<<b.links().size()<<"connections";
        return true;
    };
    if(!b.example(0)||!write("01-campus","Сеть учебного центра"))return 3;
    b.example(-1);
    b.add("server",-250,-20);b.add("ap",-20,-20);b.add("laptop",180,-140);b.add("laptop",200,110);
    Map wifi{{"op","radio"},{"enabled",true},{"secure",true},{"key","classroom"},{"ssid","Campus"},{"channel",6},{"band",24},{"powerDbm",23}};
    if(!b.configure(2,wifi)||!b.connectPorts(1,"",2,"","auto",5))return 4;
    for(int id:{1,3,4})if(!b.configure(id,{{"op","host"},{"ip","10.10.1."+QString::number(id)},{"prefix",24}}))return 4;
    if(!b.configure(3,wifi)||!b.configure(4,wifi))return 4;
    if(!b.wall({{"x",80},{"y",-220},{"x2",80},{"y2",-20},{"material","brick"}})||
       !b.wall({{"x",80},{"y",40},{"x2",80},{"y2",210},{"material","glass"}})||
       !b.wall({{"x",80},{"y",-20},{"x2",260},{"y2",-20},{"material","drywall"}}))return 4;
    if(!write("02-coverage","Wi-Fi в двух аудиториях"))return 4;
    b.example(16);
    for(int id:{3,4,5})b.execute(id,"enable\nconf t\nspanning-tree mode rapid-pvst\nspanning-tree priority "+QString::number(id==5?4096:32768)+"\nend");
    if(b.grade().contains(false)||!write("03-reserve","Резервная линия RSTP"))return 5;
    b.example(17);
    for(int id:{3,4})b.execute(id,"enable\nconf t\ninterface range Gi0/1 - 2\nchannel-group 1 mode active\nend");
    if(b.grade().contains(false)||!write("04-lacp","Две линии в EtherChannel"))return 6;
    b.example(-1);
    b.add("pc",0,0);b.add("laptop",470,0);b.add("pc",0,320);b.add("server",470,320);
    if(!write("05-assistant","Автодонастройка четырёх устройств"))return 7;
    b.example(33);
    auto file=QUrl::fromLocalFile(out.absoluteFilePath("06-studio.ntt"));
    if(!b.exportTask(file)||!b.open(file)||b.practiceId()!=33||!b.grade().contains(false))return 8;
    b.example(37);
    b.execute(3,"enable\nconf t\nrouter bgp 65001\nneighbor 192.0.2.2 remote-as 64550\nnetwork 10.37.1.0 mask 255.255.255.0\nend");
    if(b.grade().contains(false))return 9;
    auto circuit=[&](int line,int km,int forward,int back){
        return b.configure(line,{{"op","physical"},{"checkReach",false},{"queueLimit",128},{"speedMbps",0},{"berExponent",0},
                            {"transit",Map{{"fiberKm",km},{"delayAB",forward},{"delayBA",back}}}});
    };
    if(!circuit(7,204,1,2)||!circuit(8,306,3,1)||!write("07-cities","Нижний Новгород и Казань через BGP"))return 9;
    b.example(38);
    auto policy=b.tunnelSuggestion(3,5);
    policy.insert({{"op","protocol"},{"kind","tunnel"},{"protocol",vpn::wireAvailable?"wireguard":"gre"},{"id",1},{"mirror",true},{"peerId",5}});
    if(!b.configure(3,policy)||b.grade().contains(false)||!write("08-sites","Связь лицея с обсерваторией"))return 10;
    b.example(40);
    if(!write("09-incident","Посторонний DHCP в клинике"))return 11;
    b.example(34);
    for(auto i:{0,1})if(!b.configure(4,{{"op","protocol"},{"kind","hsrp"},{"group",7},{"port",i?"Gi0/1":"Gi0/0"},{"vip",i?"10.16.1.1":"10.16.0.1"}}))return 12;
    if(b.grade().contains(false)||!write("10-standby","Резервный шлюз магазина"))return 12;
    b.example(-1);
    auto hostIp=[&](int id,QString addr,QString gw="",QString dns="",QString nic="eth0"){
        return b.configure(id,{{"op","host"},{"ip",addr},{"prefix",24},{"gateway",gw},{"dns",dns},{"port",nic}});
    };
    auto enable=[&](int id){return b.configure(id,{{"op","power"}});};
    auto join=[&](int a,int d,QString ap="",QString dp=""){return b.connectPorts(a,ap,d,dp,"auto",7)>0;};
    b.add("pc",0,70);b.add("server",295,70);b.add("server",590,70);
    if(!enable(2)||!b.configure(2,{{"op","module"}})||!enable(2))return 13;
    if(!hostIp(1,"192.168.10.2","","192.168.10.1")||!hostIp(2,"192.168.10.1")||
        !hostIp(2,"10.2.0.1","","","eth1")||!hostIp(3,"10.2.0.5")||!join(1,2,"","eth0")||!join(2,3,"eth1"))return 13;
    if(!b.configure(2,{{"op","services"},{"dnsOn",true},{"zone","A shelf.test 10.2.0.5"}})||
        !b.configure(3,{{"op","services"},{"http",true},{"page","<h2>Библиотека</h2><p>Запрос принят. Сервер библиотеки видит адрес 10.2.0.1.</p><p>Отключите прокси под этой страницей. Получится ли открыть её снова?</p>"}}))return 13;
    Map profile{{"op","proxy"},{"mode","server"},{"uuid","3d9fcaa1-f440-4e29-aa60-e5730734d0c4"},{"port",8443},{"enabled",true}};
    if(!b.configure(2,profile))return 13;
    profile.insert({{"mode","client"},{"relay","192.168.10.1"},{"rules",List{Map{{"cidr","192.168.10.0/24"},{"action","direct"}}}}});
    if(!b.configure(1,profile))return 13;
    b.annotate("Читальный зал   /   192.168.10.0/24",-106,-64,288,263);
    b.annotate("Архив   /   10.2.0.0/24",416,-64,282,263);
    b.annotate("Прокси и DNS",241,-44,0,0);
    if(!write("11-proxy","Библиотека через прокси VLESS"))return 13;
    b.browse(1,"shelf.test");b.advance(SEC);
    if(!b.webPage(1).contains("Библиотека")||b.events("VLESS",0).isEmpty())return 13;
    b.example(-1);
    b.add("pc",0,0);b.add("laptop",0,262);b.add("ap",208,262);b.add("switch",208,0);
    b.add("router",413,0);b.add("server",680,0);
    if(!join(1,4)||!join(3,4)||!join(4,5,"Gi0/1","Gi0/0")||!join(5,6,"Gi0/1"))return 14;
    b.execute(4,"enable\nconf t\nint Fa0/2\nspanning-tree portfast\nend");
    b.execute(5,"enable\nconf t\nint Gi0/0\nip address 192.168.50.1 255.255.255.0\nno shutdown\nint Gi0/1\nip address 198.51.100.2 255.255.255.0\nno shutdown\nexit\nip dhcp excluded-address 192.168.50.1 192.168.50.19\nip dhcp pool HOME\nnetwork 192.168.50.0 255.255.255.0\ndefault-router 192.168.50.1\ndns-server 198.51.100.80\nend");
    Map homeWifi{{"op","radio"},{"enabled",true},{"secure",true},{"key","test-home-5"},{"ssid","Home"},{"channel",6},{"band",24},{"powerDbm",18},{"width",20}};
    if(!b.configure(5,{{"op","protocol"},{"kind","nat"},{"mode","pat"},{"inside","Gi0/0"},{"outside","Gi0/1"}})||
       !hostIp(6,"198.51.100.80")||!b.configure(6,{{"op","services"},{"dnsOn",true},{"zone","A cinema.test 198.51.100.80"},{"http",true},
       {"page","<h2>Домашний кинотеатр</h2><p>Соединение установлено. Вне дома оба устройства выходят с адреса 198.51.100.2.</p><p>Найдите на R5 в таблице NAT две записи с разными номерами портов.</p>"}})||
       !b.configure(3,homeWifi))return 14;
    homeWifi["band"]=0;
    if(!b.configure(2,homeWifi))return 14;
    for(int id:{1,2})if(!b.configure(id,{{"op","host"},{"dhcp",true}}))return 14;
    if(!b.wall({{"x",100},{"y",100},{"x2",100},{"y2",354},{"material","drywall"}}))return 14;
    b.annotate("Квартира   /   192.168.50.0/24",-105,-126,424,518);
    b.annotate("Провайдер   /   198.51.100.0/24",539,-126,286,267);
    b.annotate("Домашний шлюз",352,-105,0,0);
    if(!write("12-home","Домашняя сеть с выходом к провайдеру"))return 14;
    b.advance(12*SEC);
    for(int id:{1,2}){
        b.browse(id,"cinema.test");b.advance(SEC);
        if(!b.webPage(id).contains("Домашний кинотеатр")){
            qCritical().noquote()<<"Home"<<id<<b.webPage(id)<<b.info(id)<<b.config(5);return 14;
        }
    }
    if(!b.example(43)||!b.configure(5,{{"op","protocol"},{"kind","eigrp"},{"action","port"},{"port","Gi0/0"},{"process",120}})||
       b.grade().contains(false)||!write("13-dual","Тверь и Клин по двум каналам"))return 15;
    b.example(-1);
    b.add("server",-290,70);b.add("ap",-116,70);b.add("laptop",125,45);
    Map lab{{"op","radio"},{"enabled",true},{"secure",true},{"auth","wpa3"},{"key","campus-test"},
            {"wifi6",true},{"ssid","Мастерская"},{"band",24},{"width",20},{"streams",2},{"channel",5},{"powerDbm",21},{"load",8}};
    if(!b.configure(2,lab)||!b.configure(3,lab)||!hostIp(1,"10.5.0.10")||!hostIp(3,"10.5.0.11","","","")||
       !b.connectPorts(1,"",2,"","auto",5)||
       b.wall({{"x",-220},{"y",-56},{"x2",210},{"y2",-56},{"material","metal"}})<0||
       b.wall({{"x",18},{"y",0},{"x2",18},{"y2",210},{"material","brick"}})<0||
       b.wall({{"x",210},{"y",-56},{"x2",210},{"y2",210},{"material","glass"}})<0||
       !write("14-echo","Отражения в мастерской"))return 16;
    b.example(-1);
    b.add("server",-365,32);b.add("ap",-211,32);b.add("laptop",68,5);b.add("ap",229,-59);
    Map air{{"op","radio"},{"enabled",true},{"secure",false},{"auth","owe"},{"key",""},{"wifi6",true},
            {"ssid","Мастерская"},{"band",24},{"measured",true},{"width",20},{"streams",1},{"channel",6},{"powerDbm",15},{"load",8}};
    Map laptop=air;laptop["band"]=0;
    Map adjacent=air;adjacent["ssid"]="Студия";adjacent["channel"]=8;adjacent["powerDbm"]=7;adjacent["load"]=55;
    if(!b.configure(2,air)||!b.configure(3,laptop)||!b.configure(4,adjacent)||
       !hostIp(1,"10.5.0.10")||!hostIp(3,"10.5.0.11","","","")||!b.connectPorts(1,"",2,"","auto",5)||
       b.wall({{"x",-56},{"y",-74},{"x2",-56},{"y2",130},{"material","brick"},{"specimen",1}})!=6||
       b.wall({{"x",-260},{"y",-124},{"x2",134},{"y2",-124},{"material","metal"},{"specimen",1}})!=7||
       b.wall({{"x",-56},{"y",130},{"x2",199},{"y2",130},{"material","glass"},{"specimen",1}})!=8||
       !write("26-air","Радиолаборатория"))return 27;
    b.example(-1);
    b.add("pc",-320,-80);b.add("printer",-75,-200);b.add("phone",215,-150);
    b.add("camera",325,40);b.add("iot",25,190);b.add("phone",-265,125);b.add("switch",0,0);
    for(int id=1;id<=6;++id)if(!hostIp(id,"10.13.0."+QString::number(id))||!join(id,7))return 17;
    if(!write("15-office","Оборудование офиса"))return 17;
    b.example(-1);
    b.add("pc",-285,0);b.add("server",285,0);b.add("firewall",0,0);b.add("server",0,192);
    for(int id:{1,2,4}){
        int n=id>3?3:id;
        QString prefix="10.16."+QString::number(n)+".",port="Gi0/"+QString::number(n-1);
        if(!hostIp(id,prefix+"2",prefix+"1")||!join(id,3,"",port)||
           !b.configure(3,{{"op","port"},{"port",port},{"ip",prefix+"1"},{"prefix",24},{"up",true}}))return 18;
        if(id!=1&&!b.configure(id,{{"op","services"},{"http",true},{"page",id==2?"Внешний сайт":"Сайт в DMZ"}}))return 18;
    }
    if(!write("16-screen","Запросы и ответы"))return 18;
    b.example(-1);
    b.add("pc",-285,0);b.add("server",285,0);b.add("router",0,0);
    for(int id:{1,2}){
        QString prefix="10.17."+QString::number(id)+".",port="Gi0/"+QString::number(id-1);
        auto network6="2001:db8:"+QString::number(id*10)+"::";
        if(!hostIp(id,prefix+"2",prefix+"1")||!join(id,3,"",port)||
           !b.configure(3,{{"op","port"},{"port",port},{"ip",prefix+"1"},{"prefix",24},{"up",true}})||
           !b.configure(3,{{"op","ipv6"},{"action","interface"},{"index",id-1},{"mode",2},{"prefix",64},
              {"ip",network6+"1"},{"advertise",id},{"first",256},{"last",320},{"lifetime",120}})||
           !b.configure(id,{{"op","ipv6"},{"action","interface"},{"index",0},{"mode",1}}))return 19;
    }
    if(!write("17-dualstack","Два способа получить IPv6"))return 19;
    b.example(-1);
    b.add("pc",-285,0);b.add("server",285,0);b.add("router",0,0);
    for(int id:{1,2}){
        QString prefix="10.18."+QString::number(id)+".",port="Gi0/"+QString::number(id-1);
        if(!hostIp(id,prefix+"2",prefix+"1","10.18.2.2")||!join(id,3,"",port)||
           !b.configure(3,{{"op","port"},{"port",port},{"ip",prefix+"1"},{"prefix",24},{"up",true}}))return 20;
    }
    if(!b.configure(2,{{"op","services"},{"dnsOn",true},{"zone","A portal.test 10.18.2.2\nA archive.test 10.18.2.2"},
              {"page","<h2>Портал мастерской</h2><p>Добро пожаловать! Сравните сертификат этого сайта с адресом в строке браузера.</p>"},{"http",true}})||
       !b.configure(2,{{"op","file"},{"name","notes.txt"},{"text","Добро пожаловать в мастерскую! Этот файл загружен по отдельному соединению FTP."}})||
       !b.configure(2,{{"op","apps"},{"action","settings"},{"ssh",true},{"telnet",true},{"https",true},{"names","portal.test,10.18.2.2"},{"ftp",true}})||
       !b.configure(3,{{"op","apps"},{"action","settings"},{"ssh",true}})||
       !write("18-access","Что видно на проводе"))return 20;
    b.example(-1);
    b.add("pc",-285,0);b.add("switch",0,0);b.add("camera",285,0);b.add("pc",0,195);
    b.execute(2,"enable\nconf t\ninterface range Fa0/1 - 3\nspanning-tree portfast\nend");
    for(int id:{1,3,4})if(!hostIp(id,"10.19.0."+QString::number(id))||!join(id,2,"","Fa0/"+QString::number(id==1?1:id-1)))return 21;
    if(!b.configure(1,{{"op","snmp"},{"action","settings"},{"receiver",true}})||
       !b.configure(2,{{"op","snmp"},{"action","settings"},{"ip","10.19.0.2"},{"enabled",true},{"location","Стойка 5"},
           {"allowed","10.19.0.0/24"},{"traps","10.19.0.1"}})||
       !write("19-watch","Как заметить обрыв"))return 21;
    b.example(-1);
    b.add("pc",-466,15);b.add("server",466,15);
    for(int id=3;id<=6;++id)b.add("router",-282+188*(id-3),id==4||id==5?-48:15);
    auto portIp=[&](int id,int n,QString address){
        return b.configure(id,{{"op","port"},{"port","Gi0/"+QString::number(n)},{"ip",address},{"prefix",24},{"up",true}});
    };
    for(int id=3;id<=6;++id){
        auto left="10.20."+QString::number(id-3)+".",right="10.20."+QString::number(id-2)+".";
        if(!portIp(id,0,left+(id==3?"1":"2"))||!portIp(id,1,right+"1"))return 22;
        QString lines;
        if(id>3)lines+="interface Gi0/0\nmpls ip\nexit\nip route 10.20.0.0 255.255.255.0 "+left+"1\n";
        if(id<6)lines+="interface Gi0/1\nmpls ip\nexit\nip route 10.20.4.0 255.255.255.0 "+right+"2\n";
        b.execute(id,"enable\nconf t\n"+lines+"end");
    }
    for(int id=3;id<=5;++id)if(!join(id,id+1,"Gi0/1","Gi0/0"))return 22;
    if(!join(1,3,"","Gi0/0")||!join(2,6,"","Gi0/1")||!hostIp(1,"10.20.0.8","10.20.0.1")||!hostIp(2,"10.20.4.8","10.20.4.1"))return 22;
    b.annotate("Магистраль    /    MPLS и LDP",-356,-151,712,268);
    b.advance(3*SEC);
    if(num(b.providerInfo(4),"established")!=2||!b.probe(1,2)){
        qWarning().noquote()<<"LDP"<<b.providerInfo(4)<<b.output(4);return 22;
    }
    b.advance(SEC);
    if(num(b.probeStatus(),"received")!=1||b.events("MPLS",0).size()!=4){
        qWarning()<<"MPLS"<<b.probeStatus()<<b.events("MPLS",0).size();return 22;
    }
    if(!write("20-labels","Маршрут по меткам"))return 22;
    b.example(-1);
    b.add("pc",-466,-130);b.add("server",466,-130);b.add("pc",-466,130);b.add("server",466,130);
    for(int id=5;id<=8;++id)b.add("router",-282+188*(id-5),0);
    for(int i=1;i<=4;++i){
        QString org=i>2?"Atlas":"Luna",place=i%2?"-PC":"-Web";
        auto network=i%2?"10.1.0.":"10.2.0.";
        if(!b.configure(i,{{"op","name"},{"name",org+place}})||!hostIp(i,QString(network)+"8",QString(network)+"1"))return 23;
        if(i%2==0&&!b.configure(i,{{"op","services"},{"http",true},{"page","<h2>"+org+"</h2><p>Внутренний сайт компании "+org+".</p>"}}))return 23;
    }
    for(int i:{5,8}){
        QString local=i==5?"10.1.0.1":"10.2.0.1",remote=i==5?"10.2.0.0":"10.1.0.0";
        QString hop=i==5?"192.0.2.2":"192.0.4.1",outer=i==5?"101":"111";
        for(int p:{0,2}){
            QString vrf=p?"Atlas":"Luna",service=p?"205":"204",name="Gi0/"+QString::number(p);
            if(!b.configure(i,{{"op","mpls"},{"action","domain"},{"vrf",vrf}})||
               !b.configure(i,{{"op","mpls"},{"action","port"},{"port",name},{"mode",0},{"vrf",vrf}})||
               !portIp(i,p,local)||!join(i==5?1+p:2+p,i,"",name)||
               !b.configure(i,{{"op","mpls"},{"action","route"},{"network",remote},{"prefix",24},{"hop",hop},{"labels",outer+","+service},{"vrf",vrf}})||
               !b.configure(i,{{"op","mpls"},{"action","binding"},{"operation","deliver"},{"input",service},{"vrf",vrf}}))return 23;
        }
    }
    for(int i=5;i<=7;++i){
        auto prefix="192.0."+QString::number(i-3)+".";
        int dest=i==7?1:0;
        if(!portIp(i,1,prefix+"1")||!portIp(i+1,dest,prefix+"2")||!join(i,i+1,"Gi0/1","Gi0/"+QString::number(dest)))return 23;
        b.execute(i,"enable\nconf t\ninterface Gi0/1\nmpls static\nend");
        b.execute(i+1,"enable\nconf t\ninterface Gi0/"+QString::number(dest)+"\nmpls static\nend");
    }
    b.execute(6,"enable\nconf t\nmpls label 101 swap 102 192.0.3.2\nmpls label 112 pop 192.0.2.1\nend");
    b.execute(7,"enable\nconf t\nmpls label 102 pop 192.0.4.2\nmpls label 111 swap 112 192.0.3.1\nend");
    b.annotate("Одна магистраль    /    две компании",-352,-116,704,235);
    for(int id:{1,3}){
        b.browse(id,"10.2.0.8");b.advance(SEC);
        if(!b.webPage(id).contains(id==1?"Luna":"Atlas"))return 23;
    }
    if(!write("21-vrf","Один адрес, два сайта"))return 23;
    if(vpn::wireAvailable)for(bool translated:{false,true}){
        b.example(-1);
        b.add("pc",-390,60);b.add("server",390,60);
        b.add("router",-198,60);b.add("router",0,-83);b.add("router",198,60);
        if(!hostIp(1,"10.22.1.10","10.22.1.1")||!hostIp(2,"10.22.2.10","10.22.2.1")||
           !portIp(3,0,"10.22.1.1")||!portIp(3,1,"192.0.2.10")||!portIp(4,0,"192.0.2.1")||
           !portIp(4,1,"198.51.100.1")||!portIp(5,0,"198.51.100.10")||!portIp(5,1,"10.22.2.1")||
           !join(1,3,"","Gi0/0")||!join(3,4,"Gi0/1","Gi0/0")||!join(4,5,"Gi0/1","Gi0/0")||!join(5,2,"Gi0/1",""))return 24;
        b.execute(3,"enable\nconf t\nip route 0.0.0.0 0.0.0.0 192.0.2.1\nend");
        b.execute(5,"enable\nconf t\nip route 0.0.0.0 0.0.0.0 198.51.100.1\nend");
        b.annotate("Отдел заказов",-468,-49,348,219);
        b.annotate("Склад",120,-49,348,219);
        b.annotate(translated?"Провайдер   /   NAT":"Провайдер",translated?-74:-40,-185,0,0);
        if(translated&&!b.configure(4,{{"op","protocol"},{"kind","nat"},{"mode","pat"},{"inside","Gi0/0"},{"outside","Gi0/1"}}))return 26;
        auto pair=b.tunnelSuggestion(3,5);
        if(translated&&str(pair,"publicIp")!="198.51.100.1"){qCritical()<<pair;return 26;}
        pair.insert({{"op","protocol"},{"kind","tunnel"},{"protocol","ipsec"},{"id",1},{"mirror",true},{"peerId",5},{"pair",translated?25:22},{"mtu",translated?1438:1446}});
        if(!b.configure(3,pair)||!b.configure(2,{{"op","services"},{"http",true},
            {"page","<h2>Склад</h2><p>Заказ № 228 собран. Доставка запланирована на понедельник.</p><p>Запрос дошёл через туннель IPsec.</p>"}}))return 24;
        b.browse(1,"10.22.2.10");b.advance(SEC);
        if(!b.webPage(1).contains("собран")||b.events("ESP",0).isEmpty())return 24;
        if(translated){
            // The HTTP connection is reusable for 5 seconds. Its FIN
            // restarts the NAT timer. Look for an actual keepalive.
            for(int i=0;i<32&&b.events("NAT-T",0).isEmpty();++i)b.advance(SEC);
            if(b.events("NAT-T",0).isEmpty()||!write("25-natt","Офис за NAT"))return 26;
        }else if(!write("22-ipsec","Что видит провайдер"))return 24;
    }
    for(bool reflect:{true,false}){
        b.example(-1);
        b.add("pc",-390,60);b.add("server",390,60);
        b.add("router",-198,60);b.add("router",0,-83);b.add("router",198,60);
        if(!hostIp(1,"10.61.0.10","10.61.0.1")||!hostIp(2,"10.62.0.10","10.62.0.1")||
           !portIp(3,0,"10.61.0.1")||!portIp(3,1,"10.60.1.1")||!portIp(4,0,"10.60.1.2")||
           !portIp(4,1,"10.60.2.1")||!portIp(5,0,"10.60.2.2")||!portIp(5,1,"10.62.0.1")||
           !join(1,3,"","Gi0/0")||!join(3,4,"Gi0/1","Gi0/0")||!join(4,5,"Gi0/1","Gi0/0")||!join(5,2,"Gi0/1",""))return 25;
        b.annotate(reflect?"Редакция    /    10.61.0.0/24":"Магистраль    /    область 0",-478,-48,360,219);
        b.annotate(reflect?"Архив    /    10.62.0.0/24":"Филиал    /    область 10",118,-48,360,219);
        b.annotate(reflect?"Отражатель    /    AS 65023":"Граница областей OSPF",-90,-188,0,0);
        if(reflect){
            b.execute(3,"enable\nconf t\nip route 10.60.2.0 255.255.255.0 10.60.1.2\nrouter bgp 65023\nbgp router-id 10.0.0.3\nneighbor 10.60.1.2 remote-as 65023\nnetwork 10.61.0.0 mask 255.255.255.0\nend");
            b.execute(4,"enable\nconf t\nip prefix-list ARCHIVE permit 10.62.0.0/24\nrouter bgp 65023\nbgp router-id 10.0.0.4\nbgp cluster-id 10.0.0.40\nneighbor 10.60.1.1 remote-as 65023\nneighbor 10.60.1.1 route-reflector-client\nneighbor 10.60.1.1 prefix-list ARCHIVE out\nneighbor 10.60.2.2 remote-as 65023\nneighbor 10.60.2.2 route-reflector-client\nneighbor 10.60.2.2 set-community 65023:62\nend");
            b.execute(5,"enable\nconf t\nip route 10.60.1.0 255.255.255.0 10.60.2.1\nrouter bgp 65023\nbgp router-id 10.0.0.5\nneighbor 10.60.2.1 remote-as 65023\nnetwork 10.62.0.0 mask 255.255.255.0\nend");
        }else{
            for(int id=3;id<=5;++id){
                QString config="enable\nconf t\n";
                if(id!=3)config+="interface Gi0/0\nip ospf network point-to-point\nexit\n";
                if(id!=5)config+="interface Gi0/1\nip ospf network point-to-point\nexit\n";
                config+="router ospf 1\nrouter-id 10.0.0."+QString::number(id)+"\n";
                if(id!=5)config+="network 10.60.1.0 0.0.0.255 area 0\n";
                if(id!=3)config+="network 10.60.2.0 0.0.0.255 area 10\narea 10 stub\n";
                if(id==3)config+="network 10.61.0.0 0.0.0.255 area 0\npassive-interface Gi0/0\n";
                if(id==5)config+="network 10.62.0.0 0.0.0.255 area 10\npassive-interface Gi0/1\n";
                if(id==4)config+="area 10 range 10.62.0.0 255.255.0.0\n";
                b.execute(id,config+"end");
            }
        }
        if(!b.configure(2,{{"op","services"},{"http",true},{"page","<h2>Читальный зал</h2><p>Запрос доставлен из другой подсети. Книга готова к выдаче.</p>"}}))return 25;
        b.advance(12*SEC);
        b.browse(1,"10.62.0.10");b.advance(SEC);
        if(!b.webPage(1).contains("Книга")){
            for(int id=3;id<=5;++id){b.execute(id,"show ip route");qWarning().noquote()<<b.output(id);}
            return 25;
        }
        if(!write(reflect?"23-reflector":"24-areas",reflect?"Редакция и архив через iBGP":"Две области OSPF"))return 25;
    }
    return 0;
}
