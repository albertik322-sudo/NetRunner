// OSPF-only details, requested only while the matching inspector page is open.
struct OspfEditor {
    Router& r;
    void settings(Map& out)const{
        List stubs,ranges;Map nssa;
        for(auto& [area,cfg]:r.nssaAreas)nssa[QString::number(area)]=
            Map{{"noSummary",cfg.noSummary},{"defaultRoute",cfg.defaultRoute},{"always",cfg.always}};
        out["nssa"]=nssa;
        for(auto area:r.stubAreas)stubs<<QString::number(area);
        for(auto& [key,visible]:r.ospfRanges){
            auto [area,prefix]=key;
            ranges<<Map{{"area",QString::number(area)},{"prefix",qs(Ipv4(prefix.first).str())+"/"+QString::number(maskLength(Ipv4(prefix.second)))},{"advertise",visible}};
        }
        out["stubs"]=stubs;out["ranges"]=ranges;
        out["connected"]=r.ospfConnected;out["statics"]=r.ospfStatic;out["gateway"]=r.ospfDefault;
        out["paths"]=r.ospfPaths;out["metric"]=r.ospfMetric;out["metricType"]=r.ospfMetricType;
    }
    void neighbors(List& peers,Ns now)const{
        for(auto& [key,nb]:r.neighbors){
            if(key.first<0||key.first>=int(r.ifaces.size())||peers.size()>=128)continue;
            auto& in=r.ifaces.at(key.first);
            auto role=qs(r.ospfRole(key.first,nb.address));
            QStringList history;
            for(auto& item:nb.history)history<<qs(Router::ospfStateName(item.second));
            peers<<Map{{"port",qs(r.ports.at(key.first)->name)},{"ip",ipText(nb.address)},{"state",qs(Router::ospfStateName(nb.state))},
                {"note",qs(Ipv4(key.second).str())+"   ·   "+role+
                   (nb.peerMtu&&nb.peerMtu!=r.ipMtu(key.first)?"   ·   MTU "+QString::number(r.ipMtu(key.first))+" / "+QString::number(nb.peerMtu):QString())},{"role",role},{"priority",nb.priority},
                {"hold",std::max(0,in.deadInterval-int((now-nb.seen)/SEC))},{"dead",in.deadInterval},
                {"requests",int(nb.requests.size())},{"pending",int(nb.pending.size())},{"history",history.join(" → ")}};
        }
    }
    void overview(Map& out)const{
        Map interfaces;
        for(auto& [i,line]:r.ospfPorts){
            if(i<0||i>=int(r.ifaces.size()))continue;
            auto& in=r.ifaces[i];
            interfaces[qs(r.ports.at(i)->name)]=Map{{"role",qs(r.ospfRole(i,in.ip))},{"dr",ipText(line.dr)},{"bdr",ipText(line.bdr)},
                {"wait",line.waiting&&r.eng&&line.waitUntil>r.eng->now()?int((line.waitUntil-r.eng->now()+SEC-1)/SEC):0}};
        }
        out["interfaces"]=interfaces;
        List translators;
        for(auto& [area,t]:r.translators){
            if(!r.nssaAreas.count(area))continue;
            auto remain=r.eng&&t.holdUntil>r.eng->now()?(t.holdUntil-r.eng->now()+SEC-1)/SEC:0;
            translators<<Map{{"area",QString::number(area)},{"active",t.translating},{"winner",qs(Ipv4(t.winner).str())},
                {"always",r.nssaAreas.at(area).always},{"seconds",int(remain)}};
        }
        out["translators"]=translators;
        out["lsa"]=int(r.database.size());out["spf"]=qint64(r.ospfStats.spf);
        out["retries"]=qint64(r.ospfStats.retries);out["neighborsTotal"]=int(r.neighbors.size());
        out["lastSpf"]=double(r.ospfStats.lastSpf)/SEC;
    }
    Map database(int filter=0,int page=0,std::optional<uint32_t> area={})const{
        constexpr int perPage=96;
        int matched=0;
        auto accepts=[&](auto& key){return (!filter||std::get<1>(key)==filter)&&(!area||std::get<0>(key)==*area);};
        std::set<uint32_t> ids;
        for(auto& [key,l]:r.database){ids.insert(std::get<0>(key));if(accepts(key))++matched;}
        if(area)ids.insert(*area);
        QStringList areas;for(auto id:ids)areas<<QString::number(id);
        page=std::clamp(page,0,std::max(0,(matched-1)/perPage));
        List records;int seen=0;
        for(auto& [key,l]:r.database){
            if(!accepts(key))continue;
            if(seen++<page*perPage)continue;
            if(records.size()>=perPage)break;
            auto [a,type,src,id]=key;auto p=l.raw.data();
            QString detail;
            if(type==1){
                detail="Связей  "+QString::number(rd16(p+22));
                if(p[20]&1)detail+="   ·   ABR";
                if(p[20]&2)detail+="   ·   ASBR";
                if(p[20]&16)detail+="   ·   Nt";
            }else if(type==2)detail="Узлов  "+QString::number((l.raw.size()-24)/4);
            else{
                auto mask=rd32(p+20);
                if(type!=4)detail=qs(Ipv4(id&mask).str())+"/"+QString::number(maskLength(Ipv4(mask)))+"   ·   ";
                if(type==5)detail+=p[24]&128?"E2   ":"E1   ";
                if(type==7)detail+=p[24]&128?"N2   ":"N1   ";
                detail+="Метрика  "+QString::number(rd32(p+24)&0xffffff);
                if(type==7)detail+=(p[2]&8)?"   ·   P=1":"   ·   P=0";
                if((type==5||type==7)&&rd32(p+28))detail+="\nЧерез  "+qs(Ipv4(rd32(p+28)).str());
            }
            records<<Map{{"number",type},{"type",qs(Router::ospfLsaName(type))},{"area",QString::number(a)},{"source",ipText(Ipv4(src))},
                {"mine",src==r.rid()},{"id",qs(Ipv4(id).str())},{"age",r.ospfAge(l)},{"detail",detail},
                {"sequence","0x"+QString::number(rd32(p+12),16)},{"checksum","0x"+QString::number(rd16(p+16),16).rightJustified(4,'0')}};
        }
        auto& st=r.ospfStats;List sent;
        for(int i=1;i<=5;++i)sent<<qint64(st.sent[i]);
        Map result{{"records",records},{"total",int(r.database.size())},{"matched",matched},{"page",page},{"areas",areas},
                   {"pages",std::max(1,(matched+perPage-1)/perPage)},{"sent",sent},{"received",qint64(st.received)}};
        overview(result);return result;
    }
    QString change(const Map& v){
        if(!r.ospfId)return "Сначала включите OSPF хотя бы на одном порту.";
        if(str(v,"action")=="range"){
            auto area=Router::parseArea(str(v,"area").toStdString());auto cidr=str(v,"prefix").split('/');
            if(!area||cidr.size()!=2)return "Укажите область и сеть с префиксом, например 10.3.0.0/16.";
            auto net=Ipv4::parse(cidr.first().toStdString());auto len=integer(cidr.last().toStdString(),1,32);
            if(!net||net->octet(0)>=224||len<1||(net->v&~maskBits(len)))return "Укажите адрес начала сети и длину префикса, например 10.3.0.0/16.";
            Router::OspfRange key{*area,{net->v,maskBits(len)}};
            if(flag(v,"remove")){
                if(!r.ospfRanges.erase(key))return "Этого диапазона уже нет.";
            }else{
                if(!r.ospfRanges.count(key)&&r.ospfRanges.size()>=256)return "На одном узле доступно до 256 диапазонов.";
                r.ospfRanges[key]=!v.contains("advertise")||flag(v,"advertise");
            }
        }else{
            int paths=num(v,"paths",-1),gateway=num(v,"gateway",-1),metric=num(v,"metric",-1),kind=num(v,"metricType",-1);
            if(paths<1||paths>16)return "Выберите от 1 до 16 равных путей.";
            if(metric<1||metric>16777214||kind<1||kind>2)return "Для внешних сетей задайте метрику от 1 до 16777214 и тип E1 или E2.";
            if(gateway<0||gateway>2)return "Выберите способ объявления маршрута по умолчанию.";
            r.ospfPaths=paths;r.ospfConnected=flag(v,"connected");r.ospfStatic=flag(v,"statics");r.ospfDefault=gateway;
            r.ospfMetric=metric;r.ospfMetricType=kind;
        }
        r.updateIgp('O');return {};
    }
};
