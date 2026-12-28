#include "Bridge.h"

#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

namespace {
#include "FailoverTrace.inc"
}

Map Network::failover(const Map& doc,int wire,int from,int to,int seconds,std::shared_ptr<std::atomic_bool> cancelled,int family,int sampleMs){
    auto error=[](const QString& why){return Map{{"error",why}};};
    if(family!=0&&family!=4&&family!=6)return error("Выберите IPv4, IPv6 или автоматический выбор.");
    if(sampleMs!=100&&sampleMs!=500)return error("Выберите интервал 100 или 500 мс.");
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
    const auto target=a->peerAddress(*b);
    const bool ready4=!a->targetFor().isZero()&&!target.isZero()&&a->owns(target)<0;
    const auto target6=src->ipv6&&dst->ipv6?src->ipv6->peerAddress(*dst->ipv6):v6::Address{};
    const bool ready6=!target6.empty()&&!src->ipv6->primaryAddress().empty()&&!src->ipv6->owns(target6);
    if(!family)family=ready4?4:ready6?6:0;
    if(!family)return error("Проверьте адреса и выдачу DHCP. Нужны два разных IPv4 или два IPv6 за пределами fe80::/10.");
    if(family==4&&!ready4)return error("Нужны два разных IPv4. Проверьте адреса и выдачу DHCP.");
    if(family==6&&!ready6)return error("Для IPv6 нужны два разных готовых адреса. Проверьте DAD, SLAAC или DHCPv6. Адреса fe80:: для этого опыта не подходят.");
    if(!line->second.link->end[0]->owner->carrier(*line->second.link->end[0]))
        return error("На линии нет сигнала даже без обрыва. Проверьте питание и команды shutdown на обоих концах.");

    TestTrace trace(from,to,family==6);trace.install(net,target,target6);
    const int hz=1000/sampleMs;
    const int duration[]={3*hz,seconds*hz,std::clamp(seconds,8,45)*hz};
    const int count=duration[0]+duration[1]+duration[2];
    trace.rows.reserve(count);
    const auto start=net.engine.now();
    for(int phase=0;phase<3;++phase){
        if(phase)net.lineStatus(wire,phase==2);
        for(int i=0;i<duration[phase];++i){
            if(stopped())return {};
            trace.send(net,target,target6);
            if(!run(sampleMs*MS))return error(budget);
            if(trace.limited)return error("Слишком много копий пакетов. Проверьте петли и выберите более короткий опыт.");
        }
    }
    if(!run(responseWindow-sampleMs*MS))return error(budget);
    if(stopped())return {};
    if(trace.limited)return error("Достигнут предел переходов. Сократите время проверки.");
    List readings,paths,stats;int beforePath=-1,sparePath=-1,restoredPath=-1;
    auto pathIndex=[&](List ids){
        int i=int(paths.indexOf(QVariant(ids)));
        if(i<0){i=int(paths.size());paths.append(QVariant(ids));}
        return i;
    };
    int missing=0;bool used=false,hidden=false;
    for(int phase=0;phase<3;++phase){
        int received=0,overlap=0,firstSuccess=-1,stable=-1;
        double total=0;
        for(int i=0;i<duration[phase];++i){
            const auto& row=trace.rows[readings.size()];
            int startA=0,startB=0;
            auto forward=row.path(row.forward,startA),reverse=row.path(row.back,startB);
            int route=pathIndex(forward),answer=pathIndex(reverse);
            const double rtt=double(row.elapsed)/MS;
            const bool crossing=row.received&&phase<2&&row.sent+row.elapsed>start+(3+(phase==1?seconds:0))*SEC;
            if(row.received){
                ++received;total+=rtt;
                if(crossing)++overlap;
                else{
                    if(!phase){
                        beforePath=route;
                        used|=forward.contains(wire)||reverse.contains(wire);
                        hidden|=startA!=from||startB!=to;
                    }else if(phase==1)sparePath=route;
                    else restoredPath=route;
                    if(firstSuccess<0)firstSuccess=i;
                    if(stable<0)stable=i;
                }
            }else{
                stable=-1;++missing;
            }
            Map sample{{"phase",phase},{"time",double(readings.size()-duration[0])/hz},
                {"ok",row.received},{"rtt",rtt},{"path",route},{"returnPath",answer},
                {"forwardStart",startA},{"reverseStart",startB}};
            if(!row.received)sample["reason"]=row.diagnose(net,phase==1?wire:0,from,family==6);
            else if(crossing)
                sample["reason"]=phase?"Ответ пришёл уже после возврата линии.":"Ответ пришёл уже после обрыва.";
            readings<<sample;
        }
        stats<<Map{{"sent",duration[phase]},{"received",received},{"lost",duration[phase]-received},
                   {"overlap",overlap},{"mean",received?total/received:0.},{"first",firstSuccess<0?-1.:double(firstSuccess)/hz},
                   {"stable",stable<0?-1.:double(stable)/hz}};
    }
    auto outage=stats[1].toMap();
    QString summary;
    if(beforePath<0)summary="Связи не было ещё до обрыва. Сначала проверьте исходную сеть.";
    else if(!used&&hidden)summary="Виден только участок маршрута. По этим кадрам нельзя установить, использовалась ли выбранная линия.";
    else if(!used)summary="Проверочные пакеты изначально обходили эту линию. Выберите кабель на подсвеченном пути.";
    else if(sparePath<0&&num(outage,"overlap"))summary="Ответы пришли уже после возврата линии. Работа резерва не подтверждена.";
    else if(sparePath<0)summary="Во время обрыва ответов нет. За выбранное время резервный путь не появился.";
    else if(num(outage,"lost")==0&&num(outage,"overlap"))summary="Потерь нет. Часть ответов пришла уже после возврата линии.";
    else if(num(outage,"lost")==0)summary="Связь сохранилась. Все пробы получили ответ через резервный путь.";
    else if(outage["stable"].toDouble()<0)summary="Резерв работал нестабильно. Последняя проба во время обрыва не вернулась.";
    else summary="Стабильные ответы с отметки +"+QString::number(outage["stable"].toDouble(),'f',1).replace('.',',')+" с после обрыва.";
    if(beforePath>=0&&restoredPath<0)summary+=" После возврата линии связь не восстановилась.";
    return {{"wire",wire},{"from",from},{"to",to},{"seconds",seconds},{"summary",summary},
            {"family",family},{"sampleMs",sampleMs},{"timeoutMs",int(responseWindow/MS)},{"partial",hidden},
            {"target",family==6?qs(target6.str()):ipText(target)},{"stats",stats},{"readings",readings},{"paths",paths},{"lost",missing},{"used",used},
            {"initial",beforePath},{"alternate",sparePath},{"restored",restoredPath}};
}

void Bridge::experiment(int wire,int from,int to,int seconds,int family,int sampleMs){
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
    watcher->setFuture(QtConcurrent::run([doc=snapshot(),wire,from,to,seconds,flag,family,sampleMs](){
        return Network::failover(doc,wire,from,to,seconds,flag,family,sampleMs);
    }));
}
void Bridge::cancelExperiment(){
    if(!failureJob)return;
    failureJob->store(true);failureJob.reset();emit analyzingChanged();
}
