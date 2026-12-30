// Both solutions use the original two halls and the file already on Server5.
// Exercise the real DHCP, DNS, HTTP, NTP and TFTP exchanges in the grader.
auto pressPort=[&](int sw,QString name){
    for(const auto& item:b.info(sw)["ports"].toList()){
        auto p=item.toMap();
        if(str(p,"name")==name)return p;
    }
    return Map{};
};
auto press=[&](bool alternate){
    wire(6,7,"Gi0/2","Gi0/2");
    Map services{{"op","services"},{"http",true},{"page","Festival newsroom"},
                 {"dnsOn",true},{"ntp",true},{"tftp",true}};
    if(alternate){
        // Renumber both LANs. R8 leases locally. RIPv2 carries different
        // prefix lengths over the original transit subnet.
        port(8,0,"172.24.20.1",25);
        port(9,1,"172.24.30.193",26);
        host(5,"172.24.30.222",26,"172.24.30.193");
        for(int sw:{6,7}){
            cli(sw,"interface range Gi0/1 - 2\nchannel-group 6 mode active");
            // Plain STP could also pass the outage test if LACP was ignored.
            for(auto name:{"Gi0/1","Gi0/2"}){
                const auto p=pressPort(sw,name);
                EXPECT(p.value("group").toInt()==6&&str(p,"channelMode")=="active");
            }
        }
        for(int r:{8,9})cli(r,"router rip\nversion 2\nno auto-summary\nnetwork 10.0.0.0\nnetwork 172.24.0.0");
        cli(8,"ip dhcp excluded-address 172.24.20.2 172.24.20.30\nip dhcp pool PRESS\n"
              "network 172.24.20.0 255.255.255.128\ndefault-router 172.24.20.1\ndns-server 172.24.30.222");
        services["zone"]="A press.test 172.24.30.222";
    }else{
        // Routed DHCP across both routers. Ten addresses leave exactly
        // eight spare after both Wi-Fi clients complete their leases.
        for(int sw:{6,7})cli(sw,"spanning-tree mode rapid-pvst");
        cli(8,"ip route 10.32.2.0 255.255.255.0 10.32.3.2\ninterface Gi0/0\nip helper-address 10.32.2.50");
        cli(9,"ip route 10.32.1.0 255.255.255.0 10.32.3.1");
        services.insert({{"zone","A press.test 10.32.2.50"},{"dhcp",true},{"prefix",24},
                         {"from","10.32.1.40"},{"to","10.32.1.49"},{"gateway","10.32.1.1"},{"dns","10.32.2.50"}});
    }
    EXPECT(b.configure(5,services));
    for(int laptop:{1,2}){
        const int channel=alternate?(laptop==1?36:149):(laptop==1?1:11);
        const Map cell{{"op","radio"},{"enabled",true},{"ssid",laptop==1?"Festival-News":"Festival-Live"},
                       {"band",alternate?50:24},{"channel",channel},{"width",20},{"wifi6",alternate},
                       {"measured",true},{"powerDbm",15},{"secure",true},{"auth","wpa2"},{"key","festival-demo"}};
        EXPECT(b.configure(laptop+2,cell));
        EXPECT(b.configure(laptop,cell));
        EXPECT(b.configure(laptop,{{"op","host"},{"dhcp",true}}));
    }
};

auto breakPress=[&](int row){
    if(row==0){
        // A stronger signal just outside the first hall cannot meet its brief.
        b.moveItems({Map{{"id",1},{"x",85},{"y",-155}}});
    }else if(row==4){
        // Both cables have carrier but the backup cannot carry the guest LAN.
        for(int sw:{6,7}){
            cli(sw,"interface Gi0/2\nswitchport mode access\nswitchport access vlan 87");
            const auto p=pressPort(sw,"Gi0/2");
            EXPECT(flag(p,"used")&&!flag(p,"trunk")&&p.value("vlan").toInt()==87);
        }
    }else{
        auto services=b.info(5)["services"].toMap();
        services["op"]="services";
        if(row==1)services["to"]="10.32.1.48"; // Both leases still work, only seven spare.
        if(row==2)services["zone"]="A press.test 10.32.2.1"; // The gateway, not the site.
        if(row==3)services["ntp"]=false; // The file is still available.
        EXPECT(b.configure(5,services));
    }
};

// DHCP option 121 supersedes the legacy default. Both laptops can reach
// all newsroom services through R8 and R9 with only this specific route.
auto pressViaRoute=[&](){
    id=52;EXPECT(b.example(id));press(false);
    auto services=b.info(5)["services"].toMap();
    services["op"]="services";
    services["dhcpRoutes"]="10.32.2.0/24 10.32.1.1";
    EXPECT(b.configure(5,services));
    const auto result=b.grade();
    EXPECT(result.size()==5&&!result.contains(false));
};
