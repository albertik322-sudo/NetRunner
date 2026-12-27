#include "Bridge.h"

#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

namespace {
// Record only the ICMP exchange in the current measurement window. A MAC flood
// can create extra copies. Follow the actual parent of the frame delivered to
// the destination instead of treating every transmitted copy as a route hop.
struct TestHop {
    int wire=0,from=0,to=0,parent=0;
    bool reply=false,received=false;
    QString decision;
};

struct TestTrace {
    std::vector<TestHop> hops;
    std::map<std::pair<int,uint64_t>,int> pending;
    int source,target;
    int forward=0,back=0;
    bool reached=false,returned=false;

    TestTrace(int a,int b):source(a),target(b){}
    void reset(){
        hops.clear();pending.clear();
        forward=back=0;reached=returned=false;
    }
    void install(Network& net){
        for(auto& [key,cable]:net.cables)cable.link->lookup=[this,id=key](uint64_t seq){
            auto it=pending.find({id,seq});return it==pending.end()?0:it->second;
        };
        net.capture=[this,&net](int id,const FrameSight& sight){
            if(hops.size()>=2048)return;
            const auto& f=*sight.frame;
            if(f.size()<42)return;
            int offset=rd16(f.data()+12)==ETH_VLAN?18:14;
            if(f.size()<size_t(offset+28)||rd16(f.data()+offset-2)!=ETH_IPV4)return;
            auto p=f.data()+offset;
            if(p[9]!=PROTO_ICMP||(p[20]!=ICMP_ECHO&&p[20]!=ICMP_ECHOREPLY))return;
            auto& line=net.cables.at(id);
            int a=sight.dir?line.b:line.a,b=sight.dir?line.a:line.b;
            bool reply=p[20]==ICMP_ECHOREPLY;
            int parent=sight.parent;
            auto match=[&](int i){return i>0&&i<=int(hops.size())&&hops[i-1].to==a&&hops[i-1].reply==reply;};
            if(!match(parent)){
                // ARP completion may have released the packet in a later event.
                parent=0;
                for(int i=int(hops.size());i>0;--i)if(match(i)&&hops[i-1].received){parent=i;break;}
            }
            hops.push_back({id,a,b,parent,reply,false,{}});
            pending[{id,sight.serial}]=int(hops.size());
        };
        net.delivery=[this](int wire,uint64_t seq,const std::string& reason){
            auto it=pending.find({wire,seq});if(it==pending.end())return;
            int n=it->second;auto& leg=hops[n-1];pending.erase(it);
            leg.received=true;leg.decision=qs(reason);
            if(!leg.reply&&!reached){forward=n;reached=leg.to==target;}
            if(leg.reply&&!returned){back=n;returned=leg.to==source;}
        };
    }
    List path(int number) const{
        List ids;
        for(int i=number;i>0&&ids.size()<256;i=hops[i-1].parent){
            const auto& item=hops[i-1];
            ids.prepend(item.wire);
        }
        return ids;
    }
    QString diagnose(Network& net,int wire)const{
        int last=back?back:forward;
        if(!last){
            auto h=net.get(source)->host();
            if(std::none_of(h->ports.begin(),h->ports.end(),[&](auto& p){return h->carrier(*p);}))return "У отправителя нет активной линии.";
            if(!h->targetFor().v)return "У отправителя нет адреса IPv4.";
            return "Запрос не вышел из узла. Проверьте шлюз, ARP и доступность ближайшего порта.";
        }
        const auto& leg=hops[last-1];QString name=net.get(leg.to)->name();
        if(leg.decision.contains("ACL")||leg.decision.contains("TTL")||leg.decision.contains("не найден")||
           leg.decision.contains("не разрешает")||leg.decision.contains("отклонён"))return name+" · "+leg.decision;
        const auto& cable=net.cables.at(wire);
        if(!cable.link->signal&&(leg.to==cable.a||leg.to==cable.b))
            return name+" · Последний приём рядом с обрывом. Проверьте резервный путь.";
        if(reached&&!back)return "Запрос достиг цели, но ответ не вышел. Проверьте обратный маршрут и ARP.";
        return name+" · Дальше "+(back?"ответ":"запрос")+" не наблюдался в течение 0,5 с.";
    }
};
}

