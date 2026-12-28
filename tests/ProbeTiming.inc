// The text of a log entry is never a clock. Reconcile all contributions
// with actual arrival times and the predecessor attached to each frame.
Map verifyDelay(Bridge& b,int frames,int lookups=-1){
    const auto probe=b.probeStatus();
    auto t=probe["pathTiming"].toMap();
    auto n=[](const Map& m,QString key){return m.value(key).toULongLong();};
    auto hops=t["hops"].toList();
    EXPECT(flag(probe,"canInspectPath")&&!t.empty()&&hops.size()==frames);
    if(t.empty())return {};
    const auto total=n(probe,"rttNs");
    EXPECT(n(t,"outNs")+n(t,"backNs")==total);
    EXPECT(n(t,"wireNs")<=total&&n(t,"wireNs")>0);
    EXPECT(n(t,"lookupNs")==n(t,"arpNs")+n(t,"ndNs"));
    EXPECT(n(t,"lookupNs")+n(t,"bitsNs")+n(t,"accessNs")+n(t,"signalNs")+n(t,"otherNs")==total);
    if(lookups>=0)EXPECT(num(t,"lookups")==lookups);
    int prior=0,node=1,count=0,index=0;Ns clock=0,resolution=0;
    for(auto raw:hops){
        auto h=raw.toMap();
        int id=num(h,"serial");
        auto frame=b.hop(id),v=b.details(id)["timing"].toMap();
        EXPECT(prior==num(frame,"parent")&&node==num(h,"a")&&node==num(frame,"a")&&num(h,"b")==num(frame,"b"));
        EXPECT(flag(frame,"finished")&&flag(frame,"received"));
        EXPECT(n(h,"startNs")==clock&&n(h,"elapsedNs")>0);
        EXPECT(n(h,"bitsNs")==n(v,"serializationNs")&&n(h,"accessNs")==n(v,"queuedNs")+n(v,"rtsNs"));
        EXPECT(n(h,"propagationNs")==n(v,"propagationNs")&&n(h,"transitNs")==n(v,"transitNs"));
        EXPECT(n(h,"lookupNs")==n(frame,"resolutionNs")&&n(h,"lookupNs")==n(v,"resolutionNs"));
        if(n(h,"lookupNs")){
            int seen=num(v,"resolvedBy");auto r=b.hop(seen);
            EXPECT(seen&&num(h,"resolvedBy")==seen&&seen<id&&num(r,"b")==node);
            EXPECT(str(v,"resolution")=="NDP"||str(v,"resolution")=="ARP");
            EXPECT(str(r,"proto")==str(v,"resolution")||str(r,"proto")=="ICMPv6");
            ++count;resolution+=n(h,"lookupNs");
        }
        EXPECT(n(h,"elapsedNs")==n(h,"lookupNs")+n(h,"bitsNs")+n(h,"propagationNs")+n(h,"accessNs")+n(h,"otherNs"));
        node=num(h,"b");prior=id;clock+=n(h,"elapsedNs");
        if(++index==num(t,"outCount")){EXPECT(num(probe,"target")==node);EXPECT(clock==n(t,"outNs"));}
    }
    EXPECT(clock==total&&count==num(t,"lookups")&&resolution==n(t,"lookupNs")&&node==1);
    std::cout<<"Timed "<<frames<<" frames "<<num(probe,"family")<<" out "<<n(t,"outNs")<<" back "<<n(t,"backNs")
          <<" wait "<<n(t,"lookupNs")<<" in "<<num(t,"lookups")<<" lookups, wire "<<n(t,"wireNs")<<" ns\n";
    return t;
}
void sharedMedia(){
    // Exercise the same inspector behind real switches/APs, a tagged
    // trunk, the PAT boundary, MPLS and one dual-stack GRE tunnel.
    struct Case {QString name;int target,hops,family=4;bool radio=false;};
    for(auto c:{Case{"01-campus",6,8},Case{"02-coverage",3,4,4,true},Case{"26-air",3,4,4,true},
                Case{"20-labels",2,10},Case{"33-pvst",3,6},Case{"47-call",2,6},Case{"48-gre",2,8},
                Case{"48-gre",2,8,6},Case{"49-provider",6,8},Case{"49-provider",7,8}}){
        Bridge b(nullptr,true);
        EXPECT(b.openPreset(c.name));b.advance(42*SEC);
        std::cout<<c.name.toStdString()<<" target "<<c.target<<" family "<<c.family<<"\n";
        for(int repeat=0;repeat<2;++repeat){
            EXPECT(b.probe(1,c.target,"",c.family));b.advance(SEC);
            auto result=b.probeStatus();
            EXPECT(num(result,"received")==1);
            auto t=verifyDelay(b,c.hops);
            EXPECT(flag(t,"radio")==c.radio);
            if(c.radio)EXPECT(num(t,"accessNs")>0);
            if(repeat)EXPECT(num(t,"lookups")==0);
        }
    }
    // Two queued Echo Requests sharing a single ARP response should
    // have unequal residence times. Only the second is in the inspector.
    Bridge b(nullptr,true);pair(b);
    int line=b.connectPorts(1,"",2,"","auto");
    EXPECT(line>0&&b.probe(1,2));
    b.advance(5*US);EXPECT(b.probe(1,2));b.advance(40*MS);
    auto t=verifyDelay(b,2,1);
    EXPECT(num(t,"arpNs")==6620&&num(t,"accessNs")>0&&num(b.probeStatus(),"previousRttNs")==0);
    std::set<int> replies;
    std::set<int> waits;
    for(auto event:b.events("ICMP",line)){
        auto item=b.details(num(event.toMap(),"serial"))["timing"].toMap();
        if(num(item,"resolutionNs")){
            replies.insert(num(item,"resolvedBy"));waits.insert(num(item,"resolutionNs"));
        }
    }
    EXPECT(replies.size()==1&&*replies.begin()>0&&waits==std::set<int>({6620,11620}));
}
void routedTiming(){
    Bridge b(nullptr,true);
    EXPECT(b.openPreset("50-native"));b.advance(42*SEC);
    auto pref=[&](int id,QString address){
        EXPECT(b.configure(id,{{"op","protocol"},{"kind","bgp"},{"mode","neighbor"},{"address",address},
                               {"asn","65004"},{"pref",90}}));
        b.advance(SEC);
    };
    // Two providers with different optical lengths, and link-local
    // resolution in both directions. The first ping is deliberately cold.
    for(int k=0;k<3;++k){
        if(k==1)pref(3,"2001:db8:50:34::4");
        if(k==2)pref(6,"2001:db8:50:46::4");
        for(int repeat=0;repeat<2;++repeat){
            const auto time=probe(b);
            auto t=verifyDelay(b,8);
            const auto expected=(8-3*k)*MS;
            EXPECT(num(t,"transitNs")==int(expected));
            auto hops=t["hops"].toList();
            EXPECT(num(hops.value(1).toMap(),"b")==(!k?4:5));
            EXPECT(num(hops.value(5).toMap(),"b")==((k==2)?5:4));
            EXPECT(num(t,"outCount")==4);
            EXPECT(time==expected+38212+num(t,"lookupNs"));
            if(!repeat&&k<2)EXPECT(num(t,"lookups")>=2&&num(t,"lookupNs")>=(k?2:8)*int(MS));
            if(repeat||k==2)EXPECT(num(t,"lookupNs")==0&&time==expected+38212);
        }
    }
    // A previous result remains readable after clearing history. A
    // packet button must not open another frame which reused its number.
    b.clearEvents();
    EXPECT(!flag(b.probeStatus(),"canInspectPath")&&!b.probeStatus()["pathTiming"].toMap().empty());
    EXPECT(b.probe(1,2));b.advance(620*US);b.clearEvents();b.advance(SEC);
    EXPECT(num(b.probeStatus(),"received")==1&&b.probeStatus()["pathTiming"].toMap().empty());
    EXPECT(b.probe(1,2));b.advance(SEC);
    verifyDelay(b,8,0);
    EXPECT(b.openPreset("07-cities"));b.advance(42*SEC);
    auto cold=probe(b);auto first=verifyDelay(b,8);
    auto warm=probe(b);auto second=verifyDelay(b,8,0);
    EXPECT(!num(first,"ndNs")&&num(first,"arpNs")&&cold==warm+num(first,"arpNs"));
    EXPECT(num(second,"transitNs")==12000000&&num(second,"outNs")!=num(second,"backNs"));
}
