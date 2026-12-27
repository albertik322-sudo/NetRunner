#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    if(!vpn::wireAvailable)return 0;
    auto state=[&](int id){return b.info(id)["tunnels"].toMap()["profiles"].toList().value(0).toMap();};
    auto start=[&](int id){
        EXPECT(b.configure(id,{{"op","protocol"},{"kind","tunnel"},{"action","negotiate"},{"id",1}}));b.advance(SEC);
    };
    EXPECT(b.openPreset("22-ipsec"));
    auto original=b.snapshot();
    EXPECT(!flag(state(3),"ready")&&str(state(3),"phase")=="Нет сеанса");
    start(3);
    auto left=state(3),right=state(5);
    EXPECT(flag(left,"ready")&&flag(right,"ready"));EXPECT(str(left,"phase")=="ESP");
    EXPECT(str(left,"spiIn")==str(right,"spiOut")&&str(left,"spiOut")==str(right,"spiIn"));
    EXPECT(flag(left,"activeSide")&&!flag(right,"activeSide"));
    EXPECT(b.snapshot()==original&&!b.dirty());
    auto control=b.events("IKEv2",7);EXPECT(control.size()==4&&b.events("ESP",0).empty());
    for(auto raw:control){
        auto ev=raw.toMap();auto fields=b.details(num(ev,"serial"))["layers"].toList();
        EXPECT(str(fields.value(2).toMap(),"name").contains("UDP"));
        EXPECT(str(fields.value(3).toMap(),"name").contains("IKEv2"));
    }
    EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
    EXPECT(num(state(3),"outSeq")==1&&num(state(3),"inSeq")==1);
    b.browse(1,"10.22.2.10");b.advance(SEC);
    EXPECT(b.webPage(1).contains("собран"));EXPECT(b.events("HTTP",7).empty()&&!b.events("HTTP",6).empty());
    auto protectedData=b.events("ESP",7);EXPECT(protectedData.size()>6);
    for(auto raw:protectedData){
        auto row=raw.toMap();
        auto fields=b.details(num(row,"serial"))["layers"].toList();
        EXPECT(fields.size()==3&&str(fields.value(2).toMap(),"name").contains("ESP"));
        EXPECT(str(row,"summary").contains("SPI")&&str(row,"summary").contains("SEQ"));
        EXPECT(!str(fields.value(1).toMap(),"fields").contains("10.22."));
    }
    start(5);
    EXPECT(str(state(3),"spiIn")!=str(left,"spiIn")&&str(state(3),"spiIn")==str(state(5),"spiOut"));
    EXPECT(b.snapshot()==original);
    QTemporaryDir tmp;auto url=QUrl::fromLocalFile(tmp.filePath("session.ntt"));
    EXPECT(b.save(url));EXPECT(b.open(url));EXPECT(b.snapshot()==original&&str(state(3),"spiIn").isEmpty());
    EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
    b.execute(5,"enable\nshow crypto ipsec sa");
    EXPECT(b.output(5).contains("AES-256-GCM")&&b.output(5).contains("SEQ in"));
    auto profile=state(5);
    profile.insert({{"op","protocol"},{"kind","tunnel"},{"pair",99}});
    EXPECT(b.configure(5,profile));
    start(3);EXPECT(str(state(5),"issue").contains("IKE_AUTH"));
    auto warnings=b.diagnose();bool found=false;
    for(auto item:warnings)if(str(item.toMap(),"protocol")=="tunnel")found=true;
    EXPECT(found);
    b.advance(25*SEC);EXPECT(num(state(3),"timeoutCount")>0);
    EXPECT(b.openPreset("22-ipsec"));profile=state(3);
    profile.insert({{"op","protocol"},{"kind","tunnel"},{"keepalive",5},{"mtu",1447}});
    EXPECT(!b.configure(3,profile));profile["mtu"]=1446;EXPECT(b.configure(3,profile));b.advance(9*SEC);
    EXPECT(flag(state(3),"ready")&&b.events("IKEv2",7).size()>=6);
    EXPECT(b.configure(8,{{"op","line"},{"enabled",false}}));b.advance(37*SEC);
    EXPECT(!flag(state(3),"ready"));
    EXPECT(b.configure(8,{{"op","line"},{"enabled",true}}));b.advance(40*SEC);
    EXPECT(flag(state(3),"ready"));EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
    std::cout<<checks<<" IPsec UI checks, "<<failures<<" failures\n";
    return failures?1:0;
}
