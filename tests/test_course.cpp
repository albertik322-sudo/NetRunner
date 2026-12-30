#include "Bridge.h"
#include <QCoreApplication>
#include <QFile>
#include <QJSEngine>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    QJSEngine js;
    int checks=0,failures=0;
    auto expect=[&](bool ok,QString note){
        ++checks;
        if(!ok){qWarning().noquote()<<"FAIL"<<note;++failures;}
    };
    auto load=[&](QString path){
        QFile f(QString(COURSE_PATH)+"/"+path);
        if(!f.open(QIODevice::ReadOnly)){expect(false,path);return;}
        auto result=js.evaluate(QString::fromUtf8(f.readAll()).replace(".pragma library",""),path);
        expect(!result.isError(),path+" "+result.toString());
    };
    load("Academy.js");load("Guidance.js");load("StudySteps.js");
    QSet<int> order;
    auto position=js.globalObject().property("position");
    auto explain=js.evaluate("(function(r,id,n){const info=i=>n[i]||{};return [titleFor(r,id,info),hintFor(r,id,info)]})");
    const QRegularExpression draft(R"(^(?:ping [0-9.]+|tracert [0-9.]+|ipconfig|nslookup [a-z.]+|show [a-z ]+|type [a-z.]+)$)");
    auto resolve=js.evaluate("(function(r,id,n){return links(r,id,function(i){return n[i]||{}},Object.keys(n).map(function(k){return n[k]}))})");
    Bridge b(nullptr,true);
    expect(b.library().size()==54,"demo, 50 lessons and three final exams");
    auto guide=js.globalObject().property("guide");
    // Run the same JavaScript as the inspector, not just its static template.
    // These calls also catch missing bindings before a button is clicked.
    auto live=js.evaluate(R"JS((function(step,code,sim){
        const s=resolve(step,sim.devices,sim.links,sim,code)
        const state=status(s,code,sim,true,-1)
        return {step:s,feedback:state?.text||""}
    }))JS");
    auto resolveRule=js.globalObject().property("ruleFor");
    auto recovery=js.globalObject().property("recovery");
    QJSEngine::setObjectOwnership(&b,QJSEngine::CppOwnership);
    auto jsSim=js.newQObject(&b);
    const QRegularExpression ipv4(R"(\b(?:\d{1,3}\.){3}\d{1,3}\b)");
    auto clean=[&](const QString& text){return !text.contains("undefined")&&!text.contains("[object ")&&!text.contains("NaN");};
    int stepsChecked=0;
    List all;
    for(int id=1;id<b.library().size();++id){
        QString prefix=QString::number(id)+" ";
        expect(b.example(id),prefix+"load");
        auto lesson=b.lesson();
        int place=position.call({id}).toInt();
        expect(place>0&&place<b.library().size()&&!order.contains(place),prefix+"unique position");
        order.insert(place);
        auto rules=lesson["rules"].toList();
        expect(!rules.empty(),prefix+"rules");
        if(flag(lesson,"exam")){
            expect(id>=51&&id<=53&&num(lesson,"level")==id-50,prefix+"final per course");
            expect(place==position.call({id==51?46:id==52?44:50}).toInt()+1,prefix+"after last lesson");
            expect(guide.call({id}).isNull()&&rules.size()==5,prefix+"no tutorial");
            for(const auto& entry:rules){
                auto row=entry.toMap();
                expect(!row.contains("hint")&&!row.contains("value")&&!str(row,"title").isEmpty(),prefix+"no answer");
                expect(!ipv4.match(str(row,"label")).hasMatch(),prefix+"no fixed IP");
            }
            continue;
        }
        if(id>=45&&id<=50){
            expect(flag(lesson,"wavePractice"),prefix+"open coverage on entry");
            expect(num(lesson,"level")==1+(id-45)/2,prefix+"wave difficulty");
            auto initial=b.grade();
            expect(initial.size()==rules.size()&&initial.contains(false),prefix+"requires an intervention");
            auto readings=b.waveSurvey(1.5,false)["meters"].toList();
            expect(readings.size()==(id==48?2:1),prefix+"station count");
            for(const auto& entry:readings){
                auto m=entry.toMap();
                auto board=b.measureFor(m["x"].toDouble(),m["y"].toDouble(),num(m,"id"),m["replyPower"].toDouble(),
                                        num(m,"station"),num(m,"storey")).value(0).toMap();
                expect(board.contains("totalLevel")&&m["level"]==board["totalLevel"],prefix+"same signal as receiver");
                for(auto name:{"sinr","phy","upMargin","wavelength"})
                    expect(m.contains(name)&&m.value(name)==board.value(name),prefix+"board and guide "+name);
            }
        }
        auto tour=guide.call({id}).toVariant().toMap();
        Map nodes;
        for(auto raw:b.devices()){
            auto d=b.info(num(raw.toMap(),"id"));
            nodes[QString::number(num(d,"id"))]=d;
        }
        auto nodesValue=js.toScriptValue(nodes);
        int ruleIndex=0;
        expect(!ipv4.match(str(lesson,"goal")).hasMatch(),prefix+"address in goal");
        for(auto raw:rules){
            auto selected=resolveRule.call({js.toScriptValue(raw),ruleIndex++,id,jsSim});
            expect(!selected.isError(),prefix+"resolve rule "+selected.toString());
            auto rule=selected.toVariant().toMap();
            expect(!ipv4.match(str(rule,"label")).hasMatch(),prefix+"address in checklist "+str(rule,"label"));
            auto copy=explain.call({js.toScriptValue(rule),id,nodesValue});
            expect(!copy.isError(),prefix+"explain");
            for(auto t:copy.toVariant().toList()){
                auto message=t.toString();
                expect(message.size()>=4&&!message.contains("undefined")&&!message.contains("[object "),prefix+"bad hint "+message);
            }
            auto result=resolve.call({js.toScriptValue(rule),id,nodesValue});
            auto list=result.toVariant().toList();
            QString label=prefix+str(rule,"type")+" "+str(rule,"value");
            expect(!result.isError()&&!list.isEmpty(),label+" link "+result.toString());
            if(id==46&&str(rule,"type")=="wave"){
                expect(str(list.value(0).toMap(),"action")=="waveRoom",label+" 3D classroom action");
                expect(str(list.value(1).toMap(),"action")=="waveEcho",label+" software classroom action");
            }
            if(str(rule,"type")=="wave"){
                auto result=recovery.call({id,js.toScriptValue(tour["steps"]),jsSim,js.toScriptValue(rule)});
                auto plan=result.toVariant().toMap();
                auto task=tour["steps"].toList().value(num(plan,"index",-1)).toMap();
                expect(!result.isError()&&num(task["options"].toMap(),"row",-1)==ruleIndex-1,label+" targeted retry");
                expect(!str(plan,"button").isEmpty()&&str(plan,"text").size()>30&&clean(str(plan,"text")),label+" retry instructions");
                if(str(rule,"value")=="passage")
                    expect(str(plan,"text").contains("AP3")&&str(plan,"text").contains("0 дБ"),label+" action and exact target");
                if(str(rule,"value")=="paths")
                    expect(str(plan,"text").contains("нажмите «Пути»"),label+" require intentional path observation");
            }
            for(auto value:list){
                auto link=value.toMap();
                auto target=num(link,"id");
                auto d=nodes.value(QString::number(target)).toMap();
                auto section=str(link,"section");
                expect(!str(link,"title").isEmpty()&&!section.isEmpty(),label+" empty link");
                expect((target==0||!d.isEmpty())&&section!="missing",label+" missing "+QString::number(target));
                if(section=="services")expect(str(d,"type")=="server",label+" service");
                if(section=="protocols"||section=="subinterfaces")expect(str(d,"type")=="router",label+" router");
                if(section=="switching"||section=="protection")expect(str(d,"type")=="switch",label+" switch");
                if(section=="radio")expect(str(d,"type")=="laptop"||str(d,"type")=="ap",label+" wifi");
                if(str(link,"action")=="probe"||str(link,"action")=="cable")expect(nodes.contains(str(link,"extra")),label+" extra");
                if(!str(link,"port").isEmpty()&&target){
                    bool found=false;
                    for(auto p:d["ports"].toList())if(str(p.toMap(),"name")==str(link,"port"))found=true;
                    expect(found,label+" missing port "+str(link,"port"));
                }
            }
        }
        expect(!tour.empty(),prefix+"missing walkthrough");
        if(!tour.empty()){
            auto steps=tour["steps"].toList();
            expect(str(tour,"intro").size()>=30&&!str(tour,"question").isEmpty()&&str(tour,"why").size()>18,prefix+"context");
            QSet<QString> answers;
            for(auto answer:tour["answers"].toList())answers<<answer.toString().trimmed();
            expect(answers.size()==3&&!answers.contains(""),prefix+"three distinct answers");
            expect(!steps.empty(),prefix+"steps");
            expect(tour["answers"].toList().size()==3&&num(tour,"right",-1)>=0&&num(tour,"right")<3,prefix+"quiz");
            for(auto raw:steps){
                auto step=raw.toMap();
                expect(!str(step,"title").isEmpty()&&!str(step,"body").isEmpty()&&!str(step,"button").isEmpty(),prefix+"step text");
                const auto kind=str(step,"action");
                const auto options=step["options"].toMap();
                const auto dev=nodes.value(str(step,"id")).toMap();
                expect(str(step,"tip").size()>=18,prefix+"missing step tip "+str(step,"title"));
                if(kind=="cli")expect(draft.match(str(options,"command")).hasMatch(),prefix+"CLI draft");
                if(kind=="cable"||kind=="ping")expect(options.contains("actor")||
                    (num(step,"extra")!=num(step,"id")&&nodes.contains(str(step,"extra"))),prefix+"pair");
                if(kind=="web")expect(!str(options,"url").isEmpty(),prefix+"browser url");
                if(kind=="services")expect(str(dev,"type")=="server"&&QStringList{"dns","dhcp","http","tftp","ntp","syslog"}.contains(str(options,"part")),prefix+"role "+str(options,"part"));
                if(kind=="config"&&num(step,"id")&&id!=36&&!str(step,"extra").isEmpty()){
                    bool found=false;
                    for(auto p:dev["ports"].toList())if(str(p.toMap(),"name")==str(step,"extra"))found=true;
                    expect(found,prefix+"invalid port "+str(step,"extra"));
                }
                if(kind=="rule"){
                    int index=num(step,"extra");
                    expect(index>=0&&index<rules.size(),prefix+"guide rule index");
                }
                auto actual=live.call({js.toScriptValue(step),id,jsSim});
                auto data=actual.toVariant().toMap();
                auto active=data["step"].toMap();
                QString label=prefix+str(step,"title");
                expect(!actual.isError()&&!active.isEmpty(),label+" live guide "+actual.toString());
                auto hint=str(active,"example");
                expect(hint.size()>=12&&clean(hint),label+" example "+hint);
                expect(clean(str(data,"feedback")),label+" feedback "+str(data,"feedback"));
                expect(!ipv4.match(str(active,"title")+" "+str(active,"body")+" "+str(active,"button")).hasMatch(),label+" address outside lamp");
                ++stepsChecked;
                auto nodeId=num(step,"id");
                if(nodeId>0)expect(nodes.contains(QString::number(nodeId)),prefix+"unknown device "+QString::number(nodeId));
            }
        }
        if(app.arguments().contains("--json")){
            all<<Map{{"code",id},{"name",b.title()},{"nodes",nodes},{"lesson",lesson},{"guide",tour}};
        }
    }
    auto checkScript=[&](QString code){
        auto result=js.evaluate(code);
        expect(!result.isError()&&result.toBool(),code+" -> "+result.toString());
    };
    checkScript("bounds({ip:'172.24.99.48',prefix:23}).network==='172.24.98.0/23'");
    checkScript("formTip({options:{form:{ip:'172.21.15.17',prefix:23}}},2).includes('от 172.21.14.1 до 172.21.15.254')");
    checkScript("formTip({options:{form:{ip:'192.0.2.5',prefix:30}}},25).includes('от 192.0.2.5 до 192.0.2.6')");
    checkScript("ruleFor({type:'ip',id:2},1,2,{links:[],devices:[{type:'pc',id:1,ip:'172.18.6.1'}],info:id=>({ports:id===1?[{ip:'172.18.6.1',prefix:27}]:[{}]})}).pairHint.includes('172.18.6.20')");
    checkScript("neighbors({ip:'172.24.98.255',prefix:23},{ip:'172.24.99.0',prefix:23})");
    checkScript("!neighbors({ip:'10.0.0.1',prefix:24},{ip:'10.0.0.1',prefix:24})");
    checkScript("!neighbors({ip:'192.0.2.1',prefix:30},{ip:'192.0.2.3',prefix:30})");
    checkScript("neighbors({ip:'192.0.2.2',prefix:31},{ip:'192.0.2.3',prefix:31})");
    checkScript("freeIn(bounds({ip:'192.0.2.1',prefix:30}),{'192.0.2.1':true},'','10.0.2.1')==='192.0.2.2'");
    checkScript("freeIn(bounds({ip:'192.0.2.1',prefix:30}),{'192.0.2.1':true,'192.0.2.2':true},'','')===''");
    checkScript("freeIn(bounds({ip:'198.51.100.1',prefix:32}),{'198.51.100.1':true},'','')===''");
    checkScript("poolExample({ports:[{ip:'192.0.2.1',prefix:30}]},{})===null");
    checkScript("poolExample({ports:[{ip:'192.0.2.3',prefix:29}]},{}).to==='192.0.2.6'");
    checkScript("siteFor(7,i=>i===2?{ip:'172.18.6.1',services:{zone:'A lab.local 10.1.1.1\\nA Garden.test 172.18.6.1'}}:{},1,[])==='garden.test'");
    checkScript("addresses({services:{zone:'A 10.0.0.1 10.0.0.1\\nAAAA student.test 2001:db8::1'}}).length===0");
    checkScript("numberOf('10.2.256.4')===-1&&numberOf('10.02.1.4')===-1&&numberOf('10.2.3')===-1");
    checkScript("sharedFile(i=>({files:i===2?[{name:'plan.txt',size:5},{name:'my-map.txt',size:24}]:[{name:'my-map.txt',size:24}]}))==='my-map.txt'");
    auto watched=js.evaluate(R"JS((function(sim){
        const survey=sim.waveSurvey(1.5,false)
        const group=guide(46).steps.filter(s=>s.options.check==="wave")
        return group.map(s=>!!status(s,46,sim,true,-1,survey)?.ok)
    }))JS");
    expect(b.example(46),"open echo practice");b.advance(2*SEC);
    auto flags=[&](){return watched.call({jsSim}).toVariant().toList();};
    expect(flags()==List({false,false,false,false}),"no progress just for reading the automatically shown echoes");
    expect(b.observeWave("slice",3,120,0,2.1,1,false)&&flags()==List({false,false,false,true}),"accept high slice first");
    expect(b.observeWave("pulse",3,120,0,2.1,1,false)&&flags()==List({true,false,false,true}),"pulse without viewing paths");
    expect(b.observeWave("paths",3,120,0,2.1,1,false)&&flags()==List({true,true,false,true}),"explicit path display");
    expect(b.observeWave("slice",3,120,0,.7,1,false)&&flags()==List({true,true,true,true}),"all four observations");
    expect(b.bestResult().isEmpty(),"observation progress is separate from grading");
    // Inspect the same live DUAL table that appears next to the lesson.
    expect(b.example(43),"branch lab");
    auto reserve=guide.call({43}).toVariant().toMap()["steps"].toList().last().toMap();
    auto hint=[&](){return str(live.call({js.toScriptValue(reserve),43,jsSim}).toVariant().toMap(),"feedback");};
    for(int id:{3,4,5,6})b.execute(id,"enable\nconf t\nno router eigrp "+QString::number(id==5?210:120)+
            "\nrouter eigrp 345\nnetwork 10.43.0.0 0.0.255.255\nend");
    b.advance(5*SEC);
    expect(hint().contains("28416")&&hint().contains("28672")&&hint().contains("10.43.4.2"),"live spare "+hint());
    expect(b.configure(11,{{"op","physical"},{"speedMbps",100},{"queueLimit",128},
            {"berExponent",0},{"checkReach",false}}),"limit only the alternate route");
    b.advance(7*SEC);
    expect(hint().contains("Нет готового резерва")&&hint().contains("28672"),"live cost change "+hint());
    expect(b.example(8),"cache feedback lab");
    auto site=b.info(2)["services"].toMap();
    site["http"]=true;site["op"]="services";
    expect(b.configure(2,site),"enable HTTP");
    Map step{{"action","web"},{"id",1},{"options",Map{{"url","lab.local"},{"check","web"}}}};
    for(QString status:{"200","304"}){
        b.browse(1,"lab.local");b.advance(SEC);
        auto copy=live.call({js.toScriptValue(step),8,jsSim}).toVariant().toMap();
        expect(str(b.webStatus(1),"status")==status&&str(copy,"feedback").contains(status),"HTTP feedback "+status+" "+str(copy,"feedback"));
    }
    expect(stepsChecked>=190,"all course steps checked");
    if(!all.empty())std::cout<<QJsonDocument::fromVariant(all).toJson(QJsonDocument::Compact).toStdString()<<"\n";
    else std::cout<<stepsChecked<<" steps, "<<checks<<" course checks, "<<failures<<" failures\n";
    return failures?1:0;
}
