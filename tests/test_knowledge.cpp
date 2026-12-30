#include "Bridge.h"
#include "Glossary.h"
#include "Knowledge.h"
#include <QCoreApplication>
#include <QFile>
#include <QRegularExpression>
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
    const auto slow=book.wireExample(1000,100,10,0,0);
    expect(slow["rate"]==100&&slow["serialNs"]==6880&&slow["delayNs"]==50&&slow["totalNs"]==6930,"wire example matches 74-byte capture");
    expect(book.wireExample(1000,1000,80,0,0)["totalNs"]==1088,"two Gi ports");
    expect(book.wireExample(100,100,10,204,2)["totalNs"]==1022610,"optical transit and two preceding frame slots");
    expect(book.wireExample(100,1,-1,0,0).isEmpty(),"reject invalid wire input");
    const auto hdr=book.headerExample(8),edited=book.headerExample(9);
    expect(hdr["checksum"]!=edited["checksum"]&&hdr["accepted"].toBool()&&!edited["accepted"].toBool(),"header change requires new checksum");
    expect(hdr["checksum"].toInt()==edited["checksum"].toInt()+1&&book.headerExample(256).isEmpty(),"address bit and header bounds");
    expect(book.tunnelPayload(0)==1440&&book.tunnelPayload(32)==1408&&book.tunnelPayload(192)==1248&&book.tunnelPayload(-1)==0,"AWG model budget");
    QFile diagrams(QString(UI_PATH)+"/qml/TopicVisuals.js");
    if(!diagrams.open(QIODevice::ReadOnly))return 2;
    QJSEngine figures;
    auto loaded=figures.evaluate(QString::fromUtf8(diagrams.readAll()).replace(".pragma library",""));
    expect(!loaded.isError(),"charts load "+loaded.toString());
    auto registry=figures.globalObject().property("figures").toVariant().toList();
    QSet<QString> illustrated;
    QFile mini(QString(UI_PATH)+"/qml/LabIndex.js");
    if(!mini.open(QIODevice::ReadOnly)){std::cerr<<"Missing interactive lesson index\n";return 2;}
    QJSEngine miniJs;
    auto parsed=miniJs.evaluate(QString::fromUtf8(mini.readAll()).replace(".pragma library",""));
    expect(!parsed.isError(),"interactive lessons load "+parsed.toString());
    const auto demos=miniJs.globalObject().property("labs").toVariant().toMap();
    expect(demos.size()>=39,"standalone lessons for previously isolated terms");
    for(auto it=demos.cbegin();it!=demos.cend();++it){
        expect(!book.topic(it.key()).isEmpty()&&QFile::exists(QString(UI_PATH)+"/qml/Lab"+it.value().toString()+".qml"),
               it.key()+" has a runnable visual");
    }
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
        expect(lab||!preset.isEmpty()||demos.contains(key),key+" has something to try beyond the quiz");
        expect(topic.value("life").toString().size()>=15,key+" real life example");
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
    // Follow the same F1 targets as the reader. A valid step number alone
    // cannot detect a stale CLI command, a broken file, or the wrong lab.
    const auto guide=engine.globalObject().property("guideOrder");
    auto order=[&](int size,int target){
        auto fn=guide;
        return fn.call({size,target}).toVariant().toList();
    };
    expect(order(4,3)==QVariantList{2,0,1,3}&&order(4,4)==QVariantList{3,0,1,2},"guide prioritises selected step");
    expect(order(3,0)==QVariantList{0,1,2}&&order(3,4)==QVariantList{0,1,2}&&order(0,1).isEmpty(),"guide keeps original indices");
    auto action=[&](QString key,QString expected){
        const auto topic=book.topic(key);
        const auto preset=str(topic,"preset");
        auto sample=get.call({preset}).toVariant().toMap();
        const int index=num(topic,"step")-1;
        auto step=sample["steps"].toList().value(index).toList();
        expect(preset==bridge.presetKey()&&step.value(2).toString()==expected,key+" correct experiment");
        return step;
    };
    auto openSample=[&](QString key,int seconds=5){
        expect(bridge.openPreset(key),key+" opens for live exercises");
        bridge.advance(seconds*SEC);
    };
    auto terminal=[&](int id,QString command){
        if(id<=0)return QString{};
        bridge.clearOutput(id);
        const auto type=str(bridge.info(id),"type");
        if((type=="router"||type=="switch")&&bridge.prompt(id).trimmed().endsWith(">"))command.prepend("enable\n");
        bridge.execute(id,command);
        bridge.advance(SEC);
        return bridge.output(id);
    };
    auto run=[&](QString key){
        auto step=action(key,"cli");
        return terminal(step.value(3).toInt(),step.value(4).toString());
    };
    auto observed=[&](QString kind){
        QStringList descriptions;
        for(auto raw:bridge.events(kind,0))descriptions<<str(raw.toMap(),"summary").simplified();
        return descriptions.join("\n");
    };
    auto packetFields=[&](QString kind){
        QStringList fields;
        for(auto raw:bridge.events(kind,0)){
            auto packet=bridge.details(num(raw.toMap(),"serial"));
            for(auto layer:packet["layers"].toList())fields<<str(layer.toMap(),"fields").simplified();
        }
        return fields.join("\n");
    };
    openSample("39-zones");
    expect(run("dns_aaaa").contains("AAAA  2001:db8:3::14"),"AAAA over IPv4 transport");
    expect(run("dns_soa").contains("ns.office.test hostmaster.office.test"),"SOA includes the zone contact");
    expect(run("dns_txt").contains("Офисная сеть"),"TXT response from office zone");
    expect(run("dns_nodata").contains("NODATA"),"NODATA for existing name");
    expect(run("dns_ttl").contains("192.0.2.16"),"negative AAAA does not suppress A");
    auto hits=[&](){return num(bridge.info(2)["dnsStats"].toMap(),"hits");};
    expect(run("dns_nxdomain").contains("NXDOMAIN"),"missing name");
    const auto firstHits=hits();
    expect(run("dns_negative").contains("NXDOMAIN")&&hits()>firstHits,"second negative answer served from cache");
    openSample("18-access");
    for(QString key:{"dns_srv","dns_mx","dns_ptr"}){
        auto step=action(key,"services");
        auto id=step.value(3).toInt();
        auto help=step.value(1).toString();
        auto record=help.section(u'«',1,1).section(u'»',0,0);
        auto lookup=help.section(u'«',-1).section(u'»',0,0);
        auto service=bridge.info(id)["services"].toMap();
        service["op"]="services";
        service["zone"]=str(service,"zone")+"\n"+record;
        expect(step.value(4)=="dns"&&lookup.startsWith("nslookup ")&&bridge.configure(id,service),key+" accepts the suggested record");
        bridge.clearOutput(1);bridge.execute(1,lookup);bridge.advance(SEC);
        auto answer=record.section(' ',0,0)+"  "+record.section(' ',2);
        expect(answer.size()>6&&bridge.output(1).contains(answer),key+" returns the advertised result");
    }
    openSample("01-campus");
    auto head=run("http_head");
    expect(head.contains("HTTP/1.1 200")&&head.contains("Content-Length:")&&head.contains("ETag:")&&!head.contains("<h2>"),"HEAD only");
    auto partial=run("http_range");
    expect(partial.contains("206 Partial Content")&&partial.contains("Content-Range: bytes 0-3/")&&partial.contains("<h2>"),"range is inclusive");
    auto beyond=run("content_range");
    expect(beyond.contains("416 Range Not Satisfiable")&&beyond.contains("Content-Range: bytes */"),"unsatisfiable range");
    auto reload=action("http_validator","web");
    for(int count=0;count<2;++count){
        auto id=reload.value(3).toInt();
        bridge.browse(id,reload.value(4).toString());bridge.advance(SEC);
        auto status=bridge.webStatus(id);
        expect(str(status,"status")==QString(count?"304":"200")&&flag(status,"cached")==bool(count),"browser revalidates the same page");
    }
    expect(run("traffic_class").contains("TTL=63")&&packetFields("ICMP").contains("DSCP 46 ECN 0"),"marked ping reaches server through one router");
    expect(run("initial_ttl").contains("TTL=63"),"server reply loses one hop");
    bridge.clearOutput(6);bridge.execute(6,"ping 192.168.10.11");bridge.advance(SEC);
    expect(bridge.output(6).contains("TTL=127"),"same path with PC replying");
    openSample("46-ports");
    for(QString key:{"tftp_blocks","tftp_netascii","tftp_window"}){
        bridge.clearEvents();
        expect(run(key).contains("получено 71 байт"),key+" restored local file");
        const auto frames=observed("TFTP");
        expect(frames.contains("OACK")&&frames.contains("подтверждение #0"),key+" read negotiation");
        if(key=="tftp_window")expect(frames.contains("подтверждение #3")&&frames.contains("подтверждение #5")&&!frames.contains("подтверждение #1"),"window and final partial group");
        else expect(frames.contains(key=="tftp_blocks"?"данные #2 · 0 Б":"данные #2 · 1 Б"),"line ending changes final wire block");
    }
    openSample("17-dualstack");
    expect(run("nud").contains("fe80::"),"IPv6 neighbor table");
    expect(action("ia_na","traffic").value(3)=="DHCPv6"&&observed("DHCPv6").contains("Reply 2001:db8:20::100"),"stateful address reply");
    auto timers=packetFields(action("dhcp6_timers","traffic").value(3).toString());
    expect(timers.contains("IAID")&&timers.contains("T1 ")&&timers.contains("T2 ")&&timers.contains("Адрес действует"),"readable lease timers");
    openSample("49-provider");
    expect(packetFields(action("dhcp_broadcast","traffic").value(3).toString()).contains("BROADCAST "),"visible client broadcast flag");
    openSample("04-lacp");
    expect(run("mac_bundle").contains("TTL="),"generate LAN traffic before inspecting MAC table");
    bridge.execute(3,"enable\nshow mac address-table");
    expect(bridge.output(3).contains("Po1")&&bridge.output(3).contains("Fa0/1"),"physical and logical MAC learning");
    openSample("07-cities",12);
    auto neighbor=run("bgp_hold");
    expect(neighbor.contains("Established")&&neighbor.contains("Hold 90")&&neighbor.contains("Встречных открытий"),"negotiated BGP hold");
    openSample("50-native",12);
    auto peers=run("bgp_multipath");
    expect(peers.contains("65004 65006")&&peers.contains("65005 65006")&&peers.contains("LOCAL_PREF"),"two unequal alternatives");
    openSample("26-air");
    auto ap=action("wifi_legacy","radio").value(3).toInt();
    auto wifi=bridge.info(ap)["radio"].toMap();
    auto probeTime=[&](){
        for(auto row:bridge.info(3)["radio"].toMap()["management"].toList()){
            auto frame=row.toMap();
            if(str(frame,"frame")=="Probe Request")return num(frame,"airUs");
        }
        return 0;
    };
    auto originalAir=probeTime();
    wifi["op"]="radio";wifi["mixed24"]=true;
    expect(num(wifi,"band")==24&&bridge.configure(ap,wifi),"enable 802.11b/g on the sample AP");
    bridge.advance(SEC);
    expect(originalAir>0&&probeTime()>originalAir,"legacy basic rate takes longer");
    openSample("27-campus",21);
    auto clock=run("ntp_stratum");
    expect(clock.contains("stratum 3")&&clock.contains("Root Delay")&&observed("NTP").contains("Ответ"),"campus time service");
    // A guide must expose an observation on the selected topology. Exercise
    // both sides of each change, including the manual part of the guide.
    auto manual=[&](QString key,int offset,int id,QString commands){
        auto topic=book.topic(key);
        auto sample=get.call({str(topic,"preset")}).toVariant().toMap();
        const auto step=sample["steps"].toList().value(num(topic,"step")-1+offset).toList();
        expect(step.value(2)=="cli"&&step.value(3).toInt()==id&&step.value(1).toString().contains("\n"+commands+"\n"),key+" visible commands match the exercise");
        return terminal(id,commands);
    };
    openSample("01-campus");
    auto cable=[&](QString key){return action(key,"wire").value(3).toInt();};
    const int copper=cable("twisted");
    expect(num(bridge.info(copper),"speed")==100&&num(bridge.info(cable("gi")),"speed")==1000,"FastEthernet versus Gigabit Ethernet");
    expect(cable("fa")==copper&&bridge.setCableLength(copper,true,20),"lock the copper run");
    bridge.moveItems({Map{{"id",1},{"x",450},{"y",100}}});
    expect(num(bridge.info(copper),"length")==20,"pinned distance survives a move");
    bool groupBytes=false;
    run("bit");
    for(auto raw:bridge.events("ARP",0)){
        const auto hex=str(bridge.details(num(raw.toMap(),"serial")),"hex");
        if(hex.startsWith("0000   ff ff ff ff ff ff "))groupBytes=true;
    }
    expect(groupBytes&&action("byte","cli")==action("bit","cli"),"six broadcast octets in the ARP request");
    run("checksum");
    bool recalc=false;
    for(auto raw:bridge.events("ICMP",0)){
        const auto serial=num(raw.toMap(),"serial");
        auto hop=bridge.hop(serial);
        if(num(hop,"a")!=4||num(hop,"b")!=5)continue;
        QSet<QString> changed;
        for(auto row:bridge.compareFrames(num(hop,"parent"),serial)["rows"].toList())
            if(flag(row.toMap(),"changed"))changed.insert(str(row.toMap(),"name"));
        if(changed.contains("TTL")&&changed.contains("Сумма IPv4"))recalc=true;
    }
    expect(recalc,"ICMP forwarded by R4 has both TTL and header checksum changes");
    expect(run("l6").contains("charset=utf-8"),"HTTP text encoding is visible");
    openSample("01-campus");
    expect(run("fin").contains("200 OK")&&observed("TCP").contains("FIN, ACK · 80 →")&&
           observed("TCP").contains(QRegularExpression("FIN, ACK · [0-9]+ → 80")),"both TCP endpoints finish");
    expect(run("rst").contains("Закрыт порт 81")&&observed("TCP").contains("RST, ACK · 81 →"),"closed web port replies with reset");
    auto linkStatus=[&](QString change){
        return terminal(4,"conf t\ninterface Gi0/0\n"+change+"\nend\nshow ip interface brief").simplified();
    };
    expect(run("shutdown").simplified().contains("Gi0/0 192.168.10.1 up")&&
           linkStatus("shutdown").contains("Gi0/0 192.168.10.1 administratively down")&&
           linkStatus("no shutdown").contains("Gi0/0 192.168.10.1 up"),"recover the shut interface");
    openSample("04-lacp");
    expect(run("pagp").contains("LACP"),"start with LACP");
    manual("pagp",0,3,"conf t\ninterface range Gi0/1 - 2\nchannel-group 1 mode desirable\nend");
    manual("pagp",1,4,"conf t\ninterface range Gi0/1 - 2\nchannel-group 1 mode auto\nend");
    bridge.advance(10*SEC);
    expect(terminal(4,"show pagp neighbor").count("Bundled")==2&&run("pagp").contains("PAgP"),"two ports negotiate PAgP");
    openSample("15-office");
    int phoneSwitch=action("voice","cli").value(3).toInt();
    auto running=manual("voice",0,phoneSwitch,"conf t\nvlan 20\nexit\ninterface Fa0/3\nswitchport voice vlan 20\nend\nshow running-config");
    expect(running.simplified().contains("interface Fa0/3 switchport access vlan 1 switchport voice vlan 20"),"voice VLAN and access VLAN coexist");
    openSample("24-areas",15);
    auto ospfFrames=packetFields(action("multicast","traffic").value(3).toString());
    expect(ospfFrames.contains("224.0.0.5")&&ospfFrames.contains("01:00:5e:00:00:05")&&ospfFrames.contains("TTL 1"),"OSPF local multicast");
    expect(ospfFrames.contains("пока не обнаружены")&&ospfFrames.contains("Соседи 10.0.0.")&&ospfFrames.contains("Флаги I M MS")&&
           observed("OSPF").contains("LS Request")&&observed("OSPF").contains("LS Update"),"visible OSPF formation sequence");
    expect(run("ospf_p2p").count("point-to-point")==2&&run("ospf_stub").simplified().contains("O IA 0.0.0.0/0"),"P2P links and stub default");
    openSample("37-nssa",9);
    expect(run("ospf_asbr").simplified().contains("7 NSSA External 10.62.0.0 10.0.0.5"),"ASBR originates type 7");
    expect(run("dr").contains("point-to-point")&&action("ospf_two","cli")==action("dr","cli")&&
           action("ospf_drother","cli")==action("dr","cli"),"start elections before observing their effects");
    manual("dr",0,3,"conf t\ninterface Gi0/1\nip ospf priority 0\nip ospf network broadcast\nend");
    manual("dr",1,4,"conf t\ninterface Gi0/0\nip ospf priority 0\nip ospf network broadcast\nend");
    bridge.advance(10*SEC);
    expect(terminal(4,"show ip ospf neighbor").contains("2-Way/DROTHER"),"two ineligible neighbors stop at 2-Way");
    manual("dr",2,4,"conf t\ninterface Gi0/0\nip ospf priority 1\nend");
    bridge.advance(10*SEC);
    expect(terminal(3,"show ip ospf neighbor").contains("Full/DR")&&terminal(4,"show ip ospf neighbor").contains("Full/DROTHER"),"one eligible neighbor enables full adjacency");
    openSample("07-cities",12);
    run("trace");
    bridge.advance(7*SEC);
    auto route=bridge.output(1).simplified();
    expect(route.contains("1 10.37.1.1 2 192.0.2.2 3 198.51.100.2 4 10.37.2.10")&&
           observed("ICMP").contains("Исчерпан TTL")&&action("ttl","cli")==action("trace","cli"),"three ICMP Time Exceeded replies before the endpoint");
    auto editPeer=[&](QString key,QString field,QString value){
        auto choice=action(key,"bgp");
        int id=choice.value(3).toInt();
        Map update;
        for(auto raw:bridge.info(id)["bgp"].toMap()["peers"].toList())
            if(raw.toMap()["address"]==choice.value(5))update=raw.toMap();
        update.insert({{"op","protocol"},{"kind","bgp"},{"mode","neighbor"},{field,value}});
        expect(choice.value(4)=="peer"&&bridge.configure(id,update),key+" edit the linked peer");
        bridge.advance(9*SEC);
    };
    editPeer("med","med","35");
    expect(terminal(3,"show ip bgp").simplified().contains("10.37.2.0/24 192.0.2.2 35"),"MED reaches an external neighbor");
    editPeer("bgp_noexport","tag","no-export");
    expect(terminal(4,"show ip bgp 10.37.2.0/24").contains("no-export")&&
           !terminal(3,"show ip bgp").contains("10.37.2.0/24"),"NO_EXPORT keeps a local path but stops eBGP export");
    openSample("23-reflector",12);
    expect(terminal(3,"show ip bgp 10.62.0.0/24").contains("65023:62"),"original community");
    editPeer("bgp_community","tag","65023:63");
    expect(terminal(3,"show ip bgp 10.62.0.0/24").contains("65023:63"),"updated community reaches iBGP client");
    editPeer("bgp_noadv","tag","no-advertise");
    expect(terminal(4,"show ip bgp 10.62.0.0/24").contains("no-advertise")&&
           !terminal(3,"show ip bgp").contains("10.62.0.0/24"),"NO_ADVERTISE also stops internal reflection");
    openSample("38-mp6",12);
    expect(terminal(3,"show ip bgp neighbors").contains("Established"),"dual-family session ready");
    editPeer("bgp_max","maximum","1");
    expect(terminal(3,"show ip bgp neighbors").contains("Лимит 1 префиксов превышен"),"one prefix too many across both families");
    auto radioFor=[&](QString key){return bridge.info(action(key,"radio").value(3).toInt())["radio"].toMap();};
    auto join=[&](QString key){
        QStringList frames;
        for(auto raw:radioFor(key)["management"].toList())frames<<str(raw.toMap(),"frame");
        return frames;
    };
    openSample("14-echo");
    const auto sae=join("sae");
    expect(sae.count("SAE Commit")==2&&sae.count("SAE Confirm")==2&&sae.lastIndexOf("SAE Confirm")<sae.indexOf("Association Request"),"SAE before association");
    auto client=radioFor("mimo");
    const int two=num(client,"mbps");
    client["op"]="radio";client["streams"]=1;
    expect(bridge.configure(3,client),"set one spatial stream");
    bridge.advance(2*SEC);
    int one=num(radioFor("mimo"),"mbps");
    expect(one>0&&one<two,"one stream reduces throughput at the same spot");
    openSample("26-air");
    expect(str(radioFor("owe"),"auth")=="owe"&&join("owe").contains("Open System · ответ")&&
           join("owe").join(" ").contains("Обмен ключами"),"enhanced open still exchanges keys");
    openSample("27-campus",8);
    auto roam=[&](int x){
        bridge.moveItems({Map{{"id",action("roaming","radio").value(3)},{"x",x},{"y",-430}}});
        bridge.advance(SEC);
        return num(radioFor("hysteresis"),"ap");
    };
    expect(roam(-1457)==34&&roam(-1818)==34&&roam(-2190)==82&&roam(-1818)==82&&roam(-1457)==34,
           "station stays on different access points at the same midpoint");
    if(vpn::wireAvailable){
        auto tunnel=[&](QString key){
            return bridge.info(action(key,"tunnel").value(3).toInt())["tunnels"].toMap()["profiles"].toList().value(0).toMap();
        };
        openSample("08-sites");
        run("handshake");
        expect(observed("WireGuard").contains("Ответ на рукопожатие")&&observed("WireGuard").contains("Защищённые данные"),"first tunnel session");
        auto preview=tunnel("amnezia");
        preview.insert({{"op","protocol"},{"kind","tunnel"},{"protocol","awg2"},{"padding",32},{"mtu",1360}});
        expect(bridge.configure(3,preview)&&num(tunnel("amnezia"),"overhead")==92,"first simulated AWG header cost");
        preview["padding"]=64;
        expect(bridge.configure(3,preview)&&num(tunnel("amnezia"),"overhead")==124,"simulated AWG header cost");
        openSample("22-ipsec");
        auto idle=tunnel("dpd");
        idle.insert({{"op","protocol"},{"kind","tunnel"},{"keepalive",15}});
        expect(bridge.configure(3,idle),"set DPD on one endpoint");
        bridge.advance(40*SEC);
        expect(observed("IKEv2").contains("INFORMATIONAL · запрос")&&observed("IKEv2").contains("INFORMATIONAL · ответ"),"idle IKEv2 liveness exchange");
        bridge.browse(1,"10.22.2.10");bridge.advance(2*SEC);
        expect(str(tunnel("aesgcm"),"protocol")=="ipsec"&&observed("ESP").contains("SPI")&&
               str(bridge.webStatus(1),"status")=="200","IPsec carries the HTTP exchange");
    }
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
