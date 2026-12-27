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
    EXPECT(apply("save",extra));
    EXPECT(str(rule(1),"source")=="10.20.0.0/24"&&str(rule(1),"destination")=="10.30.0.0/24");
    auto saved=b.snapshot();
    EXPECT(!apply("save",extra));
    for(auto item:{Map{{"dportEnd","23"}},Map{{"source","10.0.0.1/33"}},Map{{"order","xx"}},Map{{"destination","10.0.1.1 nope"}}}){
        auto bad=extra;bad["order"]=11;bad.insert(item);
        EXPECT(!apply("save",bad)&&b.snapshot()==saved);
    }
    EXPECT(b.load(saved));EXPECT(b.snapshot()==saved);
    EXPECT(apply("delete",{{"sequence",15},{"before",rule(1)["text"]}}));
    EXPECT(!b.grade().contains(false));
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
    EXPECT(!b.events("DHCP",0).empty());b.execute(1,"ipconfig /renew");b.advance(SEC);EXPECT(num(live(),"bound")==2);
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
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    dhcp();
    access();
    ospfDetail();
    for(QString k:{"eigrp","ospf","rip"})check(k);
    std::cout<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