Map Network::failover(const Map& doc,int wire,int from,int to,int seconds,std::shared_ptr<std::atomic_bool> cancelled){
    auto error=[](const QString& why){return Map{{"error",why}};};
    if(seconds<1||seconds>180)return error("Длительность отключения от 1 до 180 секунд.");
    const auto stopped=[&](){return cancelled&&cancelled->load();};
    if(stopped())return {};
    Network net;
    if(!net.restore(doc))return error(net.error);
    auto line=net.cables.find(wire);
    if(line==net.cables.end()||line->second.kind=="wifi")return error("Выберите проводную линию.");
    auto src=net.get(from),dst=net.get(to);
    if(from==to||!src||!dst||!src->host()||!dst->host())return error("Выберите два разных конечных узла.");
    auto a=src->host(),b=dst->host();
    if(!a->powered||!b->powered)return error("Включите отправителя и получателя.");
    for(auto& [_,d]:net.devices){
        if(auto h=d.host())h->log={};
        if(auto r=d.router())r->log={};
        if(auto sw=d.sw())sw->log={};
    }
    net.lineStatus(wire,true);
    auto run=[&](Ns span){
        auto deadline=net.engine.now()+span;
        while(!stopped()&&net.engine.steps()<1'500'000){
            if(net.engine.runUntil(deadline,2000))return true;
        }
        return false;
    };
    const QString budget="Расчёт остановлен на пределе событий. Проверьте петли и рассылки в сети.";
    // Settle the control protocols before taking the first reference sample.
    if(!run(55*SEC))return error(budget);
    if(a->targetFor().isZero()||b->targetFor().isZero()||a->owns(a->peerAddress(*b))>=0)return error("Нужны два разных IPv4. Проверьте адреса и выдачу DHCP.");
    if(!line->second.link->end[0]->owner->carrier(*line->second.link->end[0]))
        return error("На линии нет сигнала даже без обрыва. Проверьте питание и команды shutdown на обоих концах.");

    TestTrace trace(from,to);trace.install(net);
    List readings,paths,stats;int beforePath=-1,sparePath=-1,restoredPath=-1;
    auto pathIndex=[&](List ids){
        int i=int(paths.indexOf(QVariant(ids)));
        if(i<0){i=int(paths.size());paths.append(QVariant(ids));}
        return i;
    };
    auto target=a->peerAddress(*b);
    const int duration[]={6,seconds*2,std::clamp(seconds*2,16,90)};
    int missing=0;bool used=false;
    for(int phase=0;phase<3;++phase){
        if(phase)net.lineStatus(wire,phase==2);
        int received=0,lastLoss=-1,firstSuccess=-1;
        double total=0;
        for(int i=0;i<duration[phase];++i){
            if(stopped())return {};
            trace.reset();
            uint16_t ident=a->nextIdent;
            a->ping(target,1);
            if(!run(500*MS))return error(budget);
            const auto& job=a->pings.at(ident);
            bool ok=job.received>0&&trace.reached&&trace.returned;
            auto forward=trace.path(trace.forward),reverse=trace.path(trace.back);
            int route=pathIndex(forward),answer=pathIndex(reverse);
            const double rtt=double(job.rttSum)/MS;
            if(ok){
                if(!phase){beforePath=route;used|=forward.contains(wire)||reverse.contains(wire);}
                else if(phase==1)sparePath=route;
                else restoredPath=route;
                ++received;total+=rtt;
                if(firstSuccess<0)firstSuccess=i;
            }else{
                lastLoss=i;++missing;
            }
            Map sample{{"phase",phase},{"time",(readings.size()-duration[0])*.5},
                {"ok",ok},{"rtt",rtt},{"path",route},{"returnPath",answer}};
            if(!ok)sample["reason"]=trace.diagnose(net,wire);
            readings<<sample;
        }
        stats<<Map{{"sent",duration[phase]},{"received",received},{"lost",duration[phase]-received},
                   {"mean",received?total/received:0.},{"first",firstSuccess*.5},
                   {"stable",lastLoss==duration[phase]-1?-1.:(lastLoss+1)*.5}};
    }
    auto outage=stats[1].toMap();
    QString summary;
    if(beforePath<0)summary="Связи не было ещё до обрыва. Сначала проверьте исходную сеть.";
    else if(!used)summary="Проверочные пакеты изначально обходили эту линию. Выберите кабель на подсвеченном пути.";
    else if(sparePath<0)summary="Во время обрыва ответов нет. За выбранное время резервный путь не появился.";
    else if(num(outage,"lost")==0)summary="Связь сохранилась. Все пробы получили ответ через резервный путь.";
    else if(outage["stable"].toDouble()<0)summary="Резерв работал нестабильно. Последняя проба во время обрыва не вернулась.";
    else summary="Связь восстановилась за "+QString::number(outage["stable"].toDouble(),'f',1).replace('.',',')+" с. Шаг проверки 0,5 с.";
    if(beforePath>=0&&restoredPath<0)summary+=" После возврата линии связь не восстановилась.";
    return {{"wire",wire},{"from",from},{"to",to},{"seconds",seconds},{"summary",summary},
            {"stats",stats},{"readings",readings},{"paths",paths},{"lost",missing},{"used",used},
            {"initial",beforePath},{"alternate",sparePath},{"restored",restoredPath}};
}

void Bridge::experiment(int wire,int from,int to,int seconds){
    cancelExperiment();
    auto flag=std::make_shared<std::atomic_bool>(false);
    failureJob=flag;
    emit analyzingChanged();
    auto watcher=new QFutureWatcher<Map>(this);
    connect(watcher,&QFutureWatcher<Map>::finished,this,[this,watcher,flag](){
        watcher->deleteLater();
        if(failureJob!=flag||flag->load())return;
        failureJob.reset();emit analyzingChanged();
        emit experimentReady(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run([doc=snapshot(),wire,from,to,seconds,flag](){
        return Network::failover(doc,wire,from,to,seconds,flag);
    }));
}
void Bridge::cancelExperiment(){
    if(!failureJob)return;
    failureJob->store(true);failureJob.reset();emit analyzingChanged();
}
