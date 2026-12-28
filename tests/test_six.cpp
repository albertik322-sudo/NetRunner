#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    EXPECT(b.example(-1));
    int ap=b.add("ap",-30,40),client=b.add("laptop",30,40),server=b.add("server",-220,40);
    EXPECT(b.connectPorts(server,"",ap,"","auto",7)>0);
    EXPECT(b.configure(server,{{"op","host"},{"ip","10.4.0.1"},{"prefix",24}}));
    EXPECT(b.configure(client,{{"op","host"},{"ip","10.4.0.2"},{"prefix",24}}));
    Map cfg{{"op","radio"},{"enabled",true},{"secure",true},{"ssid","Лаборатория"},{"key","test-password"},
        {"wifi6",true},{"auth","wpa3"},{"band",60},{"width",160},{"channel",5},{"powerDbm",25},{"streams",2},{"guardNs",800}};
    EXPECT(b.channelPlan(ap,60,160).size()==56);
    EXPECT(b.channelPlan(ap,60,20).size()==59);
    EXPECT(b.channelPlan(ap,50,160).size()==16);
    for(auto invalid:QStringList{"open","wpa2","wrong"}){
        auto bad=cfg;bad["auth"]=invalid;bad["secure"]=invalid!="open";
        EXPECT(!b.configure(ap,bad));
    }
#ifdef NETTRACER_WIREGUARD
    EXPECT(b.configure(ap,cfg));
    auto wrong=cfg;wrong["key"]="other-key";
    auto station=[&](){return b.info(client)["radio"].toMap();};
    EXPECT(b.configure(client,wrong));b.advance(SEC);
    EXPECT(str(station(),"state")=="Неверный ключ WPA3");
    EXPECT(b.configure(client,cfg));b.advance(SEC);
    EXPECT(str(station(),"state")=="Подключено"&&station()["association"].toList().size()==3);
    EXPECT(num(station(),"frequency")==6025);
    auto history=[&](){
        QStringList out;
        for(auto raw:station()["management"].toList())out<<str(raw.toMap(),"frame");
        return out.join(";");
    };
    EXPECT(history().contains("SAE Commit")&&history().contains("SAE Confirm"));
    EXPECT(!history().contains("Probe Request")&&(history().contains("6 ГГц")||history().contains("Beacon")));
    EXPECT(history().contains("Association Response")&&num(station(),"aid")==1&&num(station(),"beacons")>=8);
    EXPECT(b.probe(client,server));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
    auto wall=b.wall({{"x",-120},{"x2",120},{"y",0},{"y2",0},{"material","metal"}});
    EXPECT(wall>0);
    auto sample=[&](){return b.measure(30,40,ap).first().toMap();};
    auto data=sample();auto rays=data["echoes"].toList();
    EXPECT(rays.size()==1&&num(rays.value(0).toMap(),"id")==wall);
    EXPECT(data["spread"].toDouble()>0&&data["delta"].toDouble()!=0);
    EXPECT(b.previewRadio(30,40,ap,{},b.walls())==data);
    EXPECT(data["wavelength"].toDouble()>4.9&&data["wavelength"].toDouble()<5.0);
    EXPECT(b.info(wall)["db6"].toInt()==39);
    auto change=b.info(wall);change["rough"]=33;
    EXPECT(b.wall(change)<0);change["rough"]=6;EXPECT(b.wall(change)==wall);
    EXPECT(sample()["echoes"].toList().first().toMap()["signal"].toDouble()<rays.first().toMap()["signal"].toDouble());
    cfg["reflections"]=false;EXPECT(b.configure(ap,cfg));b.advance(SEC);
    EXPECT(sample()["echoes"].toList().empty());
    cfg["auth"]="owe";cfg["secure"]=false;cfg["key"]="";cfg["reflections"]=true;
    EXPECT(b.configure(ap,cfg));b.advance(SEC);
    EXPECT(str(station(),"state")=="Другой режим защиты");
    EXPECT(b.configure(client,cfg));b.advance(SEC);
    EXPECT(str(station(),"state")=="Подключено"&&station()["association"].toList().size()==2);
    EXPECT(!history().contains("SAE")&&history().contains("Open System")&&history().contains("Обмен ключами 4/4"));
    QTemporaryDir tmp;auto url=QUrl::fromLocalFile(tmp.filePath("6e.ntt"));
    auto snap=b.snapshot();EXPECT(b.save(url));EXPECT(b.open(url));b.advance(SEC);EXPECT(b.snapshot()==snap);
    EXPECT(str(station(),"state")=="Подключено"&&str(station(),"auth")=="owe");
    EXPECT(b.probe(client,server));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
    // On a preferred scanning channel the station may send a directed
    // request after the 20 TU listening window. An earlier beacon wins.
    auto listen=b.info(ap)["radio"].toMap();
    listen["op"]="radio";listen["unsolicited"]=false;listen["width"]=20;
    listen["channel"]=5;
    int directed=0,passive=0;
    for(int round=0;round<6;++round){
        EXPECT(b.configure(ap,listen));b.advance(230*MS);
        EXPECT(str(station(),"state")=="Подключено");
        if(history().contains("Probe Request")){
            ++directed;
            bool waited=false;
            for(const auto& item:station()["management"].toList()){
                auto rec=item.toMap();
                if(str(rec,"frame")=="Probe Request")
                    waited=rec["elapsedUs"].toLongLong()>=20480;
            }
            EXPECT(waited);
        }else ++passive;
    }
    EXPECT(directed>0&&passive>0);
    listen["channel"]=1;
    EXPECT(b.configure(ap,listen));b.advance(320*MS);
    EXPECT(str(station(),"state")=="Подключено"&&!history().contains("Probe Request"));
    EXPECT(!flag(b.info(ap)["radio"].toMap(),"unsolicited"));
    auto document=b.snapshot();EXPECT(b.load(document));b.advance(SEC);
    EXPECT(b.snapshot()==document&&!flag(b.info(ap)["radio"].toMap(),"unsolicited"));
    listen["unsolicited"]=42;EXPECT(!b.configure(ap,listen));
#endif
    std::cout<<checks<<" Wi-Fi 6E checks, "<<failures<<" failures\n";
    return failures?1:0;
}
