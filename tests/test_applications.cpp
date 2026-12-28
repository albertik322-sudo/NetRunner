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
    b.add("pc",0,0);b.add("server",3,1);
    QString dest="10.1.0.2";
    EXPECT(b.configure(1,{{"op","host"},{"ip","10.1.0.1"},{"prefix",24},{"dns",dest}}));
    EXPECT(b.configure(2,{{"op","host"},{"ip",dest},{"prefix",24}}));
    auto wire=b.connectPorts(1,"",2,"","auto",20);EXPECT(wire>0);
    auto setup=[&](Map x,int id=2){x["op"]="apps";x["action"]="settings";return b.configure(id,x);};
    QString body="<p>secretpage</p>"+QString(21800,'W');
    EXPECT(b.configure(2,{{"op","services"},{"dnsOn",true},{"zone","A portal.test 10.1.0.2\nA other.test 10.1.0.2"},{"page",body}}));
    EXPECT(!setup({{"https",true}}));
    EXPECT(!setup({{"names","not:site/path"}}));
    EXPECT(!setup({{"pin","password"}}));
    EXPECT(!setup({{"ssh",true}},1));
    EXPECT(setup({{"ssh",true},{"ftp",true},{"telnet",true},{"https",true},{"names","portal.test, 10.1.0.2"}}));
    auto state=[&](int id=1){return b.applicationInfo(id);};
    auto terminal=[&](){return state()["terminal"].toMap();};
    auto transfer=[&](){return state()["transfer"].toMap();};
    auto wireHas=[&](QString type,QByteArray bytes){
        for(auto it:b.events(type,0)){
            int key=num(it.toMap(),"serial");
            QByteArray blob;
            for(auto line:str(b.details(key),"hex").split('\n'))blob+=QByteArray::fromHex(line.mid(7).toLatin1());
            if(blob.contains(bytes))return true;
        }
        return false;
    };
    auto visit=[&](QString path){
        b.browse(1,"https://"+path);b.advance(SEC);
        return b.webStatus(1);
    };
    auto initial=b.snapshot();
    auto page=visit("portal.test/");
    EXPECT(flag(page,"verified"));EXPECT(str(page,"state")=="ok");
    EXPECT(b.webPage(1)==body);
    EXPECT(!str(page["certificate"].toMap(),"fingerprint").isEmpty());
    EXPECT(!b.events("TLS",0).empty());
    EXPECT(!wireHas("TLS","secretpage"));EXPECT(!wireHas("TLS","GET /"));
    EXPECT(str(visit(dest+"/missing"),"status")=="404");
    EXPECT(str(visit(dest),"state")=="ok");EXPECT(!flag(visit("other.test"),"verified"));
    EXPECT(num(state(2),"requests")==3);
    auto unchanged=visit("portal.test/");
    EXPECT(str(unchanged,"status")=="304"&&flag(unchanged,"verified")&&flag(unchanged,"cached")&&b.webPage(1)==body);
    EXPECT(str(unchanged,"headers").contains("ETag: ")&&!wireHas("TLS","If-None-Match"));
    EXPECT(num(unchanged,"bodyBytes")==body.toUtf8().size());
    EXPECT(initial==b.snapshot());
    for(int cert:{1,2,3}){
        EXPECT(setup({{"certificate",cert}}));
        auto rejected=visit("portal.test");
        EXPECT(!flag(rejected,"verified"));EXPECT(str(rejected,"state")=="error");
        EXPECT(num(rejected["certificate"].toMap(),"faults")!=0);
        EXPECT(!b.webPage(1).contains("secretpage"));
    }
    EXPECT(setup({{"certificate",0}}));
    EXPECT(str(visit("portal.test"),"state")=="ok");
    auto start=[&](bool encrypted,QString code="2406"){
        b.execute(1,QString(encrypted?"ssh ":"telnet ")+"student@"+dest);
        EXPECT(flag(state(),"pending"));
        EXPECT(b.prompt(1).contains("код"));
        b.execute(1,code);b.advance(SEC);
        EXPECT(!flag(state(),"pending"));EXPECT(!b.history(1).contains(code));
    };
    start(true);EXPECT(flag(terminal(),"ask"));EXPECT(!flag(terminal(),"ready"));
    EXPECT(!str(terminal(),"proof").isEmpty());EXPECT(str(terminal(),"proof")==str(state(2),"fingerprint"));
    b.execute(1,"no");b.advance(SEC);EXPECT(!flag(terminal(),"active"));EXPECT(num(state(2),"logins")==0);
    start(true,"1000");b.execute(1,"yes");b.advance(SEC);EXPECT(!flag(terminal(),"active"));
    EXPECT(!b.output(1).contains("1000"));
    start(true);b.execute(1,"yes");b.advance(SEC);
    EXPECT(flag(terminal(),"ready"));EXPECT(b.prompt(1).startsWith("SSH"));
    b.execute(1,"ipconfig");b.advance(SEC);EXPECT(b.output(1).contains(dest));
    EXPECT(!b.events("SSH",0).empty());EXPECT(!wireHas("SSH","ipconfig"));
    b.execute(1,"whoami");b.advance(SEC);EXPECT(b.output(1).contains("student"));
    b.execute(1,"exit");b.advance(SEC);EXPECT(!flag(terminal(),"active"));
    start(true);EXPECT(flag(terminal(),"known")&&flag(terminal(),"ready")&&!flag(terminal(),"ask"));
    b.execute(1,"exit");b.advance(SEC);
    start(false);EXPECT(flag(terminal(),"ready"));b.execute(1,"ipconfig");b.advance(SEC);
    EXPECT(b.output(1).contains(dest));EXPECT(b.output(1).count("ipconfig")==1);EXPECT(wireHas("Telnet","ipconfig"));
    EXPECT(wireHas("Telnet","2406"));EXPECT(!b.output(1).contains("2406"));
    b.execute(1,"exit");b.advance(SEC);EXPECT(!flag(terminal(),"active"));
    EXPECT(!b.history(1).contains("2406"));EXPECT(num(state(2),"logins")==3);
    auto file=[&](int id,QString name,QString value){return b.configure(id,{{"op","file"},{"name",name},{"text",value}});};
    auto ftp=[&](QString action,QString name="",QString pin="2406"){
        return b.configure(1,{{"op","apps"},{"action",action},{"address",dest},{"username","student"},{"pin",pin},{"file",name}});
    };
    QString payload=QString(65536,'x');EXPECT(file(2,"book.txt",payload));EXPECT(file(2,"empty.txt",""));
    EXPECT(!ftp("get","../invalid"));EXPECT(ftp("list"));b.advance(SEC);
    EXPECT(flag(transfer(),"success"));EXPECT(transfer()["names"].toStringList().contains("book.txt"));
    EXPECT(wireHas("FTP","EPSV"));EXPECT(wireHas("FTP-DATA","empty.txt"));
    EXPECT(ftp("get","book.txt"));b.advance(2*SEC);EXPECT(flag(transfer(),"success"));
    EXPECT(str(b.fileData(1,"book.txt"),"text")==payload);
    EXPECT(wireHas("FTP","SIZE book.txt"));EXPECT(wireHas("FTP","213 65536"));
    EXPECT(num(state(2),"sent")==1);
    EXPECT(ftp("get","empty.txt"));b.advance(SEC);EXPECT(flag(transfer(),"success"));
    EXPECT(num(b.fileData(1,"empty.txt"),"size",-1)==0);
    EXPECT(file(1,"local.txt","Сеть работает"));EXPECT(ftp("put","local.txt"));b.advance(SEC);
    EXPECT(!flag(transfer(),"success"));EXPECT(b.fileData(2,"local.txt").isEmpty());
    EXPECT(setup({{"writable",true}}));EXPECT(ftp("put","local.txt"));b.advance(SEC);
    EXPECT(flag(transfer(),"success"));EXPECT(str(b.fileData(2,"local.txt"),"text")=="Сеть работает");
    EXPECT(ftp("get","absent.txt"));b.advance(SEC);EXPECT(!flag(transfer(),"success"));
    EXPECT(ftp("list","","3000"));b.advance(SEC);EXPECT(!flag(transfer(),"success"));
    auto dataBefore=num(b.events("FTP-DATA",0).value(0).toMap(),"serial");
    int alreadySent=num(state(2),"sent");
    EXPECT(file(1,"book.txt","old"));EXPECT(ftp("get","book.txt"));
    bool someData=false;
    for(int i=0;i<2000;++i){
        b.advance(5*US);
        if(num(b.events("FTP-DATA",0).value(0).toMap(),"serial")!=dataBefore){someData=true;break;}
    }
    EXPECT(someData);EXPECT(flag(transfer(),"busy"));EXPECT(b.configure(wire,{{"op","line"},{"enabled",false}}));
    b.advance(45*SEC);EXPECT(!flag(transfer(),"success"));EXPECT(!flag(transfer(),"busy"));
    EXPECT(str(b.fileData(1,"book.txt"),"text")=="old");EXPECT(num(state(2),"sent")==alreadySent);
    EXPECT(b.configure(wire,{{"op","line"},{"enabled",true}}));
    QTemporaryDir tmp;auto url=QUrl::fromLocalFile(tmp.filePath("apps.ntt"));
    auto snap=b.snapshot();EXPECT(b.save(url));EXPECT(b.open(url));EXPECT(b.snapshot()==snap);
    EXPECT(str(visit("portal.test"),"state")=="ok");
    EXPECT(b.configure(2,{{"op","power"}}));EXPECT(b.configure(2,{{"op","power"}}));
    EXPECT(str(visit("portal.test"),"state")=="ok");
    b.execute(1,"ftp "+dest+" list");b.execute(1,"2406");b.advance(SEC);EXPECT(flag(transfer(),"success"));
    EXPECT(b.example(-1));b.add("pc",0,0);b.add("router",3,0);
    EXPECT(b.configure(1,{{"op","host"},{"ip","10.1.0.1"},{"prefix",24}}));
    b.execute(2,"enable\nconf t\ninterface Gi0/0\nip address 10.1.0.2 255.255.255.0\nno shutdown\nend");
    EXPECT(b.connectPorts(1,"",2,"Gi0/0","auto",4)>0);
    EXPECT(setup({{"ssh",true}}));EXPECT(!setup({{"ftp",true}}));
    start(true);EXPECT(flag(terminal(),"ask"));b.execute(1,"yes");b.advance(SEC);
    EXPECT(flag(terminal(),"ready"));b.execute(1,"show ip interface brief");b.advance(SEC);
    EXPECT(b.output(1).contains(dest));b.execute(1,"exit");b.advance(SEC);
    EXPECT(!flag(terminal(),"active"));
    std::cout<<checks<<" network applications checks, "<<failures<<" failures\n";
    return failures?1:0;
}
