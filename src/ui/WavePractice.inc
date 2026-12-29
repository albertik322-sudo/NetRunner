// The instructor and the live panel read the same radio model. A preview
// works on the editable network. The grader calls this with its own restored
// and converged copy, ignoring previous measurements, UI flags and stars.
namespace {
bool waveObservation(const Map& item){
    const auto kind=str(item,"value");
    return str(item,"type")=="wave"&&(kind=="pulse"||kind=="paths"||kind=="low"||kind=="high");
}
bool waveCondition(const QString& kind){
    static const QSet<QString> kinds={"passage","level","pulse","paths","low","high",
                                      "short","fast","sinr","budget","reply","shadow","bounce"};
    return kinds.contains(kind);
}

Map surveyWaveLesson(Network& net,double height,bool bounces){
    if(!flag(net.lesson,"wavePractice")||!std::isfinite(height)||height<.1||height>2.9)return {};
    const auto starter=net.lesson.value("starter").toMap();
    const auto walls=net.barriers();
    const auto sources=net.radios();
    rf::Coordination plan(sources,walls);
    const auto panels=starter.value("walls").toList();
    const auto devices=starter.value("devices").toList();
    bool intact=!panels.empty();
    for(const auto& wall:panels)intact&=net.walls.contains(wall);
    const int screen=num(panels.value(0).toMap(),"id");
    const auto seen=net.lesson.value("inspected").toList();
    const bool paired=num(net.lesson,"code")==48;
    bool originalLoad=true;
    List meters;
    for(int index=0;index<(paired?2:1);++index){
        const int apId=index?4:3,clientId=index?5:1;
        auto tx=net.get(apId),rx=net.get(clientId);
        auto ap=std::find_if(sources.begin(),sources.end(),[&](const auto& site){return site.id==apId;});
        if(!tx||!rx||ap==sources.end()||!rx->radioClient()||!rx->node->powered||!rx->radio.enabled){
            meters<<Map{};originalLoad=false;continue;
        }
        const auto& station=rx->radio;
        const double x=rx->node->x,y=rx->node->y;
        bool fixed=false;
        for(const auto& raw:devices){
            const auto spec=raw.toMap();
            if(num(spec,"id")==clientId){
                fixed=spec.value("x").toDouble()==x&&spec.value("y").toDouble()==y;
                break;
            }
        }
        const bool samePlan=fixed&&intact&&station.storey==1&&tx->radio.storey==1&&ap->measured;
        originalLoad&=samePlan&&tx->radio.load>=(index?55:20);
        const rf::Point at{x,y,rf::elevation(station.storey)+(height-1.5)*10.};
        const size_t slot=size_t(ap-sources.begin());
        rf::RadioProbe probe(at,sources,walls,plan,apId,bounces);
        const auto reading=probe.read(slot,station.power,station.clientMode());
        const auto& path=reading.path;
        const bool linked=reading.reachable&&station.state=="Подключено"&&station.ap==apId;
        const bool shadow=std::any_of(path.hits.begin(),path.hits.end(),[&](const auto& h){return h.id==screen;});
        List echoes;double strongest=-300.;
        for(const auto& echo:path.echoes){
            if((echo.id>0||echo.secondId>0)&&echo.delay>0.)strongest=std::max(strongest,echo.dbm);
            echoes<<Map{{"id",echo.id},{"second",echo.secondId},{"metres",echo.metres},{"delay",echo.delay},{"level",echo.dbm}};
        }
        meters<<Map{{"id",apId},{"station",clientId},{"x",x},{"y",y},{"storey",station.storey},
                    {"intact",samePlan},{"linked",linked},{"shadow",shadow},{"reflections",ap->reflections},
                    {"power",ap->power},{"replyPower",station.power},{"metres",path.metres},
                    {"arrival",path.metres*1.e9/rf::c0},{"loss",path.wallLoss},{"direct",path.directLevel},
                    {"level",path.signal},{"upMargin",reading.upMargin},{"sinr",reading.snr},
                    {"wavelength",rf::c0/ap->band.frequency()*1.e-4},{"phy",reading.phy},
                    {"echoes",echoes},{"strongest",strongest}};
    }
    const auto rules=net.lesson.value("rules").toList();
    List checks;
    for(int i=0;i<rules.size();++i){
        const auto rule=rules.at(i).toMap();
        const auto metric=str(rule,"value");
        const int source=num(rule,"id");
        const auto m=meters.value(source==4?1:0).toMap();
        bool ok=false;
        if(str(rule,"type")=="wave"&&num(m,"id")==source&&flag(m,"intact")){
            const bool linked=flag(m,"linked");
            if(waveObservation(rule)){
                ok=seen.contains(i)&&linked;
                if(metric=="paths")ok=ok&&flag(m,"reflections")&&m.value("strongest").toDouble()>-300.;
            }else if(metric=="passage")ok=m.value("loss").toDouble()==0.;
            else if(metric=="level")ok=linked&&m.value("level").toDouble()>=-57.;
            else if(metric=="short")ok=m.value("wavelength").toDouble()<=6.;
            else if(metric=="fast")ok=linked&&num(m,"phy")>=350;
            else if(metric=="sinr")ok=linked&&originalLoad&&m.value("sinr").toDouble()>=22.;
            else if(metric=="budget")ok=m.value("power").toDouble()<=20.&&m.value("replyPower").toDouble()<=5.;
            else if(metric=="reply")ok=linked&&m.value("upMargin").toDouble()>=14.;
            else if(metric=="shadow")ok=flag(m,"shadow");
            else if(metric=="bounce")ok=linked&&m.value("strongest").toDouble()>=-70.;
        }
        // The separate, packet-based ping check is never awarded by this panel.
        checks<<ok;
    }
    return {{"checks",checks},{"meters",meters},{"loadOk",originalLoad}};
}
}

