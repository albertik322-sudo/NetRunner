#include "Bridge.h"
#include "Transport6.h"
#include <QtCore/QSet>

namespace {
using Meter=net::perf::Meter;
QString fixed(double number,int digits=2){
    return QString::number(number,'f',digits).replace('.',',');
}
QString summary(const Map& info){
    if(!flag(info,"complete")){
        if(!flag(info,"active"))return str(info,"message").isEmpty()?
            (flag(info,"enabled")?"Приём iPerf3 включён на порту 5201.":"Измерений пока нет."):str(info,"message");
        return QString("%1 · %2 · %3 с").arg(str(info,"stage"),str(info,"target"),fixed(info.value("span").toDouble()));
    }
    auto fmt=[&](QString k,int digits=2){return fixed(info.value(k).toDouble(),digits);};
    QString text=QString("%1 · %2 · %3 · %4 с\n")
        .arg(str(info,"transport"),str(info,"target"),flag(info,"sender")?"отправка":"приём",fmt("span",3));
    text+=QString("Отправлено %1 байт · %2 Мбит/с\nПолучено %3 байт · %4 Мбит/с")
        .arg(fmt("sent",0),fmt("txMbps"),fmt("received",0),fmt("rxMbps"));
    if(flag(info,"udp")){
        text+=QString("\nПотеряно %1 из %2 (%3 %) · джиттер %4 мс · вне порядка %5")
            .arg(fmt("loss",0),fmt("packets",0),fmt("lossPercent"),fmt("jitter",3),fmt("late",0));
    }else{
        text+=QString("\nПовторных сегментов %1 · RTT %2 мс · эффективность %3 %")
            .arg(fmt("retries",0),fmt("rtt",3),fmt("efficiency"));
        text+=QString("\n%1 · cwnd %2 байт · пик %3 байт · снижений %4")
            .arg(str(info,"algorithm"),fmt("cwnd",0),fmt("peakWindow",0),fmt("cuts",0));
        if(flag(info,"css"))text+="\nHyStart++ завершил осторожный рост окна из-за повышения RTT.";
        if(flag(info,"ecn"))text+=QString("\nECN · меток CE %1 · снижений окна %2").arg(fmt("marks",0),fmt("reductions",0));
    }
    return text;
}
QString describe(Meter::Phase stage){
    switch(stage){
        case Meter::Connecting:return "Соединение с сервером";
        case Meter::Negotiating:return "Согласование параметров";
        case Meter::Opening:return "Открытие потока";
        case Meter::Measuring:return "Измерение";
        case Meter::Finishing:return "Обмен результатами";
        case Meter::Complete:return "Готово";
        case Meter::Failed:return "Нет результата";
        case Meter::Stopped:return "Остановлено";
        default:return {};
    }
}
}
Map Bridge::speedInfo(int id)const{
    auto d=net_->get(id);return d?d->speedInfo():Map{};
}
perf::Meter* Device::meter6()const{
    auto t=ipv6?ipv6->activeSockets():nullptr;
    return t?t->speed.get():nullptr;
}
void Device::speedChanged(perf::Meter& test,bool family6){
    lastFamily6=family6;
    if(!test.active())append("iPerf3 · "+(test.state==Meter::Complete?summary(speedInfo(false)):qs(test.message)));
}
bool Device::makePerf6(v6::Transport& t){
    if(!t.speed){
        t.speed=std::make_unique<Meter>(t.streams,t.udp);
        t.speed->changed=[this,ptr=t.speed.get()]{speedChanged(*ptr,true);};
    }
    return t.speed->listen(perfEnabled);
}
bool Device::syncPerf(){
    if(!host()||accessory())return false;
    if(!node->powered)return true;
    if(!speed4){
        attachStation();
        speed4=std::make_unique<Meter>(station->io,host()->udp);
        speed4->changed=[this]{speedChanged(*speed4,false);};
    }
    if(!speed4->listen(perfEnabled))return false;
    if(ipv6&&ipv6->activeSockets()&&(perfEnabled||meter6()))return makePerf6(*ipv6->activeSockets());
    return true;
}
Map Device::speedInfo(bool followActive)const{
    Map m{{"enabled",perfEnabled},{"active",false},{"complete",false},{"visible",false}};
    auto four=speed4.get(),six=meter6();
    auto test=lastFamily6?six:four;
    auto other=lastFamily6?four:six;
    if(!test||test->state==Meter::Idle||(followActive&&!test->active()&&other&&other->active()))test=other;
    if(!test||test->state==Meter::Idle)return m;
    const auto& c=test->config;
    const auto& tx=test->sent();const auto& rx=test->received();
    const auto elapsed=test->elapsed();
    m["visible"]=true;m["active"]=test->active();m["complete"]=test->state==Meter::Complete;
    m["failed"]=test->state==Meter::Failed;m["message"]=qs(test->message);
    m["client"]=test->client;m["sender"]=test->sender();m["reverse"]=c.reverse;
    m["stage"]=describe(test->state);m["udp"]=c.udp;m["transport"]=c.udp?"UDP":"TCP";
    m["target"]=test==six?qs(ipv6->activeSockets()->address(test->peer).str()):ipText(test->peer);
    m["family"]=test==six?6:4;m["rate"]=c.rate;m["bytes"]=c.bytes;
    m["seconds"]=c.seconds;m["block"]=c.block;m["dscp"]=c.dscp;
    m["span"]=double(elapsed)/SEC;
    m["progress"]=test->state==Meter::Complete?1.:
        std::min(.999,c.seconds?double(elapsed)/SEC/c.seconds:c.bytes?double(test->local.bytes)/c.bytes:0.);
    m["sent"]=double(tx.bytes);m["received"]=double(rx.bytes);
    m["txMbps"]=tx.mbps();m["rxMbps"]=rx.mbps();
    m["mbps"]=test->state==Meter::Complete?rx.mbps():test->local.mbps();
    m["packets"]=double(tx.packets);m["delivered"]=double(rx.packets);
    m["loss"]=double(test->loss());m["lossPercent"]=tx.packets?test->loss()*100./tx.packets:0.;
    m["jitter"]=rx.jitter;m["late"]=double(rx.late);m["duplicates"]=double(rx.duplicates);
    m["algorithm"]=c.udp?"":c.cubic?"CUBIC":"NewReno";
    m["cwnd"]=double(tx.cwnd);m["peakWindow"]=double(tx.peakWindow);m["cuts"]=double(tx.cuts);m["css"]=bool(tx.css);
    m["rtt"]=tx.rtt;m["ecn"]=tx.ecn;m["marks"]=double(rx.marks);m["reductions"]=double(tx.reductions);
    m["retries"]=double(tx.retries);m["repeatedBytes"]=double(tx.repeatedBytes);
    m["efficiency"]=tx.bytes?100.*tx.bytes/(tx.bytes+tx.repeatedBytes):0.;
    List samples;
    for(auto& row:test->samples)samples<<Map{{"time",double(row.since)/SEC},{"mbps",row.mbps},{"bytes",double(row.bytes)},{"cwnd",row.cwnd},{"rtt",row.rtt}};
    m["samples"]=samples;
    return m;
}
QString Device::speedAction(const Map& o){
    if(!host()||accessory())return "Для замера выберите ПК, ноутбук или сервер.";
    auto mode=str(o,"action");
    if(mode=="listen"){
        if(o.value("enabled").typeId()!=QMetaType::Bool)return "Укажите состояние приёма iPerf3.";
        bool previous=perfEnabled;perfEnabled=flag(o,"enabled");
        if(!syncPerf()){
            perfEnabled=previous;syncPerf();
            return "Порт TCP 5201 уже занят. Проверьте службы узла.";
        }
        return {};
    }
    if(!node->powered)return "Включите питание устройства.";
    auto four=speed4.get(),six=meter6();
    auto active=[&](Meter* t){return t&&t->active();};
    if(mode=="stop"){
        if(!active(four)&&!active(six))return "На устройстве нет активного измерения.";
        auto which=num(o,"family",0);
        if(which!=6&&active(four))four->cancel();
        if(which!=4&&active(six))six->cancel();
        return {};
    }
    if(mode!="start")return "Выберите действие iPerf3.";
    if(active(four)||active(six))return "На устройстве уже идёт измерение.";
    perf::Config c;
    c.udp=flag(o,"udp");c.reverse=flag(o,"reverse");
    if(o.contains("algorithm")){
        auto selection=str(o,"algorithm").toLower();
        if(c.udp)return "Выбор алгоритма доступен только для TCP.";
        if(selection!="cubic"&&selection!="reno")return "Выберите cubic или reno.";
        c.cubic=selection=="cubic";
    }
    // QML numbers can arrive as doubles and format to scientific notation.
    auto value=[&](QString k,unsigned def){
        if(!o.contains(k))return def;
        auto raw=o.value(k);bool ok=false;auto number=raw.toDouble(&ok);
        return ok&&raw.typeId()!=QMetaType::Bool&&number>=0&&number<=100000000&&
            number==double(unsigned(number))?unsigned(number):unsigned(-1);
    };
    c.block=value("block",c.udp?1200:c.block);c.dscp=value("dscp",0);
    c.rate=value("rate",c.udp?1000000:0);
    c.seconds=value("seconds",c.udp?3:0);
    c.bytes=value("bytes",c.seconds?0:c.bytes);
    if(!c.valid())return c.udp?
        "UDP принимает 1–15 с, 1 Кбит/с – 100 Мбит/с, блок 128–8192 байт и DSCP 0–63. Максимум 100 000 датаграмм.":
        "Для TCP выберите 1–15 с или до 16 МиБ, блок 256–131072 байт и DSCP 0–63. При заданной скорости передача должна укладываться в 30 с.";
    auto target=str(o,"target");
    auto dst=address(target);
    auto ip6=v6::Address::parse(target.toStdString());
    if(ip6&&ip6->usable()){
        if(!ipv6||ipv6->ports.empty())return "Сначала настройте IPv6 на этом устройстве.";
        if(ipv6->owns(*ip6))return "Для замера укажите адрес второго устройства.";
        auto& t=ipv6->sockets();
        dst=t.endpoint(*ip6);
        if(!dst.v||!makePerf6(t))return "Не удалось открыть соединение IPv6 с этим узлом.";
        lastFamily6=true;
    }else{
        if(!dst.octet(0)||dst.octet(0)>=224||dst.octet(0)==127)
            return "Введите IPv4 или IPv6 второго устройства на схеме.";
        if(host()->owns(dst)>=0)return "Для замера укажите адрес второго устройства.";
        if(!syncPerf())return "Не удалось открыть порт iPerf3.";
        lastFamily6=false;
    }
    auto test=lastFamily6?meter6():speed4.get();
    if(!test->start(dst,c))return test->message.empty()?"Не удалось начать измерение.":qs(test->message);
    return {};
}
namespace {
int perfCount(QString text,bool binary){
    static const QRegularExpression count(R"(\A([0-9]+)([kKmMgG]?)\z)");
    auto m=count.match(text);
    if(!m.hasMatch())return -1;
    qint64 parts=m.captured(1).toLongLong();
    auto suffix=m.captured(2).toLower();
    int scale=suffix.isEmpty()?0:QStringLiteral("kmg").indexOf(suffix)+1;
    while(scale--&&parts<=100000000)parts*=binary?1024:1000;
    return parts>0&&parts<=100000000?int(parts):-1;
}
}
bool Device::terminalPerf(QString raw){
    if(!host()||accessory())return false;
    auto args=raw.simplified().split(' ',Qt::SkipEmptyParts);
    if(args.isEmpty()||args.takeFirst().compare("iperf3",Qt::CaseInsensitive)!=0)return false;
    auto tell=[&](QString text){append(text);return true;};
    if(args.isEmpty()||args==QStringList{"--help"}||args==QStringList{"-h"})
        return tell("iperf3 -s        Разрешить приём на виртуальном порту 5201\n"
                    "iperf3 -c IP     Измерить скорость TCP до второго узла (10 с)\n"
                    "  -4 или -6      Выбрать IPv4 или IPv6\n"
                    "  -R             Передавать от сервера к клиенту\n"
                    "  -t 3           Длительность от 1 до 15 секунд\n"
                    "  -C cubic       Алгоритм TCP, cubic или reno (NewReno)\n"
                    "  -n 1M          Вместо времени передать 1 МиБ по TCP\n"
                    "  -u -b 5M       UDP с нагрузкой 5 Мбит/с (обычно 1 Мбит/с)\n"
                    "  -l 1200        Размер блока в байтах\n"
                    "  --dscp 46      Метка данных TCP или UDP. Можно указать EF, AF41 или CS1.\n"
                    "iperf3 --status  Результат или ход измерения\n"
                    "iperf3 --stop    Остановить измерение\n"
                    "iperf3 --off     Отключить приём\n"
                    "Сначала включите приём на другом ПК, ноутбуке или сервере.");
    if(args==QStringList{"--status"})return tell(summary(speedInfo()));
    if(args==QStringList{"-s"}||args==QStringList{"--server"}||args==QStringList{"--off"}){
        bool on=args.first()!="--off";
        auto err=speedAction({{"action","listen"},{"enabled",on}});
        return tell(!err.isEmpty()?err:on?"iPerf3 слушает порт 5201 на схеме.":"Приём iPerf3 отключён.");
    }
    if(args==QStringList{"--stop"}){
        auto err=speedAction({{"action","stop"}});
        if(!err.isEmpty())append(err);
        return true;
    }
    Map o{{"action","start"}};
    static const QMap<QString,QString> values{
        {"-c","target"},{"-C","algorithm"},{"-b","rate"},{"-n","bytes"},{"-t","seconds"},{"-l","block"},{"--dscp","dscp"}};
    QSet<QString> flags;
    auto usage=[&]{return tell("Проверьте параметры. Пример — iperf3 -c 10.1.0.2 -u -b 5M -t 3\nСправка — iperf3 --help");};
    while(!args.isEmpty()){
        auto key=args.takeFirst();
        if(key=="--congestion")key="-C";
        if(flags.contains(key))return usage();
        flags.insert(key);
        if(key=="-u")o["udp"]=true;
        else if(key=="-R")o["reverse"]=true;
        else if(key!="-4"&&key!="-6"){
            if(!values.contains(key)||args.isEmpty())return usage();
            auto text=args.takeFirst();
            if(key=="-c")o["target"]=text;
            else if(key=="-C")o["algorithm"]=text;
            else if(key=="--dscp"){
                int mark=ds::parse(text.toStdString());if(mark<0)return usage();
                o["dscp"]=mark;
            }else if(key=="-t"){
                bool valid=false;int count=text.toInt(&valid);
                if(!valid||count<1)return usage();
                o[values[key]]=count;
            }else{
                auto count=perfCount(text,key!="-b");
                if(count<=0)return usage();
                o[values[key]]=count;
            }
        }
    }
    auto target=str(o,"target");bool six=target.contains(':');
    if(target.isEmpty()||(flags.contains("-4")&&six)||(flags.contains("-6")&&!six)||
       (flags.contains("-n")&&(flags.contains("-t")||flags.contains("-u"))))return usage();
    if(!o.contains("bytes")&&!o.contains("seconds"))o["seconds"]=10;
    auto err=speedAction(o);
    return tell(err.isEmpty()?QString("iPerf3 · подключение к %1, порт 5201. Ход замера — iperf3 --status").arg(target):err);
}
