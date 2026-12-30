#include "Bridge.h"
#include "Ipv4Field.h"
#include <cmath>
#include <QSet>
#include <QSaveFile>
#include <QCryptographicHash>
#include <QUuid>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QJsonObject>
#include <QCoreApplication>
#include <QDateTime>
#include <QDataStream>

namespace {
QByteArray encode(const Map& doc){return QJsonDocument::fromVariant(doc).toJson(QJsonDocument::Compact);}
QString extended(QString file,QString ext){
    if(!file.isEmpty()&&!file.endsWith(ext,Qt::CaseInsensitive))file+=ext;
    return file;
}
void pushHistory(std::deque<QByteArray>& stack,const Map& doc){
    stack.push_back(qCompress(encode(doc),1));
    qsizetype size=0;
    for(auto& state:stack)size+=state.size();
    while(stack.size()>1&&(stack.size()>50||size>32*1024*1024)){
        size-=stack.front().size();
        stack.pop_front();
    }
}
}
Bridge::Bridge(QObject* parent,bool ephemeral,QString recoveryDir):QObject(parent),net_(std::make_unique<Network>()),ephemeral_(ephemeral){
    if(!ephemeral_){
        QDir dir(recoveryDir.isEmpty()?QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation):recoveryDir);
        dir.mkpath(".");
        courseDir=dir.filePath("Practice");
        dir.mkpath("Practice");
        readProgress();
        draftTimer.setSingleShot(true);
        draftTimer.setInterval(1300);
        connect(&draftTimer,&QTimer::timeout,this,[this](){checkpointLesson();});

        for(auto& file:dir.entryInfoList({"recovery.ntt","recovery-*.ntt"},QDir::Files|QDir::NoSymLinks,QDir::Time)){
            auto lock=std::make_unique<QLockFile>(file.absoluteFilePath()+".lock");
            lock->setStaleLockTime(0);
            if(!lock->tryLock())continue;
            recovery_=file.absoluteFilePath();recoveryLock=std::move(lock);
            break;
        }
        autoPath=dir.filePath("recovery-"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".ntt");
        autoLock=std::make_unique<QLockFile>(autoPath+".lock");
        autoLock->setStaleLockTime(0);autoLock->tryLock();
        connect(&backup,&QTimer::timeout,this,&Bridge::autosave);backup.start(15000);
    }
    connect(this,&Bridge::edited,this,&Bridge::scheduleDraft);
    connect(this,&Bridge::edited,this,&Bridge::invalidatePreview);
    connect(this,&Bridge::reset,this,&Bridge::invalidatePreview);
    connect(this,&Bridge::edited,this,&Bridge::closePlans);
    connect(this,&Bridge::reset,this,&Bridge::closePlans);
    connect(this,&Bridge::edited,this,&Bridge::cancelExperiment);
    connect(this,&Bridge::reset,this,&Bridge::cancelExperiment);
    bind();elapsed.start();connect(&clock,&QTimer::timeout,this,&Bridge::pump);
    if(!ephemeral_)clock.start(20);
}
void Bridge::bind(){
    net_->interrupted=[this](int wire){
        auto it=pendingFrames.lower_bound({wire,0});
        while(it!=pendingFrames.end()&&it->first.first==wire){
            int id=it->second;
            if(!records.empty()&&id>=records.front().serial&&id<=records.back().serial){
                auto& r=records[size_t(id-records.front().serial)];
                r.received=true;r.lost=true;r.decision="Связь прервалась до приёма кадра.";signalsPending=true;
            }
            it=pendingFrames.erase(it);
        }
    };
    net_->capture=[this](int wire,const FrameSight& s){observe(wire,s);};
    net_->delivery=[this](int wire,uint64_t seq,const std::string& msg){
        auto key=pendingFrames.find({wire,seq});if(key==pendingFrames.end())return;
        int id=key->second;pendingFrames.erase(key);
        if(!records.empty()&&id>=records.front().serial&&id<=records.back().serial){
            auto it=&records[size_t(id-records.front().serial)];
            it->decision=msg.empty()?"Кадр передан сетевому интерфейсу.":qs(msg);
            it->received=true;signalsPending=true;
            if(it->b==probeHost&&probeIdent>=0&&probeTiming.empty()&&!it->lost)finishProbe(*it);
            if(matches(*it)){
                deliveredId=it->serial;
                if(paced_&&++burst<=24)emit frame(wire,it->dir,it->protocol,it->serial);
            }
        }
    };
}
List Bridge::devices()const{return cache;}
List Bridge::links()const{return cableCache;}
uint64_t Bridge::fileVersion()const{
    uint64_t sum=0;
    for(auto& [_,d]:net_->devices)if(auto stack=d.servicesStack())sum+=stack->disk.revision+(d.station?d.station->revision:0);
    return sum;
}
void Bridge::recache(){
    fileRevision=fileVersion();
    cache=buildDevices();cableCache=buildLinks();status=dynamicState();
}
List Bridge::buildDevices()const{
    List list;
    for(auto& [id,d]:net_->devices){
        Map view{{"id",id},{"x",d.node->x},{"y",d.node->y},{"name",d.name()},{"power",d.node->powered},{"type",d.type}};
        view["modules"]=d.modules;
        if(d.ipv6&&!d.ipv6->ports.empty()){
            view["ipv6"]=true;
            int nic=-1;
            auto address=d.ipv6->primaryAddress(-1,&nic);
            if(!address.empty()){view["ip6"]=qs(address.str());view["nic6"]=nic;}
        }
        QStringList jacks;
        for(auto& p:d.node->ports){
            if(p->radio&&d.type=="ap")continue;
            if(auto r=d.router();r&&!r->wirePort(r->ifIndexOf(*p)))continue;
            jacks<<qs(p->name);
        }
        view["jacks"]=jacks;
        if(d.accessory()&&d.station)view["equipment"]=d.stationInfo(false);
        if(auto h=d.host())view["ip"]=ipText(h->targetFor());
        if(d.svi&&d.svi->host.ip.v)view["managed"]=ipText(d.svi->host.ip);
        if(d.monitor&&d.monitor->options.enabled)view["agent"]=true;
        if(d.perfEnabled)view["iperf"]=true;
        if(d.type=="ap"||d.radioClient()){
            view["wireless"]=d.radio.enabled;view["signal"]=d.radio.signal;view["radius"]=d.radio.radius;
            view["storey"]=d.radio.storey;
            view["band"]=d.radio.band;view["channel"]=d.radio.channel;view["rfWidth"]=d.radio.width;view["reflections"]=d.radio.reflections;view["frequency"]=d.radio.site(id,0,0).band.frequency();view["snr"]=d.radio.snr;
            view["measured"]=d.radio.measured;view["load"]=d.radio.load;view["wifi6"]=d.radio.wifi6;
            view["dbm"]=d.radio.power;view["rate"]=d.radio.mbps;view["loss"]=d.radio.loss;
            view["ssid"]=d.radio.ssid;view["ap"]=d.radio.ap;view["state"]=d.radio.state;
        }
        list<<view;
    }
    return list;
}
List Bridge::buildLinks()const{
    List list;for(auto& [id,c]:net_->cables)list<<c.data(true,net_->engine.now());return list;
}
Map Bridge::info(int id)const{
    if(auto d=net_->get(id))return d->data(true);
    if(net_->cables.count(id))return net_->cables.at(id).data(true,net_->engine.now());
    for(auto item:net_->notes)if(num(item.toMap(),"id")==id)return item.toMap();
    for(auto item:net_->walls)if(num(item.toMap(),"id")==id)return item.toMap();
    return {};
}
Map Bridge::treeInfo(int id,int vlan)const{
    const auto* d=net_->get(id);
    if(!d||d->type!="switch"||vlan<0||vlan>4094)return {};
    auto s=d->sw();
    if(vlan&&!s->vlans.count(uint16_t(vlan)))return {};
    auto tree=s->instance(uint16_t(vlan));if(!tree)return {};
    int key=tree->vid;
    bool local=tree->rootId==s->bridgeId(key);
    Mac mac;
    for(int i=0;i<6;++i)mac.b[i]=uint8_t(tree->rootId>>((5-i)*8));
    List ports;
    for(auto& pp:s->ports){
        auto p=pp.get();auto m=s->logical(p);
        if(!p->link||!s->treeMember(p,key))continue;
        bool active=s->carrier(*p)&&m;
        bool fault=m&&s->inconsistent(m,key);
        QString status=active?qs(stpStateName(s->portState(p,key))):m?"down":"pending";
        QString role=!active?"":fault?"Проверьте VLAN":tree->rootPort==m?"К корню":s->isDesignated(*tree,m)?"Назначен":"Резерв";
        ports<<Map{{"name",qs(p->name)},{"role",role},{"state",status},{"fault",fault},
                   {"cost",s->portCost(m?m:p,key)}};
    }
    return {{"vlan",key},{"isRoot",local},{"path",tree->rootPort?qs(tree->rootPort->name):QString()},
            {"root",QString::number(tree->rootId>>48)+" · "+qs(mac.str())},
            {"cost",tree->rootPathCost},{"priority",s->priorityFor(vlan)},{"ports",ports},
            {"separate",s->perVlan},{"custom",bool(s->priorities.count(vlan))}};
}
QString Bridge::output(int id)const{
    auto d=net_->get(id);if(!d)return {};
    if(d->apps&&d->apps->terminal.active){
        auto& term=d->apps->terminal;
        return qs(term.state)+(term.ask?"\n"+qs(term.proof)+"\nВведите yes, чтобы довериться этому ключу до выхода, или no для отмены.":"")+"\n"+qs(term.history);
    }
    return d->console;
}
QStringList Bridge::history(int id)const{
    auto d=net_->get(id);
    if(d&&d->apps&&d->apps->terminal.active){
        QStringList items;for(auto& command:d->apps->terminal.commands)items<<qs(command);return items;
    }
    return d?d->history:QStringList{};
}
void Bridge::clearOutput(int id){
    if(auto d=net_->get(id)){if(d->apps&&d->apps->terminal.active)d->apps->terminal.history.clear();else d->console.clear();emit tick();}
}
bool Bridge::exportOutput(QUrl file,int id){
    if(!net_->get(id)||output(id).isEmpty())return fail("Пока нет вывода для сохранения.");
    auto path=local(file);if(path.isEmpty())return fail("Укажите локальный файл.");
    if(!write(extended(path,".txt"),output(id).toUtf8()))return false;
    emit notice("Вывод терминала сохранён.");return true;
}
List Bridge::commandList(int id,QString prefix)const{
    List list;
    auto d=net_->get(id);if(!d||prefix.size()>2048||d->type=="ap")return list;
    auto line=prefix.simplified();
    if(!line.isEmpty()&&prefix.endsWith(' '))line+=' ';
    if(line.endsWith('?'))line.chop(1);
    QString help;
    if(d->cli)help=qs(d->cli->helpFor(line.toStdString()));
    else if(d->host())help=qs(hostCommand(*d->host(),"help"));
    else return {};
    QString lead=line.left(line.lastIndexOf(' ')+1);
    auto add=[&](QString command,QString brief,QString insert){
        if(!command.isEmpty())list<<Map{{"command",command},{"hint",brief},{"insert",insert}};
    };
    if(d->apps&&d->apps->terminal.active){
        for(QString cmd:{"help","hostname","whoami","ipconfig","show ip interface brief","show ip route","dir","exit"})
            if(cmd.startsWith(line.trimmed(),Qt::CaseInsensitive))add(cmd,"Удалённая консоль",cmd);
        return list;
    }
    if(d->host()||d->router()){
        auto extra=[&](QString cmd,QString hint){
            if(cmd.startsWith(line.trimmed(),Qt::CaseInsensitive))add(cmd,hint,cmd+" ");
        };
        extra("ssh","Войти по SSH · ssh student@10.0.0.1");
        extra("telnet","Открыть Telnet · telnet 10.0.0.1");
        extra("ftp","Передать файл · ftp 10.0.0.1 list");
        extra("ping -6","Связь по IPv6");
        if(d->host()){
            extra("curl -6","Открыть сайт по IPv6 · curl -6 -I https://portal.test");
            if(!d->accessory()){
                extra("iperf3 -s","Разрешить замеры скорости на этом узле");
                extra("iperf3 -c","Измерить скорость до сервера · iperf3 -c 10.0.0.2");
                extra("iperf3 --help","Параметры TCP, UDP, обратная передача и остановка");
            }
            extra("netstat -6","Порты, соединения и счётчики IPv6");
            extra("nslookup -6","Запросить запись AAAA · nslookup -6 portal.test");
            extra("nslookup -type=SRV","Найти порт службы · nslookup -type=SRV _sip._tcp.office.test");
            if(d->host()->kind==Node::Kind::Server){
                extra("sysctl net.ipv4.tcp_ecn","Проверить режим ECN для TCP");
                extra("sysctl -w net.ipv4.tcp_ecn=1","Предлагать ECN при новых соединениях");
            }
            extra("nslookup -norecurse","Спросить один DNS-сервер · nslookup -norecurse portal.test 192.0.2.53");
            if(d->host()->dnsServerOn)extra("dnsstat","Показать путь запроса и счётчики DNS");
        }
        extra(d->router()?"traceroute ipv6":"tracert -6","Проследить путь IPv6");
        extra(d->router()?"show ipv6 interface brief":"ipconfig /6","Адреса IPv6 на интерфейсах");
        extra(d->router()?"show ipv6 neighbors":"netsh interface ipv6 show neighbors","Таблица соседей NDP");
        extra("ping -6 -l","Задать размер данных IPv6 в байтах");
        extra("ping -6 -Q 0xB8","Проверить маркировку DSCP 46 в ответе IPv6");
        extra("show ipv6 mtu","MTU интерфейсов и известных путей");
        extra("show ipv6 traffic","Счётчики фрагментации IPv6");
        extra(d->router()?"show ipv6 route":"route print -6","Таблица маршрутов IPv6");
        if(d->router()){extra("show ipv6 dhcp binding","Кому выданы адреса");extra("ipv6 address","Задать IPv6 на выбранном интерфейсе");}
    }
    for(auto raw:help.split('\n',Qt::SkipEmptyParts)){
        auto text=raw.trimmed();
        if(text.startsWith('%')||text.isEmpty())continue;
        if(!d->cli){
            int pos=text.indexOf("  ");
            QString cmd=text.left(pos),hint=pos>=0?text.mid(pos).trimmed():QString();
            if(!cmd.startsWith(line,Qt::CaseInsensitive))continue;
            QString insert=cmd.section('[',0,0).section('<',0,0).trimmed();
            if(insert.contains('|'))insert=cmd.section(' ',0,0);
            add(cmd,hint,insert+' ');continue;
        }
        auto word=text.section(' ',0,0);
        auto hint=text.mid(word.size()).trimmed();
        if(text.startsWith("no shutdown")){word="no shutdown";hint=text.mid(word.size()).trimmed();}
        if(text.startsWith("do show")){word="do show";hint=text.mid(word.size()).trimmed();}
        if(word.startsWith('<')){
            if(lead.trimmed()=="interface"||lead.trimmed()=="int"){
                for(auto& p:d->node->ports)add(qs(p->name),"порт устройства",lead+qs(p->name)+" ");
            }else add(word,hint,{});
            continue;
        }
        add(word,hint,lead+word+" ");
    }
    return list;
}
QString Bridge::complete(int id,QString command)const{
    auto d=net_->get(id);if(!d||command.isEmpty())return command;
    if(!d->pendingLogin.isEmpty()||(d->apps&&d->apps->terminal.active))return command;
    if(d->cli)return qs(d->cli->complete(command.toStdString()));
    QStringList matches;
    if(d->host()&&d->host()->kind==Node::Kind::Server&&QStringLiteral("sysctl").startsWith(command,Qt::CaseInsensitive))
        matches<<"sysctl";
    for(QString word:{"ipconfig","curl","netstat","netsh","ss","route","arp","ping","tracert","nslookup","help","ntp","time","syslog","tftp","dir","type"})
        if(word.startsWith(command,Qt::CaseInsensitive))matches<<word;
    return matches.size()==1?matches.first()+" ":command;
}
QString Bridge::prompt(int id)const{
    auto d=net_->get(id);if(!d)return {};
    if(!d->pendingLogin.isEmpty())return "Учебный код>";
    if(d->apps&&d->apps->terminal.active){
        auto& t=d->apps->terminal;
        return QString(t.encryption?"SSH ":"Telnet ")+qs(t.peer.str())+">";
    }
    return d->cli?qs(d->cli->prompt()):"C:\\"+d->name()+">";
}
QString Bridge::config(int id)const{auto d=net_->get(id);return d?d->running():QString();}
QString Bridge::webPage(int id)const{auto d=net_->get(id);return d?d->web:QString();}
Map Bridge::fileData(int id,QString name)const{
    auto d=net_->get(id);if(!d||!d->servicesStack())return {};
    auto& files=d->servicesStack()->disk.files;
    auto it=files.find(name.toStdString());if(it==files.end())return {};
    auto bytes=QByteArray::fromStdString(it->second);
    bool binary=bytes.contains('\0')||!bytes.isValidUtf8();
    return {{"name",name},{"binary",binary},{"text",binary?QString():QString::fromUtf8(bytes)},{"size",bytes.size()}};
}
QString Bridge::logText(int id)const{
    auto d=net_->get(id);if(!d||!d->servicesStack())return {};
    return qs(d->servicesStack()->logText()).right(32000);
}
QString Bridge::clockText(int id)const{
    auto d=net_->get(id);if(!d||!d->servicesStack())return {};
    return qs(d->servicesStack()->clock.status(net_->engine.now()));
}
void Bridge::execute(int id,QString command){
    emit operation("terminal",id);
    auto d=net_->get(id);if(!d)return;
    if(!d->node->powered){fail("Сначала включите питание устройства.");return;}
    if(d->type=="ap"){d->append(d->running());emit tick();return;}
    if(command.size()>8192){fail("Команда слишком длинная.");return;}
    auto before=snapshot();
    for(auto raw:command.split('\n')){
        if(raw.trimmed().isEmpty())continue;
        if(d->terminalApps(raw))continue;
        if((raw.trimmed().compare("cls",Qt::CaseInsensitive)==0||raw.trimmed()=="clear screen")&&(!d->cli||raw.trimmed()!="cls")){
            d->console.clear();continue;
        }
        if(!raw.endsWith('?')&& (d->history.empty()||d->history.back()!=raw)){
            d->history<<raw;
            if(d->history.size()>100)d->history.removeFirst();
        }
        d->append(prompt(id)+" "+raw);
        if(d->terminalPerf(raw)||d->terminal6(raw))continue;
        auto cmd=raw.toStdString();
        std::vector<std::pair<Port*,bool>> connected;
        if(d->cli)for(auto& port:d->node->ports)if(port->link)connected.emplace_back(port.get(),port->up);
        QString text=qs(d->cli?d->cli->execute(cmd):hostCommand(*d->host(),cmd));
        if(!d->cli&&(raw.trimmed()=="?"||raw.trimmed().compare("help",Qt::CaseInsensitive)==0))
        {
            text+="ipv6 help  IPv6, ping -6, nslookup -6, curl -6, netstat -6\n";
            if(!d->accessory())text+="iperf3 --help  Измерение скорости по TCP и UDP между узлами схемы\n";
        }
        d->ensureLdp();
        if(d->ipv6)d->ipv6->linksChanged();
        if(d->monitor)d->monitor->linksChanged();
        for(auto [port,wasUp]:connected)if(port->up!=wasUp)net_->peerChanged(id,port->link);
        if(!Network::validName(d->name())){
            d->node->hostname=str(before.value("devices").toList().at(std::distance(net_->devices.begin(),net_->devices.find(id))).toMap(),"name").toStdString();
            if(d->cli)d->cli->hostname=d->node->hostname;
            text="% Недопустимое имя.";
        }
        d->append(text);
    }
    commit(before);emit tick();
}
QString Bridge::newProxyUser()const{return QUuid::createUuid().toString(QUuid::WithoutBraces);}
List Bridge::proxyServers(int id)const{
    List nearby,others;
    auto d=net_->get(id);if(!d||!d->host())return {};
    for(auto& [key,device]:net_->devices){
        if(key==id||!device.host()||!device.node->powered)continue;
        auto& p=device.host()->webProxy.profile;
        if(!p.is(proxy::Mode::Server))continue;
        for(int i=0;i<device.host()->adapterCount();++i){
            auto a=device.host()->adapter(i).ip;
            if(!a.v)continue;
            int k=d->host()->egress(a);
            auto& out=k>=0&&d->host()->adapter(k).subnet(a)?nearby:others;
            out<<Map{{"id",key},{"name",device.name()},{"relay",ipText(a)},{"port",p.port},{"uuid",qs(proxy::userString(p.user))}};
        }
    }
    nearby.append(others);return nearby;
}
Map Bridge::webStatus(int id)const{
    auto d=net_->get(id);if(!d)return {};
    auto m=d->webStatus;
    m.insert({{"back",d->visitIndex>0},{"forward",d->visitIndex+1<d->visits.size()}});
    return m;
}
void Bridge::navigate(int id,int delta){
    auto d=net_->get(id);
    if(!d||!d->host()||!d->node->powered||delta<-1||delta>1)return;
    auto next=d->visitIndex+delta;
    if(next<0||next>=d->visits.size())return;
    d->visitIndex=next;d->request(d->visits[next],false);emit tick();
}
void Bridge::browse(int id,QString url){
    emit operation("browser",id);
    if(auto d=net_->get(id)){
        if(!d->node->powered){fail("Включите питание устройства.");return;}
        d->request(url.trimmed());emit tick();
    }
}
void Bridge::commit(Map before){
    auto after=snapshot();
    if(before!=after){
        net_->syncWireless();status.clear();
        pushHistory(past,std::move(before));future.clear();dirty_=encode(after)!=saved;
        backupDue=dirty_;if(!dirty_)discardRecovery();recache();emit changed();emit edited();
    }
}
bool Bridge::replace(Map doc){
    auto candidate=std::make_unique<Network>();
    if(!candidate->restore(doc))return fail(candidate->error);
    // The studio's installed switch and access point predate the two new
    // workstations. Converge their existing link before starting the lesson.
    // The real STP timers still apply to every subsequent edit.
    if(num(candidate->lesson,"code")==33&&candidate->devices.size()==6&&knownLesson(candidate->lesson)==33){
        auto sw=candidate->get(3),ap=candidate->get(4);
        if(sw&&sw->sw()&&ap&&ap->type=="ap"){
            bool connected=false;
            for(const auto& [_,line]:candidate->cables)
                if((line.a==3&&line.b==4)||(line.a==4&&line.b==3))connected=true;
            if(connected)candidate->engine.runUntil(candidate->engine.now()+35*SEC,50000);
        }
    }
    net_=std::move(candidate);bind();status.clear();clearEvents();lastUi=0;resetPacing();elapsed.restart();
    probeHost=probePeer=0;probeIdent=-1;previousEcho=previousRtt=probeBegan=0;probeTiming.clear();filterProtocol.clear();filterWire=0;setTraceMask({});
    recache();emit tick();return true;
}
bool Bridge::load(Map doc,QString file,QString preset){
    if(!replace(doc))return false;
    preset_=std::move(preset);
    paced_=false;hold=0;initial=snapshot();saved=encode(initial);file_=file;dirty_=false;
    studySteps.clear();draftPending=false;diskDigest.clear();diskConflict=false;
    draftBase=net_->lesson.contains("code")?draftRevision(bestResult()):QByteArray{};
    draftTimer.stop();past.clear();future.clear();play(true,1);emit changed();emit progressChanged();emit reset();return true;
}
void Bridge::undo(bool forward){
    emit operation(forward?"redo":"undo",0);
    auto& from=forward?future:past;auto& to=forward?past:future;
    if(from.empty())return;
    auto before=snapshot();
    auto doc=QJsonDocument::fromJson(qUncompress(from.back())).toVariant().toMap();
    // Reading a hint is independent of edits to the diagram.
    auto task=doc.value("lesson").toMap(),now=lesson();
    if(task.value("rules")==now.value("rules")&&!task.empty()){
        for(auto name:{"used","inspected"})if(now.contains(name))task[name]=now.value(name);
        doc["lesson"]=task;
    }
    if(!replace(doc))return;
    pushHistory(to,before);from.pop_back();dirty_=encode(snapshot())!=saved;
    studySteps.clear();
    backupDue=dirty_;if(!dirty_)discardRecovery();emit changed();emit progressChanged();emit edited();emit reset();emit notice(forward?"Изменение повторено":"Изменение отменено");
}
int Bridge::add(QString type,double x,double y){
    emit operation("addDevice",0);
    auto before=snapshot();int id=net_->add(type,x,y);
    if(id<0){failNet();return id;}
    // New radios in an open workspace use the measured profile. Old documents
    // and exercises retain their own saved calibration, including during undo.
    if(type=="ap"&&net_->lesson.isEmpty()){
        auto& radio=net_->get(id)->radio;
        radio.measured=true;
        radio.radius=int(std::lround(radio.site(id,x,y).radius()));
    }
    commit(before);return id;
}
int Bridge::annotate(QString text,double x,double y,double w,double h){
    auto before=snapshot();int id=net_->note(text,x,y,0,w,h);if(id<0)failNet();else commit(before);return id;
}
int Bridge::connectPorts(int a,QString pa,int b,QString pb,QString kind,double length,bool fixed){
    emit operation("connect",a);
    auto before=snapshot();int id=net_->link(a,pa,b,pb,kind,0,length,fixed);
    if(id<0)failNet();else commit(before);return id;
}
bool Bridge::setCableLength(int id,bool fixed,double length){
    auto before=snapshot();
    if(!net_->setCableLength(id,fixed,length))return failNet();
    emit operation("cableLength",id);
    commit(before);
    return true;
}
bool Bridge::applyAirPlan(Map changes){
    emit operation("applyRadio",0);
    if(changes.isEmpty()||changes.size()>2048)return fail("Измените параметры радио в измерителе.");
    std::map<int,Radio> ready;
    for(auto it=changes.cbegin();it!=changes.cend();++it){
        int id=it.key().toInt();auto d=net_->get(id);
        bool ap=d&&d->type=="ap";
        if(!d||(!ap&&!d->radioClient())||QString::number(id)!=it.key())
            return fail("Устройство больше недоступно для настройки радио.");
        auto delta=it.value().toMap();auto cfg=d->radio.data(false);
        if(delta.empty())return fail("Проверьте параметры радиомодуля.");
        for(auto p=delta.cbegin();p!=delta.cend();++p){
            if(p.key()=="dbm")cfg["powerDbm"]=p.value();
            else if(p.key()=="storey")cfg["storey"]=p.value();
            else if(ap&&p.key()=="rfWidth")cfg["width"]=p.value();
            else if(ap&&(p.key()=="channel"||p.key()=="band"||p.key()=="load"||
                        p.key()=="measured"||p.key()=="reflections"))cfg[p.key()]=p.value();
            else return fail("В измерителе можно изменить только параметры радиоканала.");
        }
        if(ap){
            rf::Band band{num(cfg,"band",-1),num(cfg,"channel",-1),num(cfg,"width",-1)};
            if(!band.valid()||num(cfg,"load",-1)<0)return fail("Проверьте номер канала и ширину полосы.");
            if(band.ghz==60)cfg["wifi6"]=true;
            if(cfg["reflections"].typeId()!=QMetaType::Bool)return fail("Проверьте настройку отражений.");
        }
        auto next=d->radio;
        auto error=next.set(cfg,ap);
        if(!error.isEmpty())return fail(error);
        if(cfg==d->radio.data(false))continue;
        const auto& old=d->radio;
        // A gain adjustment alone does not require re-authenticating a
        // working station. syncWireless will still detach an unreachable one.
        if(old.band==next.band&&old.channel==next.channel&&old.width==next.width&&old.wifi6==next.wifi6){
            next.generation=old.generation;
            next.association=old.association;
        }
        ready.emplace(id,std::move(next));
    }
    auto before=snapshot();
    for(auto& [id,radio]:ready)net_->get(id)->radio=std::move(radio);
    commit(std::move(before));
    return true;
}
int Bridge::wall(Map spec){
    emit operation("wall",spec.value("id").toInt());
    auto before=snapshot();int id=num(spec,"id");
    int n=net_->setWall(spec,id,id>0);
    if(n<1)failNet();else commit(before);return n;
}
void Bridge::moveItems(List items){
    emit operation("move",int(items.size()));
    auto before=snapshot();
    for(auto item:items){
        auto m=item.toMap();int id=num(m,"id");
        double x=qBound(-50000.,m["x"].toDouble(),50000.),y=qBound(-50000.,m["y"].toDouble(),50000.);
        if(auto d=net_->get(id)){d->node->x=x;d->node->y=y;}
        else if(info(id).contains("material")){
            auto spec=info(id);
            double dx=spec["x2"].toDouble()-spec["x"].toDouble(),dy=spec["y2"].toDouble()-spec["y"].toDouble();
            spec["x"]=x;spec["y"]=y;spec["x2"]=x+dx;spec["y2"]=y+dy;
            if(net_->setWall(spec,id,true)<0)failNet();
        }
        else for(auto& n:net_->notes){
            auto obj=n.toMap();if(num(obj,"id")!=id)continue;
            obj["x"]=x;obj["y"]=y;n=obj;break;
        }
    }
    // Measure after both endpoints of a group have moved.
    net_->measureLinks();
    commit(before);
}
void Bridge::removeItems(List ids){
    emit operation("remove",int(ids.size()));
    auto before=snapshot();for(auto id:ids)net_->remove(id.toInt());commit(before);
}
Map Bridge::selectionDoc(List ids)const{
    const auto doc=snapshot();
    auto result=doc;
    result["lesson"]=Map{};
    QSet<int> selection;
    for(auto raw:ids)selection.insert(raw.toInt());
    for(QString key:{"devices","notes","walls","cables"}){
        List selected;
        for(auto raw:doc[key].toList()){
            auto m=raw.toMap();
            if(key=="cables"?selection.contains(num(m,"a"))&&selection.contains(num(m,"b")):selection.contains(num(m,"id")))selected<<raw;
        }
        result[key]=selected;
    }
    return result;
}
bool Bridge::copySelection(List ids){
    auto doc=selectionDoc(ids);
    if(doc["devices"].toList().isEmpty()&&doc["notes"].toList().isEmpty()&&doc["walls"].toList().isEmpty())return false;
    clipboard=std::move(doc);pasteIndex=0;
    emit notice("Объекты скопированы. Для вставки нажмите Ctrl+V.");return true;
}
List Bridge::pasteSelection(){
    if(clipboard.empty())return {};
    int next=pasteIndex+1;
    auto result=insert(clipboard,60*next,80*next);
    if(!result.empty())pasteIndex=next;
    return result;
}
List Bridge::duplicate(List ids){
    return insert(selectionDoc(ids),60,80);
}
List Bridge::insert(const Map& doc,double dx,double dy){
    auto before=snapshot();std::map<int,int> remap;List result;
    auto rollback=[&](QString reason){
        for(auto id:result)net_->remove(id.toInt());
        fail(reason);return List{};
    };
    bool resetAddresses=false;
    for(auto raw:doc["devices"].toList()){
        auto data=raw.toMap();
        int n=net_->add(str(data,"type"),data["x"].toDouble()+dx,data["y"].toDouble()+dy);
        if(n<1)return rollback(net_->error);
        remap[num(data,"id")]=n;result<<n;
        auto& d=*net_->get(n);
        auto copyName=d.name();
        if(d.host()){
            resetAddresses|=!str(data,"ip").isEmpty();
            auto err=d.configureHost({{"prefix",24},{"dhcp",flag(data,"dhcp")},{"metric",data.value("metric",10)}},false);
            for(auto entry:data["adapters"].toList()){
                auto values=entry.toMap();
                if(!err.isEmpty())break;
                resetAddresses|=!str(values,"ip").isEmpty();
                d.addModule();
                err=d.configureHost({{"port",qs(d.host()->nic(d.modules).name)},{"prefix",24},{"dhcp",flag(values,"dhcp")},{"metric",values["metric"]}},false);
            }
            if(err.isEmpty()&&d.type=="server")err=d.services(data["services"].toMap());
            if(err.isEmpty()&&!d.restoreHostOptions(data))return rollback("Не удалось перенести сетевые настройки узла.");
            if(err.isEmpty()&&data.contains("equipment")){
                auto values=data["equipment"].toMap();values["action"]="settings";err=d.stationAction(values);
            }
            if(err.isEmpty()&&data.contains("proxy"))err=d.configureProxy(data["proxy"].toMap());
            if(!err.isEmpty())return rollback(err);
        }else{
            if(d.type!="ap")for(int k=0;k<num(data,"modules");++k)d.addModule();
            auto err=d.type=="ap"?QString():Network::configure(d,str(data,"config"));
            if(err.isEmpty()&&data.contains("screen"))err=d.setScreen(data["screen"].toMap());
            if(!err.isEmpty())return rollback(err);
            d.node->hostname=copyName.toStdString();if(d.cli)d.cli->hostname=copyName.toStdString();
        }
        if(data.contains("radio")){
            auto err=d.radio.set(data["radio"].toMap(),d.type=="ap");
            if(!err.isEmpty())return rollback(err);
            if(d.radioClient()&&d.radio.enabled){d.host()->nic().name="wlan0";d.host()->nic().radio=true;}
        }
        if(data.contains("monitoring")){
            auto config=data["monitoring"].toMap();config["action"]="settings";
            if(d.sw()){config["ip"]="";config["gateway"]="";config["enabled"]=false;config["receiver"]=false;resetAddresses=true;}
            if(auto err=d.setMonitoring(config);!err.isEmpty())return rollback(err);
        }
        if(data.contains("applications")){
            auto config=data["applications"].toMap();config["action"]="settings";
            if(auto err=d.configureApps(config);!err.isEmpty())return rollback(err);
        }
        if(data.contains("ipv6")){
            auto cfg=data["ipv6"].toMap();
            if(d.host()){
                List keep;
                for(auto it:cfg["ports"].toList()){
                    auto port=it.toMap();
                    if(num(port,"mode")==v6::Manual){resetAddresses=true;continue;}
                    keep<<port;
                }
                cfg["ports"]=keep;cfg["routes"]=List{};
            }
            if(auto err=d.restore6(cfg);!err.isEmpty())return rollback(err);
        }
        if(flag(data,"iperf")){
            d.perfEnabled=true;
            if(!d.syncPerf())return rollback("Не удалось перенести приём iPerf3 на копию устройства.");
        }
        if(auto stack=d.servicesStack()){
            for(auto raw:data["files"].toList()){
                auto file=raw.toMap();
                stack->disk.write(str(file,"name").toStdString(),QByteArray::fromBase64(str(file,"bytes").toLatin1()).toStdString());
            }
        }
        if(!flag(data,"power"))d.power(false);
    }
    for(auto raw:doc["notes"].toList()){
        auto m=raw.toMap();
        int n=net_->note(str(m,"text"),m["x"].toDouble()+dx,m["y"].toDouble()+dy,0,m["w"].toDouble(),m["h"].toDouble());
        if(n<=0)return rollback(net_->error);
        result<<n;
    }
    for(auto raw:doc["walls"].toList()){
        auto m=raw.toMap();
        for(QString key:{"x","x2"})m[key]=m[key].toDouble()+dx;
        for(QString key:{"y","y2"})m[key]=m[key].toDouble()+dy;
        int n=net_->setWall(m);if(n<=0)return rollback(net_->error);
        result<<n;
    }
    for(auto raw:doc["cables"].toList()){
        auto m=raw.toMap();int a=num(m,"a"),b=num(m,"b");
        int key=net_->link(remap[a],str(m,"pa"),remap[b],str(m,"pb"),str(m,"kind"),0,m["length"].toDouble(),flag(m,"fixed"));
        if(key<=0)return rollback(net_->error);
        if(m.contains("physical")&&!net_->setPhysical(key,m["physical"].toMap()))return rollback(net_->error);
        if(flag(m,"cut"))net_->lineStatus(key,false);
    }
    commit(before);
    if(resetAddresses)emit notice("Копия создана. Статические адреса конечных узлов сброшены во избежание конфликтов.");
    return result;
}
bool Bridge::configure(int id,Map v){
    QString op=str(v,"op"),err;auto before=snapshot();auto d=net_->get(id);
    static const QStringList actionCodes=QStringLiteral("apps config dot1q file firewall host iperf ipv6 line loopback module mpls name note port power protection protocol proxy radio route services snmp station switching title utility").split(' ');
    emit operation(actionCodes.contains(op)?"configure-"+op:QStringLiteral("configure"),id);
    if(op=="physical"){
        if(!net_->setPhysical(id,v))return failNet();
        commit(before);return true;
    }
    if(op=="line"){
        if(v.value("enabled").typeId()!=QMetaType::Bool)return fail("Укажите состояние линии.");
        if(!net_->lineStatus(id,flag(v,"enabled")))return failNet();
    }else if(op=="title"){
        auto title=str(v,"title");if(title.isEmpty()||title.size()>120)return fail("Введите название схемы.");
        net_->title=title;
    }else if(op=="note"){
        auto text=str(v,"text");if(text.isEmpty()||text.size()>300)return fail("Введите от 1 до 300 символов.");
        for(auto& item:net_->notes){
            auto m=item.toMap();if(num(m,"id")!=id)continue;
            m["text"]=text;
            if(m["w"].toDouble()>0){
                int w=num(v,"w"),h=num(v,"h");
                if(w<100||w>5000||h<80||h>5000)return fail("Размер области от 100 × 80 до 5000 × 5000.");
                m["w"]=w;m["h"]=h;
            }
            item=m;break;
        }
    }else if(!d)return fail("Устройство больше не существует.");
    else if(op=="name"){
        auto name=str(v,"name");
        if(!Network::validName(name))return fail("До 31 символа. Используйте буквы, цифры, дефис, точку или подчёркивание.");
        d->node->hostname=name.toStdString();if(d->cli)d->cli->hostname=d->node->hostname;
    }else if(op=="power"){
        d->power(!d->node->powered);net_->linksChanged(id);
        for(auto& [_,c]:net_->cables)if(c.a==id||c.b==id){net_->flushLine(c);net_->linksChanged(c.a==id?c.b:c.a);}
    }else if(op=="radio"&&(d->type=="ap"||d->radioClient())){
        if(d->host()&&d->host()->nic().link&&!d->host()->nic().radio&&flag(v,"enabled"))
            return fail("Отключите Ethernet-кабель ноутбука, прежде чем выбрать Wi-Fi.");
        const auto previous=d->radio.data(false);
        const auto previousLog=d->radio.association;
        err=d->radio.set(v,d->type=="ap");
        if(!err.isEmpty())return fail(err);
        if(d->host()){
            auto& nic=d->host()->nic();nic.name=d->radio.enabled?"wlan0":"eth0";nic.radio=d->radio.enabled;
        }
        // A changed configuration is synchronized once by commit(). Only
        // an explicit retry of the same settings needs an extra refresh.
        auto changedRadio=d->radio.data(false),oldRadio=previous;
        if(changedRadio==previous){net_->syncWireless();recache();emit changed();}
        else{
            // A local MAC policy does not change SSID, carrier or credentials.
            for(auto key:{"rtsThreshold","trustDscp"}){changedRadio.remove(key);oldRadio.remove(key);}
            if(changedRadio==oldRadio){--d->radio.generation;d->radio.association=previousLog;}
        }
    }else if(op=="file"&&d->servicesStack()){
        auto& disk=d->servicesStack()->disk;
        auto name=str(v,"name").toStdString();
        if(flag(v,"remove")){
            if(!disk.files.erase(name))return fail("Такого файла нет на устройстве.");
            ++disk.revision;
        }else if(!disk.write(name,v["text"].toString().toStdString()))
            return fail("Нужны имя без пробелов и разделителей пути, файл до 64 КБ и свободное место на диске (256 КБ).");
    }else if(op=="module"){
        if(d->radioClient()||d->type=="ap"||d->modules>=4||d->node->powered)return fail("Выключите питание и проверьте наличие свободного слота.");
        d->addModule();
    }else if(op=="host")err=d->configureHost(v);
    else if(op=="switching"||op=="dot1q"){
        err=d->layerSettings(v);
        if(err.isEmpty())net_->linksChanged(id);
    }
    else if(op=="protection")err=d->protect(v);
    else if(op=="protocol"&&str(v,"kind")=="dhcp")err=net_->configureDhcp(id,v);
    else if(op=="protocol"&&str(v,"kind")=="tunnel")err=net_->configureTunnel(id,v);
    else if(op=="protocol"&&d->router())err=d->configureProtocol(v);
    else if(op=="services")err=d->services(v);
    else if(op=="mpls")err=d->configureProvider(v);
    else if(op=="snmp")err=d->setMonitoring(v);
    else if(op=="apps")err=d->configureApps(v);
    else if(op=="iperf")err=d->speedAction(v);
    else if(op=="ipv6")err=d->configure6(v);
    else if(op=="firewall")err=d->setScreen(v);
    else if(op=="station")err=d->stationAction(v);
    else if(op=="utility")err=d->utility(v);
    else if(op=="proxy")err=d->configureProxy(v);
    else if(op=="config"&&d->cli){
        auto doc=before;auto list=doc["devices"].toList();
        for(auto& item:list){
            auto m=item.toMap();if(num(m,"id")!=id)continue;
            m["config"]=v["text"];item=m;
        }
        doc["devices"]=list;
        if(!replace(doc))return false;
        d=net_->get(id);
    }else if(op=="loopback"&&d->router()){
        int number=num(v,"number",-1);
        if(d->router()->loopbackPort(number)<0)return fail("Укажите номер Loopback от 0 до 65535. На маршрутизаторе может быть до 128 интерфейсов.");
        net_->linksChanged(id);
    }else if(op=="wanLease"&&d->router()){
        int i=portIndex(*d->node,str(v,"port").toStdString());
        if(!d->router()->wan.count(i))return fail("Включите получение адреса по DHCP на выбранном порту.");
        if(!d->router()->leaseAction(i,flag(v,"renew")))return fail("Проверьте кабель и состояние порта.");
        refresh();return true;
    }else if(op=="port"&&d->cli){
        int index=portIndex(*d->node,str(v,"port").toStdString());if(index<0)return fail("Выберите порт.");
        auto p=d->node->ports[index].get();
        if(auto r=d->router()){
            auto ip=str(v,"ip"),helper=str(v,"helper");int prefix=num(v,"prefix",-1);
            auto& inGre=r->ifaces[index];
            bool client=flag(v,"dhcp");
            int distance=num(v,"leaseDistance",inGre.leaseDistance);
            if(client){
                if(!r->wanPort(index))return fail("Для DHCP нужен порт Ethernet в общей таблице или подынтерфейс с тегом VLAN.");
                if(distance<1||distance>254)return fail("Задайте дистанцию маршрута DHCP от 1 до 254.");
                if(!helper.isEmpty()||flag(v,"trustCircuit"))return fail("Выберите либо клиента DHCP, либо пересылку запросов.");
                ip.clear();prefix=24;
            }
            if(inGre.gre&&(address(ip)!=inGre.ip||(inGre.ip.v&&prefix!=inGre.prefixLen)))
                return fail("Измените адрес в разделе «VPN · туннели площадок».");
            if(r->ifaces[index].loopback&&(prefix!=32||!helper.isEmpty()||num(v,"nat")))
                return fail("Для Loopback нужна маска /32 без NAT и DHCP Relay.");
            if(prefix<1||prefix>32)return fail("Префикс должен быть от 1 до 32.");
            if(!ip.isEmpty()&&!ipv4FieldError(ip,prefix).isEmpty())return fail(ipv4FieldError(ip,prefix));
            if(!r->ifaces[index].vrf.empty()&&(!helper.isEmpty()||num(v,"nat")))return fail("Для интерфейса в VRF не включайте NAT или пересылку DHCP.");
            if(!helper.isEmpty()&&!ipv4FieldError(helper,32).isEmpty())return fail("Проверьте адрес DHCP-сервера.");
            for(auto& in:r->ifaces)if(&in!=&r->ifaces[index]&&in.vrf==r->ifaces[index].vrf&&!in.ip.isZero()&&!ip.isEmpty()&&
               !((in.ip.v^address(ip).v)&maskBits(std::min(prefix,in.prefixLen))))return fail("Сеть пересекается с сетью другого интерфейса.");
            if(flag(v,"trustCircuit")&&(r->ifaces[index].loopback||!r->ifaces[index].vrf.empty()))
                return fail("Для опции 82 выберите физический порт или подынтерфейс в общей таблице.");
            r->ifaces[index].helper=address(helper);
            if(client){
                inGre.leaseDistance=distance;
                if(!r->useDhcp(index))return fail("Не удалось включить клиента DHCP на выбранном порту.");
            }else r->setIp(index,address(ip),ip.isEmpty()?0:prefix);
            if(v.contains("trustCircuit"))r->ifaces[index].relayTrusted=flag(v,"trustCircuit");
            r->natInside.erase(index);r->natOutside.erase(index);
            if(num(v,"nat")==1)r->natInside.insert(index);else if(num(v,"nat")==2)r->natOutside.insert(index);
        }else if(auto sw=d->sw()){
            auto cfg=sw->portCfg[p];int vlan=num(v,"vlan");
            if(vlan<1||vlan>4094)return fail("Укажите номер VLAN от 1 до 4094.");
            if(v.contains("dynamic")){
                cfg.dynamic=str(v,"dynamic").toStdString();
                if(!cfg.dynamic.empty()&&cfg.dynamic!="desirable"&&cfg.dynamic!="auto")return fail("Проверьте режим DTP.");
                if(!cfg.dynamic.empty())cfg.nonegotiate=false;
            }
            if(v.contains("voice")){
                int voice=num(v,"voice",-1);
                if(voice<0||voice>4094)return fail("Укажите голосовую VLAN от 1 до 4094 или 0, чтобы отключить её.");
                if(voice&&!sw->vlans.count(voice))return fail("Сначала создайте голосовую VLAN в разделе «Коммутация».");
                cfg.voice=uint16_t(voice);
            }
            if(v.contains("nonegotiate"))cfg.nonegotiate=flag(v,"nonegotiate")&&cfg.dynamic.empty();
            if(flag(v,"secure")&&v.contains("maximum")){
                int maximum=num(v,"maximum",-1);
                auto reaction=str(v,"violation");
                if(maximum<1||maximum>128)return fail("Укажите лимит от 1 до 128 MAC-адресов.");
                if(!QStringList{"protect","restrict","shutdown"}.contains(reaction))return fail("Выберите реакцию на чужой MAC.");
                cfg.maximum=maximum;cfg.violation=reaction.toStdString();cfg.sticky=flag(v,"sticky");
                if(flag(v,"forget"))cfg.learned=cfg.configuredMac;
                if(int(cfg.learned.size())>maximum)return fail("Уже выучено больше адресов. Увеличьте лимит или очистите список.");
            }
            if(v.contains("channelMode")){
                auto mode=str(v,"channelMode");
                int group=mode.isEmpty()?0:num(v,"group",-1);
                if(!mode.isEmpty()&&(group<1||group>64))return fail("Укажите группу EtherChannel от 1 до 64.");
                cfg.group=uint16_t(group);cfg.channelMode=mode.toStdString();
                if(!SwitchL2::ieee(cfg.channelMode)){cfg.lacpPriority=32768;cfg.lacpFast=false;}
            }
            if(v.contains("storm")){
                int limit=num(v,"storm",-1);
                if(limit<0||limit>10000000)return fail("Лимит широковещательных кадров от 0 до 10 000 000 в секунду.");
                cfg.stormPps=uint32_t(limit);
            }
            if(flag(v,"trunk")){
                if(!parseVlans(str(v,"allowed").toStdString(),cfg.trunkAllowed))return fail("Список VLAN: all, 10,20 или 10-30.");
                cfg.mode=SwitchL2::PortMode::Trunk;cfg.nativeVlan=vlan;
            }else{cfg.mode=SwitchL2::PortMode::Access;cfg.accessVlan=vlan;}
            cfg.guard=flag(v,"guard");cfg.portfast=flag(v,"edge");cfg.secure=flag(v,"secure");
            if(!sw->validMember(p,cfg))return fail("Для EtherChannel на всех портах нужны одинаковые скорость, режим и VLAN. Отключите защиту по MAC.");
            if(!sw->vlans.count(vlan)){
                if(sw->vtpMode=="client")return fail("Добавьте VLAN на сервере VTP.");
                sw->vlanCreate(vlan);
            }
            sw->setPortConfig(p,cfg);
            if(sw->faults.count(p)&&!flag(v,"up"))sw->resetGuard(p); // explicit administrative shutdown
        }
        const bool enabled=flag(v,"up")&&(!d->sw()||!d->sw()->faults.count(p));
        bool linkChange=p->up!=enabled;p->up=enabled;net_->linksChanged(id);
        if(linkChange&&p->link)net_->peerChanged(id,p->link);
    }else if(op=="route"&&d->router()){
        int prefix=num(v,"prefix",-1),distance=num(v,"distance",1);
        auto network=Ipv4::parse(str(v,"network").toStdString()),hop=Ipv4::parse(str(v,"hop").toStdString());
        if(!network||!hop||!hop->v||prefix<0||prefix>32||distance<1||distance>254)return fail("Проверьте сеть, префикс 0–32, следующий узел и дистанцию 1–254.");
        if(network->v&~maskBits(prefix))return fail("Адрес сети для этой маски: "+qs(Ipv4(network->v&maskBits(prefix)).str()));
        auto& routes=d->router()->staticRoutes;
        if(flag(v,"remove"))routes.erase(std::remove_if(routes.begin(),routes.end(),[&](auto& rt){return rt.net==*network&&rt.prefixLen()==prefix&&rt.nextHop==*hop;}),routes.end());
        else d->router()->addStaticRoute(*network,prefix,*hop,distance);
    }else return fail("Неподдерживаемая настройка.");
    if(!err.isEmpty())return fail(err);
    commit(before);emit tick();return true;
}

