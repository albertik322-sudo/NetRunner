#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
namespace {
Map card(Bridge& b,int id,int i){return b.info(id)["ports"].toList().value(i).toMap();}
void install(Bridge& b,int id,int n){
    EXPECT(!b.configure(id,{{"op","module"}}));
    EXPECT(b.configure(id,{{"op","power"}}));
    for(int i=1;i<=n;++i){
        EXPECT(b.configure(id,{{"op","module"}}));
        auto a=card(b,id,i);
        EXPECT(str(a,"name")=="eth"+QString::number(i)&&num(a,"speed")==1000);
        EXPECT(!str(a,"mac").isEmpty()&&str(a,"mac")!=str(card(b,id,0),"mac"));
    }
    EXPECT(b.configure(id,{{"op","power"}}));
}
bool ip(Bridge& b,int id,QString address,QString iface="eth0",QString gateway="",int metric=10){
    return b.configure(id,{{"op","host"},{"port",iface},{"ip",address},{"gateway",gateway},{"prefix",24},{"metric",metric}});
}
bool ping(Bridge& b,int a,int d,QString target=""){
    if(!b.probe(a,d,target))return false;
    b.advance(100*MS);return num(b.probeStatus(),"received")==1;
}
void dualServing(){
    Bridge b(nullptr,true);b.example(-1);
    int s=b.add("server",0,0),h=b.add("pc",200,100),g=b.add("pc",200,-100);
    install(b,s,1);
    EXPECT(ip(b,s,"192.168.10.2"));EXPECT(ip(b,s,"10.16.0.2","eth1"));
    EXPECT(!ip(b,s,"192.168.10.2","eth1"));
    EXPECT(!ip(b,s,"10.16.0.2","eth4"));
    EXPECT(ip(b,h,"192.168.10.4","eth0","192.168.10.2"));
    EXPECT(ip(b,g,"10.16.0.5","eth0","10.16.0.2"));
    int cable=b.connectPorts(g,"",s,"eth1","auto",10);
    EXPECT(cable>0);EXPECT(ping(b,g,s));EXPECT(str(b.probeStatus(),"ip")=="10.16.0.2");
    b.diagnose();
    EXPECT(b.connectPorts(s,"eth0",h,"","auto",10)>0);
    EXPECT(ping(b,g,s));EXPECT(ping(b,h,s,"eth0"));
    EXPECT(ping(b,s,g));EXPECT(ping(b,s,h));
    EXPECT(!ping(b,g,h)); // a multihomed server isn't a router
    EXPECT(!ping(b,g,s,"eth0"));
    b.execute(s,"ipconfig\nroute print\nroute get 10.16.0.5\narp -a");
    auto log=b.output(s);EXPECT(log.contains("dev eth1 src 10.16.0.2"));
    EXPECT(log.contains("192.168.10.4")&&log.contains("10.16.0.5"));
    EXPECT(b.configure(s,{{"op","services"},{"http",true},{"page","test on two cards"},{"dnsOn",true},{"zone","A store.test 10.16.0.2"}}));
    EXPECT(b.configure(g,{{"op","host"},{"ip","10.16.0.5"},{"prefix",24},{"dns","10.16.0.2"}}));
    b.browse(h,"192.168.10.2");b.browse(g,"store.test");b.advance(2*SEC);
    EXPECT(b.webPage(h)=="test on two cards");EXPECT(b.webPage(g)=="test on two cards");
    b.browse(g,"missing.test");b.browse(g,"10.16.0.2");b.advance(8*SEC);
    EXPECT(b.webPage(g)=="test on two cards");
    auto snapshot=b.snapshot();
    QTemporaryDir tmp;auto url=QUrl::fromLocalFile(tmp.filePath("two.ntt"));
    EXPECT(b.save(url));EXPECT(b.open(url));EXPECT(b.snapshot()==snapshot);
    EXPECT(ping(b,g,s));EXPECT(ping(b,h,s));
    EXPECT(b.copySelection({h,g,s}));auto ids=b.pasteSelection();EXPECT(ids.size()==3);
    int copied=0;
    for(auto raw:ids)if(str(b.info(raw.toInt()),"type")=="server")copied=raw.toInt();
    EXPECT(copied&&card(b,copied,1)["used"].toBool()&&str(card(b,copied,1),"ip").isEmpty());
    b.undo(false);EXPECT(b.snapshot()==snapshot);
    auto devices=snapshot["devices"].toList();auto broken=devices.first().toMap();broken["adapters"]=List{};devices[0]=broken;snapshot["devices"]=devices;
    EXPECT(!b.load(snapshot));EXPECT(ping(b,g,s));
}
void proxyBrowser(){
    Bridge b(nullptr,true);b.example(-1);
    auto h=b.add("pc",-250,0),p=b.add("server",0,0),s=b.add("server",250,0);
    install(b,p,1);
    EXPECT(ip(b,h,"192.168.10.2"));EXPECT(ip(b,p,"192.168.10.1"));
    EXPECT(ip(b,p,"10.2.0.1","eth1"));EXPECT(ip(b,s,"10.2.0.5"));
    EXPECT(b.connectPorts(h,"",p,"eth0","auto",5)>0);EXPECT(b.connectPorts(p,"eth1",s,"","auto",5)>0);
    EXPECT(b.configure(s,{{"op","services"},{"http",true},{"page","real transfer"}}));
    b.browse(h,"10.2.0.5");b.advance(SEC);
    EXPECT(b.webPage(h).contains("Нет пути"));
    auto user=b.newProxyUser();
    Map cfg{{"op","proxy"},{"mode","server"},{"uuid",user},{"port",8443},{"enabled",true}};
    EXPECT(b.configure(p,cfg));EXPECT(!b.configure(h,cfg));
    EXPECT(b.proxyServers(h).size()==2&&str(b.proxyServers(h).first().toMap(),"relay")=="192.168.10.1");
    cfg.insert({{"mode","client"},{"relay","192.168.10.2"}});EXPECT(!b.configure(h,cfg));
    cfg["relay"]="192.168.10.1";cfg["rules"]=List{Map{{"cidr","192.168.10.0/24"},{"action","direct"}}};
    EXPECT(b.configure(h,cfg));
    auto snapshot=b.snapshot();
    EXPECT(b.load(snapshot));EXPECT(b.snapshot()==snapshot);
    b.browse(h,"10.2.0.5/?user=1");b.advance(SEC);EXPECT(b.webPage(h)=="real transfer");
    auto status=b.webStatus(h);EXPECT(str(status,"route")=="Через 192.168.10.1"&&str(status,"status")=="200");
    EXPECT(!b.events("VLESS",0).isEmpty());
    b.browse(h,"10.2.0.5/nope");b.advance(SEC);
    EXPECT(str(b.webStatus(h),"status")=="404"&&flag(b.webStatus(h),"back"));
    b.navigate(h,-1);b.advance(SEC);EXPECT(b.webPage(h)=="real transfer"&&flag(b.webStatus(h),"forward"));
    b.navigate(h,1);b.advance(SEC);EXPECT(str(b.webStatus(h),"status")=="404");
    EXPECT(num(b.info(p)["proxy"].toMap(),"completed")==4);
    EXPECT(b.configure(p,{{"op","power"}}));EXPECT(b.proxyServers(h).empty());
    EXPECT(b.configure(p,{{"op","power"}}));b.browse(h,"10.2.0.5");b.advance(SEC);EXPECT(b.webPage(h)=="real transfer");
    cfg["enabled"]=false;EXPECT(b.configure(h,cfg));
    b.navigate(h,0);b.advance(SEC);EXPECT(b.webPage(h).contains("Нет пути"));
    cfg["enabled"]=true;
    cfg["rules"]=List{Map{{"cidr","10.2.0.0/24"},{"action","deny"}},Map{{"cidr","10.2.0.5/32"},{"action","direct"}}};
    EXPECT(!b.configure(h,cfg));
    cfg["rules"]=List{Map{{"cidr","10.2.0.0/24"},{"action","deny"}}};EXPECT(b.configure(h,cfg));
    b.navigate(h,0);b.advance(SEC);EXPECT(num(b.webStatus(h),"rule")==1&&b.webPage(h).contains("блокирует"));
    EXPECT(b.configure(h,{{"op","proxy"},{"remove",true}}));EXPECT(!b.info(h).contains("proxy"));
    auto doc=snapshot;auto rows=doc["devices"].toList();auto dev=rows.first().toMap();
    auto profile=dev["proxy"].toMap();profile["uuid"]="test";dev["proxy"]=profile;rows[0]=dev;doc["devices"]=rows;
    EXPECT(!b.load(doc));
}
void dualClients(){
    Bridge b(nullptr,true);b.example(-1);
    int pc=b.add("pc",0,0),s1=b.add("server",100,0),s2=b.add("server",-100,0);
    install(b,pc,4);install(b,s2,1);
    EXPECT(ip(b,s1,"10.10.0.1"));
    EXPECT(ip(b,s2,"10.20.0.1","eth1"));
    EXPECT(b.configure(pc,{{"op","power"}}));EXPECT(!b.configure(pc,{{"op","module"}}));EXPECT(b.configure(pc,{{"op","power"}}));
    for(int id:{s1,s2}){
        auto prefix=QString(id==s1?"10.10.0.":"10.20.0.");
        EXPECT(b.configure(id,{{"op","services"},{"dhcp",true},{"dhcpPort",id==s1?"eth0":"eth1"},
            {"from",prefix+"100"},{"to",prefix+"120"},{"gateway",prefix+"1"},{"prefix",24}}));
        EXPECT(b.configure(pc,{{"op","host"},{"dhcp",true},{"port",id==s1?"eth0":"eth1"},{"metric",id==s1?40:5}}));
    }
    EXPECT(b.connectPorts(s1,"eth0",pc,"eth0","auto",10)>0);
    int second=b.connectPorts(s2,"eth1",pc,"eth1","auto",10);EXPECT(second>0);
    b.advance(10*SEC);
    EXPECT(str(card(b,pc,0),"ip").startsWith("10.10.0."));
    EXPECT(str(card(b,pc,1),"ip").startsWith("10.20.0."));
    EXPECT(ping(b,pc,s1));EXPECT(ping(b,pc,s2));
    b.execute(pc,"route get 198.51.100.1");EXPECT(b.output(pc).contains("dev eth1 src 10.20.0."));
    b.execute(pc,"ipconfig /renew eth1");b.advance(5*SEC);EXPECT(ping(b,pc,s1));EXPECT(ping(b,pc,s2));
    EXPECT(b.configure(second,{{"op","line"},{"enabled",false}}));
    b.clearOutput(pc);b.execute(pc,"route get 198.51.100.1");EXPECT(b.output(pc).contains("dev eth0 src 10.10.0."));
    EXPECT(!ping(b,pc,s2));EXPECT(ping(b,pc,s1));
    EXPECT(b.configure(second,{{"op","line"},{"enabled",true}}));b.advance(10*SEC);
    EXPECT(ping(b,pc,s2));
    auto snapshot=b.snapshot();EXPECT(b.load(snapshot));b.advance(10*SEC);EXPECT(ping(b,pc,s2));EXPECT(ping(b,pc,s1));
}
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    dualServing();dualClients();proxyBrowser();
    std::cout<<"Adapters: "<<checks<<" checks, "<<failures<<" failed\n";return failures?1:0;
}

