#include "Network.h"
#include "RadioProbe.h"

List Network::materials(){
    // Editable examples in dB. Actual loss also depends on thickness and construction.
    static List rows;
    if(rows.isEmpty()){
        auto add=[](QString key,QString name,int a,int b,int c,double rough){
            rows<<Map{{"material",key},{"title",name},{"db24",a},{"db5",b},{"db6",c},{"rough",rough}};
        };
        add("drywall","Гипсокартон",3,5,6,.45);
        add("glass","Стекло",2,4,5,.05);
        add("wood","Дерево",4,6,7,.7);
        add("brick","Кирпич",9,13,16,2.5);
        add("concrete","Бетон",14,21,24,1.8);
        add("metal","Металл",28,36,39,.2);
    }
    return rows;
}
namespace {
const QStringList panelKeys{"drywall","glass","wood","brick","concrete","metal"};
rf::Material materialId(const QString& name){
    return rf::Material(qMax(0,int(panelKeys.indexOf(name))));
}
}
List Network::specimens(){
    static const List rows=[]{
        List out;
        const QStringList names{"Гипсокартон · 12,8 мм","Стекло · 2,5 мм","Пихта · 37,7 мм",
                                "Кирпич · 102 мм","Бетон · 102 мм","Металл · лист","Бетон · 203 мм"};
        for(int i=0;i<names.size();++i){
            int index=i==6?4:i;
            auto preset=materials().at(index).toMap();
            rf::Wall wall;
            wall.material=rf::Material(index);wall.specimen=i==6?2:1;
            preset["title"]=names[i];preset["specimen"]=wall.specimen;
            preset["rough"]=0.;
            List reference;
            for(auto band:{rf::Band{24,6,20},rf::Band{50,36,20},rf::Band{60,113,20}}){
                auto layer=rf::surface(wall,band,1.);
                preset[band.ghz==24?"db24":band.ghz==50?"db5":"db6"]=int(std::lround(layer.loss));
                reference<<Map{{"frequency",band.frequency()},{"loss",layer.loss},
                               {"reflection",-rf::dbm(std::norm(layer.reflected))}};
            }
            preset["reference"]=reference;
            out<<preset;
        }
        return out;
    }();
    return rows;
}

