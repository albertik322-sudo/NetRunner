#include "Knowledge.h"
#include "ChannelResponse.h"
#include "RadioModel.h"
#include "Node.h"
#include "Tunnel.h"
#include <QCryptographicHash>
#include <QDebug>
#include <QFile>
#include <QSettings>
#include <QTextStream>
#include <algorithm>
#include <array>

namespace {
QString normal(const QString& original){
    QString s=original.toCaseFolded().replace(u'ё',u'е');
    for(auto& c:s)if(c==u'‑'||c==u'‐'||c==u'–')c=u'-';
    return s.simplified();
}
QString compact(QString s){
    return s.remove(' ').remove('-').remove('*');
}
QStringList strings(QStringList list){
    for(auto& word:list)word=word.trimmed();
    return list;
}
const auto savedKey = QStringLiteral("Practice/verified");
const auto passedGroup = QStringLiteral("Practice/answers");
}

Knowledge::Knowledge(const QString& path,const QVariantList& terms,bool ephemeral):scratch(ephemeral){
    QHash<QString,QVariantMap> dictionary;
    for(const auto& term:terms){
        auto entry=term.toMap();
        dictionary.insert(entry["key"].toString(),entry);
    }
    QFile file(path);
    if(!file.open(QFile::ReadOnly)){
        problems<<"Не найден файл заданий "+path;
        qWarning().noquote()<<problems.first();
        return;
    }
    QTextStream input(&file);
    input.setEncoding(QStringConverter::Utf8);
    QString destination;
    int line=0,section=0;
    while(!input.atEnd()){
        auto text=input.readLine().trimmed();
        ++line;
        if(text.isEmpty()||text.startsWith('#'))continue;
        auto fields=strings(text.split('|'));
        auto invalid=[&](){problems<<QString::number(line)+" · "+text.left(45);};
        if(text.startsWith('@')){
            if(fields.size()!=2||fields[0].size()<2){invalid();continue;}
            auto heading=fields[0].mid(1).trimmed();
            if(!sections.contains(heading))sections<<heading;
            section=sections.indexOf(heading)+1;
            destination=fields[1];
            continue;
        }
        if(sections.isEmpty()||fields.size()<6||fields.size()>7||fields.mid(0,6).contains("")){
            invalid();continue;
        }
        bool protocol=fields[0].startsWith('+');
        auto key=fields[0].mid(protocol?1:0);
        if(!dictionary.contains(key)){invalid();continue;}
        if(!index.contains(key)){
            auto data=dictionary.value(key);
            Row row;
            row.key=key;
            row.title=compact(normal(data["name"].toString()));
            row.english=compact(normal(data["english"].toString()));
            for(const auto& word:data["aliases"].toString().split(',',Qt::SkipEmptyParts))
                row.aliases<<compact(normal(word));
            row.body=normal(data["meaning"].toString()+" "+data["example"].toString()+" "+data["life"].toString());
            row.protocol=protocol;
            row.section=section;
            QString target=fields.value(6,destination);
            if(target=="-")target.clear();
            data["protocol"]=protocol;
            data["group"]=sections[section-1];
            data["lesson"]=target.toInt();
            data["preset"]=target.section('.',0,0).contains('-')?target.section('.',0,0):QString();
            data["step"]=target.section('.',1).toInt();
            data["cases"]=QVariantList{};
            if(!target.isEmpty()&&!data["lesson"].toInt()&&data["preset"].toString().isEmpty())invalid();
            row.item=data;
            index.insert(key,rows.size());
            rows.append(row);
        }
        auto& row=rows[index.value(key)];
        auto cases=row.item["cases"].toList();
        if(row.section!=section||(!cases.isEmpty()&&fields.size()==7)){invalid();continue;}
        // Stable ordering during a retry. A change to an exercise invalidates
        // only its own mark, even when chapters are re-ordered in a new build.
        // The name on the title bar changed in 1.4. Keep previously earned
        // marks and the position of each answer for otherwise identical text.
        const auto identity=fields.mid(1,5).join("|").replace("NetRunner","NetTracer");
        const auto digest=QCryptographicHash::hash((key+"|"+identity).toUtf8(),QCryptographicHash::Sha256);
        QString token=key+"-"+QString::fromLatin1(digest.left(8).toHex());
        QStringList choices=fields.mid(2,3);
        if(static_cast<unsigned char>(digest[1])&1)choices.swapItemsAt(1,2);
        int right=static_cast<unsigned char>(digest[0])%3;
        choices.swapItemsAt(0,right);
        cases<<QVariantMap{{"prompt",fields[1]},{"choices",choices},{"why",fields[5]},{"right",right},{"token",token}};
        row.item["cases"]=cases;
        ++questions;
    }
    for(const auto& row:rows)recount(row);
    refreshMarks();
    for(const auto& problem:problems)qWarning().noquote()<<"Knowledge"<<problem;
}

