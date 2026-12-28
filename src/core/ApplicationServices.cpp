#include "ApplicationServices.h"
#include "Telnet.h"
#include <charconv>
#include <sstream>
namespace net {
namespace {
using String=std::string;
String drain(Stream& s){return std::exchange(s.input,{});}
bool word(const String& s){
    if(s.empty()||s.size()>64)return false;
    for(unsigned char c:s)if(c<33||c>126)return false;
    return true;
}
bool writeBytes(Stream& s,secure::Pipe& p){
    auto wire=p.take(0);return wire.empty()||s.write(wire);
}
String trimLines(const String& s){
    auto v=s;v.erase(std::remove(v.begin(),v.end(),'\r'),v.end());return v;
}
String networkLines(const String& s){
    String out;for(auto ch:s)if(ch!='\r'){if(ch=='\n')out+='\r';out+=ch;}return out;
}
}
bool ApplicationServices::apply(Settings c){
    if(((c.ssh||c.https)&&!secure::supported)||!word(c.username)||!word(c.pin))return false;
    if(c.https&&(c.names.empty()||node.kind!=Node::Kind::Server))return false;
    if(c.ftp&&node.kind!=Node::Kind::Server)return false;
    auto allowed=[&](uint16_t n){return io.listening(n)||!io.tcp.listeners.count(n);};
    if((c.ssh&&!allowed(22))||(c.telnet&&!allowed(23))||(c.https&&!allowed(443))||(c.ftp&&!allowed(21)))return false;
    if(c.https&&(!webKeys||settings.names!=c.names||settings.certificate!=c.certificate||settings.days!=c.days)){
        auto host=dynamic_cast<Host*>(&node);
        auto now=host?Ns(std::max<int64_t>(0,host->services.clock.now(io.clock.now()))):io.clock.now();
        auto identity=std::make_unique<secure::Keys>(c.names,c.certificate,now,c.days);
        if(!identity->valid())return false;
        webKeys=std::move(identity);
    }
    if(c.ssh&&!shellKeys){
        auto identity=std::make_unique<secure::Keys>("",0,io.clock.now(),0);
        if(!identity->valid())return false;
        shellKeys=std::move(identity);
    }
    if(!c.https)webKeys.reset();
    bool changed=c.username!=settings.username||c.pin!=settings.pin;
    if(!c.ssh||changed)io.stop(22);
    if(!c.telnet||changed)io.stop(23);
    if(!c.ftp||changed){
        io.stop(21);
        for(int port=32000;port<32128;++port){
            if(io.listening(port))io.stop(port);
            else if(settings.ftp)io.stopAccepted(port);
        }
    }
    if(!c.https)io.stop(443);
    settings=std::move(c);
    if(node.powered){
        auto terminal=[this](Stream& s,Stream::Event e){handleRemote(s,e);};
        if(settings.ssh)io.listen(22,terminal);
        if(settings.telnet)io.listen(23,terminal);
        if(settings.https)io.listen(443,[this](Stream& s,Stream::Event e){web(s,e);});
        if(settings.ftp)io.listen(21,[this](Stream& s,Stream::Event e){ftpSession(s,e);});
    }
    return true;
}
void ApplicationServices::restart(){
    terminal=Terminal{};transfer=Transfer{};
    requests=logins=filesSent=filesReceived=0;
    if(node.powered)apply(settings);
}
#include "WebSecurity.inc"
#include "RemoteShell.inc"
#include "FileTransfer.inc"
}
