#pragma once
#include "SecurePipe.h"
#include "StreamHub.h"

namespace net {
class ApplicationServices {
public:
    using String=std::string;
    using Result=std::function<void(bool,String,String)>;
    using Command=std::function<String(const String&)>;
    struct Settings {
        bool https=false,ssh=false,telnet=false,ftp=false,writable=false;
        String names,username="student",pin="2406";
        int certificate=0,days=180;
    } settings;
    // Each listener and client lives on the virtual host or router.
    Node& node;
    StreamHub& io;
    VirtualFiles& files;
    std::function<Command()> command; // one isolated terminal per TCP session
    std::function<void(const String&)> log;
    std::unique_ptr<secure::Keys> webKeys,shellKeys;
    struct Terminal {
        String history,prompt,proof,algorithm,state,previous;
        bool verified=false;
        bool active=false,ready=false,ask=false,encryption=false;
        Ipv4 peer;
        std::weak_ptr<Stream> socket;
        unsigned version=0;
        std::vector<String> commands;
    } terminal;
    // Volatile, per workstation. The simulated server's key also lives
    // only as long as that device, never in the saved project.
    std::map<uint32_t,String> knownHosts;
    struct Transfer {
        String state,reply,action,name;
        bool busy=false,success=false;
        Ipv4 peer;
        unsigned version=0;
        std::vector<String> names;
        uint64_t count=0;
    } transfer;
    uint64_t requests=0,logins=0,filesSent=0,filesReceived=0;
    explicit ApplicationServices(Node& n,StreamHub& hub,VirtualFiles& disk):node(n),io(hub),files(disk){}
    ApplicationServices(const ApplicationServices&)=delete;
    void restart();
    bool apply(Settings config);
    String fingerprint()const{return shellKeys?shellKeys->proof():String{};}
    void browse(Ipv4 dst,uint16_t port,const String& host,const String& path,Result callback,http::Options options={},
                StreamHub* native=nullptr,uint32_t opened=0);
    void serveNative(StreamHub& native);
    bool login(Ipv4 dst,bool encrypted,const String& user,const String& pin);
    bool verifyHost(bool accept);
    bool line(const String& text);
    void leave();
    bool ftp(Ipv4 dst,const String& user,const String& pin,const String& action,const String& name);
private:
    struct Remote;
    struct FtpControl;
    struct FtpAgent;
    uint16_t passivePort=32000;
    uint32_t generation=0;
    void web(Stream&,Stream::Event);
    void handleRemote(Stream&,Stream::Event);
    void client(Stream&,Stream::Event,const std::shared_ptr<Remote>&);
    void display(const String& text);
    void status(const String& text);
    void terminate(const String& reason);
    void ftpSession(Stream&,Stream::Event);
    void sendFile(const std::shared_ptr<FtpControl>&);
    void transferData(const std::shared_ptr<FtpAgent>&,uint16_t port);
    void transferEvents(Stream&,Stream::Event,const std::shared_ptr<FtpAgent>&);
};
}
