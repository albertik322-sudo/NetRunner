#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
static void inspect(Bridge& b,QString kind){
    auto live=b.routingInfo(3,kind,true);
    auto table=live.value("learned").toList(),peers=live.value("neighbors").toList();
    if(table.size()!=1)std::cerr<<kind.toStdString()<<"  "<<QJsonDocument::fromVariant(live).toJson().toStdString()<<"\n";
    EXPECT(num(live,"count")==1);
    EXPECT(str(table.value(0).toMap(),"prefix")=="10.0.2.0/24");
    EXPECT(str(table.value(0).toMap(),"next")=="10.0.1.2");
    EXPECT(kind=="rip"?peers.empty():peers.size()==1);
    EXPECT(num(table.value(0).toMap(),"distance")== (kind=="rip"?120:kind=="ospf"?110:90));
    if(kind=="eigrp"){
        auto alternatives=live.value("alternatives").toList();
        EXPECT(alternatives.size()==1);
        auto p=alternatives.value(0).toMap().value("paths").toList().value(0).toMap();
        EXPECT(str(p,"role")=="Основной");
        EXPECT(num(p,"rd")<num(p,"total"));
        EXPECT(!b.events("EIGRP",0).isEmpty());
    }
    EXPECT(b.probe(1,2,""));b.advance(SEC);
    EXPECT(num(b.probeStatus(),"received")==1);
}
static void variance(){
    Bridge b(nullptr,true);
    EXPECT(b.openPreset("41-shares"));if(b.presetKey()!="41-shares")return;
    b.advance(12*SEC);
    auto info=[&](int id){return b.routingInfo(id,"eigrp");};
    auto peers=[&](int id){return b.routingInfo(id,"eigrp",true)["neighbors"].toList();};
    auto shares=[&](){
        for(auto raw:b.routingInfo(3,"eigrp",true)["alternatives"].toList())
            if(str(raw.toMap(),"prefix")=="10.43.2.0/24")return num(raw.toMap(),"shares");
        return 0;
    };
    auto opts=Map{{"op","protocol"},{"kind","eigrp"},{"action","policy"},{"paths",6},{"variance",2},
                  {"minimum",false},{"role",0},{"activeMinutes",0}};
    auto timers=Map{{"op","protocol"},{"kind","eigrp"},{"action","port"},{"port","Gi0/1"},{"process",120},{"eiHello",2},{"eiHold",8}};
    auto bad=[&](Map data,QString key,QVariant val){
        auto old=b.snapshot();data[key]=val;EXPECT(!b.configure(3,data));EXPECT(b.snapshot()==old);
    };
    bad(opts,"paths",17);bad(opts,"variance",0);bad(opts,"variance",129);
    bad(opts,"activeMinutes",-1);bad(opts,"role",3);
    bad(timers,"eiHello",0);bad(timers,"eiHold","abc");
    EXPECT(num(info(3),"variance")==3&&num(info(6),"role")==1&&shares()==3);
    auto p=info(6)["ports"].toList().value(1).toMap();
    EXPECT(num(p,"eiHello")==2&&num(p,"eiHold")==8);
    bool branch=false;
    for(auto peer:peers(4)){
        auto n=peer.toMap();
        if(str(n,"ip")=="10.43.5.2")branch=str(n,"note").contains("Филиал")&&num(n,"hold")<=8&&num(n,"rto")==200;
    }
    EXPECT(branch);
    EXPECT(b.configure(3,opts));b.advance(SEC);
    EXPECT(num(info(3),"paths")==6&&num(info(3),"activeMinutes")==0&&shares()==1);
    opts["variance"]=3;opts["minimum"]=true;
    EXPECT(b.configure(3,opts));b.advance(SEC);
    EXPECT(shares()==1&&flag(info(3),"minimum"));
    auto copy=b.snapshot();EXPECT(b.load(copy));b.advance(8*SEC);
    EXPECT(copy==b.snapshot()&&shares()==1&&num(info(3),"activeMinutes")==0);
    opts["minimum"]=false;EXPECT(b.configure(3,opts));b.advance(SEC);EXPECT(shares()==3);
    opts["role"]=2;EXPECT(b.configure(6,opts));b.advance(SEC);
    EXPECT(shares()==0&&num(info(6),"role")==2);
    opts["role"]=1;EXPECT(b.configure(6,opts));b.advance(SEC);EXPECT(shares()==3);
    timers["eiHold"]=1;EXPECT(b.configure(3,timers));b.advance(SEC);
    bool warned=false;for(auto raw:b.diagnose()){
        auto issue=raw.toMap();
        if(str(issue,"protocol")=="eigrp"&&str(issue,"port")=="Gi0/1"&&num(issue,"id")==3)warned=true;
    }
    EXPECT(warned);
    timers["eiHold"]=7;EXPECT(b.configure(3,timers));b.advance(10*SEC);
    EXPECT(peers(3).size()==2&&shares()==3);
    for(auto raw:b.diagnose())EXPECT(str(raw.toMap(),"protocol")!="eigrp");
    EXPECT(b.configure(3,{{"op","protocol"},{"kind","eigrp"},{"action","stop"}}));b.advance(150*MS);
    EXPECT(!num(info(3),"process")&&peers(3).isEmpty()&&peers(4).size()==1&&peers(5).size()==1);
}
static void ospfDetail(){
    Bridge b(nullptr,true);EXPECT(b.example(11));
    Map base{{"op","protocol"},{"kind","ospf"},{"action","port"},{"port","Gi0/1"},{"area",0},{"process",1},
        {"hello",2},{"dead",8},{"retransmit",3},{"media",2}};
    for(auto i:{3,4})for(int j:{0,1}){
        auto v=base;v["port"]="Gi0/"+QString::number(j);v["passive"]=i==3?!j:bool(j);
        EXPECT(b.configure(i,v));
    }
    b.advance(3*SEC);
    for(auto i:{3,4}){
        auto peer=b.routingInfo(i,"ospf",true)["neighbors"].toList().value(0).toMap();
        EXPECT(str(peer,"state")=="Full"&&str(peer,"role")=="P2P"&&str(peer,"history").contains("Exchange")&&num(peer,"dead")==8);
        auto state=b.routingInfo(i,"ospf-db");
        EXPECT(num(state,"total")==2&&num(state,"spf")>0&&state["sent"].toList().size()==5);
        for(auto raw:state["records"].toList()){
            auto row=raw.toMap();
            EXPECT(str(row,"type")=="Router"&&str(row,"sequence").startsWith("0x")&&str(row,"checksum").size()==6);
        }
    }
    QSet<QString> kinds;
    for(auto raw:b.events("OSPF",0)){
        auto item=raw.toMap();auto fields=b.details(num(item,"serial"))["layers"].toList().value(2).toMap();
        EXPECT(str(fields,"name").contains("OSPFv2")&&!str(fields,"why").isEmpty()&&str(fields,"fields").contains("✓"));
        kinds.insert(str(item,"summary").section(" · ",0,0));
    }
    for(QString s:{"Hello","Database Description","LS Request","LS Update","LS Ack"})EXPECT(kinds.contains(s));
    auto issue=[&](QString label){
        for(auto raw:b.diagnose()){
            auto row=raw.toMap();
            if(str(row,"protocol")=="ospf"&&str(row,"port")=="Gi0/1"&&str(row,"title").contains(label))return true;
        }
        return false;
    };
    auto edit=base;edit["hello"]=3;EXPECT(b.configure(3,edit)&&issue("таймеры"));
    edit=base;edit["media"]=1;EXPECT(b.configure(3,edit)&&issue("тип сети"));
    EXPECT(b.configure(3,base));
    auto reject=[&](Map v){auto snapshot=b.snapshot();EXPECT(!b.configure(3,v));EXPECT(b.snapshot()==snapshot);};
    for(QString field:{"cost","hello","dead","retransmit","priority","media","area"}){
        edit=base;edit[field]="NaN";reject(edit);
    }
    edit=base;edit["stub"]=true;reject(edit);edit["area"]="0.0.0.1";EXPECT(b.configure(3,edit));
    edit=base;edit["port"]="Gi0/0";edit["area"]=1;EXPECT(b.configure(4,edit));EXPECT(issue("типы области"));
    edit["stub"]=true;EXPECT(b.configure(4,edit));
    // The branch LAN belongs in area 1 too. Only the border connects to area 0.
    edit["port"]="Gi0/1";edit["passive"]=true;EXPECT(b.configure(4,edit));
    edit={{"op","protocol"},{"kind","ospf"},{"action","export"},{"statics",true},{"connected",true},
        {"gateway",2},{"metric",80},{"paths",8},{"metricType",1}};
    EXPECT(b.configure(3,edit));
    for(auto name:{"metric","metricType","paths","gateway"}){auto bad=edit;bad[name]=-1;reject(bad);}
    Map range{{"op","protocol"},{"kind","ospf"},{"action","range"},{"area",1},{"prefix","10.9.0.0/16"},{"advertise",false}};
    EXPECT(b.configure(3,range));range["prefix"]="10.9.2.0/16";reject(range);
    auto cfg=b.routingInfo(3,"ospf");
    EXPECT(num(cfg,"paths")==8&&num(cfg,"metricType")==1&&flag(cfg,"statics")&&num(cfg,"gateway")==2);
    EXPECT(cfg["ranges"].toList().size()==1&&cfg["stubs"].toList().size()==1);
    QTemporaryDir tmp;auto url=QUrl::fromLocalFile(tmp.filePath("ospf.ntt"));
    b.advance(5*SEC);EXPECT(b.save(url)&&b.open(url));b.advance(7*SEC);
    EXPECT(b.routingInfo(3,"ospf")==cfg);EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
    EXPECT(!issue("типы области"));
    range["prefix"]="10.9.0.0/16";range["remove"]=true;EXPECT(b.configure(3,range));
    EXPECT(b.routingInfo(3,"ospf")["ranges"].toList().empty());
}
static void nssa(){
    Bridge b(nullptr,true);EXPECT(b.openPreset("37-nssa"));b.advance(53*SEC);
    auto snapshot=b.snapshot();
    auto state=[&](){return b.routingInfo(4,"ospf")["nssa"].toMap()["10"].toMap();};
    EXPECT(!state().empty()&&!flag(state(),"always")&&!flag(state(),"noSummary"));
    Map update{{"kind","ospf"},{"op","protocol"},{"action","port"},{"port","Gi0/1"},{"process",1},{"rid","10.0.0.4"},
               {"area",10},{"nssa",true},{"nssaDefault",1},{"translateAlways",true}};
    EXPECT(b.configure(4,update));
    EXPECT(flag(state(),"always")&&flag(state(),"defaultRoute"));
    auto latest=b.snapshot();
    EXPECT(b.load(latest));b.advance(52*SEC);
    EXPECT(b.snapshot()==latest&&flag(state(),"always")&&flag(state(),"defaultRoute"));
    EXPECT(flag(b.routingInfo(4,"ospf",true)["translators"].toList().value(0).toMap(),"active"));
    auto db=b.routingInfo(4,"ospf-db/7/0/10");
    EXPECT(num(db,"matched")==2&&num(db,"pages")==1&&db["areas"].toStringList()==QStringList({"0","10"}));
    bool hello=false,lsa=false;
    for(auto raw:b.events("OSPF",9)){
        auto item=b.details(num(raw.toMap(),"serial"))["layers"].toList().value(2).toMap();
        auto fields=str(item,"fields");
        hello|=fields.contains("NSSA")&&fields.contains("N=1");
        lsa|=fields.contains("P=1")&&fields.contains("10.255.0.5");
    }
    EXPECT(hello&&lsa);
    for(Map bad:{Map{{"nssaDefault",3}},Map{{"stub",true}},Map{{"area",0}}}){
        auto v=update;v.insert(bad);
        EXPECT(!b.configure(4,v)&&b.snapshot()==latest);
    }
    update["stub"]=true;update["nssa"]=false;EXPECT(b.configure(4,update));
    bool issue=false;
    for(auto raw:b.diagnose())if(str(raw.toMap(),"title").contains("типы области"))issue=true;
    EXPECT(issue&&state().empty());
    EXPECT(b.load(snapshot));b.advance(52*SEC);
    QString lines="en\nconf t\n";
    for(int k=0;k<120;++k)lines+="ip route 192.0."+QString::number(k)+".0 255.255.255.0 10.62.0.10\n";
    b.execute(5,lines+"router ospf 1\nredistribute static subnets\nend");
    b.advance(12*SEC);
    for(auto filter:{"7/0/10","5/0/0"}){
        auto page=b.routingInfo(4,"ospf-db/"+QString(filter));
        EXPECT(num(page,"matched")==121&&num(page,"pages")==2&&page["records"].toList().size()==96);
        auto second=b.routingInfo(4,QString("ospf-db/")+filter[0]+"/999/"+(filter[0]=='7'?"10":"0"));
        EXPECT(num(second,"page")==1&&second["records"].toList().size()==25);
        QSet<QString> prefixes;
        for(auto& d:{page,second})for(auto v:d["records"].toList())prefixes.insert(str(v.toMap(),"id"));
        EXPECT(prefixes.size()==121);
    }
    for(QString filter:{"4","7/-1/10","8/0","7/0/4294967296","no/0","5/0/0/5","7/1.5"})EXPECT(b.routingInfo(4,"ospf-db/"+filter).isEmpty());
}
static void vpnProcessGuard(){
    Bridge b(nullptr,true);
    EXPECT(b.example(37));
    Map process{{"op","protocol"},{"kind","bgp"},{"mode","process"},{"asn","65001"}};
    EXPECT(b.configure(3,process));
    Map neighbor{{"op","protocol"},{"kind","bgp"},{"mode","neighbor"},{"address","192.0.2.2"},
                 {"asn","65001"},{"vpnv4",true}};
    EXPECT(b.configure(3,neighbor));
    auto active=[&]{return flag(b.info(3)["bgp"].toMap()["peers"].toList().value(0).toMap(),"vpnv4");};
    EXPECT(active());
    auto saved=b.snapshot();
    process["asn"]="65002";process["requirePolicy"]=true;
    EXPECT(!b.configure(3,process));
    EXPECT(b.snapshot()==saved);
    EXPECT(b.load(saved)&&active()&&b.snapshot()==saved);
    neighbor["vpnv4"]=false;
    EXPECT(b.configure(3,neighbor)&&!active());
    EXPECT(b.configure(3,process)&&str(b.info(3)["bgp"].toMap(),"asn")=="65002");
}
static void transition(){
    Bridge b(nullptr,true);
    EXPECT(b.example(37));
    b.execute(3,"enable\nconf t\nrouter bgp 65001\nneighbor 192.0.2.2 remote-as 64550\nneighbor 192.0.2.2 dont-capability-negotiate\nnetwork 10.37.1.0 mask 255.255.255.0\nend");
    b.execute(4,"enable\nconf t\nrouter bgp 64550\nneighbor 198.51.100.2 remote-as 4200000111\nend");
    b.execute(5,"enable\nconf t\nno router bgp 65002\nrouter bgp 4200000111\nneighbor 198.51.100.1 remote-as 64550\nnetwork 10.37.2.0 mask 255.255.255.0\nend");
    auto saved=b.snapshot();
    EXPECT(b.load(saved));b.advance(8*SEC);
    auto peer=[&](){return b.info(3)["bgp"].toMap()["peers"].toList().value(0).toMap();};
    EXPECT(str(peer(),"state")=="Established"&&!flag(peer(),"refresh")&&flag(peer(),"classic"));
    EXPECT(!b.configure(3,{{"op","protocol"},{"kind","bgp"},{"mode","neighbor"},{"address","192.0.2.2"},{"asn","64550"},{"ipv6",true}}));
    EXPECT(!b.configure(3,{{"op","protocol"},{"kind","bgp"},{"mode","process"},{"asn","4200000100"}}));
    EXPECT(b.snapshot()==saved);
    bool restored=false;
    for(auto raw:b.events("BGP",0)){
        for(auto layer:b.details(num(raw.toMap(),"serial"))["layers"].toList()){
            const auto fields=str(layer.toMap(),"fields");
            if(fields.contains("AS_PATH 64550 23456")&&fields.contains("AS4_PATH 64550 4200000111")&&
               fields.contains("Путь после восстановления   64550 4200000111"))restored=true;
        }
    }
    EXPECT(restored);
    EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
    b.execute(3,"enable\nconf t\nrouter bgp 65001\nno neighbor 192.0.2.2 dont-capability-negotiate\nend");
    b.advance(10*SEC);
    EXPECT(str(peer(),"state")=="Established"&&flag(peer(),"refresh")&&flag(peer(),"as4"));
    Map legacy{{"op","protocol"},{"kind","bgp"},{"mode","neighbor"},{"address","192.0.2.2"},{"asn","64550"},{"classic",true}};
    auto wide=b.snapshot();
    auto conflict=legacy;conflict["ipv6"]=true;
    EXPECT(!b.configure(3,conflict)&&b.snapshot()==wide);
    conflict=legacy;conflict["asn"]="4200000111";
    EXPECT(!b.configure(3,conflict)&&b.snapshot()==wide);
    EXPECT(b.configure(3,legacy));b.advance(10*SEC);
    EXPECT(flag(peer(),"classic")&&!flag(peer(),"as4")&&!flag(peer(),"refresh")&&str(peer(),"state")=="Established");
    legacy["classic"]=false;
    EXPECT(b.configure(3,legacy));b.advance(10*SEC);
    EXPECT(!flag(peer(),"classic")&&flag(peer(),"as4")&&flag(peer(),"refresh")&&b.snapshot()==wide);
    EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
}
static void mp6(){
    Bridge b(nullptr,true);
    EXPECT(b.openPreset("38-mp6"));b.advance(7*SEC);
    auto info=[&](int id,QString path="6/0"){return b.routingInfo(id,"bgp/"+path,true);};
    auto change=[&](int id,Map edit){edit["op"]="protocol";edit["kind"]="bgp";return b.configure(id,edit);};
    auto old=b.snapshot();
    for(Map bad:{Map{{"mode","network"},{"ip","2001:db8:31::1"},{"prefix",64}},
       Map{{"mode","network"},{"ip","fe80::"},{"prefix",10}},Map{{"mode","network"},{"ip","2001:db8::"},{"prefix",129}},
       Map{{"mode","prefix-list"},{"name","PORTAL6"},{"remove",true}},Map{{"mode","prefix-list"},{"name","PORTAL6"},{"body","permit ::/0 le 129"}},
       Map{{"mode","neighbor"},{"address","10.31.0.1"},{"asn","65061"},{"outList6","MISSING"}}}){
        bad["ipv6"]=true;EXPECT(!change(4,bad)&&b.snapshot()==old);
    }
    EXPECT(change(3,{{"mode","network"},{"ipv6",true},{"ip","2001:db8:240::"},{"prefix",56}}));b.advance(SEC);
    EXPECT(!flag(info(3)["networks6"].toList().value(1).toMap(),"active"));
    bool issue=false;
    for(auto raw:b.diagnose())if(str(raw.toMap(),"title").contains("2001:db8:240::/56"))issue=true;
    EXPECT(issue);
    EXPECT(change(3,{{"mode","network"},{"ipv6",true},{"ip","2001:db8:240::"},{"prefix",56},{"remove",true}}));
    EXPECT(b.snapshot()==old);
    b.execute(3,"show bgp ipv6 unicast summary\nshow ipv6 route bgp\nshow bgp ipv6 unicast");
    EXPECT(b.output(3).contains("BGP IPv6 unicast")&&b.output(3).contains("B  2001:db8:62::/64")&&b.output(3).contains("2001:db8:31::2"));
    b.execute(4,"enable\nconf t\nipv6 prefix-list PORTAL6 seq 20 permit 2001:db8:8000::/36 le 64\nend\nshow ipv6 prefix-list");
    EXPECT(b.output(4).contains("permit 2001:db8:8000::/36 le 64"));
    QString statics="enable\nconf t\n",announcements="router bgp 65062\naddress-family ipv6 unicast\n";
    for(int i=0;i<36;i++){
        auto subnet="2001:db8:"+QString::number(0x8000+i,16)+"::/64";
        statics+="ipv6 route "+subnet+" Gi0/1 2001:db8:62::10\n";
        announcements+="network "+subnet+"\n";
    }
    b.execute(5,statics+announcements+"exit-address-family\nend");b.advance(6*SEC);
    auto first=info(3),last=info(3,"6/999");
    if(num(first,"total6")!=37)std::cerr<<"mp6 "<<num(first,"total6")<<" "<<b.output(5).right(350).toStdString()<<"\n";
    EXPECT(num(first,"total6")==37&&num(first,"pages")==3&&first["paths6"].toList().size()==16);
    EXPECT(num(last,"page")==2&&last["paths6"].toList().size()==5);
    EXPECT(num(info(3,"4/0"),"pages")==1&&info(3,"4/0")["paths"].toList().size()==1);
    QSet<QString> prefixes;
    for(auto page:{first,info(3,"6/1"),last})for(auto v:page["paths6"].toList())prefixes.insert(str(v.toMap(),"network"));
    EXPECT(prefixes.size()==37&&prefixes.contains("2001:db8:8023::/64"));
    for(QString filter:{"6/","6/-1","7/1","4/1/1","4/no"})EXPECT(info(3,filter).isEmpty());
    auto copy=b.snapshot();EXPECT(b.load(copy));b.advance(9*SEC);
    EXPECT(copy==b.snapshot()&&num(info(3),"total6")==37&&num(info(3),"total")==1);
    EXPECT(change(3,{{"mode","neighbor"},{"address","10.31.0.2"},{"asn","65061"},{"ipv6",false}}));b.advance(18*SEC);
    issue=false;
    for(auto d:b.diagnose())if(str(d.toMap(),"title").contains("IPv6 не согласован"))issue=true;
    EXPECT(issue&&num(info(3),"total6")==0&&num(info(3),"total")==1);
}
static void check(QString kind){
    Bridge b(nullptr,true);
    EXPECT(b.example(kind=="rip"?10:11));
    EXPECT(b.routingInfo(1,kind).isEmpty()&&b.routingInfo(3,"unknown").isEmpty());
    EXPECT(!num(b.routingInfo(3,kind),"process"));
    EXPECT(b.routingInfo(3,kind).value("ports").toList().size()==2);
    Map base{{"op","protocol"},{"kind",kind},{"port","Gi0/0"},{"action","port"},{"process",120},{"area",0}};
    auto unacceptable=[&](QString k,QVariant value){
        auto old=b.snapshot(),data=base;data[k]=value;
        EXPECT(!b.configure(3,data));EXPECT(b.snapshot()==old);
    };
    unacceptable("port","missing");
    unacceptable("action","something");
    if(kind!="rip"){unacceptable("process",-1);unacceptable("process",65536);}
    if(kind=="ospf"){
        unacceptable("area","abc");unacceptable("cost",-2);unacceptable("priority",256);
        unacceptable("rid","not an ip");unacceptable("rid","255.255.255.255");
    }
    if(kind=="eigrp"){unacceptable("bandwidth","abc");unacceptable("delay",17000000);}
    for(int i:{3,4})for(int j:{0,1}){
        auto opts=base;
        opts["port"]="Gi0/"+QString::number(j);
        opts["passive"]=i==3?!j:bool(j);
        if(kind=="eigrp"){opts["delay"]=5;opts["bandwidth"]=50000;}
        if(kind=="ospf"){opts["cost"]=15;opts["priority"]=100;opts["process"]=i;}
        EXPECT(b.configure(i,opts));
    }
    auto config=b.routingInfo(3,kind);
    EXPECT(num(config,"process")== (kind=="rip"?1:kind=="ospf"?3:120));
    EXPECT(config.value("selectors").toList().size()== (kind=="rip"?1:2));
    EXPECT(flag(config.value("ports").toList().value(0).toMap(),"passive"));
    EXPECT(!flag(config.value("ports").toList().value(1).toMap(),"passive"));
    b.advance(12*SEC);
    inspect(b,kind);
    for(auto row:b.diagnose())EXPECT(str(row.toMap(),"protocol")!=kind);
    QTemporaryDir tmp;auto url=QUrl::fromLocalFile(tmp.filePath("lab.ntt"));
    EXPECT(b.save(url));EXPECT(b.open(url));b.advance(15*SEC);
    EXPECT(b.routingInfo(3,kind)==config);
    inspect(b,kind);
    if(kind!="eigrp")for(auto entry:b.grade())EXPECT(entry.toBool());
    if(kind!="rip"){
        auto change=base;
        change["port"]="Gi0/1";
        change["area"]=4;change["process"]=319;
        EXPECT(b.configure(3,change));
        bool seen=false;
        for(auto raw:b.diagnose()){
            auto issue=raw.toMap();
            if(str(issue,"protocol")==kind){
                EXPECT(num(issue,"id")==3&&str(issue,"port")=="Gi0/1");
                seen=true;
            }
        }
        EXPECT(seen);
        b.undo(false);EXPECT(b.routingInfo(3,kind)==config);
    }
    auto select=config.value("selectors").toList().value(0).toMap();
    select["op"]="protocol";select["kind"]=kind;select["action"]="remove";
    EXPECT(b.configure(3,select));
    EXPECT(!b.configure(3,select));
    EXPECT(!flag(b.routingInfo(3,kind).value("ports").toList().value(0).toMap(),"enabled"));
    b.undo(false);EXPECT(b.routingInfo(3,kind)==config);
    EXPECT(b.configure(3,{{"op","protocol"},{"kind",kind},{"action","stop"}}));
    EXPECT(num(b.routingInfo(3,kind),"process")==0);
    EXPECT(b.routingInfo(3,kind).value("selectors").toList().empty());
    EXPECT(!num(b.routingInfo(3,kind,true),"count"));
}
static void access(){
    Bridge b(nullptr,true);
    EXPECT(b.example(20));
    QString name="OFFICE";
    auto apply=[&](QString action,Map data){
        data.insert({{"op","protocol"},{"kind","acl"},{"name",name},{"action",action}});
        return b.configure(3,data);
    };
    auto status=[&](){return b.accessInfo(3,name);};
    auto rule=[&](int i){return status()["entries"].toList().value(i).toMap();};
    auto counters=[&](){return b.accessInfo(3,name,{{"mode","counters"}});};
    auto hits=[&](){return counters()["hits"].toList();};
    Map echo{{"source","10.20.0.10"},{"destination","10.30.0.10"},{"mode","probe"},{"protocol","icmp"},{"icmp","echo"}};
    auto create=echo;create.insert({{"extended",true},{"echo",true}});
    EXPECT(apply("create",create)&&!apply("create",create));
    EXPECT(str(status(),"suggested")=="Gi0/0");
    EXPECT(num(status(),"filters")==2&&status()["bound"].toList().empty());
    EXPECT(str(rule(0),"text")=="deny icmp host 10.20.0.10 host 10.30.0.10 echo");
    EXPECT(str(rule(1),"text")=="permit ip any any");
    for(int i=0;i<100;++i){
        auto v=b.accessInfo(3,name,echo);
        EXPECT(!v.isEmpty()&&!flag(v,"permit")&&num(v,"sequence")==10);
        auto web=echo;web.insert({{"protocol","tcp"},{"sport","49999"},{"dport","80"}});
        auto w=b.accessInfo(3,name,web);
        EXPECT(flag(w,"permit")&&num(w,"sequence")==20);
    }
    EXPECT(!hits().value(0).toInt()&&!hits().value(1).toInt());
    EXPECT(!b.grade().value(0).toBool());
    Map port{{"port","Gi0/0"},{"direction","in"}};
    EXPECT(apply("bind",port));EXPECT(!apply("remove",{}));
    EXPECT(!b.grade().contains(false));
    EXPECT(b.probe(1,2,""));b.advance(SEC);
    EXPECT(!num(b.probeStatus(),"received")&&hits().value(0).toInt()>0);
    b.browse(1,"10.30.0.10");b.advance(SEC);
    EXPECT(str(b.webStatus(1),"status")=="200"&&hits().value(1).toInt()>0);
    auto before=b.snapshot();
    EXPECT(apply("clear",{})&&before==b.snapshot()&&!hits().value(0).toInt());
    Map up{{"sequence",20},{"before",rule(1)["text"]},{"step",-1}};
    EXPECT(apply("move",up)&&!apply("move",up));
    EXPECT(num(rule(1),"shadow")==10&&b.grade().contains(false));
    bool warning=false;
    for(auto raw:b.diagnose())if(str(raw.toMap(),"acl")==name)warning=true;
    EXPECT(warning);
    b.undo(false);EXPECT(b.snapshot()==before);
    Map extra{{"protocol","udp"},{"permit",true},{"source","10.20.0.9/24"},{"destination","10.30.0.0 0.0.0.255"},
              {"dportOp",4},{"dport","53"},{"dportEnd","69"},{"order","15"},{"log",true}};
    extra["dscp"]="AF41";
    EXPECT(apply("save",extra)&&str(rule(1),"dscp")=="af41");
    auto test=echo;test.insert({{"protocol","udp"},{"dport","53"},{"sport","50000"},{"dscp","34"}});
    EXPECT(num(b.accessInfo(3,name,test),"sequence")==15);
    test["dscp"]="EF";EXPECT(num(b.accessInfo(3,name,test),"sequence")==20);
    test["dscp"]="64";EXPECT(b.accessInfo(3,name,test).contains("error"));
    EXPECT(str(rule(1),"source")=="10.20.0.0/24"&&str(rule(1),"destination")=="10.30.0.0/24");
    auto saved=b.snapshot();
    EXPECT(!apply("save",extra));
    for(auto item:{Map{{"dscp","64"}},Map{{"dscp","precedence 8"}},Map{{"dscp","AF50"}},Map{{"dportEnd","23"}},Map{{"source","10.0.0.1/33"}},Map{{"order","xx"}},Map{{"destination","10.0.1.1 nope"}}}){
        auto bad=extra;bad["order"]=11;bad.insert(item);
        EXPECT(!apply("save",bad)&&b.snapshot()==saved);
    }
    EXPECT(b.load(saved));EXPECT(b.snapshot()==saved);
    EXPECT(apply("delete",{{"sequence",15},{"before",rule(1)["text"]}}));
    EXPECT(!b.grade().contains(false));
    extra["dscp"]="precedence 4";EXPECT(apply("save",extra));
    EXPECT(str(rule(1),"dscp")=="precedence 4");
    test["dscp"]="AF43";EXPECT(num(b.accessInfo(3,name,test),"sequence")==15);
    EXPECT(apply("delete",{{"sequence",15},{"before",rule(1)["text"]}}));
    name="OTHER";
    EXPECT(apply("create",{{"extended",false}}));
    EXPECT(!apply("bind",port));
    port["replace"]="OFFICE";EXPECT(apply("bind",port));
    EXPECT(!b.grade().value(0).toBool());
    EXPECT(apply("save",{{"permit",false},{"source","10.20.0.0/24"},{"otherwise",true}}));
    EXPECT(str(rule(0),"text")=="deny 10.20.0.0 0.0.0.255"&&str(rule(1),"text")=="permit any");
    port["off"]=true;EXPECT(apply("bind",port));EXPECT(apply("remove",{}));
    name="OFFICE";EXPECT(apply("remove",{}));
    EXPECT(b.accessInfo(3,"")["names"].toList().isEmpty());
}
static void dhcp(){
    Bridge b(nullptr,true);
    auto suggestion=[&](QString port="Gi0/0"){return b.dhcpInfo(5,{{"mode","suggest"},{"port",port}});};
    auto automatic=[&](const Map& plan){
        return b.configure(5,{{"op","protocol"},{"kind","dhcp"},{"port","Gi0/0"},{"action","auto"},{"guard",plan["guard"]}});
    };
    auto action=[&](QString op,Map v){
        v["kind"]="dhcp";v["action"]=op;v["op"]="protocol";
        return b.configure(5,v);
    };
    auto live=[&](QString query=""){return b.dhcpInfo(5,{{"name","LAN1"},{"mode","live"},{"detail",true},{"search",query}});};
    EXPECT(b.example(44));
    auto before=b.snapshot();
    auto plan=suggestion();
    EXPECT(str(plan,"reason").isEmpty());
    EXPECT(str(plan,"first")=="10.44.0.3"&&str(plan,"dns")=="10.44.0.10");
    EXPECT(num(plan,"free")==251&&num(plan,"waiting")==2);
    EXPECT(str(plan,"network")=="10.44.0.0"&&num(plan,"prefix")==24);
    EXPECT(plan["excluded"].toList().size()==2&&b.snapshot()==before);
    EXPECT(!automatic({}));EXPECT(b.snapshot()==before);
    EXPECT(!str(suggestion("Gi0/2"),"reason").isEmpty());
    EXPECT(b.configure(3,{{"op","host"},{"ip","10.44.0.100"},{"prefix",24}}));
    EXPECT(!automatic(plan)); // reserved address changed since preview
    b.undo(false);EXPECT(b.snapshot()==before);
    EXPECT(automatic(plan));EXPECT(!b.grade().contains(false));
    EXPECT(!automatic(plan));auto saved=b.snapshot();
    EXPECT(b.dhcpInfo(5)["excluded"].toList().size()==2);
    b.undo(false);EXPECT(b.snapshot()==before);
    b.undo(true);EXPECT(b.snapshot()==saved);
    b.advance(3*SEC);
    for(int id:{1,2}){
        auto checking=b.info(id)["ports"].toList().value(0).toMap();
        EXPECT(num(checking,"dhcpStage")==3&&num(checking,"probes")>=1&&num(checking,"probes")<=3);
        EXPECT(!flag(checking,"bound")&&str(checking,"ip").isEmpty());
    }
    b.advance(5*SEC);
    auto list=live();
    EXPECT(num(list,"bound")==2&&num(list,"free")==249&&num(list,"total")==251);
    EXPECT(list["records"].toList().size()==2);
    EXPECT(!str(list["records"].toList().at(0).toMap(),"peer").isEmpty());
    EXPECT(num(live(str(b.info(1),"ip")),"matches")==1);
    auto selected=b.info(1);auto card=selected["ports"].toList().value(0).toMap();
    EXPECT(card["dhcpStage"].toInt()==4&&str(card,"dhcpServer")=="10.44.0.1");
    EXPECT(card["leaseExpiry"].toDouble()>86400&&card["t2"].toDouble()>card["t1"].toDouble());
    bool detailed=false;
    for(auto raw:b.events("DHCP",0)){
        auto item=b.details(num(raw.toMap(),"serial"));auto text=QJsonDocument::fromVariant(item).toJson();
        if(text.contains("ACK")&&text.contains("T1")&&text.contains("T2")&&text.contains("86400"))detailed=true;
    }
    EXPECT(detailed);
    Map vals{{"name","LAN1"},{"network","10.44.0.0"},{"prefix",24},{"gateway","10.44.0.1"},{"minutes",60},{"dns","10.44.0.10"}};
    for(auto [k,v]:std::vector<std::pair<QString,QVariant>>{{"gateway","10.41.0.10"},{"gateway","10.44.0.255"},{"dns","unknown"},{"minutes",0},{"network","10.44.0.52"},{"prefix",31},{"prefix",0}}){
        auto bad=vals;bad[k]=v;EXPECT(!action("edit",bad));EXPECT(b.snapshot()==saved);
    }
    EXPECT(action("edit",vals));EXPECT(num(live(),"bound")==2);
    EXPECT(num(b.dhcpInfo(5),"minutes")==60);
    EXPECT(b.commandList(1,"ipconfig /release").first().toMap()["insert"]=="ipconfig /release ");
    b.execute(1,"ipconfig /release");b.advance(SEC);EXPECT(num(live(),"bound")==1);
    EXPECT(!b.events("DHCP",0).empty());b.execute(1,"ipconfig /renew");b.advance(8*SEC);EXPECT(num(live(),"bound")==2);
    EXPECT(b.info(1)["ports"].toList().at(0).toMap()["leaseExpiry"].toDouble()<3610);
    auto doc=b.snapshot();EXPECT(b.load(doc));EXPECT(b.snapshot()==doc);EXPECT(!b.grade().contains(false));
    vals["name"]="OTHER";EXPECT(!action("add",vals));EXPECT(b.snapshot()==doc); // overlap
    EXPECT(action("exclude",{{"from","10.44.0.10"},{"remove",true}}));EXPECT(b.grade().contains(false));
    EXPECT(action("exclude",{{"from","10.44.0.10"}}));EXPECT(!b.grade().contains(false));
    EXPECT(action("remove",{{"name","LAN1"}}));
    EXPECT(action("add",vals));EXPECT(!b.grade().contains(false));
    EXPECT(action("remove",{{"name","OTHER"}}));
    b.execute(5,"en\nconf t\nint Gi0/0\nip helper-address 10.44.1.5\nend");
    EXPECT(str(suggestion(),"reason").contains("10.44.1.5"));
    EXPECT(b.example(44));
    EXPECT(b.configure(6,{{"op","services"},{"dhcp",true},{"from","10.44.0.100"},{"to","10.44.0.150"},{"prefix",24},{"lease",10}}));
    EXPECT(!str(suggestion(),"reason").isEmpty());EXPECT(!automatic(plan));
    b.advance(5*SEC);
    EXPECT(num(b.dhcpInfo(6),"bound")==2);
    EXPECT(b.example(44));
    b.execute(4,"en\nconf t\nip dhcp snooping\nip dhcp snooping vlan 1\nend");
    EXPECT(str(suggestion(),"reason").contains("Snooping"));
    b.execute(4,"conf t\nint Gi0/1\nip dhcp snooping trust\nend");
    EXPECT(str(suggestion(),"reason").isEmpty());
    EXPECT(automatic(suggestion()));EXPECT(!b.grade().contains(false));
    EXPECT(b.example(44));
    EXPECT(b.configure(5,{{"op","protocol"},{"kind","hsrp"},{"group",1},{"port","Gi0/0"},{"vip","10.44.0.254"}}));
    EXPECT(str(suggestion(),"gateway")=="10.44.0.254"&&num(suggestion(),"free")==250);
    EXPECT(b.example(44));
    auto other=b.add("pc",750,450);
    EXPECT(b.configure(other,{{"op","host"},{"ip","10.44.0.3"},{"prefix",24}}));
    EXPECT(b.configure(other,{{"op","power"}}));
    EXPECT(num(suggestion(),"free")==250&&str(suggestion(),"first")=="10.44.0.4");
    EXPECT(automatic(suggestion()));EXPECT(b.dhcpInfo(5)["excluded"].toList().size()==2); // .2 and .3 merged
}
static void gre(){
    Bridge b(nullptr,true);
    EXPECT(b.openPreset("08-sites"));if(b.presetKey()!="08-sites")return;
    b.advance(SEC);
    for(int id:{3,5})
        EXPECT(b.configure(id,{{"op","protocol"},{"kind","tunnel"},{"id",1},{"remove",true}}));
    // Include a powered-off address plan and a less-specific route in the
    // automatic allocation. Neither may be reused for a suggested /30.
    auto guest=b.add("pc",122,32);
    EXPECT(guest>0&&b.configure(guest,{{"op","host"},{"dhcp",false},{"ip","10.255.255.250"},{"prefix",28}}));
    EXPECT(b.configure(guest,{{"op","power"},{"on",false}}));
    b.execute(3,"enable\nconf t\nip route 10.255.255.224 255.255.255.240 192.0.2.1\nend");
    auto before=b.snapshot();
    auto data=b.tunnelSuggestion(3,5,true);
    EXPECT(!data.contains("reason")&&b.snapshot()==before);
    EXPECT(str(data,"source")=="192.0.2.11"&&str(data,"endpoint")=="198.51.100.11");
    EXPECT(str(data,"local")=="10.255.255.221/30"&&str(data,"remote")=="10.255.255.222/30");
    data.insert({{"op","protocol"},{"kind","tunnel"},{"protocol","gre"},{"routed",true},{"id",1},{"keepalive",1},
                 {"mtu",1390},{"checks",4},{"outerDscp","af21"},{"mirror",true},{"peerId",5}});
    auto bad=[&](QString k,QVariant v){
        auto copy=data;copy[k]=v;
        EXPECT(!b.configure(3,copy));EXPECT(b.snapshot()==before);
    };
    bad("checks",0);bad("checks",256);bad("remote","10.255.255.220/30");bad("remote","10.8.8.1/30");
    bad("local","10.255.255.222/30");bad("protocol","ipsec");bad("outerDscp","af66");
    EXPECT(b.configure(3,data));b.advance(5*SEC);
    auto info=[&](int i){return b.info(i)["tunnels"].toMap()["profiles"].toList().value(0).toMap();};
    auto verify=[&](){
        for(int i:{3,5}){
            auto t=info(i);
            EXPECT(flag(t,"routed")&&flag(t,"ready")&&flag(t,"line")&&flag(t,"admin"));
            EXPECT(str(t,"outerDscp")=="af21"&&num(t,"checks")==4);
            EXPECT(num(t,"returned")>=2&&!num(t,"outages"));
            bool found=false;
            for(auto raw:b.info(i)["ports"].toList()){
                auto p=raw.toMap();if(str(p,"name")!="Tunnel1")continue;
                found=true;EXPECT(num(p,"gre")==1&&str(p,"mac").isEmpty()&&num(p,"prefix")==30);
                EXPECT(str(p,"ip")==str(t,"local").section('/',0,0));
            }
            EXPECT(found);
        }
    };
    auto saved=b.snapshot();
    verify();
    EXPECT(b.connectPorts(3,"Tunnel1",5,"Tunnel1","auto",10)<0);
    EXPECT(!b.configure(3,{{"op","port"},{"port","Tunnel1"},{"up",true},{"ip","10.255.0.1"},{"prefix",24}}));
    EXPECT(b.snapshot()==saved);
    b.undo(false);EXPECT(b.snapshot()==before);
    b.undo(true);b.advance(4*SEC);EXPECT(saved==b.snapshot());verify();
    auto next=b.tunnelSuggestion(3,5,true);
    EXPECT(num(next,"pair")==2&&str(next,"local")=="10.255.255.217/30");
    EXPECT(b.load(saved));b.advance(4*SEC);EXPECT(b.snapshot()==saved);verify();
    b.execute(3,"enable\nconf t\nip route 10.38.2.0 255.255.255.0 10.255.255.222\nend");
    b.execute(5,"enable\nconf t\nip route 10.38.1.0 255.255.255.0 10.255.255.221\nend");
    b.advance(2*SEC);EXPECT(b.probe(1,2));b.advance(SEC);
    EXPECT(num(b.probeStatus(),"received")==1);
    auto copy=info(3);copy.insert({{"op","protocol"},{"kind","tunnel"},{"checks",1},{"outerDscp","0"}});
    EXPECT(b.configure(3,copy));b.advance(2*SEC);
    EXPECT(str(info(3),"outerDscp")=="default"&&num(info(3),"checks")==1);
    EXPECT(b.configure(5,{{"op","protocol"},{"kind","tunnel"},{"id",1},{"remove",true}}));
    b.advance(3*SEC);EXPECT(!flag(info(3),"line")&&num(info(3),"outages")==1);
    auto savedDown=b.snapshot();EXPECT(b.load(savedDown));b.advance(3*SEC);EXPECT(!flag(info(3),"line"));
    EXPECT(b.openPreset("48-gre"));b.advance(14*SEC);
    auto dual=b.snapshot();EXPECT(b.load(dual));b.advance(10*SEC);
    EXPECT(b.snapshot()==dual&&num(b.ipv6Info(3)["ospf"].toMap(),"full")==2);
    EXPECT(b.tunnelSuggestion(3,6,true).contains("reason")); // two distinct external paths
    EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
}
#include "ProviderGui.inc"
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    gre();dhcp();provider();
    access();
    ospfDetail();nssa();mp6();transition();vpnProcessGuard();
    variance();
    for(QString k:{"eigrp","ospf","rip"})check(k);
    std::cout<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
