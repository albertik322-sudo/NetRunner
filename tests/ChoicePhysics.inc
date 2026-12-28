// Reopen a student's own working solution as JSON. Apply the physical
// settings through the editor, save and reopen again before running a
// separate grade. Never import live leases or the previous evaluation.
static int physicalRuns=0,brokenRuns=0,physicalWires=0;
static void checkPhysical(int id,const Map& source,const List& expected){
    Bridge lab(nullptr,true);
    auto reopen=[&](const Map& doc){
        auto bytes=QJsonDocument::fromVariant(doc).toJson(QJsonDocument::Compact);
        EXPECT(lab.load(QJsonDocument::fromJson(bytes).toVariant().toMap()));
        EXPECT(lab.practiceId()==id);
    };
    reopen(source);
    List wires;
    int wireless=0,span=0;
    auto router=[&](int device){auto type=str(lab.info(device),"type");return type=="router"||type=="firewall";};
    for(auto raw:lab.links()){
        auto line=raw.toMap();
        if(str(line,"kind")=="wifi"){++wireless;continue;}
        wires<<num(line,"id");
        if(!span||(router(num(line,"a"))&&router(num(line,"b"))))span=num(line,"id");
    }
    auto verify=[&](const char* profile){
        const auto snapshot=lab.snapshot();
        auto result=lab.grade();
        if(result!=expected)
            std::cerr<<"Exercise "<<id<<" "<<profile<<" "<<QJsonDocument::fromVariant(result).toJson(QJsonDocument::Compact).toStdString()<<"\n";
        EXPECT(result==expected);
        EXPECT(num(lab.rating(result),"stars")==3);
        EXPECT(lab.snapshot()==snapshot);
    };
    verify("reopened");
    physicalWires+=wires.size();
    EXPECT(span&&!wires.empty());
    if(!span)return;
    for(bool wan:{false,true}){
        Map setup{{"op","physical"},{"speedMbps",wan?100:10},{"checkReach",true},{"queueLimit",128},{"berExponent",0}};
        if(wan)setup["transit"]=Map{{"fiberKm",2040},{"delayAB",1},{"delayBA",3}};
        for(auto raw:wires){
            int line=raw.toInt();
            EXPECT(lab.setCableLength(line,true,wan?1:100));
            EXPECT(lab.configure(line,setup));
        }
        reopen(lab.snapshot());
        for(auto raw:wires){
            auto info=lab.info(raw.toInt());
            EXPECT(flag(info,"fixed")&&num(info,"length")==int(wan?1:100));
            EXPECT(num(info["physical"].toMap(),"speedMbps")==int(wan?100:10));
            EXPECT(num(info,"propagationNs")==int(wan?11*MS+5:500));
            EXPECT(wan?num(info,"reverseNs")==int(13*MS+5):!info.contains("reverseNs"));
        }
        verify(wan?"asymmetric fiber":"100 m copper");
        ++physicalRuns;
    }
    // One long-haul circuit among ordinary LAN cables. With empty
    // ARP caches a single Echo now needs over 1.2 s, which the actual
    // PC accepts. Where possible, put this delay between two routers.
    reopen(source);
    EXPECT(lab.setCableLength(span,true,10));
    // Delay only. Preserve the negotiated rate used by the IGP.
    EXPECT(lab.configure(span,{{"op","physical"},{"speedMbps",0},{"checkReach",true},{"queueLimit",128},
           {"berExponent",0},{"transit",Map{{"fiberKm",2040},{"delayAB",210},{"delayBA",370}}}}));
    reopen(lab.snapshot());
    EXPECT(num(lab.info(span),"propagationNs")==int(220*MS+50)&&num(lab.info(span),"reverseNs")==int(380*MS+50));
    verify("one 600ms circuit");
    ++physicalRuns;
    if(id==43){
        // Changing *only* the speed of R5--R6 changes the vector that
        // R5 can advertise. Eventual convergence isn't a precomputed
        // feasible successor. Keep the delivery and DUAL checks separate.
        EXPECT(span==11&&num(lab.info(span),"speed")==1000);
        auto profile=lab.info(span)["physical"].toMap();
        profile["op"]="physical";
        profile["speedMbps"]=100;
        EXPECT(lab.configure(span,profile));
        reopen(lab.snapshot());
        auto result=lab.grade();
        EXPECT((result==List{true,true,false,true}));
        lab.advance(5*SEC);
        auto paths=[&](){
            for(auto raw:lab.routingInfo(3,"eigrp",true)["alternatives"].toList())
                if(str(raw.toMap(),"prefix")=="10.43.2.0/24")return raw.toMap();
            return Map{};
        };
        EXPECT(num(paths(),"fd")==28672&&paths()["paths"].toList().size()==1);
        auto narrowed=lab.snapshot();
        EXPECT(lab.configure(8,{{"op","line"},{"enabled",false}}));
        lab.advance(2*SEC);
        EXPECT(num(paths(),"fd")==43520&&lab.probe(1,2));
        lab.advance(2*SEC);
        EXPECT(num(lab.probeStatus(),"received")==1);
        reopen(narrowed);
        profile["speedMbps"]=1000;
        EXPECT(lab.configure(span,profile));
        verify("restored feasible successor");
        lab.advance(5*SEC);
        auto via=paths()["paths"].toList();
        EXPECT(num(paths(),"fd")==28672&&via.size()==2);
        EXPECT(num(via.value(1).toMap(),"rd")==28416);
    }
    // LAN from scratch. No other request has warmed its ARP cache.
    // 2 x 1498 ms plus serialization still fits. 2 x 1500 ms plus
    // serialization arrives just after the PC stops accepting replies.
    if(id==32){
        for(int delay:{749,750}){
            EXPECT(lab.configure(span,{{"op","physical"},{"speedMbps",100},{"checkReach",true},{"queueLimit",128},
                 {"berExponent",0},{"transit",Map{{"fiberKm",0},{"delayAB",delay},{"delayBA",delay}}}}));
            auto result=lab.grade();
            EXPECT(result.size()==1&&result[0].toBool()==(delay==749));
        }
    }
    // A disconnected exercise must not keep passing on the strength
    // of an old successful measurement, cached file or saved stars.
    for(auto raw:wires)EXPECT(lab.configure(raw.toInt(),{{"op","line"},{"enabled",false}}));
    auto offline=lab.grade();
    if(offline.empty()||!offline.contains(false))
        std::cerr<<"Exercise "<<id<<" passes with "<<wires.size()<<" disconnected wires, "<<wireless<<" radio links\n";
    EXPECT(!offline.empty()&&offline.contains(false));
    ++brokenRuns;
}
