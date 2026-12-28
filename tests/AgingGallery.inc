    // Three examples start with work for a student. Complete them through
    // the same editable actions before starting the long uninterrupted run.
    void prepare(){
        if(name=="05-assistant"){
            QEventLoop wait;
            QObject::connect(&b,&Bridge::suggestionsChanged,&wait,[&](){if(!b.planning())wait.quit();});
            b.suggest({});
            if(b.planning()){
                QTimer::singleShot(15000,&wait,&QEventLoop::quit);
                wait.exec();
            }
            check(!b.planning()&&!b.plans()["options"].toList().empty()&&b.applyPlan(0),"wire and address all four hosts");
        }else if(name=="06-studio"){
            check(b.practiceId()==33&&b.grade().contains(false),"unsolved exercise in a saved file");
            check(b.connectPorts(1,"",3,"Fa0/5","auto",8)>0,"attach workstation");
            check(b.configure(2,{{"op","radio"},{"enabled",true},{"secure",true},{"ssid","Studio"},{"key","campus-lab"}}),"join AP");
            for(int id:{1,2})check(b.configure(id,{{"op","host"},{"ip",id==1?"10.7.0.91":"10.7.0.52"},
                {"gateway","10.7.0.1"},{"dns","10.7.1.10"},{"prefix",24}}),"address workstation");
            check(b.configure(6,{{"op","services"},{"dnsOn",true},{"zone","A portal.test 10.7.1.10"},
                {"http",true},{"page","Studio"}}),"enable the studio site");
        }else if(name=="09-incident"){
            tick(10);
            check(str(b.info(1),"ip").startsWith("10.99."),"initial lease from the closer server");
            check(b.configure(4,{{"op","protection"},{"mode","policy"},{"port","Fa0/2"},{"vlan",1},
                {"snooping",true},{"dhcpTrusted",true}}),"trust the correct uplink");
        }else return;
        check(b.load(b.snapshot())&&!b.dirty(),"resume from the changed configuration");
    }
    void delivered(bool ok,QString label){check(ok,label);deliveries+=ok;}
    void office(){
        auto service=[&](QString action,QString target="",QString value=""){
            check(b.configure(1,{{"op","station"},{"action",action},{"target",target},{"value",value}}),action);
        };
        auto info=[&](){return b.stationInfo(1);};
        // Observe independent SIP and camera traffic, then check an actual
        // response and a newly completed print job instead of a stale status.
        check(b.configure(3,{{"op","station"},{"action","call"},{"target","10.13.0.6"},{"seconds",2},{"buffer",60}}),"phone");
        service("watch","10.13.0.4");tick(2);
        auto video=info()["video"].toMap();
        delivered(flag(video,"active")&&num(video,"frames")>0&&num(video,"received")>0,"new camera frames");
        service("stop");tick(1);
        auto call=b.stationInfo(3)["call"].toMap();
        delivered(!flag(call,"active")&&num(call["quality"].toMap(),"played")==100,"100 RTP samples during video");
        service("measure","10.13.0.5");tick(1);
        delivered(str(info(),"response")=="22.0","temperature");
        auto text=QString("report %1").arg(int(b.seconds()));
        service("print","10.13.0.2",text);tick(4);
        auto job=b.stationInfo(2)["jobs"].toList().value(0).toMap();
        delivered(str(job,"body")==text&&num(job,"state")==9,"new print job delivered");
    }
    void terminal(bool secure){
        auto status=[&](){return b.applicationInfo(1)["terminal"].toMap();};
        b.execute(1,QString(secure?"ssh":"telnet")+" student@10.18.2.2\n2406");tick(1);
        if(secure&&flag(status(),"ask")){
            check(str(status(),"proof")==str(b.applicationInfo(2),"fingerprint"),"server fingerprint");
            b.execute(1,"yes");tick(1);
        }
        check(flag(status(),"ready")&&flag(status(),"secure")==secure,"remote terminal transport");
        b.clearOutput(1);
        b.execute(1,"ipconfig");tick(1);
        delivered(b.output(1).contains("10.18.2.2"),secure?"SSH output":"Telnet output");
        b.execute(1,"exit");tick(1);check(!flag(status(),"active"),"session closed");
    }
    void older(){
        if(name=="01-campus"){echo4(2,6);web(1,"lab.local");}
        else if(name=="02-coverage"){echo4(3,1);echo4(4,1);}
        else if(name=="05-assistant"){echo4(1,4);echo4(2,3);}
        else if(name=="06-studio"){
            echo4(1,2);web(1,"portal.test");web(2,"portal.test");
            auto grade=b.grade();
            check(!grade.isEmpty()&&!grade.contains(false),"saved exercise still solved");
        }else if(name=="08-sites"||name=="22-ipsec"||name=="25-natt"){
            web(1,str(b.info(2),"ip"));
            for(int id:{3,5}){
                auto profile=b.info(id)["tunnels"].toMap()["profiles"].toList().value(0).toMap();
                check(flag(profile,"ready"),"the tunnel carried fresh data");
            }
            echo4(2,1);
        }else if(name=="09-incident"){
            check(flag(b.info(1),"bound")&&str(b.info(1),"ip").startsWith("10.40."),"trusted DHCP server");
            check(!b.info(4)["protection"].toMap()["entries"].toList().empty(),"binding refreshed");
            echo4(1,2);
        }else if(name=="11-proxy"){web(1,"shelf.test");check(!b.events("VLESS",0).empty(),"proxied exchange");}
        else if(name=="12-home"){
            for(int id:{1,2}){
                check(flag(b.info(id),"bound"),"wired and wireless leases");
                web(id,"cinema.test");
            }
        }else if(name=="14-echo"||name=="26-air"){echo4(3,1);echo4(1,3);}
        else if(name=="15-office")office();
        else if(name=="16-screen"){
            web(1,"10.16.2.2");
            int blocked=num(b.firewallInfo(3),"blocked");
            check(b.probe(2,1),"test reverse path");tick(4);
            check(!num(b.probeStatus(),"received")&&num(b.firewallInfo(3),"blocked")>blocked,"zone rule denies reverse ping");
        }else if(name=="17-dualstack"){
            check(flag(nic(2),"leased"),"IPv6 lease");
            echo6(1,2);echo6(2,1);echo4(1,2);
        }else if(name=="18-access"){
            web(1,"https://portal.test");
            check(flag(b.webStatus(1),"verified"),"HTTPS site identity");
            terminal(true);terminal(false);
            check(b.configure(1,{{"op","apps"},{"action","list"},{"address","10.18.2.2"},
                    {"username","student"},{"pin","2406"}}),"request file list");
            tick(2);
            auto ftp=b.applicationInfo(1)["transfer"].toMap();
            delivered(flag(ftp,"success")&&ftp["names"].toStringList().contains("notes.txt"),"FTP directory");
        }else if(name=="19-watch"){
            check(b.configure(1,{{"op","snmp"},{"action","start"},{"address","10.19.0.2"},
                    {"index",2},{"interval",1},{"group","lab"}}),"begin SNMP poll");
            tick(2);
            check(b.configure(4,{{"op","station"},{"action","watch"},{"target","10.19.0.3"}}),"begin video");
            tick(2);
            auto sample=b.monitoringInfo(1)["latest"].toMap();
            delivered(flag(sample,"ok")&&sample["in"].toDouble()>100000,"traffic on the camera port");
            check(b.configure(4,{{"op","station"},{"action","stop"}}),"stop video");
            check(b.configure(1,{{"op","snmp"},{"action","stop"}}),"end SNMP poll");
        }else if(name=="20-labels"){
            check(num(b.providerInfo(4),"established")==2,"both LDP sessions");
            echo4(1,2);echo4(2,1);check(!b.events("MPLS",0).empty(),"label switching");
        }else if(name=="21-vrf"){
            for(int id:{1,3}){
                web(id,"10.2.0.8");
                check(b.webPage(id).contains(id==1?"Luna":"Atlas")&&!b.webPage(id).contains(id==1?"Atlas":"Luna"),"VRF isolation");
            }
        }else if(name=="23-reflector"||name=="24-areas"){
            web(1,"10.62.0.10");echo4(2,1);
            if(name=="23-reflector"){
                auto path=b.info(3)["bgp"].toMap()["paths"].toList().value(0).toMap();
                check(str(path,"clusters")=="10.0.0.40"&&str(path,"tags")=="65023:62","reflected route");
            }else check(b.routingInfo(4,"ospf",true)["neighbors"].toList().size()==2,"both areas");
        }else if(name=="27-campus"){
            QSet<QString> active;
            for(auto raw:b.devices()){
                auto d=raw.toMap();auto type=str(d,"type");
                if(type!="pc"&&type!="laptop")continue;
                auto port=b.info(num(d,"id"));
                if(flag(port,"bound"))active.insert(str(port,"ip"));
            }
            check(active.size()==48&&!active.contains(""),"all 48 DHCP clients across the campus");
            web(37,"https://learn.campus.test");web(44,"https://news.test");
            check(str(b.webStatus(44),"family")=="IPv4","guest IPv4 via firewall");
            web(128,"https://news.test");
            check(str(b.webStatus(128),"target")=="2001:db8:51:100::80","IPv6 external route");
            echo4(26,123);
        }else {echo4(1,2);echo4(2,1);}
    }
