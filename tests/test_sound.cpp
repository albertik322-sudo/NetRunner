#include "Feedback.h"
#include <QCoreApplication>
#include <QDataStream>
#include <QFile>
#include <QSet>
#include <cmath>
#include <iostream>

int main(int argc,char** argv){
    using namespace feedback;
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    QSet<QByteArray> unique;
    Samples wav;
    for(int id=0;id<Count;++id){
        for(int variant=0;variant<4;++variant){
            auto sample=render(Tone(id),variant);
            EXPECT(sample.size()>rate*.03&&sample.size()<rate*.3);
            if(sample.empty())continue;
            EXPECT(!sample.front()&&!sample.back());
            double peak=0,sum=0,dc=0,diff=0,prev=0;
            for(auto v:sample){
                double x=v/32768.;
                peak=std::max(peak,std::abs(x));
                diff=std::max(diff,std::abs(x-prev));prev=x;
                sum+=x*x;dc+=x;
            }
            EXPECT(peak<.25&&peak>.06);
            EXPECT(diff<.06);
            EXPECT(std::abs(dc/sample.size())<.002);
            EXPECT(sum/sample.size()<.005&&sum/sample.size()>.0002);
            unique.insert(QByteArray(reinterpret_cast<const char*>(sample.data()),int(sample.size()*2)));
            if(!variant){
                for(auto v:sample)wav.push_back(int16_t(v*.32));
                wav.resize(wav.size()+rate/3,0);
            }
        }
    }
    EXPECT(cue("place")==Place&&cue("remove")==Remove&&cue("wall")==Wall&&cue("page")==Page);
    EXPECT(cue("checkpoint")==Select&&cue("solved")==Solved&&cue("solved")!=cue("checkpoint"));
    EXPECT(unique.size()==Count*4);
    Feedback test(true);
    test.adjust(true,32);test.play("pc");
    EXPECT(test.count()==1&&test.latest()=="pc");
    test.play("tap");EXPECT(test.count()==1);
    test.adjust(false,100);test.play("plug");EXPECT(test.count()==1);
    test.adjust(true,0);test.play("solved");EXPECT(test.count()==1);
    test.adjust(true,32);test.play("router");EXPECT(test.count()==2);
    test.play("solved");EXPECT(test.count()==3&&test.latest()=="solved");
    test.adjust(false,100);test.play("checkpoint");test.play("solved");EXPECT(test.count()==3);
    EXPECT(cue("pc")!=cue("router")&&cue("switch")!=cue("server"));
    if(app.arguments().contains("--silent-output"))EXPECT(silentOutputCheck());
    int index=app.arguments().indexOf("--wav");
    if(index>=0){
        QFile f(app.arguments().value(index+1));
        EXPECT(f.open(QIODevice::WriteOnly));
        QDataStream out(&f);out.setByteOrder(QDataStream::LittleEndian);
        auto bytes=quint32(wav.size()*2);
        out.writeRawData("RIFF",4);out<<quint32(36+bytes);out.writeRawData("WAVEfmt ",8);
        out<<quint32(16)<<quint16(1)<<quint16(1)<<quint32(rate)<<quint32(2*rate)<<quint16(2)<<quint16(16);
        out.writeRawData("data",4);out<<bytes;
        for(auto sample:wav)out<<qint16(sample);
        EXPECT(out.status()==QDataStream::Ok);
    }
    std::cout<<checks<<" audio checks, "<<failures<<" failures\n";
    return failures?1:0;
}