Map Bridge::waveSurvey(double height,bool bounces)const{
    if(!flag(net_->lesson,"wavePractice")||!practiceId())return {};
    return surveyWaveLesson(*net_,height,bounces);
}

bool Bridge::observeWave(QString action,int source,double x,double y,double height,int storey,bool bounces){
    if(num(net_->lesson,"code")!=46||source!=3||storey!=1||!std::isfinite(height)||height<.1||height>2.9||
       !std::isfinite(x)||!std::isfinite(y)||std::abs(x)>50000||std::abs(y)>50000||practiceId()!=46)return false;
    QString kind;
    if(action=="pulse"||action=="paths")kind=action;
    else if(action=="slice"&&height<=.8)kind="low";
    else if(action=="slice"&&height>=2.)kind="high";
    else return false;
    const auto rules=net_->lesson.value("rules").toList();
    auto seen=net_->lesson.value("inspected").toList();
    for(int i=0;i<rules.size();++i){
        const auto rule=rules[i].toMap();
        if(!waveObservation(rule)||str(rule,"value")!=kind||num(rule,"id")!=source||seen.contains(i))continue;
        auto tx=net_->get(source);
        if(!tx||tx->type!="ap"||!tx->node->powered||!tx->radio.enabled||!tx->radio.measured||
           tx->radio.storey!=storey)return false;
        if(kind=="paths"){
            const auto ap=tx->radio.site(tx->id,tx->node->x,tx->node->y);
            const auto path=rf::receive(ap,{x,y,rf::elevation(storey)+(height-1.5)*10.},
                                         net_->barriers(),-1.e9,8,nullptr,bounces);
            if(std::none_of(path.echoes.begin(),path.echoes.end(),[](const auto& e){return (e.id>0||e.secondId>0)&&e.delay>0.;}))return false;
        }
        seen<<i;net_->lesson["inspected"]=seen;
        dirty_=true;backupDue=true;scheduleDraft();
        emit changed();emit edited();
        return true;
    }
    return false;
}
