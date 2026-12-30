#include "Bridge.h"
#include <QCoreApplication>
#include <QSet>
#include <QTemporaryDir>
#include <iostream>

static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL #"<<id<<" line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    Bridge b(nullptr,true);
    const auto items=b.library();
    int id=0;
    QSet<int> levels;
    int lessons=0;
    for(id=1;id<items.size();++id){
        const auto item=items[id].toMap();
        if(!flag(item,"exam")){++lessons;continue;}
        const int level=num(item,"level");
        EXPECT(level>=1&&level<=3&&!levels.contains(level));
        levels.insert(level);
        EXPECT(b.example(id)&&b.practiceId()==id);
        auto task=b.lesson();
        EXPECT(flag(task,"exam")&&num(task,"level")==level);
        EXPECT(num(item,"minutes")>=15);
        const auto rules=task["rules"].toList();
        EXPECT(rules.size()==5&&str(task,"theory").isEmpty());
        for(const auto& row:rules){
            const auto rule=row.toMap();
            EXPECT(!str(rule,"label").isEmpty()&&!rule.contains("hint"));
        }
        const auto before=b.snapshot();
        const auto results=b.grade();
        EXPECT(results.size()==5&&!results.contains(true));
        EXPECT(before==b.snapshot());
        for(int correct=0;correct<=5;++correct){
            List marks;
            for(int i=0;i<5;++i)marks<<bool(i<correct);
            auto rating=b.rating(marks);
            EXPECT(num(rating,"stars")==correct&&num(rating,"limit")==5);
            EXPECT(num(rating,"score")==20*correct);
        }
    }
    EXPECT(lessons==50);
    EXPECT(levels.size()==3);
