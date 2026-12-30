#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    auto find=[&](QString part,QString label=""){
        for(auto raw:b.diagnose()){
            auto row=raw.toMap();
            if(str(row,"part")==part&&str(row,"title").contains(label))return row;
        }
        return Map{};
    };
    auto host=[&](int id,QString ip,QString gw="",QString dns="",int prefix=24){
        return b.configure(id,{{"op","host"},{"ip",ip},{"prefix",prefix},{"gateway",gw},{"dns",dns}});
    };
    auto port=[&](int id,QString name,QString ip){
        return b.configure(id,{{"op","port"},{"port",name},{"ip",ip},{"prefix",24},{"up",true}});
    };
    EXPECT(b.example(-1));
    auto authority=b.add("server",80,120);
    auto zone=[&](QString records){
        return b.configure(authority,{{"op","services"},{"dnsOn",true},{"dnsMode","zone"},
                                      {"dnsOrigin","office.test"},{"zone",records}});
    };
    EXPECT(zone("MX office.test 10 mail.office.test\nCNAME mail.office.test node.office.test"));
    EXPECT(str(find("dns","MX"),"section")=="services"&&str(find("dns","MX"),"fix").contains("CNAME"));
    EXPECT(zone("CNAME node.office.test real.office.test\nNS office.test node.office.test"));
    EXPECT(str(find("dns","NS"),"fix").contains("CNAME"));
    EXPECT(zone("SRV _sip._tcp.office.test 0 5 5060 phone.office.test 300"));
    EXPECT(str(find("dns","SRV"),"fix").contains("phone.office.test"));
    EXPECT(zone("SRV _sip._tcp.office.test 0 5 5060 phone.office.test 300\nAAAA phone.office.test 2001:db8::1"));
    EXPECT(find("dns").isEmpty());
    EXPECT(zone("SRV _sip._tcp.office.test 0 0 0 .\nMX office.test 10 smtp.example.test"));
    EXPECT(find("dns").isEmpty());
    EXPECT(zone("NS dept.office.test ns.example.test\nSRV _sip._tcp.office.test 0 0 5060 sip.dept.office.test"));
    EXPECT(find("dns").isEmpty());
    EXPECT(b.example(0));b.advance(40*SEC);EXPECT(b.diagnose().isEmpty());
    EXPECT(host(1,"192.168.10.11","192.168.10.222","192.168.20.10"));
    auto issue=find("gateway");
    EXPECT(num(issue,"id")==1&&str(issue,"port")=="eth0");
    EXPECT(str(issue,"extra")=="192.168.10.1");
    EXPECT(host(1,"192.168.10.11",str(issue,"extra"),"192.168.20.10"));
    EXPECT(find("gateway").isEmpty());
    auto roles=b.info(6)["services"].toMap();roles["op"]="services";roles["dnsOn"]=false;
    EXPECT(b.configure(6,roles));
    auto dns=find("dns");EXPECT(num(dns,"id")==6&&str(dns,"section")=="services");
    roles["dnsOn"]=true;EXPECT(b.configure(6,roles));EXPECT(find("dns").isEmpty());
    EXPECT(b.example(-1));
    for(auto type:{"pc","router","pc","router"})b.add(type,0,0);
    EXPECT(host(1,"10.2.0.10","10.2.0.2"));EXPECT(host(3,"10.2.0.10","10.2.0.2"));
    EXPECT(port(2,"Gi0/0","10.2.0.1"));EXPECT(port(4,"Gi0/0","10.2.0.2"));
    EXPECT(b.connectPorts(1,"",2,"Gi0/0","auto",2)>0);
    EXPECT(b.connectPorts(3,"",4,"Gi0/0","auto",2)>0);
    b.advance(SEC);
    EXPECT(find("ip","повторяется").isEmpty());
    EXPECT(str(find("gateway","прямой связи"),"extra")=="10.2.0.1");
    EXPECT(b.example(-1));for(auto type:{"pc","switch","router","router","server"})b.add(type,0,0);
    for(int id:{1,3,4,5})EXPECT(b.connectPorts(id,"",2,"","auto",2)>0);
    EXPECT(port(3,"Gi0/0","10.4.0.1"));EXPECT(port(4,"Gi0/0","10.4.0.2"));
    EXPECT(host(1,"10.4.0.11","10.4.0.3","10.4.0.201"));
    EXPECT(host(5,"10.4.0.8","10.4.0.1"));
    EXPECT(b.configure(5,{{"op","services"},{"dnsOn",true},{"zone","A home.local 10.4.0.11"}}));
    b.advance(40*SEC);
    EXPECT(!find("gateway").isEmpty()&&str(find("gateway"),"extra").isEmpty());
    EXPECT(str(find("dns"),"extra")=="10.4.0.8");
    EXPECT(host(1,"10.4.0.8"));EXPECT(!find("ip","повторяется").isEmpty());
    EXPECT(b.configure(1,{{"op","host"},{"dhcp",true}}));b.advance(5*SEC);
    EXPECT(!find("dhcp","сегменте нет").isEmpty());
    EXPECT(b.configure(5,{{"op","services"},{"dhcp",true},{"from","10.4.0.8"},{"to","10.4.0.8"},{"prefix",24}}));
    EXPECT(num(find("dhcp","свободных"),"id")==5);
    // A configured pool alone cannot answer if the serving adapter lost its IPv4.
    EXPECT(b.example(29));
    EXPECT(str(b.info(3),"ip")=="10.8.0.5");
    EXPECT(host(3,""));
    EXPECT(b.configure(3,{{"op","services"},{"dhcp",true},{"from","10.8.0.100"},{"to","10.8.0.150"},{"prefix",24}}));
    b.advance(40*SEC);
    const auto request=Map{{"op","host"},{"dhcp",true}};
    int lastFrame=b.events("",0).value(0).toMap()["serial"].toInt();
    EXPECT(b.configure(1,request));
    b.advance(3*SEC);
    int arrived=0,sent=0;
    for(const auto& record:b.events("DHCP",0)){
        const auto serial=num(record.toMap(),"serial");
        if(serial<=lastFrame)break;
        const auto hop=b.hop(serial);
        if(num(hop,"b")==3&&flag(hop,"received"))++arrived;
        if(num(hop,"a")==3)++sent;
    }
    EXPECT(arrived>0&&sent==0);
    EXPECT(str(b.info(1),"ip").isEmpty()&&str(b.info(2),"ip").isEmpty());
    auto missing=find("ip","DHCP");
    EXPECT(num(missing,"id")==3&&str(missing,"port")=="eth0"&&str(missing,"section")=="config");
    EXPECT(find("dhcp","Нет ответа").isEmpty());
    // On a direct link the server selects the pool by ingress subnet.
    // An off-link pool requires a relay, as tested in test_network.
    EXPECT(host(3,"194.0.2.5"));
    EXPECT(b.configure(1,request)&&b.configure(2,request));
    b.advance(8*SEC);
    for(int id:{1,2}){
        const auto lease=b.info(id)["ports"].toList().value(0).toMap();
        EXPECT(!flag(lease,"bound")&&str(lease,"ip").isEmpty());
        EXPECT(str(lease,"dhcpServer").isEmpty());
    }
    EXPECT(num(find("dhcp","другой подсети"),"id")==3);
    EXPECT(!b.probe(1,2));
    EXPECT(b.grade().contains(false));
    EXPECT(host(3,"10.8.0.5"));
    EXPECT(b.configure(1,request)&&b.configure(2,request));
    b.advance(2*SEC);
    EXPECT(find("dhcp","Нет ответа").isEmpty());
    b.advance(6*SEC);
    EXPECT(flag(b.info(1),"bound")&&flag(b.info(2),"bound")&&str(b.info(1),"ip")!=str(b.info(2),"ip"));
    EXPECT(b.probe(1,2));b.advance(5*SEC);
    EXPECT(num(b.probeStatus(),"received")==1);
    EXPECT(b.probe(1,3));b.advance(5*SEC);
    EXPECT(num(b.probeStatus(),"received")==1);
    EXPECT(find("ip","DHCP").isEmpty());
    EXPECT(!b.grade().contains(false));
    EXPECT(b.example(34));b.advance(95*SEC);
    auto hsrp=find("group","без резерва");
    EXPECT(num(hsrp,"id")==3&&str(hsrp,"protocol")=="hsrp"&&str(hsrp,"port").startsWith("Gi0/"));
    std::cout<<checks<<" diagnostics checks, "<<failures<<" failures\n";
    return failures?1:0;
}
