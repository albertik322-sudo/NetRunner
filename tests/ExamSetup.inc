    auto host=[&](int n,QString ip,int bits=24,QString gw="",QString dns="",QString nic=""){
        EXPECT(b.configure(n,{{"op","host"},{"ip",ip},{"prefix",bits},{"gateway",gw},{"dns",dns},{"port",nic}}));
    };
    auto port=[&](int n,int which,QString ip,int bits=24){
        EXPECT(b.configure(n,{{"op","port"},{"port",QString("Gi0/%1").arg(which)},{"ip",ip},{"prefix",bits},{"up",true}}));
    };
    auto wire=[&](int a,int c,QString pa="",QString pc=""){EXPECT(b.connectPorts(a,pa,c,pc,"auto",6)>0);};
    auto radio=[&](int n,int channel,QString ssid="LabRoom"){
        auto opts=b.info(n)["radio"].toMap();
        opts.insert({{"op","radio"},{"enabled",true},{"ssid",ssid},{"key","different-pass"},{"secure",true},{"auth","wpa2"},{"channel",channel}});
        EXPECT(b.configure(n,opts));
    };
    auto cli=[&](int n,QString commands){b.execute(n,"enable\nconf t\n"+commands+"\nend");};
#include "ExamLibrary.inc"