// Previewing a slider must not change the live radio, trigger association,
// append hundreds of undo entries, or silently change network security.
void Network::previewSite(rf::Site& site,const Map& change){
    if(change.isEmpty())return;
    if(change.contains("x")&&change.contains("y")){
        auto x=change["x"].toDouble(),y=change["y"].toDouble();
        if(std::isfinite(x)&&std::isfinite(y)&&std::abs(x)<=200000&&std::abs(y)<=200000)site.at={x,y,site.at.z};
    }
    if(int level=num(change,"storey");level>=1&&level<=rf::topStorey)site.at.z=rf::elevation(level);
    rf::Band band{num(change,"band",site.band.ghz),num(change,"channel",site.band.channel),
                  num(change,"rfWidth",site.band.width)};
    if(band.valid())site.band=band;
    if(change.contains("dbm")){
        bool valid=false;
        double dbm=change["dbm"].toDouble(&valid);
        if(valid&&std::isfinite(dbm)&&dbm>=-5&&dbm<=32)site.power=dbm;
    }
    if(change.contains("load"))site.utilization=std::clamp(num(change,"load"),0,95)/100.;
    if(change.contains("measured"))site.measured=flag(change,"measured");
    if(change.contains("reflections"))site.reflections=flag(change,"reflections");
    if(change.contains("wifi6"))site.wifi6=flag(change,"wifi6");
    if(site.band.ghz==60)site.wifi6=true;
}
int Network::setWall(Map spec,int custom,bool replace){
    int row=-1;
    if(replace){
        for(int i=0;i<walls.size();++i)if(num(walls.at(i).toMap(),"id")==custom){row=i;break;}
        if(row<0)return fail("Преграда не найдена.");
    }else if(walls.size()>=256)return fail("На схеме уже 256 преград.");
    Map result;
    for(auto raw:materials())if(str(raw.toMap(),"material")==str(spec,"material"))result=raw.toMap();
    if(result.empty())return fail("Выберите материал преграды.");
    int specimen=spec.contains("specimen")?num(spec,"specimen",-1):0;
    if(specimen<0||specimen>2||(specimen==2&&str(spec,"material")!="concrete"))
        return fail("Неверный образец материала.");
    if(specimen){
        int index=specimen==2?6:int(materialId(str(spec,"material")));
        result=specimens().at(index).toMap();
        result.remove("reference");
    }
    for(QString key:{"x","y","x2","y2"}){
        bool ok=false;double v=spec[key].toDouble(&ok);
        if(!ok||!std::isfinite(v)||std::abs(v)>50000)return fail("Преграда выходит за границы схемы.");
        result[key]=v;
    }
    auto size=std::hypot(result["x"].toDouble()-result["x2"].toDouble(),result["y"].toDouble()-result["y2"].toDouble());
    if(size<5||size>5000)return fail("Длина преграды должна быть от 0,5 до 500 м.");
    for(QString key:{"db24","db5","db6"}){
        int v=spec.contains(key)?num(spec,key,-1):num(result,key);
        if(v<0||v>80)return fail("Потери в материале должны быть от 0 до 80 дБ.");
        if(!specimen)result[key]=v;
    }
    if(spec.contains("rough")){
        bool ok=false;double rough=spec["rough"].toDouble(&ok);
        if(!ok||!std::isfinite(rough)||rough<0||rough>30)return fail("Неровность поверхности от 0 до 30 мм.");
        result["rough"]=rough;
    }
    int level=spec.contains("storey")?num(spec,"storey",-1):replace?num(walls[row].toMap(),"storey",1):1;
    if(level<1||level>rf::topStorey)return fail("Укажите этаж стены от 1 до 16.");
    if(level!=1)result["storey"]=level;
    int id=replace?custom:allocate(custom);
    if(id<1)return fail("Повторяется номер преграды.");
    result["id"]=id;
    if(replace)walls[row]=result;else walls.push_back(result);
    return id;
}
std::vector<rf::Wall> Network::barriers(const List* preview)const{
    std::vector<rf::Wall> out;out.reserve(walls.size());
    for(const auto& item:(preview?*preview:walls)){
        auto m=item.toMap();
        out.push_back({num(m,"id"),{m["x"].toDouble(),m["y"].toDouble()},
            {m["x2"].toDouble(),m["y2"].toDouble()},num(m,"db24"),num(m,"db5"),num(m,"db6",-1),
            materialId(str(m,"material")),m["rough"].toDouble(),num(m,"specimen"),
            std::clamp(num(m,"storey",1),1,rf::topStorey)});
    }
    return out;
}
std::vector<rf::Site> Network::radios()const{
    std::vector<rf::Site> sources;
    for(const auto& [id,d]:devices)if(d.type=="ap"&&d.node->powered&&d.radio.enabled)
        sources.push_back(d.radio.site(id,d.node->x,d.node->y));
    return sources;
}
List Network::measure(double x,double y,int only,bool usable,const Map* moved,const List* preview,double clientPower,int receiver,int storey)const{
    List list;
    if(storey<0||storey>rf::topStorey)return list;
    if(!std::isfinite(x)||!std::isfinite(y)||std::abs(x)>200000||std::abs(y)>200000)return list;
    auto sources=radios();
    if(moved)for(auto& ap:sources){
        auto pos=moved->value(QString::number(ap.id)).toMap();
        previewSite(ap,pos);
    }
    const auto station=devices.find(receiver);
    const auto* client=station!=devices.end()&&station->second.radioClient()?&station->second:nullptr;
    const auto mode=client?client->radio.clientMode():rf::ClientMode{};
    if(!storey&&client){
        storey=client->radio.storey;
        if(moved)storey=std::clamp(num(moved->value(QString::number(receiver)).toMap(),"storey",storey),
                                  1,rf::topStorey);
    }
    const auto panels=barriers(preview);
    std::vector<rf::Sample> values;
    if(only){
        auto it=std::find_if(sources.begin(),sources.end(),[&](const rf::Site& tx){return tx.id==only;});
        if(it==sources.end())return list;
        rf::Coordination plan(sources,panels);
        if(!storey)storey=rf::storeyAt(it->at.z);
        rf::RadioProbe probe({x,y,rf::elevation(storey)},sources,panels,plan,only);
        values.push_back(probe.read(size_t(it-sources.begin()),clientPower,mode));
    }else{
        if(!storey)storey=1;
        values=rf::measure({x,y,rf::elevation(storey)},sources,panels,0,clientPower,mode);
    }
    auto source=[&](int id)->const rf::Site&{return *std::find_if(sources.begin(),sources.end(),[&](const auto& ap){return ap.id==id;});};
    for(auto& reading:values){
        if(usable&&!reading.reachable)continue;
        auto& path=reading.path;auto& ap=devices.at(path.id);auto& r=ap.radio;
        List crossed,interferers,echoes,edges;
        for(auto& ray:path.echoes){
            QString name,secondName;
            for(const auto& item:(preview?*preview:walls)){
                auto wall=item.toMap();
                if(num(wall,"id")==ray.id)name=str(wall,"title");
                if(ray.twice()&&num(wall,"id")==ray.secondId)secondName=str(wall,"title");
            }
            Map echo{{"id",ray.id},{"name",name},{"x",ray.point.x},{"y",ray.point.y},
                {"storey",rf::storeyAt(ray.point.z)},{"height",1.5+ray.point.z/10.},
                {"metres",ray.metres},{"first",ray.firstLeg},{"signal",ray.dbm},{"angle",ray.angle},
                {"delay",ray.delay},{"reflectionDb",ray.reflectionDb},{"wallLoss",ray.wallLoss},
                {"phase",ray.phase*180./rf::pi}};
            if(ray.twice()){
                echo["secondId"]=ray.secondId;echo["secondName"]=secondName;
                echo["x2"]=ray.second.x;echo["y2"]=ray.second.y;
                echo["storey2"]=rf::storeyAt(ray.second.z);
                echo["height2"]=1.5+ray.second.z/10.;
                echo["middle"]=ray.middleLeg;echo["angle2"]=ray.secondAngle;
            }
            echoes<<echo;
        }
        for(const auto& ray:path.edges){
            edges<<Map{{"id",ray.id},{"edge",true},{"side",ray.side},{"x",ray.point.x},{"y",ray.point.y},
                {"metres",ray.metres},{"first",ray.firstLeg},{"signal",ray.dbm},{"delay",ray.delay},
                {"edgeDb",ray.edgeDb},{"wallLoss",ray.wallLoss},{"phase",ray.phase*180./rf::pi}};
        }
        for(auto hit:path.hits){
            if(hit.id<0){
                const int lower=-hit.id;
                crossed<<Map{{"name",QString("Плита %1–%2").arg(lower).arg(lower+1)},{"loss",hit.loss},
                    {"angle",hit.angle},{"phase",hit.phase*180./rf::pi},{"id",hit.id},
                    {"slab",true},{"fraction",hit.position}};
                continue;
            }
            for(const auto& raw:(preview?*preview:walls)){
                auto m=raw.toMap();if(num(m,"id")!=hit.id)continue;
                crossed<<Map{{"name",str(m,"title")},{"loss",hit.loss},{"angle",hit.angle},{"phase",hit.phase*180./rf::pi},{"id",hit.id},{"fraction",hit.position}};break;
            }
        }
        for(auto other:reading.neighbors){
            auto& peer=devices.at(other.id);
            interferers<<Map{{"id",other.id},{"name",peer.name()},{"channel",source(other.id).band.channel},{"shared",other.shared},
                {"duty",int(std::lround(other.duty*100))},{"interferes",other.contribution>0},
                {"contribution",rf::dbm(other.contribution)},
                {"signal",int(std::lround(other.dbm))},{"overlap",int(std::lround(other.overlap*100))}};
        }
        const auto tx=mode.link(source(path.id));
        auto band=tx.band;
        // RF reception and network admission are separate. A meter must
        // still be able to inspect other networks, or a proposed new band.
        QString hint;
        if(client){
            const auto& cr=client->radio;
            if(!client->node->powered)hint="Устройство выключено.";
            else if(!cr.enabled)hint="На устройстве выключен Wi-Fi.";
            else if(cr.band&&cr.band!=band.ghz)hint="У приёмника выбран другой диапазон.";
            else if(band.ghz==60&&!cr.wifi6)hint="Для 6 ГГц включите у приёмника Wi-Fi 6E.";
            else if(cr.ssid!=r.ssid)hint="На устройстве выбрана другая сеть.";
            else if(cr.security()!=r.security())hint="У устройства другой режим защиты.";
        }
        list<<Map{{"id",path.id},{"name",ap.name()},{"ssid",r.ssid},{"channel",band.channel},{"band",band.ghz},{"width",band.width},
                  {"receiver",client?client->id:0},{"receiverHint",hint},
                  {"frequency",band.frequency()},{"threshold",tx.threshold()},{"power",tx.power},{"measured",tx.measured},
                  {"thermal",band.thermal()},{"background",reading.floor},{"combined",reading.noise},
                  {"hasInterference",reading.interference>0},{"interference",rf::dbm(reading.interference)},
                  {"sinr",reading.snr},{"downMargin",reading.downMargin},{"upMargin",reading.upMargin},
                  {"reply",reading.returnLevel},{"returnNoise",reading.returnNoise},{"clientPower",clientPower},
                  {"usedStreams",reading.usedStreams},{"propagationLoss",tx.power-path.freeLevel},
                  {"signal",int(std::lround(path.signal))},{"direct",int(std::lround(path.freeLevel))},
                  {"noise",int(std::lround(reading.noise))},{"snr",int(std::lround(reading.snr))},
                  {"airtime",int(std::lround(100*reading.airtime))},{"mbps",reading.mbps},{"phy",reading.phy},{"secure",r.secure},{"available",reading.reachable},
                  {"wifi6",tx.wifi6},{"streams",tx.streams},{"guardNs",r.guardNs},{"mcs",reading.mcs},
                  {"auth",r.security()},{"echoes",echoes},{"edges",edges},{"reflections",tx.reflections},
                  {"fresnel",rf::firstFresnelRadius(band,path.metres)},
                  {"pointLevel",path.pointLevel},{"directLevel",path.directLevel},{"totalLevel",path.signal},
                  {"delta",path.signal-path.directLevel},{"spread",path.spread},{"wavelength",rf::c0/band.frequency()*1.e-4},
                  {"txStorey",rf::storeyAt(tx.at.z)},{"rxStorey",storey},{"slabs",path.slabs},
                  {"slabLoss",path.slabLoss},{"rise",path.slabs*rf::storeyPitch/10.},
                  {"metres",path.metres},{"loss",path.wallLoss},{"hits",crossed},{"neighbors",interferers}};
    }
    std::stable_sort(list.begin(),list.end(),[](auto& a,auto& b){
        auto l=a.toMap(),r=b.toMap();
        if(flag(l,"available")!=flag(r,"available"))return flag(l,"available");
        return num(l,"signal")>num(r,"signal");
    });
    return list;
}
// Compare the return channel at the AP under the same test signal. Each
// candidate uses the packet engine's interference and carrier-sense rules.
// This only ranks candidates. The planner then replays real associations.
List Network::channels(int ap,int bandId,int width,const Map& forecast)const{
    auto it=devices.find(ap);if(it==devices.end()||it->second.type!="ap")return {};
    auto& d=it->second;
    auto local=d.radio.site(ap,d.node->x,d.node->y);
    previewSite(local,forecast);
    if(bandId)local.band.ghz=bandId;
    if(local.band.ghz==60)local.wifi6=true;
    if(width)local.band.width=width;
    auto wallsNow=barriers();auto all=radios();List rows;
    if(local.measured){
        auto it=std::find_if(all.begin(),all.end(),[&](const rf::Site& site){return site.id==ap;});
        const auto index=size_t(it-all.begin());
        if(it==all.end())all.push_back(local);
        local.streams=1;
        std::vector<rf::Path> paths(all.size());
        for(size_t j=0;j<all.size();++j)if(j!=index)
            paths[j]=rf::receive(all[j],local.at,wallsNow);
        for(int ch=1;ch<=233;++ch){
            local.band.channel=ch;
            if(!local.band.valid())continue;
            all[index]=local;
            // Reference power: last measured SISO sensitivity at this
            // channel width. No spatial multiplexing or hypothetical range.
            int top=local.wifi6?11:local.band.ghz==24?7:local.band.width==20?8:9;
            auto& probe=paths[index];
            probe.id=local.id;
            probe.signal=rf::sensitivity(local.band,top,local.wifi6);
            const auto nominal=rf::sample(0,{local},{probe},{},nullptr,false,local.power);
            const auto result=rf::sample(index,all,paths,wallsNow,nullptr,true,local.power);
            QStringList names;int waiting=0;
            for(const auto& other:result.neighbors){
                if(other.shared)++waiting;
                if(other.shared||other.contribution>0)names<<devices.at(other.id).name();
            }
            const double estimate=100.*result.phy*result.airtime/(nominal.phy*nominal.airtime);
            rows<<Map{{"channel",ch},{"center",local.band.frequency()},{"measured",true},
                      {"others",names.size()},{"names",names.join(", ")},{"defer",waiting},
                      {"rise",result.noise-result.floor},{"level",result.noise},
                      {"free",int(std::lround(100.*result.airtime))},{"reference",probe.signal},
                      {"score",std::clamp(int(std::lround(estimate)),0,100)}};
        }
        return rows;
    }
    // Preserve the scoring of legacy exercises.
    std::vector<rf::Path> reach;
    for(auto& peer:all)reach.push_back(rf::receive(peer,local.at,wallsNow));
    for(int n=1;n<=233;++n){
        rf::Band band=local.band;band.channel=n;if(!band.valid())continue;
        double penalty=0;int count=0;QStringList names;
        for(size_t j=0;j<all.size();++j){
            auto& neighbor=all[j];
            if(neighbor.id==ap||reach[j].signal<-92||!neighbor.utilization)continue;
            double overlap=band.overlap(neighbor.band);if(!overlap)continue;
            ++count;names<<devices.at(neighbor.id).name();
            double weight=band.channel==neighbor.band.channel?.55:1;
            penalty+=weight*neighbor.utilization*overlap*std::clamp((reach[j].signal+92)/35.,.02,1.);
        }
        rows<<Map{{"channel",n},{"center",band.frequency()},{"others",count},{"names",names.join(", ")},
            {"score",int(std::round(100/(1+penalty*10)))}};
    }
    return rows;
}