// Six metres along a smooth wall. Both radios are 1.5 m from the wall.
// Use the actual floor-plan propagation model, without touching the project.
static QVariantMap wallExample(int band,int cm,bool metal,int width,bool spectrum){
    using namespace net::rf;
    Site tx;
    tx.id=1;tx.at={0,15};tx.measured=tx.wifi6=true;
    if(band==60)tx.band={60,113,width};
    else if(band==50)tx.band={50,36,width};
    else tx.band={24,6,width};
    if(!tx.band.valid())return {};
    Point rx{60.+std::clamp(cm,-20,20)/10.,15.};
    Wall wall{2,{-5,0},{70,0},metal?30:4,metal?36:6,metal?39:7,metal?Material::Metal:Material::Wood,0,1};
    const auto readings=measure(rx,{tx},{wall},1);
    const auto& path=readings.front().path;
    if(path.echoes.empty())return {};
    const auto& ray=path.echoes.front();
    QVariantMap response{{"direct",path.metres},{"echo",ray.metres},{"delay",ray.delay},{"angle",ray.angle},
                         {"frequency",tx.band.frequency()},{"phase",ray.phase*180./pi},{"spread",path.spread},
                         {"power",path.pointLevel},{"reflected",ray.dbm},{"wavelength",c0/tx.band.frequency()*1.e-4}};
    if(spectrum)response["spectrum"]=room::channelResponse(tx,path);
    return response;
}
QVariantMap Knowledge::reflection(int band,int cm,bool metal)const{
    return wallExample(band,cm,metal,20,false);
}
QVariantMap Knowledge::channelExample(int band,int cm,bool metal,int width)const{
    if(band!=24&&band!=50&&band!=60)return {};
    return wallExample(band,cm,metal,width,true);
}

// Compare the same listener, useful signal and background against a
// partially overlapping channel, a shared primary and a different band.
// Use the very same serialization, propagation and transit units as Link.
// One full-duplex direction, equal-size frames and no errors or switching.
QVariantMap Knowledge::wireExample(int localMbps,int remoteMbps,int copperM,int fiberKm,int queued) const{
    const auto port=[](int speed){return speed==100||speed==1000;};
    if(!port(localMbps)||!port(remoteMbps)||copperM<0||copperM>100||fiberKm<0||fiberKm>40000||queued<0||queued>128)return {};
    const int rate=std::min(localMbps,remoteMbps);
    const auto bps=uint64_t(rate)*1000000;
    constexpr int bytes=8+74+4;
    const auto serial=net::phy::bitTime(bytes,bps);
    const auto wait=queued*net::phy::bitTime(bytes+12,bps);
    net::phy::Transit transit;
    transit.fiberKm=unsigned(fiberKm);
    const auto delay=net::Link::copperDelay(copperM)+transit.fiber();
    return {{"rate",rate},{"serialNs",qint64(serial)},{"delayNs",qint64(delay)},
            {"waitNs",qint64(wait)},{"totalNs",qint64(wait+serial+delay)}};
}

QVariantMap Knowledge::headerExample(int lastOctet) const{
    if(lastOctet<0||lastOctet>255)return {};
    net::Ipv4Hdr h;
    h.src=net::Ipv4(0xc0000201);h.dst=net::Ipv4(0xcb007108);
    h.totalLen=60;h.proto=net::PROTO_ICMP;
    std::array<uint8_t,net::Ipv4Hdr::LEN> bytes{};
    h.write(bytes.data());
    const int original=net::rd16(bytes.data()+10);
    bytes.back()=uint8_t(lastOctet);
    const bool accepted=net::Ipv4Hdr::parse(bytes.data(),bytes.size()).has_value();
    h.dst=net::Ipv4(0xcb007100u+unsigned(lastOctet));
    h.write(bytes.data());
    return {{"original",original},{"accepted",accepted},{"checksum",int(net::rd16(bytes.data()+10))}};
}

int Knowledge::tunnelPayload(int extraBytes) const{
    if(extraBytes<0||extraBytes>192)return 0;
    net::vpn::Config cfg;
    cfg.kind=net::vpn::Kind::AwgModel;
    cfg.padding=extraBytes;
    return 1500-cfg.overhead();
}

