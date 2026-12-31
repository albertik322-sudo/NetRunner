    // Compiled into the QA executable only. This fragment runs in the
    // window's own scope so that captures exercise the actual controls.
    readonly property QtObject feedbackStats:uiAudio
    function sceneItem(root, key){
        if(!root)return null
        if(root.objectName===key)return root
        for(let child of root.children){
            const item=sceneItem(child,key)
            if(item)return item
        }
        return null
    }
    function arrangeScene(name){
        const pages={ospfNssa:0,ospfLive:0,ospfDB:3,ospfPolicy:4,ospfRoutes:2,ospfPort:1,ospfDark:3,dual:2,branch:2,eiShares:0}
        if(pages[name]!==undefined){
            const item=sceneItem(inspector,"interiorPane")
            if(!item)return
            item.page=pages[name]
            if(item.ospf){
                item.tuning=name==="ospfPort"
                const selectPort=sceneItem(item,"igpPort")
                if(selectPort)selectPort.currentIndex=Math.max(0,item.ports.findIndex(p=>p.enabled&&!p.passive))
                item.fill()
            }
            item.poll()
        }else if(name==="ospf6Stub"||name==="ospf6StubDark"){
            Qt.callLater(()=>sceneItem(inspector,"o6Areas")?.clicked())
        }else if(name==="bgpClassic"||name==="bgpClassicDark"){
            Qt.callLater(()=>{
                const toggle=sceneItem(inspector,"bgpClassic")
                if(toggle)revealGoal(toggle)
            })
        }else if(name==="bgpPaths"){
            const item=sceneItem(inspector,"bgpPane")
            if(item)item.page=2
        }else if(name==="guardLog"||name==="guardLab"){
            const item=sceneItem(inspector,"protectionPane")
            if(item){item.page=name==="guardLog"?3:1;if(item.page===1)item.test()}
        }else if(["poolEdit","poolExclude","leaseList"].includes(name)){
            const item=sceneItem(inspector,"dhcpPane")
            if(item){if(name==="poolEdit")item.manual(true);else item.open(name==="leaseList"?1:2)}
        }else if(["aclRule","aclTest","aclPort"].includes(name)){
            const item=sceneItem(inspector,"accessPane")
            if(item){if(name==="aclRule")item.edit(item.lines[0]);else item.open(name==="aclTest"?2:1)}
        }
    }
    Timer {
        id:sampleDefinition
        interval:310
        function lookup(item){
            if(!item||!item.visible)return null
            if(item.objectName==="term-gateway")return item
            for(let child of item.children){
                let found=lookup(child)
                if(found)return found
            }
            return null
        }
        onTriggered:{const target=lookup(inspector);if(target)termHelp.ask(target)}
    }
    Timer {
        id:panelCommands;interval:340
        function reveal(item){
            if(!item||!item.visible)return false
            if(item.objectName==="terminalHelp"){item.clicked();return true}
            for(let c of item.children)if(reveal(c))return true
            return false
        }
        onTriggered:reveal(inspector)
    }
    function review(name) {
        if(persistentSettings)return
        Qt.callLater(()=>arrangeScene(name))
        knowledge.reset();closeModal();finder.close();shortHelp.preview=false;shortHelp.leave(null);fullPanel=false;toast="";Theme.dark=name==="dark";showComparison=name==="compare";sim.example(0)
        if(name==="main"||name==="dark"||name==="live")startDemo()
        if(name==="big")sim.benchmarkNetwork(1200)
        if(name==="probe"){sendProbe(2,7,false)}
        if(name==="compare"){
            testPing()
            for(let k=0;k<23;k++)sim.step()
            for(let e of sim.events("ICMP",0)){
                let prev=sim.hop(e.serial).parent
                if(prev&&sim.compareFrames(prev,e.serial).reason?.includes("TTL")){showPacket(e.serial);break}
            }
        }
        if(name==="pc"||name==="ports"||name==="services"||name==="switch")
            select(name==="pc"?1:name==="ports"?4:name==="switch"?3:6,name==="services"?"services":"config")
        if(name==="cli"){select(4,"cli");sim.execute(4,"enable\nshow ip route")}
        if(name==="hint"||name==="idlehint"){
            sim.play(false,1)
            Qt.callLater(()=>{let p=stage.pos(3);sceneItem(stage,"portTip")?.pointTo(3,name==="hint"?"Fa0/1":"Fa0/8",Qt.point(stage.panX+p.x*stage.zoom,stage.panY+p.y*stage.zoom),"review")})
        }
        if(name==="campus"){sim.example(23);pane="lab";checkLab()}
        if(name==="course"){sim.example(14);pane="lab";stage.showCoverage=true;checkLab();stage.fit()}
        if(/^class4[5-9]$|^class50$|^classEcho$/.test(name)){
            sim.example(name==="classEcho"?46:Number(name.slice(5)))
            pane="lab";stage.showCoverage=true;checkLab();stage.fit()
            if(name==="classEcho")Qt.callLater(()=>sceneItem(win.contentItem,"lessonEcho")?.clicked())
        }
        if(name==="bundle"){sim.example(17);pane="lab"}
        if(name==="lab"||name==="terms"){sim.example(5);pane="lab";if(name==="terms")sampleDefinition.start()}
        if(name==="glossary")openDictionary("адрес")
        if(name.startsWith("topic")){
            Theme.dark=name.endsWith("Dark")
            let key=name.includes("-")?name.split("-")[1]:name.includes("Network")?"network":name.includes("Bgp")?"bgp":name.includes("IPsec")?"ipsec":"arp"
            knowledge.present("",key)
            if(name.includes("Task")||name.includes("Pass")||name.includes("Miss")){
                knowledge.shelf.startPractice()
                if(name.includes("Pass"))knowledge.shelf.choose(knowledge.shelf.exercise.right)
                if(name.includes("Miss"))knowledge.shelf.choose((knowledge.shelf.exercise.right+1)%3)
            }
        }
        if(name==="progress"||name==="finished"){
            sim.example(1);sim.connectPorts(1,"",2,"","auto",5);checkLab()
            sim.example(2);sim.configure(1,{op:"host",ip:"192.168.1.150",prefix:24});checkLab()
            sim.example(0);openModal("library")
            if(name==="finished")Qt.callLater(()=>{if(dialog.practice)dialog.practice.archive=true})
        }
        if(name==="fullscreen"){startDemo();toggleFullscreen()}
        if(name==="maximized"){startDemo();showMaximized()}
        if(name==="eiShares"){
            loadPreset("41-shares")
            protocolPage="eigrp"
            select(3,"protocols")
            stage.fit();return
        }
        if(name==="branch"||name==="branchCase"){
            if(name==="branch")loadPreset("13-dual")
            else sim.example(43)
            if(name==="branch"){protocolPage="eigrp";select(3,"protocols")}
            else{pane="lab";checkLab()}
            stage.fit();return
        }
        if(name==="welcome"||name==="entrydark"){Theme.dark=name==="entrydark";sim.example(0);startDemo();openModal("welcome")}
        if(name==="commands"){sim.example(0);select(1,"cli");panelCommands.start()}
        if(name==="terminal"||name==="terminalpc"||name==="terminalhelp"){
            sim.example(0);select(name==="terminalpc"?1:4,"cli")
            if(name!=="terminalpc"){widePanel=true;sim.execute(4,"en\nshow ip interface brief\nshow ip route");if(name==="terminalhelp")sim.execute(4,"?")}
        }
        if(name==="planner"||name==="planApplied"){
            sim.example(-1)
            sim.add("pc",0,0);sim.add("laptop",470,0);sim.add("pc",0,320);sim.add("server",470,320)
            stage.fit();openPlanner()
            if(name==="planApplied")applySample.start()
        }
        if(name==="addresses"){sim.example(5);openPlanner()}
        if(name==="outage"||name==="reserve"||name==="fault"){
            sim.example(16)
            for(let i of [3,4,5])sim.execute(i,"en\nconf t\nspanning-tree mode rapid-pvst\nspanning-tree priority "+(i===5?4096:32768)+"\nend")
            let line=sim.links.find(l=>l.a===3&&l.b===5)
            select(line.id)
            if(name==="fault")sim.configure(line.id,{op:"line",enabled:false})
            else{startExperiment();sim.experiment(line.id,1,2,45)}
        }
        if(name==="newbie"||name==="quiz"||name==="learn"){
            sim.example(1)
            if(name==="quiz"){sim.connectPorts(1,"",2,"","auto",5);checkLab(false);tutor.answer=1}
            if(name==="learn"){sim.connectPorts(1,"",2,"","auto",5);tutor.visit(1);tutor.act()}
        }
        if(name==="nat"||name==="pat"){
            sim.example(12)
            if(name==="pat"){
                sim.configure(3,{op:"protocol",kind:"nat",mode:"pat",inside:"Gi0/0",outside:"Gi0/1"})
                sim.probe(1,2)
            }
            select(3,"protocols")
            stage.fit()
        }
        if(name==="toolhint"){
            let source=top.findButton
            shortHelp.ask(source,source.help)
            shortHelp.preview=true
        }
        if(name==="finder"){finder.start()}
        if(name==="full"){fullPanel=true}
        if(name==="cards"||name==="casework"){
            sim.example(0)
            sim.configure(6,{op:"power"})
            sim.configure(6,{op:"module"})
            sim.configure(6,{op:"power"})
            sim.configure(6,{op:"host",port:"eth1",ip:"10.10.0.4",prefix:24})
            select(6,name==="cards"?"config":"physical","eth1")
            stage.fit()
        }
        if(["guards","guardLab","guardLog"].includes(name)){
            sim.example(40)
            sim.configure(4,{op:"protection",mode:"policy",vlan:1,port:"Fa0/2",snooping:true,dhcpTrusted:true,arpTrusted:true})
            sim.configure(4,{op:"protection",mode:"policy",vlan:1,port:"Fa0/1",dai:true,source:true,bpdu:true,rate:16})
            select(4,"protection","Fa0/1");sim.play(true,1);stage.fit();return
        }
        if(["natOffice","natOfficeDark","natForm","natPublic"].includes(name)){
            sim.openPreset("25-natt")
            let peer=name==="natPublic"?5:3
            gotoIssue({id:peer,section:"protocols",protocol:"tunnel",pointer:{id:peer,section:"protocols",part:name==="natForm"?"ike-form":"ike-detail"}})
            stage.fit();sim.play(true,1)
            if(name==="natOfficeDark")Theme.dark=true
            if(name!=="natForm")sim.probe(1,2)
            return
        }
        if(["ipsec","ikeForm","ikeReady","ikeDrop","ikeDark"].includes(name)){
            sim.openPreset("22-ipsec")
            gotoIssue({id:3,section:"protocols",protocol:"tunnel",pointer:{id:3,section:"protocols",part:name==="ikeForm"?"ike-form":name==="ipsec"?"":"ike-detail"}})
            stage.fit();sim.play(true,1)
            if(name==="ikeDark")Theme.dark=true
            if(name==="ikeDrop")sim.execute(5,"enable\nconf t\nno tunnel 1\nend")
            if(name!=="ikeForm"&&name!=="ipsec")sim.probe(1,2)
            return
        }
        if(["vpn","vpnForm","vpnBroken","awg"].includes(name)){
            sim.example(name==="vpnBroken"?39:38)
            if(name==="vpn"||name==="awg"){
                let c=sim.tunnelSuggestion(3,5)
                let variant=name==="awg"?"awg2":"wireguard"
                sim.configure(3,Object.assign({},c,{op:"protocol",kind:"tunnel",protocol:variant,id:1,mirror:true,peerId:5}))
                sim.play(true,1);sim.probe(1,2)
            }
            select(3,"protocols");stage.fit();return
        }
        if(["dhcp","pool","poolEdit","poolExclude","leaseList","leaseClient"].includes(name)){
            sim.example(44)
            if(name!=="dhcp"){
                let suggestion=sim.dhcpInfo(5,{mode:"suggest",port:"Gi0/0"})
                sim.configure(5,{op:"protocol",kind:"dhcp",action:"auto",port:"Gi0/0",guard:suggestion.guard})
                for(let id of [1,2])sim.execute(id,"ipconfig /renew")
                sim.play(true,1)
            }
            if(name==="leaseClient")select(1,"config")
            else{protocolPage="dhcp";select(5,"protocols")}
            stage.fit();return
        }
        if(["acl","aclTest","aclPort","aclCreate","aclRule","aclShadow"].includes(name)){
            sim.example(20)
            if(name!=="aclCreate"){
                let v={op:"protocol",kind:"acl",name:"OFFICE"}
                sim.configure(3,Object.assign({},v,{action:"create",extended:true,echo:true,source:"10.20.0.10",destination:"10.30.0.10"}))
                sim.configure(3,Object.assign({},v,{action:"bind",port:"Gi0/0",direction:"in"}))
                if(name==="aclShadow")sim.configure(3,Object.assign({},v,{action:"move",sequence:20,before:"permit ip any any",step:-1}))
                sim.probe(1,2);sim.browse(1,"10.30.0.10")
            }
            protocolPage="acl";select(3,"protocols");stage.fit();return
        }
        if(["workshop","workshopDark","workshopOff","workshopLarge","workshopRadio"].includes(name)){
            Theme.dark=name==="workshopDark"
            sim.example(-1)
            let units=["pc","server","laptop","ap","switch","router","firewall","iot","printer","phone","camera"]
            let cols=4
            if(name==="workshopLarge"){units=["printer","phone","camera","iot"];cols=2}
            for(let i=0;i<units.length;++i){
                let row=Math.floor(i/cols),shift=units.length>8&&row===2?0.5:0
                let id=sim.add(units[i],(i%cols+shift)*159,row*141)
                if(name==="workshopOff")sim.configure(id,{op:"power",on:false})
                if(units[i]==="iot")sim.configure(id,{op:"station",action:"settings",temperature:234,enabled:true,lamp:true})
            }
            clearPick();stage.fit()
            if(name==="workshopLarge")stage.scaleAt(2.1,stage.width/2,stage.height/2)
            return
        }
        if(name==="dnsZone"||name==="dnsRoots"){
            sim.openPreset("39-zones");stage.fit();sim.play(false,1)
            trySample(["","","services",name==="dnsRoots"?2:4,"dns"])
            return
        }
        if(name==="mp6Path"||name==="mp6Peer"){
            sim.openPreset("38-mp6");stage.fit();sim.play(true,5)
            if(name==="mp6Path")trySample(sample.steps[1])
            else{protocolPage="bgp";select(4,"protocols")}
            return
        }
        if(name==="ospfNssa"){
            sim.openPreset("37-nssa");sim.play(true,5)
            protocolPage="ospf";select(4,"protocols");stage.fit();return
        }
        if(["ospfLive","ospfDB","ospfPolicy","ospfRoutes","ospfPort","ospfDark"].includes(name)){
            if(name==="ospfDark")Theme.dark=true
            sim.example(11)
            for(let i of [3,4])for(let port of ["Gi0/0","Gi0/1"])
                sim.configure(i,{op:"protocol",kind:"ospf",action:"port",port:port,passive:i===3?port==="Gi0/0":port==="Gi0/1",process:i,area:0,rid:i===3?"1.1.1.1":"2.2.2.2",hello:2,dead:8})
            sim.play(true,5)
            protocolPage="ospf";select(3,"protocols");stage.fit();return
        }
        if(["ospf","rip","eigrp","dual"].includes(name)){
            let kind=name==="dual"?"eigrp":name
            sim.example(kind==="rip"?10:11)
            if(kind!=="ospf") {
                for(let i of [3,4])for(let port of ["Gi0/0","Gi0/1"])
                    sim.configure(i,{op:"protocol",kind:kind,action:"port",port:port,passive:i===3?port==="Gi0/0":port==="Gi0/1",process:120})
                sim.play(true,5)
            }
            protocolPage=kind;select(3,"protocols");stage.fit()
            return
        }
        if(["reflect","reflectPath","reflectList","areaMap","areaDB"].includes(name)){
            let ospf=name.startsWith("area")
            sim.openPreset(ospf?"24-areas":"23-reflector")
            stage.fit();sim.play(true,12)
            if(name==="areaDB"||name==="reflectPath"||name==="reflectList")trySample(sample.steps[name==="reflectList"?3:1])
            return
        }
        if(name==="bgpClassic"||name==="bgpClassicDark"){
            Theme.dark=name==="bgpClassicDark"
            sim.openPreset("07-cities")
            sim.configure(3,{op:"protocol",kind:"bgp",mode:"neighbor",asn:"64550",address:"192.0.2.2",classic:true})
            gotoIssue({id:3,section:"protocols",protocol:"bgp",pointer:{id:3,section:"protocols",part:"peer",extra:"192.0.2.2"}})
            stage.fit();sim.play(true,5)
            return
        }
        if(["bgp","bgpForm","bgpPaths","bgpFilter","bgpPolicy","bgpLive"].includes(name)){
            sim.example(37)
            if(name!=="bgpForm"){
                sim.configure(3,{op:"protocol",kind:"bgp",mode:"process",asn:"65001"})
                sim.configure(3,{op:"protocol",kind:"bgp",mode:"neighbor",asn:"64550",address:"192.0.2.2"})
                sim.configure(3,{op:"protocol",kind:"bgp",mode:"network",ip:"10.37.1.0",prefix:24})
                sim.play(true,5)
            }
            if(name==="bgpFilter"||name==="bgpPolicy"||name==="bgpLive"){
                sim.configure(3,{op:"protocol",kind:"bgp",mode:"prefix-list",name:"LAN",body:"permit 10.37.2.0/24"})
                sim.configure(3,{op:"protocol",kind:"bgp",mode:"neighbor",asn:"64550",address:"192.0.2.2",maximum:25,inList:"LAN",tag:"65001:10"})
                gotoIssue({id:3,section:"protocols",protocol:"bgp",pointer:{id:3,section:"protocols",part:name==="bgpFilter"?"filters":name==="bgpLive"?"sessions":"peer",extra:"192.0.2.2"}})
            }else select(3,"protocols")
            stage.fit()
            return
        }
        if(name==="gateway"||name==="standby"){
            sim.example(34)
            if(name==="standby"){
                for(let i of [0,1])sim.configure(4,{op:"protocol",kind:"hsrp",group:7,port:"Gi0/"+i,vip:"10.16."+i+".1"})
                sim.play(true,100)
                select(4,"protocols")
            }
            stage.fit()
        }
        if(name==="finalExam"){sim.example(33);stage.fit()}
        if(name==="walk"||name==="walkFar"||name==="walkCache"){
            sim.example(26);openModal("arp")
            Qt.callLater(()=>{if(dialog.walker){dialog.walker.mode(name==="walkFar");dialog.walker.go(name==="walk"?0:name==="walkFar"?2:4)}})
        }
        if(["stpForm","groupForm","vlanForm","taggedForm","guardHint","hintDNS","hintPing","hintCmd"].includes(name)){
            let lesson=({"stpForm":16,"groupForm":17,"vlanForm":18,"taggedForm":21,"guardHint":40,"hintDNS":7,"hintPing":1,"hintCmd":19})[name]
            sim.example(lesson)
            if(name==="hintDNS"||name==="hintPing"){tutor.tip=name==="hintDNS"?0:1;tutor.rememberGoal=tutor.tip;sim.revealHint(tutor.tip);Qt.callLater(()=>{if(inspector)inspector.showGoal(tutor.tip)})}
            else if(name==="vlanForm")select(4,"switching")
            else if(name==="hintCmd")tutor.point({id:1,command:"ntp 10.3.0.20",section:"cli"},"Проверьте команду и нажмите Enter.")
            else {if(name==="taggedForm"||name==="guardHint")tutor.visit(1);tutor.act()}
        }
        if(/^unit[0-9]+_[0-9]+[a-z]*$/.test(name)){
            let which=/^unit([0-9]+)_([0-9]+)([a-z]*)$/.exec(name)
            let id=Number(which[1]),step=Number(which[2])-1,mode=which[3]
            sim.example(id);stage.fit();tutor.visit(step)
            if(mode==="help")tutor.reason=true
            if(mode==="act"||mode==="fill"||mode==="compare")tutor.act()
            if(mode==="compare")Qt.callLater(()=>{if(dialog.subnetLab)dialog.subnetLab.chosen=id===30?27:24})
            if(mode==="story"||mode==="last"||mode==="mid"){
                if(id===6)sim.configure(1,{op:"host",dhcp:true})
                else{
                    if(id===8)sim.configure(2,Object.assign({},sim.info(2).services,{op:"services",http:true}))
                }
                sim.lessonExchange(true)
                tutor.act()
                Qt.callLater(()=>{let view=dialog.exchangeStudy;if(view&&view.ready)view.select(mode==="last"?view.frames.length-1:mode==="mid"?Math.floor(view.frames.length/2):0)})
            }
            if(mode==="fail")checkLab()
        }
        if(["arpStart","letter0","letter1","letter2","letter3","letter4","letter5","letter6","letter7","letterNight","letterDetail","arpManual"].includes(name)){
            sim.example(26);stage.fit()
            if(name==="arpManual"){tutor.arpManual=true;tutor.visit(1);sim.probe(1,2)}
            else if(name!=="arpStart"){
                if(name==="letterNight")Theme.dark=true
                openModal("letter")
                let phase=name==="letterNight"?7:name==="letterDetail"?3:Number(name.slice(-1))
                Qt.callLater(()=>{if(dialog.story){dialog.story.startAt(phase);if(name==="letterDetail")dialog.story.openDetails()}})
            }
        }
        if(name==="studyPing"){sim.example(26);tutor.arpManual=true;sim.probe(1,2);tutor.visit(1)}
        if(name==="labdone"||name==="success"||name==="successDark"){
            Theme.dark=name==="successDark"
            sim.example(1);sim.connectPorts(1,"",2,"","auto",5);checkLab(name!=="labdone")
        }
        if(name==="firstStar"||name==="secondStar"){
            sim.example(2);stage.fit();sim.configure(1,{op:"host",ip:"192.168.1.12",prefix:24})
            if(name==="secondStar")sim.configure(2,{op:"host",ip:"192.168.1.19",prefix:24})
            tutor.visit(name==="firstStar"?1:2)
        }
        if(name==="diagnosis"){sim.example(5);diagnose()}
        if(["directIssue","issueDNS","issueGateway"].includes(name)){
            if(name==="directIssue"){sim.example(5);diagnose();gotoIssue(problems.find(m=>m.id===3)||problems[0])}
            else {
                if(name==="issueGateway")sim.configure(1,{op:"host",ip:"192.168.10.11",prefix:24,gateway:"192.168.10.222",dns:"192.168.20.10"})
                else sim.configure(6,Object.assign({},sim.info(6).services,{op:"services",dnsOn:false}))
                diagnose()
                let issue=problems.find(m=>m.part===(name==="issueDNS"?"dns":"gateway"))
                if(issue)gotoIssue(issue)
            }
        }
        if(name==="simulation"||name==="packet"){
            testPing();toast=""
            for(let i=0;i<8;i++)sim.step()
            sim.play(name!=="packet",1)
            if(name==="packet")showPacket(sim.events("ICMP",0)[0].serial)
        }
        if(name==="cable"){sim.example(1);tool="cable";clickNode(1,0)}
        if(name==="empty")sim.example(-1)
        if(name==="v6Acl"){
            sim.openPreset("35-filter6");stage.fit()
            trySample(["","","acl6",3,"rules","Gi0/1"])
            sim.play(false,1)
        }
        if(["pdWan","pdProvider","pdLan"].includes(name)){
            sim.openPreset("40-prefix");stage.fit();sim.play(false,1)
            trySample(["","","ipv6",name==="pdProvider"?4:3,"address",name==="pdWan"?"Gi0/2":"Gi0/0"])
            return
        }
        if(name==="v6Relay"||name==="v6Service"){
            sim.openPreset("34-relay6");stage.fit()
            trySample(["","","ipv6",name==="v6Relay"?3:5,name==="v6Relay"?"address":"status",name==="v6Relay"?"Gi0/0":"eth0"])
            sim.play(true,5)
        }
        if(name==="v6Reserve"){
            sim.openPreset("31-ospf6");stage.fit()
            trySample(sample.steps[8]);return
        }
        if(name==="ospf6Stub"||name==="ospf6StubDark"){
            Theme.dark=name==="ospf6StubDark"
            sim.openPreset("31-ospf6");stage.fit()
            for(let uid of [3,4])sim.configure(uid,{op:"ipv6",action:"ospf",scope:"process",stubs:{"10":uid===4?17:1}})
            trySample(["","","ospf6",4,"ports"])
            sim.play(true,5)
        }
        if(name==="ospf6"){
            sim.openPreset("31-ospf6");stage.fit()
            trySample(["","","ospf6",4,"neighbors"])
            sim.play(true,5)
        }
        if(name==="vpnv4"){
            sim.openPreset("30-vpnv4");stage.fit()
            trySample(["","","mpls",5,"vpnv4"])
            sim.play(true,5)
        }
        if(["vrf","vrfRoutes","mpls","mplsRule","mplsPush","ldp","ldpIds","ldpDark","lfib"].includes(name)){
            let dist=["ldp","ldpIds","ldpDark","lfib"].includes(name)
            if(name==="ldpDark")Theme.dark=true
            sim.openPreset(dist?"20-labels":"21-vrf");stage.fit()
            trySample(["","","mpls",dist?4:name==="mpls"?8:5,({vrf:"vrf",vrfRoutes:"routes",mpls:"labels",mplsRule:"binding",mplsPush:"route",ldp:"ldp",ldpIds:"id",ldpDark:"ldp",lfib:"labels"})[name]])
            sim.play(true,5)
        }
        if(["snmp","svi","oid","trap","trafficChart","chartDark"].includes(name)){
            sim.openPreset("19-watch");stage.fit()
            let which=name==="svi"?"agent":name==="oid"?"query":name==="trap"?"events":"poll"
            trySample(["","","snmp",name==="svi"?2:1,which,"10.19.0.2 2"])
            if(name==="trafficChart"||name==="chartDark"){
                if(name==="chartDark")Theme.dark=true
                sim.configure(1,{op:"snmp",action:"start",group:"lab",address:"10.19.0.2",index:2,interval:1})
                sim.configure(4,{op:"station",action:"watch",target:"10.19.0.3"})
            }
            sim.play(true,10)
        }
        if(["ssl","sslFail","sslServer","sshServer","telnet","sshOpen","sshAuth","sshClient","ftpServer","ftpClient","ftpList"].includes(name)){
            sim.openPreset("18-access");stage.fit();sim.play(true,1)
            if(name.endsWith("Server"))trySample(["","","services",2,name==="sslServer"?"https":name==="sshServer"?"access":"ftp"])
            else if(name==="ssl"||name==="sslFail")trySample(["","","web",1,name==="ssl"?"https://portal.test":"https://archive.test"])
            else if(name==="sshAuth"||name==="sshOpen"||name==="telnet"){
                select(1,"cli")
                sim.execute(1,(name==="telnet"?"telnet":"ssh")+" student@10.18.2.2"+(name==="sshAuth"?"":"\n2406"))
            }else{
                let ftp=name.startsWith("ftp")
                trySample(["","","tools",1,ftp?"ftp":"remote","10.18.2.2"])
                if(name==="ftpList")sim.execute(1,"ftp 10.18.2.2 list\n2406")
            }
        }
        if(["v6","v6Router","v6Host","v6Routes","v6Lease","v6Ndp","v6Ping"].includes(name)){
            sim.openPreset("17-dualstack");stage.fit()
            let host=name==="v6Router"?3:name==="v6Lease"?2:1
            let part=({v6:"address",v6Router:"address",v6Host:"status",v6Lease:"status",v6Ndp:"neighbors",v6Routes:"routes",v6Ping:"ping"})[name]
            trySample(["","","ipv6",host,part,host===3?"Gi0/1":"eth0"])
            sim.play(true,10)
        }
        if(["fw","fwLog","fwRules","fwTest","fwAdd","fwSessions"].includes(name)){
            sim.openPreset("16-screen");stage.fit()
            sim.browse(1,"10.16.2.2")
            if(name==="fwLog")sim.probe(2,1,"")
            trySample(["","","firewall",3,({fwLog:"log",fwRules:"rules",fwTest:"test",fwAdd:"edit",fwSessions:"sessions"})[name]||"zones"])
        }
        if(["desk","call","picture","print","sensor","printer","phone","camera","iot","officeDark","deskCompact"].includes(name)){
            sim.example(-1)
            let units=[["pc",-320,-80],["printer",-75,-200],["phone",215,-150],["camera",325,40],["iot",25,190],["phone",-265,125],["switch",0,0]]
            for(let u of units)sim.add(u[0],u[1],u[2])
            for(let i=1;i<7;i++){
                sim.configure(i,{op:"host",ip:"10.13.0."+i,prefix:24});sim.connectPorts(i,"",7,"","auto",7)
            }
            sim.configure(0,{op:"title",title:"Оборудование офиса"})
            Theme.dark=name==="officeDark";stage.fit()
            let partner=({picture:4,print:2,call:6,sensor:5,printer:2,phone:6,camera:4,iot:5})[name]||0
            let client=name==="call"||name==="phone"?3:1
            if(partner&&Theme.peripherals.includes(name))select(partner,"equipment")
            else if(partner)trySample(["","","equipment",client,partner])
            else select(1,"config")
            if(partner){
                let a=({picture:"watch",call:"call",print:"print",sensor:"measure",printer:"print",phone:"call",camera:"watch",iot:"lamp"})[name]
                sim.configure(client,{op:"station",action:a,target:"10.13.0."+partner,value:a==="print"?"Проверка печати из учебной сети":a==="lamp"?"1":""})
            }
        }
        if(["utility","ntpTool","httpService","dhcpService","dnsForm","utilityResult"].includes(name)){
            let which=({httpService:"http",dhcpService:"dhcp",dnsForm:"dns"})[name]
            if(which)tutor.point({id:6,section:"services",part:which},"")
            else tutor.point({id:1,section:"tools",part:name==="ntpTool"?"ntp":"trace",extra:"192.168.20.10"},"")
        }
        const inspectRadio=["roomEcho","roomEchoDark","roomChannel","roomChannelDark","roomFresnel","roomFresnelDark"].includes(name)
        if(inspectRadio||["roomDemo","roomDemoDark","roomSection","roomSingle","roomPlan","roomFlat","roomRays","roomCeiling","roomOptions","roomPaths","roomClose","roomReverse","roomPulse","roomReflect","roomRise","roomPair"].includes(name)){
            // Exercise the same editable project that ships in the gallery.
            if(!sim.openPreset("51-room"))return
            Theme.dark=name.endsWith("Dark")
            clearPick();collapsed=true
            stage.showCoverage=true;stage.relief=name!=="roomPlan"&&name!=="roomFlat"
            stage.fit()
            if(name==="roomPlan"&&!stage.planMode)stage.togglePlan()
            if(stage.relief)Qt.callLater(()=>{
                const panel=sceneItem(stage,"waveSurface")
                if(!panel)return
                if(name==="roomSection"){panel.section=true;panel.heightM=1.1}
                if(name==="roomSingle"){panel.selected=2;panel.yaw=-34;panel.pitch=32}
                if(name==="roomReverse"){panel.yaw=144;panel.pitch=28;panel.solid=true}
                if(inspectRadio||["roomRays","roomCeiling","roomPaths","roomClose"].includes(name)){
                    panel.selected=1
                    panel.position(Qt.point(64,-24),"")
                    panel.yaw=-19;panel.pitch=34
                    if(name==="roomCeiling"){panel.horizontalEchoes=true;panel.heightM=2.2}
                    if(name==="roomPaths")sceneItem(panel,"surfacePaths").clicked()
                    if(inspectRadio){
                        panel.horizontalEchoes=true
                        panel.heightM=1.9
                        sceneItem(panel,"surfacePaths").clicked()
                        Qt.callLater(()=>{
                            const root=win.popupLayer
                            if(name.startsWith("roomEcho")){
                                sceneItem(root,"pickPath3").clicked()
                                sceneItem(root,"viaStop0").clicked()
                            }else sceneItem(root,name.startsWith("roomChannel")?"routePage1":"routePage2").clicked()
                        })
                    }
                    if(name==="roomClose")panel.detail()
                }
                if(name==="roomOptions")sceneItem(panel,"surfaceOptions").clicked()
                if(["roomPulse","roomReflect","roomRise","roomPair"].includes(name)){
                    Theme.dark=true
                    panel.yaw=-20;panel.pitch=34
                    panel.selected=name==="roomPair"?0:1
                    if(name==="roomRise"){panel.horizontalEchoes=true;panel.pitch=23}
                    if(name==="roomReflect")panel.position(Qt.point(64,-24),"")
                    panel.sendPulse()
                    panel.seek(name==="roomReflect"?14.5:name==="roomPair"?6.4:name==="roomRise"?4.35:9.1)
                }
            })
            return
        }
        if(["waveShow","waveShowDark","wavePulse","wavePulseDark","waveRelief","waveReliefDark","waveReliefSix","waveReliefFive","waveMicro","waveMicroDark","waveMicroSix","waveSiteDark"].includes(name)){
            sim.openPreset("26-air")
            Theme.dark=name.endsWith("Dark")||name.endsWith("Six")||name.endsWith("Five")
            select(2,"radio")
            stage.showCoverage=false
            stage.fit()
            sim.play(false,1)
            stage.carrierClock=.0001
            if(name.startsWith("wavePulse")){
                stage.openAir()
                stage.page(1)
                stage.pulseActive=true
                Qt.callLater(()=>stage.seekPulse(0))
            }
            if(name.startsWith("waveRelief")){
                if(name.endsWith("Six")||name.endsWith("Five")){
                    stage.openAir()
                    stage.tune(2,name.endsWith("Six")?{band:60,channel:113}:{band:50,channel:36})
                    stage.page(0)
                }
                stage.relief=true
            }
            if(name.startsWith("waveMicro")||name==="waveSiteDark"){
                stage.openAir()
                if(name.endsWith("Six"))stage.tune(2,{band:60,channel:113})
                stage.page(0)
                stage.relief=true
                stage.naturalScale=name.startsWith("waveMicro")
            }
            toast=""
        }
        if(["waveLab","waveDark","waveClean","waveBusy","waveFive","waveSix","waveWalk","waveWall","wavePower","waveReply","waveEdge","waveEdgeSix","waveRuler","waveRulerDark","waveNoGrid","waveFar","waveNear","waveCorner","waveCornerDark"].includes(name)){
            sim.openPreset("26-air")
            let wall=6
            Theme.dark=name==="waveDark"||name==="waveRulerDark"||name==="waveCornerDark";stage.grid=name!=="waveNoGrid";stage.showCoverage=true;select(2,"radio");stage.fit()
            if(name==="waveEdge"||name==="waveEdgeSix"){
                stage.pinShadow(7,2)
                if(name==="waveEdgeSix")stage.tune(2,{band:60,channel:113})
            }
            else if(name==="waveWall")select(wall)
            else if(name!=="wavePower"){
                stage.openAir()
                stage.showDistances=name.startsWith("waveRuler")||name==="waveFar"||name==="waveNear"
                if(name==="waveFar"||name==="waveNear")Qt.callLater(()=>{
                    stage.fitted=false
                    stage.zoom=name==="waveFar"?.5:3.2
                    stage.panX=stage.width/2+71*stage.zoom
                    stage.panY=stage.height/2
                })
                if(name==="waveBusy")stage.tune(4,{dbm:23})
                if(name==="waveClean")stage.tune(4,{band:50,channel:36})
                if(name.startsWith("waveCorner")){
                    stage.tune(2,{band:60,channel:113})
                    stage.controller=3;stage.tune(3,{dbm:-4});stage.receiverPower=-4
                    sim.play(false,1)
                    stage.carrierClock=0
                }
                if(name==="waveFive")stage.tune(2,{band:50,channel:36})
                if(name==="waveSix")stage.tune(2,{band:60,channel:113})
                if(name==="waveWalk")stage.page(1)
                if(name==="waveReply")stage.page(0)
            }
            toast=""
        }
        if(["echo","echoDark","echoStudy","echoChart","sixE","sixClient"].includes(name)){
            sim.example(-1)
            sim.add("server",-290,70);sim.add("ap",-116,70);sim.add("laptop",125,45)
            let six=name==="sixE"||name==="sixClient"
            let cfg={op:"radio",enabled:true,secure:true,auth:"wpa3",wifi6:true,key:"campus-test",ssid:"Мастерская",band:six?60:24,
                width:six?80:20,streams:2,channel:5,powerDbm:six?31:21,load:8}
            sim.configure(2,cfg);sim.configure(3,cfg)
            sim.configure(1,{op:"host",ip:"10.5.0.10",prefix:24});sim.configure(3,{op:"host",ip:"10.5.0.11",prefix:24})
            sim.connectPorts(1,"",2,"","auto",5)
            sim.wall({x:-220,y:-56,x2:210,y2:-56,material:"metal"})
            sim.wall({x:18,y:0,x2:18,y2:210,material:"brick"})
            sim.wall({x:210,y:-56,x2:210,y2:210,material:"glass"})
            sim.configure(0,{op:"title",title:"Отражения в мастерской"})
            Theme.dark=name==="echoDark";stage.showCoverage=true;select(2,"radio");stage.fit()
            if(name==="sixClient")select(3,"radio")
            if(!six&&name!=="echo"){
                stage.startMeter();stage.samplePoint=Qt.point(125,45);stage.locked=true;stage.readSignal();stage.pathsPage=true
                if(name==="echoChart")Qt.callLater(()=>inspector.endOfPage())
            }
        }
        if(["wifi","radio","roam","walls","meter","monitor","wall","heat","five","interference","rfdark","field"].includes(name)){
            sim.example(-1)
            sim.add("server",-250,-20);sim.add("ap",-20,-20);sim.add("laptop",180,-140);sim.add("laptop",200,110)
            let config={op:"radio",enabled:true,secure:true,key:"classroom",ssid:"Campus",channel:6,radius:300}
            sim.configure(2,config);sim.connectPorts(1,"",2,"","auto",5)
            for(let i of [1,3,4])sim.configure(i,{op:"host",ip:"10.10.1."+i,prefix:24})
            sim.configure(3,config);sim.configure(4,config)
            sim.configure(0,{op:"title",title:"Беспроводная сеть"})
            if(!["wifi","radio","roam"].includes(name)){
                let id=sim.wall({x:80,y:-220,x2:80,y2:-20,material:"brick"})
                sim.wall({x:80,y2:210,x2:80,y:40,material:"glass"})
                sim.wall({x:80,y:-20,x2:260,y2:-20,material:"drywall"})
                if(name==="five")sim.configure(2,Object.assign({},config,{band:50,channel:36,width:40,powerDbm:25}))
                if(name==="interference"){
                    let other=sim.add("ap",260,40)
                    sim.configure(other,Object.assign({},config,{ssid:"Guest",channel:8,load:40,powerDbm:13}))
                }
                select(2,"radio");stage.showCoverage=true;stage.heatMap=name==="heat";Theme.dark=name==="rfdark"
                stage.fit()
                if(name==="wall")select(id)
                if(["meter","interference","monitor"].includes(name)){
                    stage.startMeter();stage.samplePoint=Qt.point(185,-112);stage.locked=true;stage.readSignal()
                }
                if(name==="monitor"){stage.compareSignal();sim.moveItems([{id:2,x:60,y:-110}]);stage.fit()}
                if(name==="field"){select(3,"radio");stage.startWall(4)}
            }
            else if(name==="wifi")select(2,"radio")
            else select(3,"radio")
            if(name==="roam")sim.moveItems([{id:3,x:360,y:-180}])
            toast=""
        }
        if(name==="files"){
            sim.configure(6,{op:"file",name:"readme.txt",text:"Учебная сеть. Файл передаётся по TFTP."})
            sim.configure(6,Object.assign({},sim.info(6).services,{op:"services",ntp:true,syslog:true,tftp:true}))
            select(6,"files");sim.execute(1,"syslog 192.168.20.10 Связь есть\nntp 192.168.20.10\ntftp 192.168.20.10 get readme.txt")
        }
        if(["proxy","relay","proxyWeb","proxyFrame"].includes(name)){
            let profile={op:"proxy",mode:"server",uuid:"d39ed3d7-f372-4324-8dda-01f7f6d6c3f4",port:8443,enabled:true}
            let middle=sim.add("server",112,-220)
            sim.configure(middle,{op:"host",ip:"192.168.10.5",prefix:24,gateway:"192.168.10.1"})
            sim.connectPorts(middle,"",3,"","auto",5)
            sim.configure(middle,profile)
            sim.configure(1,Object.assign({},profile,{mode:"client",relay:"192.168.10.5",rules:[{cidr:"192.168.10.0/24",action:"direct"}]}))
            select(name==="relay"?middle:1,name==="proxyWeb"?"web":"proxy")
            if(name==="proxyFrame"){beginSimulation(true);protocol="VLESS"}
            if(name==="proxyWeb"||name==="proxyFrame")sim.browse(1,"lab.local")
            stage.fit()
            return
        }
        if(["gallery","galleryDark","home","reading","coverage","homeLab","demoWeb"].includes(name)){
            Theme.dark=name==="galleryDark"
            if(name==="gallery"||name==="galleryDark"){openModal("gallery");return}
            loadPreset(name==="reading"||name==="demoWeb"?"11-proxy":name==="coverage"?"02-coverage":"12-home")
            if(name==="homeLab"||name==="demoWeb")trySample(sample.steps[0])
            return
        }
        if(name==="web"){select(1,"web");sim.browse(1,"lab.local")}
        if(["library","help","teacher","config","connect","settings","note"].includes(name)){
            if(name==="connect"){sim.example(1);pendingCable={a:1,b:2}}
            if(name==="config")select(4)
            openModal(name)
        }
    }
    Timer {id:applySample;interval:170;onTriggered:{if(sim.planning)restart();else if(sim.applyPlan(0)){win.clearPick();stage.fit()}}}
    Timer {id: reviewPacket;interval:230;onTriggered:{let entries=sim.events("ICMP",0); if(entries.length)win.showPacket(entries[0].serial);else if(sim.count)win.showPacket(sim.events("",0)[0].serial)}}
