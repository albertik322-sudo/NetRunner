// Public editor operations, reloads and live evidence behind the port pane.
static void provider(){
    Bridge b(nullptr,true);
    EXPECT(b.openPreset("49-provider"));if(b.presetKey()!="49-provider")return;
    auto initial=b.snapshot();
    auto card=[&](int id,int i=0){return b.info(id)["ports"].toList().value(i).toMap();};
    auto route=[&](QString text){return str(b.info(2),"table").contains(text);};
    auto issue=[&](QString text){
        for(auto raw:b.diagnose())if(str(raw.toMap(),"title").contains(text))return true;
        return false;
    };
    auto action=[&](bool renew){return b.configure(2,{{"op","wanLease"},{"port","Gi0/1"},{"renew",renew}});};
    QString specific="198.51.100.0/24 192.0.2.9";
    QString list="0.0.0.0/0 192.0.2.1\n"+specific;
    EXPECT(flag(card(2,1),"dhcp")&&!flag(card(2,1),"bound"));
    EXPECT(str(b.dhcpInfo(4),"dhcpRoutes")==list);
    EXPECT(str(b.dhcpInfo(2,{{"mode","suggest"},{"port","Gi0/1"}}),"reason").contains("DHCP"));
    b.advance(2*SEC);
    EXPECT(!issue("нет IPv4")&&!issue("Нет ответа DHCP"));
    b.advance(40*SEC);
    auto active=card(2,1);
    EXPECT(flag(active,"bound")&&str(active,"ip")=="192.0.2.2"&&str(active,"gateway")=="192.0.2.1");
    EXPECT(str(active,"dhcpRoutes")==list&&num(active,"dhcpStage")==4);
    EXPECT(active["leaseExpiry"].toDouble()>=90&&str(active,"dhcpServer")=="192.0.2.1");
    EXPECT(route("198.51.100.0/24 [254/0]")&&route("0.0.0.0/0 [254/0]"));
    EXPECT(!b.dirty()&&b.snapshot()==initial);
    EXPECT(action(false));b.advance(SEC);
    EXPECT(!flag(card(2,1),"bound")&&str(card(2,1),"ip").isEmpty()&&!route("DHCP"));
    EXPECT(issue("освобождён")&&!b.dirty()&&b.snapshot()==initial);
    EXPECT(!b.configure(2,{{"op","wanLease"},{"renew",true},{"port","Gi0/0"}}));
    EXPECT(action(true));b.advance(8*SEC);
    EXPECT(flag(card(2,1),"bound")&&!issue("освобождён"));
    auto pool=[&](QString routes){
        return b.configure(4,{{"op","protocol"},{"kind","dhcp"},{"action","edit"},{"name","WAN"},
                             {"network","192.0.2.0"},{"prefix",24},{"gateway","192.0.2.1"},
                             {"dhcpRoutes",routes},{"minutes",1}});
    };
    for(auto invalid:{"10.47.0.0/24","10.47.0.0/33 192.0.2.1","0.0.0.0/0 10.49.0.1",
                      "203.0.113.1/24 192.0.2.1","224.0.0.0/8 192.0.2.1","0.0.0.0/0 192.0.2.255",
                      "0.0.0.0/0 192.0.2.1\n0.0.0.0/0 192.0.2.9"}){
        EXPECT(!pool(invalid));EXPECT(initial==b.snapshot()&&flag(card(2,1),"bound"));
    }
    EXPECT(pool("\n "+specific+"\n"));EXPECT(b.dirty()&&str(b.dhcpInfo(4),"dhcpRoutes")==specific);
    EXPECT(route("0.0.0.0/0 [254/0]")); // nothing changes until the next ACK
    EXPECT(action(true));b.advance(SEC);
    EXPECT(!route("0.0.0.0/0 [254/0]")&&route("198.51.100.0/24 [254/0]"));
    EXPECT(flag(card(2,1),"bound")&&str(card(2,1),"gateway").isEmpty());
    auto edited=b.snapshot();
    b.undo(false);EXPECT(b.snapshot()==initial);
    b.undo(true);EXPECT(b.snapshot()==edited);b.advance(42*SEC);
    EXPECT(str(card(2,1),"dhcpRoutes")==specific);
    QTemporaryDir tmp;EXPECT(tmp.isValid());
    QUrl url=QUrl::fromLocalFile(tmp.filePath("Аренда провайдера.ntt"));
    EXPECT(b.save(url));EXPECT(b.open(url));b.advance(42*SEC);
    EXPECT(str(card(2,1),"dhcpRoutes")==specific&&!b.dirty()&&b.snapshot()==edited);
    EXPECT(pool(""));EXPECT(action(true));b.advance(SEC);
    EXPECT(!route("198.51.100.0/24 [254/0]")&&route("0.0.0.0/0 [254/0]"));
    EXPECT(str(card(2,1),"gateway")=="192.0.2.1");
    EXPECT(b.configure(9,{{"op","line"},{"enabled",false}}));b.advance(SEC);
    EXPECT(!flag(card(2,1),"bound")&&!route("DHCP")&&!action(true));
    EXPECT(b.configure(9,{{"op","line"},{"enabled",true}}));b.advance(42*SEC);
    EXPECT(flag(card(2,1),"bound"));
    EXPECT(b.configure(2,{{"op","power"}}));b.advance(SEC);
    EXPECT(!flag(card(2,1),"bound")&&!route("DHCP"));
    EXPECT(b.configure(2,{{"op","power"}}));b.advance(42*SEC);
    EXPECT(flag(card(2,1),"bound")&&route("DHCP"));

    // Empty sheet. A server now leases an address to a firewall. PAT can
    // be configured before the address is known. A different LAN prefix
    // resolves an overlap without replacing the client's port or cable.
    EXPECT(b.example(-1));
    int edge=b.add("firewall",0,0),server=b.add("server",210,0),pc=b.add("pc",-210,0);
    EXPECT(edge>0&&server>0&&pc>0);
    EXPECT(b.configure(server,{{"op","host"},{"ip","192.0.2.1"},{"prefix",24}}));
    EXPECT(b.configure(pc,{{"op","host"},{"ip","10.53.0.2"},{"gateway","10.53.0.1"},{"prefix",24}}));
    EXPECT(b.connectPorts(edge,"Gi0/1",server,"eth0","auto")>0);
    EXPECT(b.connectPorts(edge,"Gi0/0",pc,"eth0","auto")>0);
    auto lan=[&](QString ip){return b.configure(edge,{{"op","port"},{"port","Gi0/0"},{"ip",ip},{"prefix",24},{"up",true},{"nat",1}});};
    auto wan=[&](int ad,QString helper=""){return b.configure(edge,{{"op","port"},{"port","Gi0/1"},{"dhcp",true},
             {"leaseDistance",ad},{"up",true},{"helper",helper},{"nat",2}});};
    EXPECT(lan("192.0.2.100"));auto partial=b.snapshot();
    EXPECT(!wan(0)&&!wan(255)&&!wan(30,"10.2.1.1")&&b.snapshot()==partial);
    EXPECT(wan(80));b.advance(8*SEC);
    EXPECT(issue("Нет ответа DHCP"));
    EXPECT(b.configure(edge,{{"op","protocol"},{"kind","nat"},{"mode","pat"},{"inside","Gi0/0"},{"outside","Gi0/1"}}));
    Map services{{"op","services"},{"dhcp",true},{"from","192.0.2.10"},{"to","192.0.2.99"},
        {"prefix",24},{"lease",20},{"gateway","192.0.2.1"},{"dhcpRoutes","192.168.10.0/24 192.0.2.200"}};
    EXPECT(b.configure(server,services));b.advance(10*SEC);
    EXPECT(!flag(card(edge,1),"bound")&&issue("применить аренду"));
    EXPECT(str(card(edge,1),"leaseIssue").contains("Gi0/0"));
    EXPECT(lan("10.53.0.1"));
    EXPECT(b.configure(edge,{{"op","wanLease"},{"port","Gi0/1"},{"renew",true}}));b.advance(8*SEC);
    EXPECT(str(card(edge,1),"ip")=="192.0.2.10"&&num(card(edge,1),"leaseDistance")==80);
    EXPECT(str(b.info(edge),"table").contains("192.168.10.0/24 [80/0]"));
    EXPECT(!issue("применить аренду"));
    auto valid=b.snapshot();
    services["dhcpRoutes"]="192.168.10.0/24 192.0.3.1";EXPECT(!b.configure(server,services)&&b.snapshot()==valid);
    EXPECT(b.load(valid));b.advance(9*SEC);
    EXPECT(str(card(edge,1),"ip")=="192.0.2.10"&&str(card(edge,1),"dhcpRoutes")=="192.168.10.0/24 192.0.2.200");
    auto nat=[&]{return b.info(edge)["nat"].toMap();};
    auto advice=nat()["advice"].toMap();
    EXPECT(str(advice,"network")=="10.53.0.0/24"&&str(advice,"previous")=="192.0.2.0/24");
    EXPECT(issue("PAT пропускает"));
    EXPECT(b.probe(pc,server));b.advance(7*SEC);
    EXPECT(!num(b.probeStatus(),"received")&&!num(nat(),"out"));
    auto fix=Map{{"op","protocol"},{"kind","nat"},{"mode","reassign"},{"guard",advice["guard"]},
                 {"inside","Gi0/0"},{"outside","Gi0/1"}};
    auto wrong=fix;wrong["guard"]="previous revision";
    EXPECT(!b.configure(edge,wrong)&&b.snapshot()==valid);
    EXPECT(b.configure(edge,fix));
    EXPECT(!issue("PAT пропускает")&&nat()["advice"].toMap().isEmpty()&&!b.configure(edge,fix));
    auto corrected=b.snapshot();
    auto config=str(corrected["devices"].toList().value(0).toMap(),"config");
    EXPECT(config.contains("access-list standard lan1")&&config.contains("access-list standard lan2"));
    EXPECT(config.contains("source list lan2 interface Gi0/1 overload"));
    EXPECT(b.probe(pc,server));b.advance(SEC);
    EXPECT(num(b.probeStatus(),"received")==1&&num(nat(),"out")>0&&num(nat(),"in")>0);
    b.undo(false);b.advance(8*SEC);
    EXPECT(issue("PAT пропускает")&&b.snapshot()==valid);
    b.undo(true);b.advance(8*SEC);
    EXPECT(!issue("PAT пропускает")&&b.snapshot()==corrected);
    EXPECT(b.probe(pc,server));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
    // A server-side list may legitimately exceed the small generic setting
    // limit. Preserve it across JSON, DHCP option fragmentation and reload.
    QStringList rows;
    for(int i=1;i<=64;++i)rows<<"198.51.100."+QString::number(i)+"/32 192.0.2.1";
    auto routes=rows.join('\n');
    EXPECT(routes.size()>1024);
    services["dhcpRoutes"]=routes;
    EXPECT(b.configure(server,services));
    auto longList=b.snapshot();
    services["dhcpRoutes"]=routes+"\n198.51.100.65/32 192.0.2.1";
    EXPECT(!b.configure(server,services)&&b.snapshot()==longList);
    EXPECT(b.load(longList));b.advance(8*SEC);
    EXPECT(str(card(edge,1),"dhcpRoutes")==routes&&b.snapshot()==longList);
    EXPECT(b.load(valid));b.advance(8*SEC);
    EXPECT(wan(20));EXPECT(str(b.info(edge),"table").contains("192.168.10.0/24 [20/0]"));
    EXPECT(b.configure(edge,{{"op","port"},{"port","Gi0/1"},{"up",true},{"dhcp",false},{"ip","192.0.2.35"},{"prefix",24},{"nat",2}}));
    b.advance(SEC);EXPECT(!flag(card(edge,1),"dhcp")&&str(card(edge,1),"ip")=="192.0.2.35");
    EXPECT(!str(b.info(edge),"table").contains("DHCP"));
}