#include "ExamSetup.inc"
#include "ExamPress.inc"
#include "ExamBranch.inc"
    auto exercise=[&](int code,auto setup,auto damage){
        id=code;
        if(!b.example(id)){EXPECT(false);return;}
        EXPECT(!b.revealHint(0));
        EXPECT(!b.assign({}));
        auto forged=b.snapshot(),task=b.lesson();
        task["used"]=List{0};forged["lesson"]=task;
        EXPECT(!b.load(forged));
        task.remove("used");task["goal"]="Different question";forged["lesson"]=task;
        EXPECT(!b.load(forged));
        for(bool alt:{false,true}){
            EXPECT(b.example(id));
            setup(alt);
            auto original=b.snapshot();
            auto checksBefore=b.bestResult();
            auto result=b.grade();
            if(result.size()!=5||result.contains(false))std::cerr<<"Exam "<<id<<"/"<<alt<<" results "
                <<QJsonDocument::fromVariant(result).toJson(QJsonDocument::Compact).toStdString()<<"\n";
            EXPECT(result.size()==5&&!result.contains(false));
            EXPECT(b.snapshot()==original&&b.bestResult()==checksBefore);
            EXPECT(b.assess()==result);
            EXPECT(num(b.bestResult(),"stars")==5&&num(b.bestResult(),"score")==100);
            EXPECT(b.savedSteps().isEmpty()&&b.savedEvaluation()==result);
            EXPECT(b.resumeLesson(id)&&b.snapshot()==original);
            EXPECT(b.savedEvaluation()==result&&b.grade()==result);
        }
        for(int row=0;row<5;++row){
            EXPECT(b.example(id));
            setup(false);damage(row);
            auto before=b.snapshot();
            const auto result=b.assess();
            if(id==52)EXPECT(result.count(true)==4);
            if(result.size()!=5||result.value(row).toBool())std::cerr<<"Unexpected credit #"<<id<<" row "<<row<<"\n";
            EXPECT(result.size()==5&&!result.value(row).toBool());
            EXPECT(before==b.snapshot());
            EXPECT(num(b.bestResult(),"lastStars")==result.count(true));
            EXPECT(num(b.bestResult(),"stars")==5&&flag(b.bestResult(),"complete"));
        }
        EXPECT(b.resumeLesson(id,true)&&num(b.rating(b.grade()),"stars")==5);
        EXPECT(b.example(-2)&&num(b.rating(b.grade()),"stars")==0);
        EXPECT(num(b.bestResult(),"stars")==5);
    };
    exercise(51,media,breakMedia);
    exercise(52,press,breakPress);
    exercise(53,branch,breakBranch);
    // The reader's laptop learns its default gateway solely via DHCP option
    // 121. The legacy Router field on Server6 is intentionally empty.
    id=51;{
        EXPECT(b.example(id));media(false);
        auto services=b.info(6)["services"].toMap();
        services["op"]="services";
        services["gateway"]="";
        services["dhcpRoutes"]="0.0.0.0/0 192.168.14.1";
        EXPECT(b.configure(6,services));
        const auto result=b.grade();
        EXPECT(result.size()==5&&!result.contains(false));
    }
    pressViaRoute();
    portalAfterFailure();
    // A disconnected guest is not an ACL. It must not, however, remove
    // credit for a functioning employee route and real PAT translation.
    id=53;EXPECT(b.example(id));branch(false);
    EXPECT(b.configure(2,{{"op","power"}}));
    auto offline=b.grade();
    EXPECT(offline.size()==5&&!offline.value(0).toBool()&&offline.value(1).toBool()&&
           !offline.value(2).toBool()&&offline.value(3).toBool()&&!offline.value(4).toBool());
    EXPECT(b.example(id));branch(false);translatedGuest();
    const auto downstream=b.grade();
    EXPECT(downstream.size()==5&&!downstream.contains(false));
    cli(7,"interface Gi0/1\nno ip access-group 131 in\ninterface Gi0/2\nno ip access-group 131 in");
    const auto noAcl=b.grade();
    EXPECT(noAcl.size()==5&&!noAcl.value(2).toBool()&&!noAcl.value(4).toBool());
    // Dummy links to a dead-end switch cannot prove redundancy. Both
    // clients and their gateway would stay on SW6 even with both links cut.
    id=52;EXPECT(b.example(id));press(false);
    bool moved=false;
    for(auto line:b.links()){
        auto cable=line.toMap();
        int a=num(cable,"a"),c=num(cable,"b");
        if((a==7&&c==8)||(a==8&&c==7)){
            b.removeItems({num(cable,"id")});
            wire(6,8,"Fa0/3","Gi0/0");moved=true;break;
        }
    }
    const auto bypass=b.grade();
    EXPECT(moved&&bypass.size()==5&&bypass.count(true)==4&&!bypass.value(4).toBool());
    EXPECT(b.example(id));press(false);
    int extra=b.add("pc",448,-162);EXPECT(extra>0);wire(extra,6);
    host(extra,"10.32.1.49",24,"10.32.1.1");
    const auto fullPool=b.grade();
    EXPECT(fullPool.size()==5&&fullPool.count(true)==4&&!fullPool.value(1).toBool());
    id=51;EXPECT(b.example(id));media(false);
    // SW4 may be reached over an extra switch. With both endpoints on
    // the extra switch a spare, unused NIC on SW4 cannot earn this star.
    auto unplug=[&](int dev){
        for(auto raw:b.links()){
            const auto m=raw.toMap();
            if((num(m,"a")==dev&&num(m,"b")==4)||(num(m,"b")==dev&&num(m,"a")==4)){
                b.removeItems({num(m,"id")});return;
            }
        }
        EXPECT(false);
    };
    const int relay=b.add("switch",95,-301);EXPECT(relay>0);
    unplug(1);wire(1,relay,"eth0");wire(relay,4);
    const auto indirect=b.grade();
    EXPECT(indirect.size()==5&&!indirect.contains(false));
    unplug(6);wire(6,relay);
    EXPECT(b.configure(1,{{"op","power"}}));
    EXPECT(b.configure(1,{{"op","module"}}));
    EXPECT(b.configure(1,{{"op","power"}}));
    wire(1,4,"eth1");
    const auto idle=b.grade();
    EXPECT(idle.size()==5&&!idle.value(0).toBool());
    // Close the editor between attempts. The real progress files must keep
    // the latest draft separate from the best score and the passed version.
    QTemporaryDir records;
    EXPECT(records.isValid());
    if(!records.isValid())return 2;
    id=51;EXPECT(b.example(id));media(true);
    auto successful=b.snapshot();
    breakMedia(4);
    auto partial=b.snapshot();
    {
        Bridge first(nullptr,false,records.path());
        first.upgradeScores(R"({"51":{"score":100,"complete":true}})");
        EXPECT(!first.progress().contains("51"));
        EXPECT(first.load(partial)&&first.practiceId()==id);
        auto check=first.assess();
        EXPECT(check.size()==5&&check.count(true)==4);
        EXPECT(!flag(first.bestResult(),"complete")&&num(first.bestResult(),"stars")==4);
    }
    {
        Bridge second(nullptr,false,records.path());
        EXPECT(second.resumeLesson(id));
        EXPECT(second.savedEvaluation().count(true)==4&&second.savedSteps().isEmpty());
        EXPECT(second.load(successful)&&second.assess().count(true)==5);
        EXPECT(num(second.bestResult(),"stars")==5&&num(second.bestResult(),"attempts")==2);
        EXPECT(second.load(partial)&&second.assess().count(true)==4);
    }
    {
        Bridge third(nullptr,false,records.path());
        EXPECT(third.resumeLesson(id));
        EXPECT(third.savedEvaluation().count(true)==4&&third.grade().count(true)==4);
        EXPECT(num(third.bestResult(),"stars")==5&&num(third.bestResult(),"lastStars")==4);
        EXPECT(flag(third.bestResult(),"complete")&&num(third.bestResult(),"attempts")==3);
        EXPECT(third.resumeLesson(id,true)&&third.grade().count(true)==5);
    }
    std::cout<<checks<<" checks for "<<levels.size()<<" exams, "<<failures<<" failures\n";
    return failures?1:0;
}
