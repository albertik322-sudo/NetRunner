// Test data lives under a new private directory. This source can also be
// linked against the previous version's editor to make a real old profile.
#include "Bridge.h"
#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>
#include <iostream>

static int checks=0,errors=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++errors;}}while(false)
static QString label(int id){return QStringLiteral("Наблюдение к работе № %1").arg(id);}
static void create(const QString& dir){
    Bridge b(nullptr,false,dir);
    EXPECT(b.progress().isEmpty());
    for(int id=1;id<=44;++id){
        EXPECT(b.example(id));
        EXPECT(b.practiceId()==id);
        EXPECT(b.annotate(label(id),230,130,0,0)>0);
        if(id==1){
            EXPECT(b.revealHint(0));EXPECT(b.connectPorts(1,"",2,"","auto",7)>0);
            auto checked=b.assess();
            EXPECT(checked.size()==2&&!checked.contains(false));
            EXPECT(num(b.bestResult(),"stars")==3);
        }else if(id==2){
            EXPECT(b.configure(1,{{"op","host"},{"ip","192.168.1.53"},{"prefix",24}}));
            auto checked=b.assess();
            EXPECT(checked.contains(false)&&checked.contains(true));
        }else EXPECT(b.checkpointLesson());
        EXPECT(flag(b.bestResult(),"draft"));
    }
    EXPECT(b.progress().size()==44);
    EXPECT(b.openPreset("22-ipsec"));
    EXPECT(b.annotate("Отчёт по защищённой линии",200,110,0,0)>0);
    EXPECT(b.save(QUrl::fromLocalFile(QDir(dir).filePath("Моя сеть.ntt"))));
    b.discardRecovery();
}
static void verify(const QString& dir){
    Bridge b(nullptr,false,dir);
    QObject::connect(&b,&Bridge::problem,[](QString msg){
        ++errors;std::cerr<<"unexpected problem "<<msg.toStdString()<<"\n";
    });
    EXPECT(b.progress().size()==44);
    for(int id=1;id<=44;++id){
        EXPECT(b.resumeLesson(id));EXPECT(b.practiceId()==id);
        bool hasNote=false;
        for(auto raw:b.notes())if(raw.toMap().values().contains(label(id)))hasNote=true;
        if(!hasNote)std::cerr<<"lost note in exercise "<<id<<"\n";
        EXPECT(hasNote);
        if(id==1){
            EXPECT(b.links().size()==1&&b.lesson()["used"].toList().size()==1);
            EXPECT(num(b.bestResult(),"stars")==3&&num(b.bestResult(),"attempts")==1);
            EXPECT(b.savedEvaluation().size()==2&&b.savedEvaluation()==b.grade());
        }else if(id==2){
            EXPECT(str(b.info(1),"ip")=="192.168.1.53");
            EXPECT(!flag(b.bestResult(),"complete")&&num(b.bestResult(),"done")==1);
            EXPECT(b.savedEvaluation().size()==3);
        }
    }
    EXPECT(b.resumeLesson(1,true)&&b.links().size()==1);
    EXPECT(num(b.bestResult(),"stars")==3);
    EXPECT(b.open(QUrl::fromLocalFile(QDir(dir).filePath("Моя сеть.ntt"))));
    EXPECT(b.devices().size()==5&&b.links().size()==4);
    EXPECT(b.probe(1,2));b.advance(SEC);
    EXPECT(num(b.probeStatus(),"received")==1&&!b.events("ESP",0).empty());
    b.discardRecovery();
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    if(!vpn::wireAvailable)return 0;
    QTemporaryDir tmp;
    if(!tmp.isValid())return 2;
    auto args=app.arguments();
    if(args.size()==3&&args.at(1)=="--write"){
        auto output=args.at(2);
        if(!QDir::isAbsolutePath(output)||QFileInfo::exists(output)||!QDir().mkpath(output))return 2;
        create(output);
    }else if(args.size()==3&&args.at(1)=="--read"){
        auto input=args.at(2);
        if(!QDir::isAbsolutePath(input)||!QFileInfo::exists(QDir(input).filePath("Моя сеть.ntt")))return 2;
        verify(input);
    }else if(args.size()==1){
        create(tmp.path());verify(tmp.path());
    }else return 2;
    std::cout<<checks<<" upgrade checks, "<<errors<<" failures\n";
    return errors?1:0;
}
