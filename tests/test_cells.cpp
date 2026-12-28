// A regular canvas with two separate wired servers and two BSSs.
// Compare busy time / destructive interference, then retune during traffic.
#include "Bridge.h"
#include <QCoreApplication>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(failures<15)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    auto step=[&](Ns span){while(span>0){auto dt=std::min<Ns>(span,40*MS);b.advance(dt);span-=dt;}};
    auto radio=[&](int id){return b.info(id)["radio"].toMap();};
    auto ch=[&](int id,int n){
        auto m=radio(id);m["op"]="radio";m["channel"]=n;
        EXPECT(b.configure(id,m));step(SEC);
    };
    EXPECT(b.openPreset("42-cells"));if(b.presetKey()!="42-cells")return 1;
    auto doc=b.snapshot();step(SEC);
    EXPECT(!b.practiceId()&&!b.dirty()&&num(radio(2),"ap")==1&&num(radio(3),"ap")==7);
    EXPECT(flag(radio(1),"sharedAir")&&flag(radio(7),"sharedAir"));
    auto events=b.events("",0).size();auto counters=radio(1);
    auto trial=b.compareCells(1,2,3,149,false);
    std::cout<<QJsonDocument::fromVariant(trial).toJson(QJsonDocument::Compact).toStdString()<<'\n';
    auto ab=trial["current"].toMap(),off=trial["trial"].toMap();
    EXPECT(num(ab,"channel")==36&&num(ab,"overlaps")>0&&num(ab,"losses")>0);
    EXPECT(num(off,"channel")==149&&num(off,"overlaps")==0&&num(off,"total")==128);
    EXPECT(ab["mbps"].toDouble()<off["mbps"].toDouble()&&num(ab,"tries")>num(off,"tries"));
    EXPECT(num(ab,"hear")==0&&num(off,"hear")==0);
    auto down=b.compareCells(1,2,3,149,true)["current"].toMap();
    EXPECT(num(down,"hear")==2&&num(down,"deferred")>0);
    EXPECT(trial==b.compareCells(1,2,3,149,false));
    EXPECT(b.compareCells(1,2,3,36,false)["trial"]==ab);
    EXPECT(b.compareCells(1,2,2,36,false).isEmpty()&&b.compareCells(1,3,2,44,false).isEmpty());
    EXPECT(b.compareCells(1,2,8,36,true).isEmpty()&&b.compareCells(1,2,3,37,true).isEmpty());
    EXPECT(b.snapshot()==doc&&radio(1)==counters&&events==b.events("",0).size()&&!b.dirty());
    auto check=[&](){
        for(auto pair:{std::pair{2,4},std::pair{3,8}}){
            EXPECT(b.probe(pair.first,pair.second,""));step(SEC);EXPECT(num(b.probeStatus(),"received")==1);
        }
    };
    check();
    auto launch=[&](){
        b.execute(2,"iperf3 -c 10.50.0.4 -u -b 8M -l 1250 -t 1");
        b.execute(3,"iperf3 -c 10.51.0.8 -u -b 8M -l 1250 -t 1");
    };
    auto flood=[&](bool overlap){
        int before=0;
        for(int i:{1,7})before+=num(radio(i),"foreignLosses");
        b.clearEvents();launch();step(4*SEC);
        int delta=-before;
        for(int i:{1,7})delta+=num(radio(i),"foreignLosses");
        EXPECT(overlap?delta>0:delta==0);
        int frames=0,disturbed=0;
        auto all=b.events("iPerf3",0);
        if(all.empty())all=b.events("",0);
        for(auto raw:all){
            auto info=b.details(num(raw.toMap(),"serial"))["timing"].toMap();
            if(flag(info,"radio"))++frames;
            if(info.contains("otherCount")){
                ++disturbed;EXPECT(num(info,"otherNs")>0&&!str(info,"otherAP").isEmpty()&&info.contains("otherMin"));
                EXPECT(num(info,"otherCount")>=num(info,"otherLosses"));
            }
            if(disturbed>12)break;
        }
        EXPECT(frames>0);
        EXPECT(overlap?disturbed>0:disturbed==0);
        for(int id:{2,3}){
            auto result=b.speedInfo(id);
            if(!flag(result,"complete")||!num(result,"received"))std::cerr<<b.output(id).right(600).toStdString()<<'\n';
            EXPECT(flag(result,"complete")&&num(result,"received")>0&&num(result,"received")<=1'000'000);
            if(!overlap)EXPECT(num(result,"received")==1'000'000&&!num(result,"loss"));
        }
        std::cout<<(overlap?"shared":"separate")<<" RF losses "<<delta<<" UDP received "
            <<num(b.speedInfo(2),"received")<<" and "<<num(b.speedInfo(3),"received")<<" B\n";
    };
    flood(true);EXPECT(b.snapshot()==doc);
    ch(1,149);
    EXPECT(!flag(radio(1),"sharedAir")&&!flag(radio(7),"sharedAir"));
    check();flood(false);
    EXPECT(b.compareCells(1,2,3,36,false)["trial"]==ab);
    EXPECT(b.load(doc));step(SEC);
    EXPECT(flag(radio(1),"sharedAir"));
    b.moveItems({Map{{"id",6},{"x",550},{"y",5}}});
    auto clear=b.compareCells(1,2,3,149,false)["current"].toMap();
    EXPECT(num(clear,"hear")==2&&num(clear,"deferred")>0);
    EXPECT(num(clear,"losses")<num(ab,"losses"));
    b.undo(false);step(SEC);EXPECT(b.snapshot()==doc);
    launch();step(85*MS);b.removeItems({7});step(4*SEC);
    EXPECT(!flag(radio(1),"sharedAir")&&!num(radio(3),"ap")&&flag(b.speedInfo(2),"complete"));
    EXPECT(b.load(doc));step(SEC);
    EXPECT(num(radio(3),"ap")==7&&b.compareCells(1,2,3,149,false)==trial);
    std::cout<<checks<<" Wi-Fi BSS checks, "<<failures<<" failures\n";
    return failures?1:0;
}