void Bridge::resetPacing(){
    bool lag=catchingUp();
    pumpDebt=0;lagSlices=0;
    progressMark=net_->engine.now();stepMark=net_->engine.steps();
    if(lag)emit workloadChanged();
}
void Bridge::play(bool on,double factor){
    playing=on;rate=qBound(0.01,factor,100.0);resetPacing();elapsed.restart();emit playback();
}
void Bridge::refresh(){
    if(signalsPending){emit traffic();signalsPending=false;}
    emit tick();
    if(fileVersion()!=fileRevision){
        dirty_=encode(snapshot())!=saved;backupDue=dirty_;future.clear();recache();emit changed();emit edited();
    }else if(dynamicState()!=status){recache();emit changed();}
    burst=0;
}
QByteArray Bridge::dynamicState()const{
    // Check state bits without materializing thousands of QVariantMaps on every UI tick.
    QByteArray current;
    current.reserve(net_->devices.size()*4+net_->cables.size()*2);
    for(auto& [id,d]:net_->devices)if(auto h=d.host()){
        for(int i=0;i<h->adapterCount();++i)current.append(reinterpret_cast<const char*>(&h->adapter(i).ip.v),4);
    }
    for(auto& [_,d]:net_->devices)if(auto r=d.router())for(auto& [i,lease]:r->wan){
        current.append(reinterpret_cast<const char*>(&r->ifaces[i].ip.v),4);
        current.append(char(lease.client.state));
    }
    for(auto& [_,d]:net_->devices)if(d.ipv6)for(auto& [i,p]:d.ipv6->ports){
        current.append(char(i));current.append(char(p.online));current.append(char(!p.link().empty()));
        for(auto& a:p.addresses)if(!a.ip.local()&&a.ready()){
            current.append(char(a.state));current.append(reinterpret_cast<const char*>(a.ip.b.data()),16);
        }
        current.append(char(255));
    }
    for(auto& [_,d]:net_->devices)if(d.radio.enabled)current+=d.radio.state.toUtf8()+';';
    for(auto& [_,c]:net_->cables)for(auto p:c.link->end){
        auto sw=dynamic_cast<SwitchL2*>(p->owner);
        current.append(!p->owner->carrier(*p)?char(0):sw?char(!sw->selected(p)?6:int(sw->overviewState(p))+(sw->portCfg.at(p).mode==SwitchL2::PortMode::Trunk?8:0)):char(5));
    }
    return current;
}
Map Bridge::fadingProfile(double x,double y,int id,Map preview,int storey)const{
    if(storey<0||storey>rf::topStorey)return {};
    auto d=net_->get(id);
    if(!d||d->type!="ap"||!d->node->powered||!d->radio.enabled||
        !std::isfinite(x)||!std::isfinite(y)||std::abs(x)>200000||std::abs(y)>200000)return {};
    auto site=d->radio.site(id,d->node->x,d->node->y);
    Network::previewSite(site,preview.value(QString::number(id)).toMap());
    auto walls=net_->barriers();
    List signal,spot;
    double lo=1e6,hi=-1e6;
    for(int i=-50;i<=50;++i){
        auto path=rf::receive(site,{x+i*.05,y,storey?rf::elevation(storey):site.at.z},walls);
        signal<<path.signal;spot<<path.pointLevel;
        lo=std::min({lo,path.signal,path.pointLevel});hi=std::max({hi,path.signal,path.pointLevel});
    }
    return {{"values",spot},{"average",signal},{"low",std::floor(lo-1.)},{"high",std::ceil(hi+1.)}};
}
void Bridge::advance(Ns span){
    if(!net_->engine.runUntil(net_->engine.now()+span,50000)){
        play(false,rate);emit problem("Слишком много событий. Симуляция приостановлена. Проверьте петли в сети.");
    }
    refresh();
}
void Bridge::pump(){
    auto elapsedNs=elapsed.nsecsElapsed();elapsed.restart();
    if(!playing)return;
    if(paced_){
        hold-=qMin(150.0,double(elapsedNs)/MS)*rate;
        if(hold<=0){
            int previous=deliveredId;advanceFrame(250*MS);
            auto packet=deliveredId!=previous?record(deliveredId):nullptr;
            hold=packet?packet->visualMs*1.65+120:125;refresh();
        }
        return;
    }
    // The real clock budgets rendering work only. Never skip events or set
    // Engine::now to a wall-clock deadline while earlier events are queued.
    auto& e=net_->engine;
    const Ns until=e.now()+pumpDebt+Ns(std::min<qint64>(elapsedNs,150000000)*rate);
    QElapsedTimer slice;slice.start();
    bool caught=false;
    for(int batch=0;batch<48;++batch){
        if((caught=e.runUntil(until,256)))break;
        if(slice.nsecsElapsed()>=6'000'000)break;
    }
    const bool lag=catchingUp();
    // Bound catch-up after a burst. Prolonged overload slows the clock,
    // instead of accumulating minutes of work while the user is editing.
    pumpDebt=caught?0:std::min(until-e.now(),Ns(150*MS*rate));
    lagSlices=caught?0:std::min(3u,lagSlices+1);
    if(lag!=catchingUp())emit workloadChanged();
    if(caught||e.now()-progressMark>=10*US){
        progressMark=e.now();stepMark=e.steps();
    }
    if(e.steps()-stepMark>=1'000'000||e.queued()>300'000){
        play(false,rate);
        emit problem("Очередь событий растёт слишком быстро. Проверьте петли между коммутаторами и повторите передачу.");
    }
    if(net_->engine.now()-lastUi>=Ns(100*MS*rate)||signalsPending){
        lastUi=net_->engine.now();refresh();
    }
}
void Bridge::advanceFrame(Ns span){
    auto& e=net_->engine;
    auto limit=e.now()+span;
    int prev=deliveredId;
    for(int k=0;k<20000&&e.pending()&&e.nextTime()<=limit;++k){
        if(!e.step(limit))break;
        if(deliveredId!=prev)return;
    }
    if(!e.pending()||e.nextTime()>limit)e.runUntil(limit);
}
void Bridge::step(){
    emit operation("step",0);
    paced_=true;
    play(false,rate);
    advanceFrame(SEC);
    hold=0;
    refresh();
}
void Bridge::captureFilter(QString protocol,int wire){
    bool changed=filterProtocol!=protocol||filterWire!=wire;
    filterProtocol=protocol;filterWire=wire;hold=0;
    if(changed)emit traceFilterChanged();
}
// Endpoint selection is shared by the toolbar and a particular cable.
// If the user selected ports, never silently send through some other NIC.
namespace {
struct ProbeTargets {
    Ipv4 bound,target;
    v6::Address target6;
    int egress=-1;
    bool four=false,six=false,wrongPort=false;
    ProbeTargets(const Device* a,const Device* b,QString destination,QString source){
        if(!a||!b||!a->host()||!b->host()||a==b||!a->node->powered)return;
        auto src=a->host(),dst=b->host();
        egress=source.isEmpty()?-1:src->adapterIndex(source.toStdString());
        int port=destination.isEmpty()?-1:dst->adapterIndex(destination.toStdString());
        if((!source.isEmpty()&&egress<0)||(!destination.isEmpty()&&port<0)){wrongPort=true;return;}
        if(egress>=0)bound=src->adapter(egress).ip;
        target=port>=0?dst->adapter(port).ip:src->peerAddress(*dst,bound);
        four=(egress>=0?bound.v:src->targetFor().v)&&target.v&&src->owns(target)<0;
        if(!a->ipv6||!b->ipv6)return;
        auto& left=*a->ipv6;auto& right=*b->ipv6;
        target6=left.peerAddress(right,port,egress);
        if(!target6.empty()&&!left.primaryAddress(egress).empty()){
            six=!left.owns(target6);
            return;
        }
        // Unambiguous link-local scope: both jacks on the selected wire.
        if(egress>=0&&port>=0&&left.enabled(egress)&&right.enabled(port)&&
           src->nic(egress).link&&src->nic(egress).link==dst->nic(port).link&&
           left.online(egress)&&right.online(port)&&!left.ports.at(egress).link().empty()){
            target6=right.ports.at(port).link();
            six=!target6.empty()&&!left.owns(target6);
        }
    }
};
}
List Bridge::probeFamilies(int from,int to,QString portName,QString sourcePort)const{
    ProbeTargets endpoints(net_->get(from),net_->get(to),portName,sourcePort);
    List options;
    if(endpoints.four)options<<4;
    if(endpoints.six)options<<6;
    return options;
}
Map Bridge::probeStatus() const{
    auto a=net_->get(probeHost),b=net_->get(probePeer);
    if(!a||!b||!a->host()||!b->host()||probeIdent<0)return {};
    Map info{{"source",probeHost},{"target",probePeer},{"ident",probeIdent},{"previousNs",qulonglong(previousEcho)}};
    info["previousRttNs"]=qulonglong(previousRtt);
    if(!probeTiming.empty())info["canInspectPath"]=record(num(probeTiming,"first"))!=nullptr;
    // Keep an IPv6 sequence distinct from all IPv4 ping jobs and from
    // exercises whose feedback is tied to one particular IPv4 identifier.
    if(probeIdent>=65536){
        info["family"]=6;
        if(!a->ipv6||a->ipv6->ping.trace||a->ipv6->ping.seq!=probeIdent-65536){
            info.insert({{"sent",1},{"received",0},{"running",false},{"reason","Проверка прервана. Отправьте ping ещё раз."}});
            return info;
        }
        const auto& job=a->ipv6->ping;
        auto elapsed=job.success?job.elapsed:0;
        auto nd=job.success?std::min(job.nd,elapsed):0;
        info.insert({{"ip",qs(job.destination.str())},{"sourceIp",job.source.empty()?QString():qs(job.source.str())},
            {"egress",job.egress},{"sent",1},{"received",int(job.success)},{"running",job.waiting},
            {"reason",job.success||job.waiting||job.lines.empty()?QString():qs(job.lines.back())},
            {"rtt",double(elapsed)/MS},{"rttNs",qulonglong(elapsed)},{"ndNs",qulonglong(nd)},
            {"echoNs",qulonglong(elapsed-nd)}});
        if(job.success&&!probeTiming.empty())info["pathTiming"]=probeTiming;
        return info;
    }
    auto& jobs=a->host()->pings;
    auto it=jobs.find(uint16_t(probeIdent));
    if(it==jobs.end())return {};
    auto& job=it->second;
    info.insert({{"family",4},{"ip",ipText(job.dst)},{"sourceIp",ipText(job.source)},{"sent",job.sent},
            {"received",job.received},{"running",job.running&&job.failure.empty()},{"reason",qs(job.failure)},
            {"rtt",double(job.rttSum)/MS},{"rttNs",qulonglong(job.rttSum)},
            {"arpNs",qulonglong(job.arpSum)},{"echoNs",qulonglong(job.rttSum-job.arpSum)}});
    if(job.received&&!probeTiming.empty())info["pathTiming"]=probeTiming;
    return info;
}
bool Bridge::probe(int from,int to,QString portName,int family,QString sourcePort){
    auto a=net_->get(from),b=net_->get(to);
    if(!a||!b||!a->host()||!b->host()||a==b)return fail("Выберите два разных конечных узла.");
    if(!a->node->powered)return fail("Включите питание отправителя.");
    ProbeTargets endpoints(a,b,portName,sourcePort);
    if(endpoints.wrongPort)return fail("Выберите установленную сетевую карту.");
    if(!family)family=endpoints.four?4:endpoints.six?6:0;
    if(family!=4&&family!=6)return fail("У обоих устройств должна быть настроена одна версия IP. Проверьте адреса выбранных портов.");
    const auto previous=probeStatus();
    auto compare=[&](QString ip,QString source){
        bool same=from==probeHost&&to==probePeer&&num(previous,"family")==family&&str(previous,"ip")==ip&&
            str(previous,"sourceIp")==source&&num(previous,"received");
        previousEcho=same?previous.value("echoNs").toULongLong():0;
        previousRtt=same?previous.value("rttNs").toULongLong():0;
    };
    if(family==6){
        if(!endpoints.six)return fail("Нужны два разных готовых IPv6. Проверьте адреса, подключение и завершение DAD.");
        if(a->ipv6->ping.waiting)return fail("Дождитесь окончания предыдущей проверки IPv6.");
        if(!a->ipv6->run(endpoints.target6,endpoints.egress))return fail("Проверьте порт IPv6 отправителя.");
        auto& job=a->ipv6->ping;
        compare(qs(job.destination.str()),qs(job.source.str()));
        probeIdent=65536+job.seq;
    }else{
        auto destination=endpoints.target;
        if(a->host()->owns(destination)>=0)return fail("У этих узлов одинаковый IPv4. Задайте каждому свой адрес.");
        if(!endpoints.four)return fail("Задайте IPv4 обоим узлам или дождитесь ответа DHCP.");
        auto& jobs=a->host()->pings;
        if(jobs.size()>=64)for(auto it=jobs.begin();it!=jobs.end()&&jobs.size()>=48;){
            if(!it->second.running)it=jobs.erase(it);else ++it;
        }
        auto ident=a->host()->nextIdent;
        a->host()->ping(destination,1,32,false,a->host()->defaultTtl(),endpoints.bound);
        if(ident==a->host()->nextIdent)return fail("Дождитесь окончания предыдущей проверки.");
        compare(ipText(destination),ipText(endpoints.bound.v?endpoints.bound:a->host()->sourceFor(destination)));
        probeIdent=ident;
    }
    probeHost=from;probePeer=to;probeBegan=net_->engine.now();probeTiming.clear();
    emit tick();
    return true;
}
#ifdef NETTRACER_QA
void Bridge::benchmarkNetwork(int count){
    if(!ephemeral_||count<10||count>1800)return;
    QElapsedTimer stats;stats.start();
    Network n;n.title="Стенд · "+QString::number(count)+" узлов";
    auto cols=int(std::ceil(std::sqrt(count/8.0*1.6)));
    for(int g=0;g<count/8;++g){
        int x=(g%cols)*910,y=(g/cols)*480;
        int sw=n.add("switch",x,y);
        for(int i=0;i<7;++i){
            int pc=n.add("pc",x+(i%4-1.5)*205,y+(i<4?-173:173));
            n.get(pc)->host()->ip=Ipv4::bytes(10,0,g,i+1);
            n.link(pc,"",sw,"");
        }
    }
    qInfo()<<"build network ms"<<stats.restart();
    auto doc=n.snapshot();qInfo()<<"snapshot ms"<<stats.restart();
    load(doc);qInfo()<<"restore + publish ms"<<stats.restart();
}
#endif
QString Bridge::local(QUrl url)const{
    if(url.isLocalFile())return url.toLocalFile();
    if(url.isEmpty())return {};
    return url.scheme().size()<=1?url.toString(QUrl::PreferLocalFile):QString();
}
bool Bridge::write(QString file,const QByteArray& data){
    if(file.isEmpty())return fail("Выберите локальный файл.");
    QSaveFile out(file);
    if(!out.open(QIODevice::WriteOnly)||out.write(data)!=data.size()||!out.commit())
        return fail("Не удалось записать "+file+". "+out.errorString());
    return true;
}
bool Bridge::save(QUrl url){
    emit operation("save",0);
    diskConflict=false;
    const auto file=extended(url.isEmpty()?file_:local(url),".ntt");
    if(file.isEmpty())return fail("Выберите локальный файл.");
    const auto data=encode(snapshot());
    if(data.size()>16*1024*1024)return fail("Проект превышает лимит 16 МБ.");
    const auto next=QCryptographicHash::hash(data,QCryptographicHash::Sha256);
    // Compare the exact bytes that were opened, before legacy normalization.
    // Keep the lock across both comparison and atomic replacement. A stale
    // window must never discard its recovery file when a conflict is found.
    const QFileInfo target(file);
    const auto current=target.canonicalFilePath();
    QLockFile lock((current.isEmpty()?target.absoluteFilePath():current)+".lock");
    if(!lock.tryLock(150)){
        if(lock.error()==QLockFile::LockFailedError)return fail("Другой редактор сохраняет файл. Повторите сохранение через секунду.");
        return fail("Не удалось подготовить файл к записи. Проверьте права на папку или сохраните схему в другом месте.");
    }
    if(!file_.isEmpty()&&!diskDigest.isEmpty()&&target==QFileInfo(file_)&&QFile::exists(file)){
        QFile disk(file);
        if(!disk.open(QIODevice::ReadOnly))return fail("Не удалось сверить файл на диске. Сохраните схему отдельно.");
        const auto limit=16*1024*1024;
        const auto content=disk.read(limit+1);
        if(disk.error()!=QFile::NoError)return fail("Не удалось прочитать файл. Сохраните схему отдельно.");
        const auto actual=QCryptographicHash::hash(content,QCryptographicHash::Sha256);
        if(actual!=diskDigest&&actual!=next){
            diskConflict=true;
            return fail("Файл изменился в другом окне или другой программе. Сохраните свою копию.");
        }
    }
    if(!write(file,data))return false;
    diskDigest=next;
    draftTimer.stop();draftPending=false;
    file_=file;saved=data;dirty_=false;discardRecovery();emit changed();emit notice("Сохранено в "+QDir::toNativeSeparators(file));return true;
}
void Bridge::autosave(){
    if(ephemeral_||!dirty_||!backupDue)return;
    if(!autoLock->isLocked()&&!autoLock->tryLock()){fail("Не удалось заблокировать резервную копию. Сохраните схему вручную.");return;}
    auto data=encode(snapshot());
    if(data.size()>16*1024*1024){fail("Схема превышает 16 МБ. Уменьшите её для автосохранения.");return;}
    if(write(autoPath,data))backupDue=false;
}
void Bridge::discardRecovery(){
    if(!ephemeral_&&autoLock&&autoLock->isLocked())QFile::remove(autoPath);
    backupDue=false;
}
bool Bridge::resolveRecovery(bool restore){
    if(recovery_.isEmpty()||!recoveryLock||!recoveryLock->isLocked())return false;
    if(restore){
        if(!open(QUrl::fromLocalFile(recovery_)))return false;
        backupDue=true;autosave();
        if(backupDue)return true; // Keep the original file if the new copy could not be written.
    }
    if(!QFile::remove(recovery_)&&!restore)return fail("Не удалось удалить резервную копию.");
    recovery_.clear();recoveryLock.reset();emit recoveryChanged();return true;
}
bool Bridge::open(QUrl url){
    emit operation("open",0);
    auto path=local(url);QFile f(path);
    if(!f.open(QIODevice::ReadOnly))return fail("Не удалось открыть проект. "+f.errorString());
    if(f.size()>16*1024*1024)return fail("Файл больше 16 МБ.");
    QJsonParseError err;
    const auto bytes=f.readAll();
    auto doc=QJsonDocument::fromJson(bytes,&err);
    if(!doc.isObject())return fail("Ожидался проект .ntt. Ошибка JSON у байта "+QString::number(err.offset)+".");
    bool recovered=!recovery_.isEmpty()&&path==recovery_;
    if(!load(doc.object().toVariantMap(),recovered?QString():path))return false;
    if(!recovered)diskDigest=QCryptographicHash::hash(bytes,QCryptographicHash::Sha256);
    discardRecovery();if(recovered){dirty_=true;backupDue=true;saved.clear();scheduleDraft();emit changed();emit notice("Проект восстановлен. Сохраните его в отдельный файл.");}
    return true;
}
bool Bridge::exportFile(QUrl url,int device,int wire){
    auto path=local(url);
    if(device>0)return write(extended(path,".txt"),config(device).toUtf8());
    return writePcap(path,wire,false);
}
bool Bridge::exportShown(QUrl url){
    return writePcap(local(url),filterWire,true);
}
bool Bridge::writePcap(QString path,int wire,bool shown){
    QByteArray bytes;QDataStream out(&bytes,QIODevice::WriteOnly);out.setByteOrder(QDataStream::LittleEndian);
    out<<quint32(0xa1b23c4d)<<quint16(2)<<quint16(4)<<quint32(0)<<quint32(0)<<quint32(65535)<<quint32(1);
    int packets=0;
    for(auto item:captureOrder){
        const auto& record=*item;
        if(wire>0&&record.wire!=wire)continue;
        if(shown&&((paced_&&!record.received)||!matches(record)))continue;
        auto size=quint32(record.bytes.size());
        out<<quint32(record.time/SEC)<<quint32(record.time%SEC)<<size<<size;
        out.writeRawData(reinterpret_cast<const char*>(record.bytes.data()),size);++packets;
    }
    if(!packets)return fail(shown?"Нет кадров, подходящих под фильтр.":"В журнале нет пакетов для этого кабеля.");
    if(!write(extended(path,".pcap"),bytes))return false;
    emit notice(QString("В файл записано кадров — %1").arg(packets));return true;
}
namespace {
Map bundledPreset(const QString& key){
    static const QRegularExpression allowed("^[0-9]{2}-[a-z0-9-]{1,48}$");
    if(!allowed.match(key).hasMatch())return {};
    QFile f(":/presets/"+key+".ntt");
    if(!f.open(QIODevice::ReadOnly)||f.size()>16*1024*1024)return {};
    return QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
}
}
Map Bridge::previewPreset(QString key)const{
    auto m=bundledPreset(key);
    if(m.isEmpty())return {};
    Network trial;if(!trial.restore(m))return {};
    List devices,links;
    for(const auto& [id,d]:trial.devices)
        devices<<Map{{"id",id},{"type",d.type},{"name",d.name()},{"x",d.node->x},{"y",d.node->y}};
    for(auto& [id,l]:trial.cables)links<<Map{{"a",l.a},{"b",l.b},{"kind",l.kind}};
    return {{"title",trial.title},{"devices",devices},{"links",links},{"walls",trial.walls}};
}
bool Bridge::openPreset(QString key){
    auto doc=bundledPreset(key);
    if(doc.isEmpty())return fail("Готовая схема не найдена в комплекте.");
    return load(doc,{},key);
}
bool Bridge::example(int index){
    if(index==-1){Network blank;return load(blank.snapshot());}
    if(index==-2){
        auto task=lesson();auto starter=task.value("starter").toMap();
        if(starter.empty())return load(initial);
        task.remove("used");task.remove("inspected");starter["lesson"]=task;
        return load(starter);
    }
    auto items=library();
    if(index<0||index>=items.size())return false;
    auto m=items.at(index).toMap();
    // Reserved origin outside the numbered gallery keys. Like a preset,
    // it survives undo but never becomes part of a saved network.
    return load(m["doc"].toMap(),{},index==0?QStringLiteral("demo"):QString{});
}
Map Bridge::calculate(QString input,QString p){
    auto ip=Ipv4::parse(input.trimmed().toStdString());bool ok;
    int prefix=p.trimmed().toInt(&ok);
    if(!ok){auto mask=Ipv4::parse(p.trimmed().toStdString());if(mask)prefix=maskLength(*mask);else prefix=-1;}
    if(!ip||prefix<0||prefix>32)return {{"error","Введите IPv4 и префикс 0–32 либо непрерывную маску."}};
    auto mask=maskBits(prefix);uint32_t a=ip->v&mask,b=a|~mask;
    auto hosts=(quint64(1)<<(32-prefix))-(prefix<31?2:0);
    return {{"network",qs(Ipv4(a).str())+"/"+QString::number(prefix)},{"mask",qs(Ipv4(mask).str())},{"wild",qs(Ipv4(~mask).str())},{"broadcast",prefix<31?qs(Ipv4(b).str()):QString("нет")},{"first",qs(Ipv4(a+(prefix<31)).str())},{"last",qs(Ipv4(b-(prefix<31)).str())},{"hosts",QString::number(hosts)}};
}
