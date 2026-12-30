#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QEventLoop>
#include <QTimer>
#include <QThreadPool>
#include <iostream>

static int checks=0,failed=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failed;}}while(false)
static void staticSolution(Bridge& b){
    // A default on the left and a host route on the right, different from both hints.
    b.execute(3,"en\nconf t\nip route 0.0.0.0 0.0.0.0 10.0.1.2\nend");
    b.execute(4,"en\nconf t\nip route 10.0.0.10 255.255.255.255 10.0.1.1\nend");
}
static void configure(Bridge& b,int i,QString address){
    EXPECT(b.configure(i,{{"op","host"},{"ip",address},{"prefix",24}}));
}
static void alternativeSolutions(){
    Bridge b(nullptr,true);
    EXPECT(b.example(2));
    EXPECT(b.practiceId()==2);
    configure(b,1,"192.168.1.47");configure(b,2,"192.168.1.47");
    EXPECT(b.assess().contains(false));
    EXPECT(!flag(b.bestResult(),"complete"));
    EXPECT(num(b.bestResult(),"stars")==0);
    configure(b,2,"192.168.1.201");
    EXPECT(!b.assess().contains(false));
    EXPECT(num(b.bestResult(),"stars")==3);
    EXPECT(b.example(9));staticSolution(b);
    EXPECT(!b.assess().contains(false));
    EXPECT(num(b.bestResult(),"stars")==3);
    EXPECT(b.example(21));
    b.execute(3,"en\nconf t\nint Gi0/1\nswitchport mode trunk\nend");
    b.execute(4,"en\nconf t\nint Gi0/0\nno sh\nint Gi0/0.75\nencapsulation dot1q 10\nip address 10.1.0.1 255.255.255.0\nint Gi0/0.91\nencapsulation dot1q 20\nip address 10.2.0.1 255.255.255.0\nend");
    EXPECT(!b.assess().contains(false));EXPECT(num(b.bestResult(),"stars")==3);
    EXPECT(b.example(15));
    auto radio=b.info(3)["radio"].toMap();radio["op"]="radio";radio["channel"]=13;
    EXPECT(b.configure(3,radio));EXPECT(!b.assess().contains(false));
    EXPECT(num(b.bestResult(),"stars")==3);
    EXPECT(b.example(16));
    for(int id:{3,4,5})b.execute(id,"en\nconf t\nspanning-tree mode rapid-pvst\nspanning-tree priority "+QString::number(id==3?16384:id==4?8192:4096)+"\nend");
    EXPECT(!b.assess().contains(false));EXPECT(num(b.bestResult(),"stars")==3);
    EXPECT(b.example(1));
    auto original=b.snapshot();auto copy=original;
    auto task=copy["lesson"].toMap();task["rules"]=List{Map{{"type","power"},{"id",1},{"label","Проверка питания"}}};
    copy["lesson"]=task;
    EXPECT(b.load(copy));EXPECT(b.practiceId()==0);
    EXPECT(!b.assess().contains(false));EXPECT(num(b.bestResult(),"stars")==3);
    EXPECT(!b.progress().contains("1"));EXPECT(!b.checkpointLesson());
    EXPECT(b.load(original));EXPECT(b.bestResult().isEmpty());
}
static void ospfDrafts(){
    // The original OSPF paragraph shipped both before and after the edition field.
    for(bool withEdition:{false,true}){
        QTemporaryDir directory;EXPECT(directory.isValid());
        Bridge b(nullptr,false,directory.path());
        EXPECT(b.example(11));
        auto doc=b.snapshot();
        const auto current=b.lesson();
        auto legacy=doc["lesson"].toMap();
        if(!withEdition)legacy.remove("edition");
        legacy["theory"]="Область 0 объединяет соседей. Обмен LSA описывает связи, затем каждый роутер рассчитывает кратчайшие пути.";
        legacy["used"]=List{0};
        doc["lesson"]=legacy;
        EXPECT(b.load(doc));
        EXPECT(b.practiceId()==11);
        EXPECT(b.lesson()["theory"]==current["theory"]);
        EXPECT(b.lesson()["used"].toList()==List{0});
        EXPECT(b.annotate("Проверить маршрут R4",230,130,0,0)>0);
        const auto notes=b.notes();
        EXPECT(b.checkpointLesson());
        Bridge next(nullptr,false,directory.path());
        EXPECT(next.resumeLesson(11));
        EXPECT(next.practiceId()==11&&next.notes()==notes);
        EXPECT(next.lesson()["theory"]==current["theory"]);
        EXPECT(next.lesson()["used"].toList()==List{0});
        EXPECT(next.snapshot()["lesson"].toMap()["theory"]==legacy["theory"]);
        // A teacher's version with the same code and historical text stays separate.
        legacy["goal"]="Проверьте маршрут до филиала";
        doc["lesson"]=legacy;
        EXPECT(next.load(doc));
        EXPECT(next.practiceId()==0);
        EXPECT(next.lesson()["theory"]==legacy["theory"]);
        EXPECT(!next.checkpointLesson());
        EXPECT(next.resumeLesson(11)&&next.notes()==notes);
        next.discardRecovery();b.discardRecovery();
    }
}
static void partialProgress(){
    Bridge b(nullptr,true);
    auto catalogue=b.library();
    int maximum=0;
    for(int id=1;id<catalogue.size();++id){
        EXPECT(b.example(id));
        int size=b.lesson()["rules"].toList().size();
        int limit=flag(catalogue[id].toMap(),"exam")?5:3;
        maximum=std::max(size,maximum);
        List values;
        for(int i=0;i<size;++i)values<<false;
        for(int done=0;done<=size;++done){
            if(done)values[done-1]=true;
            auto badge=b.rating(values);
            EXPECT(num(badge,"stars")==done*limit/size&&num(badge,"limit")==limit);
            EXPECT(num(badge,"done")==done);
            EXPECT(qAbs(badge["fill"].toDouble()-double(limit)*done/size)<0.000001);
            EXPECT(flag(badge,"complete")==bool(done==size));
        }
        EXPECT(b.bestResult().empty());
    }
    EXPECT(maximum>3);
    EXPECT(b.example(2));
    EXPECT(b.rating({true,false}).empty());
    EXPECT(b.rating({true,true,true,true}).empty());
    b.rememberSteps({true,false,false},1);
    auto original=b.snapshot();
    EXPECT(b.checkpointLesson());
    EXPECT(num(b.bestResult(),"attempts")==0);
    EXPECT(!flag(b.bestResult(),"complete"));
    EXPECT(b.snapshot()==original);
    EXPECT(b.example(3));EXPECT(b.resumeLesson(2));
    EXPECT(num(b.savedSteps(),"cursor")==1);
    EXPECT(b.savedSteps()["checks"].toList()==List({true,false,false}));
    EXPECT(!flag(b.bestResult(),"complete"));
    EXPECT(b.example(1));
    EXPECT(b.savedSteps().isEmpty());
    EXPECT(b.example(9));EXPECT(b.revealHint(0));
    List yes;for(auto rule:b.lesson()["rules"].toList())yes<<true;
    EXPECT(b.rating(yes)["fill"].toDouble()==2);
    EXPECT(b.revealHint(1));
    EXPECT(b.rating(yes)["fill"].toDouble()==1);
    // A background response must never grade another revision or leak
    // simulated traffic into the user's running topology.
    List result;
    int calls=0;
    QEventLoop loop;
    QObject::connect(&b,&Bridge::previewReady,&loop,[&](List checks){result=checks;++calls;loop.quit();});
    b.previewGrade();
    EXPECT(b.example(2));
    b.previewGrade();
    configure(b,1,"192.168.1.25");
    auto before=b.snapshot();
    auto packets=b.count();
    b.previewGrade();
    QTimer::singleShot(5000,&loop,&QEventLoop::quit);
    loop.exec();
    EXPECT(calls==1);
    EXPECT(result==List({true,false,false}));
    EXPECT(b.snapshot()==before&&b.count()==packets);
    EXPECT(num(b.bestResult(),"attempts")==0&&!flag(b.bestResult(),"complete"));
    b.previewGrade();b.example(4);
    QThreadPool::globalInstance()->waitForDone(5000);
    QCoreApplication::processEvents();
    EXPECT(calls==1);
}
static void persist(){
    QTemporaryDir directory;EXPECT(directory.isValid());
    {
        Bridge b(nullptr,false,directory.path());
        EXPECT(b.progress().isEmpty());EXPECT(b.resumeLesson(1));
        EXPECT(b.revealHint(0));EXPECT(b.connectPorts(1,"",2,"","auto",7)>0);
        auto result=b.assess();
        EXPECT(result.size()==2&&!result.contains(false));
        EXPECT(b.savedEvaluation()==result);
        EXPECT(b.practiceId()==1);EXPECT(num(b.bestResult(),"stars")==3);
        EXPECT(num(b.bestResult(),"score")==100);
        EXPECT(b.example(2));configure(b,1,"192.168.1.53");
        auto partial=b.assess();EXPECT(partial.contains(false)&&partial.contains(true));
        EXPECT(!flag(b.bestResult(),"complete"));EXPECT(num(b.bestResult(),"done")==1);
        EXPECT(b.example(9));EXPECT(b.revealHint(0));EXPECT(b.revealHint(1));staticSolution(b);
        EXPECT(!b.assess().contains(false));EXPECT(num(b.bestResult(),"stars")==1);
        EXPECT(num(b.bestResult(),"score")==96);
        EXPECT(b.example(-2));EXPECT(b.revealHint(0));staticSolution(b);
        b.undo(false);EXPECT(b.lesson()["used"].toList().size()==1);b.undo(true);
        EXPECT(!b.assess().contains(false));EXPECT(num(b.bestResult(),"stars")==2);
        EXPECT(num(b.bestResult(),"score")==98);
        EXPECT(b.example(-2));staticSolution(b);
        EXPECT(!b.assess().contains(false));EXPECT(num(b.bestResult(),"stars")==3);
        EXPECT(num(b.bestResult(),"score")==100);
        EXPECT(b.example(-2));EXPECT(b.revealHint(0));EXPECT(b.revealHint(0));staticSolution(b);
        EXPECT(!b.assess().contains(false));EXPECT(num(b.bestResult(),"lastStars")==2);
        EXPECT(num(b.bestResult(),"lastScore")==98);
        EXPECT(num(b.bestResult(),"attempts")==4);
        EXPECT(num(b.bestResult(),"score")==100);
        EXPECT(b.example(3));EXPECT(b.connectPorts(1,"",3,"","auto",15)>0);
        EXPECT(b.checkpointLesson());EXPECT(b.savedEvaluation().empty());
        b.discardRecovery();
    }
    {
        Bridge b(nullptr,false,directory.path());EXPECT(b.progress().size()==4);
        EXPECT(b.resumeLesson(9,true));EXPECT(b.practiceId()==9);
        EXPECT(b.lesson()["used"].toList().empty());EXPECT(num(b.bestResult(),"stars")==3);
        EXPECT(b.resumeLesson(9));EXPECT(b.lesson()["used"].toList().size()==1);
        EXPECT(!b.savedEvaluation().empty());EXPECT(b.savedEvaluation()==b.grade());
        EXPECT(b.resumeLesson(3));EXPECT(b.links().size()==1);
        EXPECT(b.resumeLesson(2));EXPECT(b.info(1)["ip"]=="192.168.1.53");
        EXPECT(b.savedEvaluation().size()==3);
        configure(b,2,"192.168.1.122");EXPECT(b.savedEvaluation().empty());
        EXPECT(b.checkpointLesson());EXPECT(b.savedEvaluation().empty());
        EXPECT(!b.assess().contains(false));EXPECT(flag(b.bestResult(),"complete"));
        EXPECT(b.resumeLesson(1,true));EXPECT(b.links().size()==1);EXPECT(b.savedEvaluation().size()==2);
        b.upgradeScores(R"({"1":{"score":1,"complete":true},"17":{"score":96,"complete":true},"0":{"score":100,"complete":true}})");
        EXPECT(num(b.progress()["1"].toMap(),"score")==100);
        EXPECT(num(b.progress()["17"].toMap(),"stars")==2);
        EXPECT(!b.progress().contains("0"));
        Bridge another(nullptr,false,directory.path());
        EXPECT(another.example(5));EXPECT(another.assess().contains(false));
        EXPECT(b.example(8));EXPECT(b.assess().contains(false));
        another.readProgress();
        EXPECT(b.progress().contains("5"));EXPECT(another.progress().contains("8"));
        EXPECT(b.example(2));configure(b,1,"192.168.1.89");
        auto file=QUrl::fromLocalFile(directory.filePath("своя работа.ntt"));EXPECT(b.save(file));
        configure(b,2,"192.168.1.90");EXPECT(!b.checkpointLesson());
        b.discardRecovery();
    }
    {
        Bridge b(nullptr,false,directory.path());
        EXPECT(b.resumeLesson(2,true));EXPECT(b.info(1)["ip"]=="192.168.1.53");
        QFile f(directory.filePath("Practice/2-draft.ntt"));
        EXPECT(f.open(QIODevice::WriteOnly));f.write("{bad json");f.close();
        EXPECT(b.resumeLesson(2));EXPECT(b.practiceId()==2);
        EXPECT(b.info(1)["ip"].toString().isEmpty());EXPECT(num(b.bestResult(),"stars")==3);
    }
}
static void independentDrafts(){
    QTemporaryDir directory;EXPECT(directory.isValid());
    Bridge first(nullptr,false,directory.path());
    EXPECT(first.example(2));
    configure(first,1,"192.168.1.40");
    EXPECT(first.checkpointLesson());
    Bridge second(nullptr,false,directory.path());
    EXPECT(second.resumeLesson(2));
    configure(second,1,"192.168.1.42");
    EXPECT(second.checkpointLesson());
    // Closing an older window after its autosave must never undo a newer save.
    first.readProgress();
    EXPECT(first.checkpointLesson());
    Bridge fresh(nullptr,false,directory.path());
    EXPECT(fresh.resumeLesson(2));
    EXPECT(fresh.info(1)["ip"]=="192.168.1.42");
    // A genuinely divergent edit must stay open for Save As, without
    // displacing the newer draft or the best ever solution.
    configure(first,1,"192.168.1.43");
    EXPECT(!first.checkpointLesson());
    EXPECT(!first.safeToLeave());
    EXPECT(first.dirty());
    fresh.readProgress();
    EXPECT(fresh.resumeLesson(2));
    EXPECT(fresh.info(1)["ip"]=="192.168.1.42");
    EXPECT(first.save(QUrl::fromLocalFile(directory.filePath("Моя копия.ntt"))));
    EXPECT(!first.assess().empty());
    EXPECT(first.safeToLeave());
    configure(first,2,"192.168.1.55");
    EXPECT(!first.safeToLeave());
    const auto localResult=first.assess();
    EXPECT(!localResult.empty()&&!localResult.contains(false));
    EXPECT(first.save(QUrl())&&first.safeToLeave());
    fresh.readProgress();
    EXPECT(num(fresh.bestResult(),"stars")==3);
    EXPECT(fresh.resumeLesson(2,true));
    EXPECT(fresh.info(1)["ip"]=="192.168.1.43");
    EXPECT(fresh.resumeLesson(2));
    EXPECT(fresh.info(1)["ip"]=="192.168.1.42");
    EXPECT(fresh.open(QUrl::fromLocalFile(directory.filePath("Моя копия.ntt"))));
    EXPECT(fresh.info(1)["ip"]=="192.168.1.43");
    first.discardRecovery();second.discardRecovery();fresh.discardRecovery();
}
static void revertDraft(){
    QTemporaryDir directory;EXPECT(directory.isValid());
    Bridge b(nullptr,false,directory.path());
    EXPECT(b.example(2));EXPECT(!b.dirty());
    configure(b,1,"192.168.1.40");
    EXPECT(b.checkpointLesson());
    b.undo(false);EXPECT(!b.dirty());
    EXPECT(b.info(1)["ip"].toString().isEmpty());
    EXPECT(b.checkpointLesson());
    Bridge another(nullptr,false,directory.path());
    EXPECT(another.resumeLesson(2));
    EXPECT(another.info(1)["ip"].toString().isEmpty());
    EXPECT(!another.bestResult().contains("attempts"));
    b.rememberSteps({true,false,false},1);
    EXPECT(!b.dirty()&&b.safeToLeave());
    EXPECT(another.resumeLesson(2));
    EXPECT(num(another.savedSteps(),"cursor")==1);
    another.rememberSteps({true,true,false},2);
    EXPECT(another.safeToLeave());
    b.rememberSteps({true,false,true},2);
    EXPECT(!b.safeToLeave());
    EXPECT(b.resumeLesson(2));
    EXPECT(b.savedSteps()["checks"].toList()==List({true,true,false}));
    EXPECT(b.example(-1)&&b.safeToLeave());
    EXPECT(b.add("pc",120,110)>0&&!b.safeToLeave());
    b.discardRecovery();another.discardRecovery();
}
static void waveDrafts(){
    QTemporaryDir directory;EXPECT(directory.isValid());
    const auto task=QUrl::fromLocalFile(directory.filePath("echo.ntt"));
    {
        Bridge b(nullptr,false,directory.path());
        EXPECT(b.example(46));
        const auto initial=b.snapshot();
        EXPECT(b.grade()==List({false,false,false,false,true}));
        EXPECT(!b.dirty()&&b.snapshot()==initial);
        auto invalid=[&](List seen){
            auto doc=initial;
            auto lesson=doc["lesson"].toMap();lesson["inspected"]=seen;doc["lesson"]=lesson;
            EXPECT(!b.load(doc));EXPECT(b.snapshot()==initial);
        };
        invalid({"unknown"});invalid({false});invalid({.25});invalid({0,0});invalid({4});invalid({-1});
        EXPECT(!b.assign(b.lesson()));
        EXPECT(b.observeWave("paths",3,120,0,1.5,1,false));
        EXPECT(b.observeWave("slice",3,120,0,.4,1,false));
        EXPECT(b.observeWave("pulse",3,120,0,.4,1,false));
        EXPECT(b.dirty());EXPECT(b.revealHint(0));EXPECT(num(b.lesson(),"hintPrice")==0);
        EXPECT(b.grade()==List({true,true,true,false,true}));
        b.rememberSteps({true,true,true,false,false},3);
        EXPECT(b.checkpointLesson());EXPECT(!flag(b.bestResult(),"complete"));
        EXPECT(b.exportTask(task));
        b.discardRecovery();
    }
    {
        Bridge b(nullptr,false,directory.path());
        EXPECT(b.resumeLesson(46));EXPECT(b.practiceId()==46);
        EXPECT(num(b.savedSteps(),"cursor")==3);
        EXPECT(b.savedSteps()["checks"].toList()==List({true,true,true,false,false}));
        EXPECT(b.grade()==List({true,true,true,false,true}));
        EXPECT(!b.observeWave("pulse",3,120,0,1.5,1,false));
        EXPECT(b.observeWave("slice",3,120,0,2.4,1,true));
        const auto evaluation=b.assess();
        EXPECT(evaluation.size()==5&&!evaluation.contains(false));
        EXPECT(num(b.bestResult(),"stars")==3&&num(b.bestResult(),"score")==100);
        EXPECT(b.example(-2));EXPECT(b.lesson()["inspected"].toList().isEmpty());
        EXPECT(b.grade().contains(false));EXPECT(num(b.bestResult(),"stars")==3);
        EXPECT(b.resumeLesson(46,true));EXPECT(!b.grade().contains(false));
        b.discardRecovery();
    }
    {
        Bridge learner(nullptr,true);
        EXPECT(learner.open(task));EXPECT(learner.practiceId()==46);
        EXPECT(learner.lesson()["used"].toList().isEmpty());
        EXPECT(learner.lesson()["inspected"].toList().isEmpty());
        EXPECT(learner.grade()==List({false,false,false,false,true}));
    }
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    alternativeSolutions();ospfDrafts();partialProgress();persist();independentDrafts();revertDraft();waveDrafts();
    std::cout<<checks<<" checks, "<<failed<<" failures\n";return failed?1:0;
}