QVariantMap Knowledge::onAir(int power,int arrangement) const{
    using namespace net::rf;
    Site a{1,{0,0},{24,6,20},15.,.08,true,true,1,800,true};
    Site b{2,{380,0},{24,8,20},double(std::clamp(power,-5,32)),.55,true,true,1,800,true};
    if(arrangement==1)b.band={24,6,20};
    else if(arrangement==2)b.band={50,36,20};
    Wall brick{3,{90,-100},{90,100},5,14,22,Material::Brick,0.,1};
    const auto value=measure({180,0},{a,b},{brick},1).front();
    return {{"totalLevel",value.path.signal},{"background",value.floor},
            {"hasInterference",value.interference>0.},{"interference",dbm(value.interference)},
            {"sinr",value.snr},{"downMargin",value.downMargin},{"available",value.reachable},
            {"airtime",int(std::lround(100.*value.airtime))},{"mbps",value.mbps},
            {"shared",!value.neighbors.empty()&&value.neighbors[0].shared}};
}

QVariantMap Knowledge::screenEdge(int band,int cm) const{
    using namespace net::rf;
    auto b=band==60?Band{60,113,20}:band==50?Band{50,36,20}:Band{24,6,20};
    Site source{1,{-80,0},b,15.,0.,true,true,1,800,true};
    Wall w{2,{0,-std::clamp(cm,-150,150)/10.},{0,60},80,80,80,Material::Metal,0.,1};
    const auto path=receive(source,{80,0},{w});
    return {{"direct",path.directLevel},{"free",path.freeLevel},{"signal",path.signal},
            {"blocked",!path.hits.empty()},{"zone",firstFresnelRadius(b,path.metres)*100.},
            {"change",path.signal-path.freeLevel},{"wavelength",c0/b.frequency()*1.e-4}};
}

QVariantList Knowledge::find(const QString& query,int chapter,bool protocols)const{
    const auto text=normal(query);
    const auto q=compact(text);
    std::array<QVariantList,7> ranks;
    for(const auto& row:rows){
        if((protocols&&!row.protocol)||(chapter>0&&row.section!=chapter))continue;
        int rank=0;
        if(!q.isEmpty()){
            if(row.title==q)rank=0;
            else if(row.english==q||row.aliases.contains(q))rank=1;
            else if(row.title.startsWith(q)||row.english.startsWith(q))rank=2;
            else if(row.title.contains(q)||row.english.contains(q))rank=3;
            else if(std::any_of(row.aliases.cbegin(),row.aliases.cend(),[&](const QString& a){return a.contains(q);}))rank=4;
            else if(row.body.contains(text))rank=5;
            else if(compact(normal(row.item["group"].toString())).contains(q))rank=6;
            else continue;
        }
        ranks[rank]<<QVariantMap{{"key",row.key},{"name",row.item.value("name")},{"count",row.item.value("cases").toList().size()}};
    }
    QVariantList result;
    for(const auto& group:ranks)result.append(group);
    return result;
}

QVariantMap Knowledge::topic(const QString& key) const{
    auto id=index.constFind(key);
    return id==index.cend()?QVariantMap{}:rows[*id].item;
}

void Knowledge::recount(const Row& row){
    int done=0;
    for(const auto& item:row.item.value("cases").toList()){
        auto token=item.toMap().value("token").toString();
        if(completed.contains(token))++done;
        scores.insert(token,completed.contains(token));
    }
    scores.insert(row.key,done);
}

void Knowledge::refreshMarks(){
    if(scratch)return;
    // Every solved exercise has a distinct key, so another editor cannot
    // overwrite the entire collection with a stale in-memory copy.
    QSettings storage;
    storage.sync();
    const auto oldList=storage.value(savedKey).toStringList();
    const QSet<QString> legacy(oldList.cbegin(),oldList.cend());
    storage.beginGroup(passedGroup);
    const auto ids=storage.childKeys();
    const QSet<QString> known(ids.cbegin(),ids.cend());
    const auto before=completed.size();
    for(const auto& row:rows){
        for(const auto& item:row.item.value("cases").toList()){
            const auto token=item.toMap().value("token").toString();
            if(completed.contains(token))continue;
            if(known.contains(token))completed.insert(token);
            else if(legacy.contains(token)){
                completed.insert(token);
                storage.setValue(token,true);
            }
        }
    }
    if(before!=completed.size()){
        for(const auto& row:rows)recount(row);
        emit changed();
    }
}

bool Knowledge::answer(const QString& key,int number,int choice){
    auto id=index.constFind(key);
    if(id==index.cend())return false;
    const auto& row=rows[*id];
    auto question=row.item.value("cases").toList().value(number).toMap();
    if(question.isEmpty()||question.value("right").toInt()!=choice)return false;
    const auto token=question.value("token").toString();
    if(completed.contains(token))return true;
    completed.insert(token);
    recount(row);
    if(!scratch)QSettings().setValue(passedGroup+"/"+token,true);
    emit changed();
    return true;
}
