#include "Bridge.h"
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>
#include <random>

// Exercise the actual editor, association state machine and ICMP path in
// example 26. Receiver and material data are checked in test_physics.
// The optional CSV reports simulated observations, not laboratory readings.
namespace {
struct Sweep {
    QTemporaryDir temp;
    Bridge app{nullptr,true};
    QFile results;
    int checks=0,errors=0,profiles=0,positions=0,blocked=0;
    int reflected=0,diffracted=0,asymmetric=0,recovered=0,rollbacks=0;
    Map initial;
    static constexpr int ap=2,laptop=3,server=1;
    void expect(bool ok,const char* expr,int line){
        ++checks;
        if(!ok&&++errors<=16)
            std::cerr<<"profile "<<profiles<<", position "<<positions<<", line "<<line<<": "<<expr<<"\n";
    }
#define EXPECT(expr) expect(bool(expr),#expr,__LINE__)
    bool start(const QString& target){
        if(!temp.isValid())return false;
        QObject::connect(&app,&Bridge::problem,&app,[this](QString message){
            if(++errors<=16)std::cerr<<message.toStdString()<<"\n";
        });
        if(!app.openPreset("26-air"))return false;
        app.play(false,1);app.advance(2*SEC);
        initial=app.snapshot();
        if(!target.isEmpty()){
            results.setFileName(target);
            if(!results.open(QIODevice::WriteOnly|QIODevice::NewOnly))return false;
            return write(QString(QChar(0xFEFF))+
                "№;Условие;AP2, МГц;Полоса AP2, МГц;AP2, дБм;AP4, МГц;AP4, дБм;Ноутбук, дБм;"
                "Потери в кирпиче, дБ;Сильнейшее отражение, дБм;Полезный сигнал, дБм;Шум и помехи, дБм;"
                "SINR, дБ;Запас ответа, дБ;Запас к клиенту, дБ;Свободное время, %;PHY, Мбит/с;"
                "Прогноз связи;Подключение;Ответ на ping");
        }
        return true;
    }
    bool write(const QString& line){
        const auto bytes=(line+"\r\n").toUtf8();
        return results.write(bytes)==bytes.size();
    }
    Map station()const{return app.info(laptop).value("radio").toMap();}
    bool connected()const{return str(station(),"state")=="Подключено";}
    static Map tx(int band,int ch,int power,int width=20){
        return {{"band",band},{"channel",ch},{"dbm",power},{"rfWidth",width}};
    }
    void reopen(const Map& reading,double x,double y,double power){
        const auto doc=app.snapshot();
        const auto dest=QUrl::fromLocalFile(temp.filePath(QString("Радиосеть %1.ntt").arg(++recovered)));
        EXPECT(app.save(dest)&&app.open(dest));
        app.advance(2*SEC);
        EXPECT(app.snapshot()==doc&&connected()==flag(reading,"available"));
        EXPECT(app.measureFor(x,y,ap,power,laptop).value(0).toMap()==reading);
    }
    bool verify(const Map& reading){
        const bool available=flag(reading,"available");
        EXPECT(available==connected());
        const auto radio=station();
        if(connected()){
            EXPECT(num(reading,"phy")==num(radio,"phy"));
            EXPECT(num(reading,"mbps")==num(radio,"mbps"));
            EXPECT(num(reading,"signal")==num(radio,"signal"));
            EXPECT(num(reading,"mcs")==num(radio,"mcs"));
        }else EXPECT(num(radio,"ap")==0&&num(radio,"mbps")==0);
        const bool sent=app.probe(laptop,server);
        app.advance(2*SEC);
        const bool reply=sent&&num(app.probeStatus(),"received")==1;
        EXPECT(sent&&reply==available);
        if(!reply)++blocked;
        return reply;
    }
    void profile(QString label,int band,int ch,int power,int otherBand,int otherCh,int otherPower,int replyPower,int width=20){
        ++profiles;
        const Map changes{{"2",tx(band,ch,power,width)},{"3",Map{{"dbm",replyPower}}},{"4",tx(otherBand,otherCh,otherPower)}};
        auto old=app.snapshot();
        const auto preview=app.previewRadio(68,5,ap,changes,app.walls(),replyPower,laptop);
        EXPECT(!preview.isEmpty()&&app.snapshot()==old);
        EXPECT(app.applyAirPlan(changes));
        app.advance(2*SEC);
        const auto view=app.measureFor(68,5,ap,replyPower,laptop).value(0).toMap();
        EXPECT(view==preview);
        const auto up=view["upMargin"].toDouble(),down=view["downMargin"].toDouble();
        EXPECT((std::min(up,down)>=-1.e-6)==flag(view,"available"));
        const bool associated=connected();
        const bool arrived=verify(view);
        if(profiles%67==0)reopen(view,68,5,replyPower);
        if(!results.isOpen())return;
        auto echo=view["echoes"].toList().value(0).toMap();
        const int center=net::rf::Band{otherBand,otherCh,20}.frequency();
        QStringList row{QString::number(profiles),label};
        for(int v:{num(view,"frequency"),width,power,center,otherPower,replyPower})row<<QString::number(v);
        for(double v:{view["loss"].toDouble(),echo["signal"].toDouble(),view["totalLevel"].toDouble(),
                      view["combined"].toDouble(),view["sinr"].toDouble(),up,down})
            row<<QString::number(v,'g',7).replace('.',',');
        row<<QString::number(num(view,"airtime"))<<QString::number(num(view,"phy"));
        for(bool v:{flag(view,"available"),associated,arrived})row<<(v?"Да":"Нет");
        EXPECT(write(row.join(';')));
    }
    void bands(){
        for(int power=-5;power<=32;++power)
            profile("Изменение мощности AP4",24,6,15,24,8,power,15);
        for(int band:{24,50,60})for(int width:{20,40,80,160}){
            if(band==24&&width>40)continue;
            int ch=band==24?6:band==50?36:113;
            int other=band==24?50:24;
            int c=other==50?36:6;
            for(int p=-5;p<=32;++p){
                profile("Изменение мощности AP2",band,ch,p,other,c,7,15,width);
                profile("Изменение мощности ноутбука",band,ch,15,other,c,7,p,width);
            }
        }
        for(int band:{24,50,60})for(int ch=1;ch<=233;++ch)for(int w:{20,40,80,160})
            if(net::rf::Band{band,ch,w}.valid())
                profile("Общий первичный канал",band,ch,15,band,ch,15,15,w);
        EXPECT(profiles==1141&&blocked>0&&blocked<profiles);
        if(results.isOpen()){EXPECT(results.flush());results.close();}
        std::cout<<profiles<<" profiles, "<<blocked<<" expected disconnections\n";
    }
    void move(){
        blocked=0;
        EXPECT(app.openPreset("26-air"));
        app.advance(SEC);
        std::mt19937 rnd(3721);
        for(int band:{24,50,60}){
            const auto own=tx(band,band==24?6:band==50?36:113,15);
            EXPECT(app.applyAirPlan({{"2",own},{"4",tx(band==24?50:24,band==24?36:6,7)}}));
            app.advance(SEC);
            for(int i=0;i<720;++i){
                ++positions;
                if(i%36==0){
                    Map wall=app.info(6);
                    const auto specimen=app.specimens().at((i/36)%7).toMap();
                    wall["material"]=specimen["material"];wall["specimen"]=specimen["specimen"];
                    wall["rough"]=double((i/36)%4);
                    EXPECT(app.wall(wall)==6);
                }
                if(i%20==0){
                    int a=int(rnd()%38)-5,c=int(rnd()%38)-5;
                    EXPECT(app.applyAirPlan({{"2",Map{{"dbm",a}}},{"3",Map{{"dbm",c}}}}));
                }
                const double x=double(int(rnd()%720)-360),y=double(int(rnd()%590)-295);
                const auto before=app.snapshot();
                const auto power=station()["powerDbm"].toDouble();
                const auto estimate=app.previewRadio(x,y,ap,{},app.walls(),power,laptop);
                EXPECT(!estimate.isEmpty()&&before==app.snapshot());
                app.moveItems({Map{{"id",laptop},{"x",x},{"y",y}}});
                app.advance(SEC);
                const auto view=app.measureFor(x,y,ap,power,laptop).value(0).toMap();
                EXPECT(estimate==view);
                for(QString key:{"totalLevel","reply","downMargin","upMargin","sinr","wavelength","fresnel","pointLevel","delta","spread"})
                    EXPECT(view.contains(key)&&std::isfinite(view[key].toDouble()));
                if(i%15==7){
                    const auto after=app.snapshot();
                    app.undo(false);EXPECT(before==app.snapshot());
                    app.undo(true);app.advance(SEC);
                    EXPECT(after==app.snapshot()&&connected()==flag(view,"available"));
                    ++rollbacks;
                }
                if(i%161==0)reopen(view,x,y,power);
                verify(view);
                if(!view["echoes"].toList().isEmpty())++reflected;
                if(!view["edges"].toList().isEmpty())++diffracted;
                if((view["downMargin"].toDouble()>=0)!=(view["upMargin"].toDouble()>=0))++asymmetric;
            }
        }
        EXPECT(app.openPreset("26-air"));app.advance(SEC);
        EXPECT(initial==app.snapshot());
        EXPECT(positions==2160&&reflected&&diffracted&&asymmetric&&blocked&&blocked<positions);
        std::cout<<positions<<" positions, "<<blocked<<" offline, "<<reflected<<" with echoes, "
                 <<diffracted<<" with diffraction, "<<asymmetric<<" one way, "
                 <<rollbacks<<" undo/redo pairs, "<<recovered<<" files reopened\n";
    }
#undef EXPECT
};
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    const auto args=app.arguments();
    if(argc!=1&&(argc!=3||args[1]!="--csv"))return 2;
    Sweep sweep;
    if(!sweep.start(argc==3?args[2]:QString()))return 2;
    sweep.bands();
    sweep.move();
    std::cout<<sweep.checks<<" air lab checks, "<<sweep.errors<<" failures\n";
    return sweep.errors?1:0;
}
