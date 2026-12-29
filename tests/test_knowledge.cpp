#include "Bridge.h"
#include "Glossary.h"
#include "Knowledge.h"
#include <QCoreApplication>
#include <QFile>
#include <QCryptographicHash>
#include <QJSEngine>
#include <QSettings>
#include <QTemporaryDir>
#include <iostream>
#include <cmath>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    app.setOrganizationName("NetTracerTests");
    app.setApplicationName("Knowledge");
    QTemporaryDir tmp;
    if(!tmp.isValid())return 2;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
    const QString assets=QString(UI_PATH)+"/assets/";
    const QString source=assets+"questions.txt";
    Glossary dictionary(assets+"terms.txt");
    auto terms=dictionary.entries();
    int checks=0,errors=0;
    auto expect=[&](bool ok,QString note){
        ++checks;
        if(!ok){qWarning().noquote()<<"FAIL"<<note;++errors;}
    };
    Knowledge book(source,terms,true);
    Bridge bridge(nullptr,true);
    QJSEngine engine;
    QFile file(QString(UI_PATH)+"/qml/Experiments.js");
    if(!file.open(QIODevice::ReadOnly))return 2;
    auto js=engine.evaluate(QString::fromUtf8(file.readAll()).replace(".pragma library",""));
    expect(!js.isError(),"experiments "+js.toString());
    auto get=engine.globalObject().property("get");
    expect(book.errors().isEmpty(),"source is valid");
    expect(book.count()==terms.size(),"complete coverage");
    expect(book.solved()==0,"no existing marks");
    QFile diagrams(QString(UI_PATH)+"/qml/TopicVisuals.js");
    if(!diagrams.open(QIODevice::ReadOnly))return 2;
    QJSEngine figures;
    auto loaded=figures.evaluate(QString::fromUtf8(diagrams.readAll()).replace(".pragma library",""));
    expect(!loaded.isError(),"charts load "+loaded.toString());
    auto registry=figures.globalObject().property("figures").toVariant().toList();
    QSet<QString> illustrated;
    int animated=0,tables=0,steps=0;
    for(const auto& record:registry){
        auto figure=record.toMap();
        auto id=figure["id"].toString(),kind=figure["kind"].toString();
        auto keys=figure["keys"].toStringList();
        expect(!keys.isEmpty()&&!figure["title"].toString().isEmpty(),id+" title");
        for(const auto& key:keys){
            expect(!illustrated.contains(key)&&!book.topic(key).isEmpty(),key+" illustrated once");
            illustrated<<key;
        }
        auto rows=figure["rows"].toList();
        if(kind=="scene"){
            ++animated;
            auto nodes=figure["nodes"].toList();
            auto frames=figure["frames"].toList();
            auto n=nodes.size();
            expect(n>=2&&n<=5&&(!figure["branch"].toBool()||n==4),id+" nodes");
            for(const auto& node:nodes){
                auto data=node.toStringList();
                expect(data.size()==2&&!data[1].isEmpty()&&QStringList{"pc","laptop","server","iot","phone","camera","printer","router","firewall","ap","switch"}.contains(data[0]),id+" equipment");
            }
            expect(frames.size()>=2&&frames.size()<=8,id+" steps");
            for(const auto& rawFrame:frames){
                ++steps;
                auto frame=rawFrame.toList();
                expect(frame.size()==3&&!frame[0].toString().isEmpty()&&frame[1].toString().size()>=20,id+" frame");
                auto arrows=frame.value(2).toStringList();
                expect(!arrows.isEmpty(),id+" active line");
                for(auto& arrow:arrows){
                    int a=arrow.at(0).digitValue(),b=arrow.at(1).digitValue();
                    expect(arrow.size()==2&&a>=0&&b>=0&&a<n&&b<n&&a!=b,id+" valid edge");
                    expect(qAbs(a-b)==1||figure["branch"].toBool(),id+" no crossing through node");
                }
            }
        }else if(kind=="table"||kind=="layers"){
            if(kind=="table"){
                ++tables;
                expect(figure["headers"].toStringList().size()==3,id+" table headers");
            }
            const int count=kind=="table"?4:3;
            expect(rows.size()>=2,id+" rows");
            for(const auto& rawRow:rows){
                auto values=rawRow.toStringList();
                expect((values.size()==count||values.size()==count+1)&&!values.contains("")&&values.value(count-1).size()>=20,id+" cells");
                for(auto term:values.value(count).split(' ',Qt::SkipEmptyParts))expect(keys.contains(term),id+" related "+term);
            }
        }else expect(QStringList{"cost","route","radio","spectrum","subnet","air","shadow"}.contains(kind),id+" diagram type");
    }
    expect(illustrated.size()==terms.size(),"complete coverage of figures");
    auto quiet=book.onAir(0,0),busy=book.onAir(22,0),away=book.onAir(22,2),shared=book.onAir(22,1);
    expect(quiet["totalLevel"]==busy["totalLevel"]&&busy["background"]==away["background"],"useful power and noise unchanged");
    expect(quiet["sinr"].toDouble()>busy["sinr"].toDouble()+21.&&busy["sinr"].toDouble()<0.,"overlap");
    expect(!away["hasInterference"].toBool()&&shared["shared"].toBool()&&shared["airtime"].toInt()==37,"separate vs defer");
    expect(!book.screenEdge(60,-55)["blocked"].toBool()&&book.screenEdge(24,65)["blocked"].toBool(),"obstruction");
    expect(qAbs(book.screenEdge(50,0)["zone"].toDouble()-48.1144)<.001,"Fresnel radius");
    double previous=100;
    for(int band:{24,50,60}){
        auto model=book.reflection(band,0,true);
        const auto distance=std::sqrt(45.);
        expect(qAbs(model["direct"].toDouble()-6.)<.0001&&qAbs(model["echo"].toDouble()-distance)<.0001,"image source geometry");
        expect(qAbs(model["delay"].toDouble()-(distance-6.)/.299792458)<.0001,"relative delay");
        expect(qAbs(model["angle"].toDouble()-63.435)<.002,"angle from normal");
        expect(model["wavelength"].toDouble()>4.5&&model["wavelength"].toDouble()<previous,"wavelength by band");
        previous=model["wavelength"].toDouble();
        expect(book.reflection(band,0,false).value("reflected").toDouble()<model["reflected"].toDouble(),"material effect");
        expect(book.reflection(band,2,true).value("phase")!=model["phase"],"position matters");
    }
    expect(!book.reflection(24,0,true).contains("spectrum"),"ordinary reflection lesson skips the plot");
    expect(book.channelExample(24,0,true,80).isEmpty()&&book.channelExample(50,0,true,17).isEmpty(),
           "reject invalid channel widths");
    for(int band:{24,50,60})for(int width:{20,40,80,160}){
        if(band==24&&width>40)continue;
        const auto example=book.channelExample(band,0,true,width);
        const auto chart=example["spectrum"].toMap();
        const auto tones=chart["levels"].toList();
        expect(!tones.isEmpty()&&tones.size()==chart["offsets"].toList().size(),"F1 spectrum bins");
        expect(chart["center"]==example["frequency"]&&num(chart,"width")==width,"F1 channel metadata");
        expect(chart["mean"]==example["power"],"F1 chart and diagram use one path");
        expect(tones!=book.channelExample(band,2,true,width)["spectrum"].toMap()["levels"].toList(),
               "moving the receiver changes actual carrier levels");
        expect(tones!=book.channelExample(band,0,false,width)["spectrum"].toMap()["levels"].toList(),
               "reflector affects carrier levels");
    }
    std::cout<<registry.size()<<" illustrations, "<<animated<<" animated flows with "<<steps<<" steps, "<<tables<<" tables\n";
    QSet<QString> prompts,tokens;
    QSet<int> correct;
    int courses=0,experiments=0;
    auto search=[&](QString text){return book.find(text,0,false).value(0).toMap()["key"].toString();};
    auto chapters=book.chapters();
    expect(chapters.size()==QSet<QString>(chapters.cbegin(),chapters.cend()).size(),"unique chapter names");
    for(auto raw:terms){
        auto term=raw.toMap();
        auto key=term["key"].toString(),name=term["name"].toString();
        auto topic=book.topic(key);
        expect(topic.value("name")==name,key+" present");
        if(topic.isEmpty())continue;
        expect(search(name)==key,key+" exact lookup");
        expect(chapters.contains(topic["group"].toString()),key+" chapter");
        auto qs=topic["cases"].toList();
        bool lab=topic["lesson"].toInt()>0;
        QString preset=topic["preset"].toString();
        expect(!(lab&&!preset.isEmpty()),key+" single destination");
        expect(!qs.isEmpty()&&qs.size()+int(lab)+int(!preset.isEmpty())<=3,key+" 1–3 tasks");
        if(lab){
            auto id=topic["lesson"].toInt();
            expect(id>0&&id<bridge.library().size()&&!bridge.library().value(id).toMap()["name"].toString().isEmpty(),key+" course target");
            ++courses;
        }
        if(!preset.isEmpty()){
            auto sample=get.call({preset}).toVariant().toMap();
            auto step=topic["step"].toInt();
            expect(sample["key"].toString()==preset&&step>0&&step<=sample["steps"].toList().size(),key+" sample "+preset+" #"+QString::number(step));
            ++experiments;
        }
        expect(!book.answer(key,-1,0)&&!book.answer(key,qs.size(),0),key+" bounds");
        for(int i=0;i<qs.size();++i){
            auto q=qs[i].toMap();
            QString prompt=q["prompt"].toString(),token=q["token"].toString();
            expect(prompt.size()>=23&&prompt.size()<=290&&!prompts.contains(prompt),key+" unique situation");
            expect(!token.isEmpty()&&!tokens.contains(token),key+" unique token");
            prompts<<prompt;tokens<<token;
            expect(q["why"].toString().size()>=32&&q["why"].toString().size()<=315,key+" explanation");
            auto choices=q["choices"].toStringList();
            expect(choices.size()==3&&QSet<QString>(choices.cbegin(),choices.cend()).size()==3&&!choices.contains(""),key+" choices");
            auto right=q["right"].toInt();
            correct.insert(right);
            int before=book.solved();
            expect(!book.answer(key,i,(right+1)%3)&&!book.answer(key,i,-1)&&book.solved()==before,key+" retry");
            expect(!book.answer(key,i,(right+2)%3)&&!book.answer(key,i,3)&&book.solved()==before,key+" other alternative");
            expect(book.answer(key,i,right)&&book.solved()==before+1&&book.marks().value(token).toBool(),key+" correct");
            expect(book.answer(key,i,right)&&book.solved()==before+1&&book.marks().value(key).toInt()==i+1,key+" once only");
        }
    }
    // A user returning after the rename has pre-1.4 marks. Compare every
    // case to the established token, independently of the reader internals.
    QFile sourceFile(source);
    if(!sourceFile.open(QIODevice::ReadOnly))return 2;
    int originalCount=0;
    for(auto line:QString::fromUtf8(sourceFile.readAll()).split('\n')){
        line=line.trimmed();
        if(line.isEmpty()||line.startsWith('#')||line.startsWith('@'))continue;
        auto fields=line.replace("NetRunner","NetTracer").split('|');
        if(fields.size()<6)continue;
        auto id=fields.first().remove('+').trimmed();
        for(auto& value:fields)value=value.trimmed();
        auto input=id+"|"+fields.mid(1,5).join("|");
        auto digest=QCryptographicHash::hash(input.toUtf8(),QCryptographicHash::Sha256);
        expect(tokens.contains(id+"-"+QString::fromLatin1(digest.left(8).toHex())),id+" old marks survive rename");
        ++originalCount;
    }
    expect(originalCount==book.total(),"old key checked for every case");
    const QMap<QString,int> investigations={
        {"radiowave",45},{"wallloss",45},{"directray",45},
        {"radioecho",46},{"excessdelay",46},{"rfcut",46},{"wavepulse",46},{"wavefront",46},
        {"phy_rate",47},{"ofdm",47},{"subcarrier",47},{"selectivefade",47},{"fieldresponse",47},
        {"adjacent",48},{"uplinkmargin",49},{"returnpath",49},{"rfshadow",50}
    };
    QSet<int> checkedLabs;
    for(auto at=investigations.cbegin();at!=investigations.cend();++at){
        const auto topic=book.topic(at.key());
        expect(num(topic,"lesson")==at.value(),at.key()+" opens relevant wave practice");
        if(checkedLabs.contains(at.value()))continue;
        checkedLabs<<at.value();
        expect(bridge.example(at.value())&&flag(bridge.lesson(),"wavePractice"),at.key()+" opens real topology");
        expect(!bridge.waveSurvey(1.5,false)["meters"].toList().isEmpty(),at.key()+" on-site RF reading");
        expect(bridge.grade().contains(false),at.key()+" no credit just for opening F1");
    }
    // Open each editable laboratory that a topic can point to. Check all
    // actions in the laboratory, including steps after the initial jump.
    int labs=0,actions=0,alternates=0;
    auto resolve=engine.evaluate(R"JS((function(step,nodes){
        return liveStep(step,n=>nodes[n]||{})
    }))JS");
    for(auto rawSample:engine.globalObject().property("cases").toVariant().toList()){
        auto sample=rawSample.toMap();
        auto key=str(sample,"key");
        if(!vpn::wireAvailable&&(key=="22-ipsec"||key=="25-natt"))continue;
        if(!bridge.openPreset(key)){expect(false,key+" opens");continue;}
        expect(bridge.presetKey()==key&&!bridge.dirty()&&bridge.path().isEmpty(),key+" fresh copy");
        auto before=bridge.snapshot();
        ++labs;
        Map nodes;
        for(auto raw:bridge.devices()){
            auto id=num(raw.toMap(),"id");
            nodes[QString::number(id)]=bridge.info(id);
        }
        for(const auto& stepValue:sample["steps"].toList()){
            auto step=stepValue.toList();
            auto type=step.value(2).toString();
            auto name=key+" "+type+" "+step.value(0).toString();
            auto source=step.value(3).toInt();
            ++actions;
            expect(!step.value(0).toString().isEmpty()&&!step.value(1).toString().isEmpty(),name+" text");
            if(type=="room"){
                const auto mode=step.value(4).toString();
                expect(flag(sample,"room")&&flag(sample,"coverage")&&!bridge.walls().isEmpty(),name+" floor plan");
                expect(mode=="view"||mode=="pulse"||mode=="section",name+" rendering mode");
                if(mode=="view"){
                    expect(source==0&&bridge.devices().size()>=2,name+" all transmitters");
                    continue;
                }
                expect(str(bridge.info(source),"type")=="ap"&&flag(bridge.info(source)["radio"].toMap(),"enabled"),name+" enabled AP");
            }
            if(type=="plan"||type=="diagnose"||type=="traffic")continue;
            auto origin=bridge.info(source);
            expect(source>0&&!origin.isEmpty(),name+" source");
            if(type=="cut"||type=="shadow"||type=="ping"||type=="equipment"){
                for(int j=4;j<step.size();++j)if(step[j].toInt())expect(!bridge.info(step[j].toInt()).isEmpty(),name+" peer");
            }
            if(type=="cut"&&step.size()>6){
                auto settings=step[6].toMap();
                expect(step.size()==7&&(num(settings,"family")==4||num(settings,"family")==6),name+" family");
                expect(num(settings,"interval")==100||num(settings,"interval")==500,name+" probe rate");
                expect(QList<int>{5,15,45,90,180}.contains(num(settings,"seconds")),name+" outage duration");
            }
            if(type=="callLoad"){
                expect(str(origin,"type")=="phone"&&str(bridge.info(step.value(4).toInt()),"type")=="phone",name+" endpoints");
                expect(str(bridge.info(step.value(5).toInt()),"type")=="pc"&&flag(bridge.speedInfo(step.value(6).toInt()),"enabled"),name+" load");
                expect(step.size()==8&&step.value(7).typeId()==QMetaType::Bool,name+" buffer");
            }
            if(type=="config"||type=="ipv6"){
                auto wanted=step.value(type=="config"?4:5).toString();
                if(!wanted.isEmpty()){
                    bool match=false;
                    for(auto p:origin.value("ports").toList())match|=str(p.toMap(),"name")==wanted;
                    expect(match,name+" port "+wanted);
                }
            }
            if(type!="web"&&type!="tools")continue;
            const int pos=type=="web"?4:5;
            if(step.size()<=pos+1){expect(false,name+" missing destination fields");continue;}
            const auto target=step.value(pos+1).toString();
            auto server=nodes.value(target).toMap();
            expect(str(server,"type")=="server"&&server.contains("ip"),name+" destination");
            auto resolved=[&](Map data){
                auto result=resolve.call({engine.toScriptValue(step),engine.toScriptValue(data)});
                expect(!result.isError(),name+" resolved "+result.toString());
                return result;
            };
            expect(resolved(nodes).toVariant().toList()==step,name+" original action");
            auto changed=nodes;
            changed.remove(target);
            expect(!resolved(changed).property("unavailable").toString().isEmpty()&&
                   resolved(changed).property("unavailable").isString(),name+" missing destination");
            if(step[pos].toString().startsWith("http://[")){
                auto view=server["ipv6"].toMap();
                auto ports=view["ports"].toList();auto nic=ports.value(0).toMap();
                nic["ip"]="2001:db8:34::75";ports[0]=nic;view["ports"]=ports;
                server["ipv6"]=view;changed[target]=server;
                expect(resolved(changed).toVariant().toList().value(pos).toString()=="http://[2001:db8:34::75]",name+" adapts IPv6 URL");
                ++alternates;continue;
            }
            if(step[pos].toString().startsWith("https://"))continue;
            const QString newIp="172.21.16.58";
            server["ip"]=newIp;changed[target]=server;
            auto resolver=step.value(6).toString();
            const bool byName=type=="web"&&!resolver.isEmpty();
            if(byName){
                auto dns=changed.value(resolver).toMap();
                dns["services"]=Map{{"zone","A shelf-old.test 10.1.1.1\nA my-site.test "+newIp}};
                changed[resolver]=dns;
            }
            auto active=resolved(changed).toVariant().toList();
            auto value=active.value(pos).toString();
            expect(byName?value=="my-site.test":value.startsWith(newIp),name+" adapts "+value);
            expect(resolved(nodes).toVariant().toList()==step,name+" same untouched template");
            ++alternates;
        }
        expect(bridge.snapshot()==before,key+" preview leaves project alone");
    }
    std::cout<<labs<<" editable labs, "<<actions<<" actions, "<<alternates<<" substituted endpoints\n";
    expect(book.total()==prompts.size()&&book.solved()==book.total()&&correct.size()==3,"all verified");
    expect(book.find("",0,false).size()==book.count()&&book.find("zzzzxyq",0,false).isEmpty(),"empty query");
    expect(search("   address   resolution protocol  ")=="arp"&&search("ArP")=="arp","English or abbreviation");
    expect(search("МАСКА ПОДСЕТИ")=="mask"&&search("Wi‑Fi")=="wifi","Russian and punctuation");
    expect(!book.find("ящик",0,false).isEmpty(),"daily example");
    expect(book.find("ARP",0,true).value(0).toMap()["key"]=="arp","protocol filter");
    expect(book.find("ПК",1,true).isEmpty()&&book.find("ПК",1,false).size()>0,"chapter filter");
    expect(!book.answer("missing",0,0)&&book.topic("unknown").isEmpty(),"unknown key");
    auto first=book.topic("arp")["cases"].toList().value(0).toMap();
    {
        Knowledge disk(source,terms,false);
        expect(disk.solved()==0,"no writes during review");
        expect(disk.answer("arp",0,first["right"].toInt()),"save");
    }
    Knowledge restored(source,terms,false);
    expect(restored.solved()==1&&restored.marks().value("arp").toInt()==1,"resume across sessions");
    // Two running editors can answer different questions against the same profile.
    // Leaving the older application open must not roll the newer progress back.
    Knowledge sibling(source,terms,false);
    auto solve=[&](Knowledge& window,QString key){
        auto query=window.topic(key)["cases"].toList().value(0).toMap();
        expect(window.answer(key,0,query["right"].toInt()),"save "+key);
    };
    solve(sibling,"ospf");
    solve(restored,"bgp");
    Knowledge third(source,terms,false);
    expect(third.solved()==3&&third.marks().value("ospf").toInt()==1&&third.marks().value("bgp").toInt()==1,
           "retain answers from two concurrent editors");
    sibling.refreshMarks();
    expect(sibling.solved()==3,"reload shared marks without restart");
    const auto other=book.topic("tcp")["cases"].toList().value(0).toMap()["token"].toString();
    QSettings().setValue("Practice/verified",QStringList{other,"unrelated-legacy-mark"});
    Knowledge legacy(source,terms,false);
    expect(legacy.solved()==4&&legacy.marks().value("tcp").toInt()==1,"migrate legacy list and ignore stale exercises");
    QSettings().setValue("Practice/verified",QStringList{});
    Knowledge later(source,terms,false);
    expect(later.solved()==4,"an older client cannot clear migrated marks");
    expect(bridge.progress().isEmpty(),"does not award course stars");
    std::cout<<book.count()<<" topics, "<<book.total()<<" cases, "<<courses<<" lesson links, "<<experiments<<" experiments, "<<checks<<" checks, "<<errors<<" errors\n";
    return errors?1:0;
}
