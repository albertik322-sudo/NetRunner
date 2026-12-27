#pragma once
#include "Udp.h"
#include "Engine.h"
#include <charconv>
#include <cctype>
#include <limits>
#include <sstream>
#include <iomanip>

// The filesystem, time source and log belong to a simulated node. No OS sockets,
// disk access or wall-clock reads are made by a service.
namespace net {
struct VirtualFiles {
    std::map<std::string,std::string> files;
    uint64_t revision=0;
    static constexpr size_t maxSize=64*1024;
    static constexpr size_t maxTotal=256*1024;
    static bool valid(const std::string& name){
        if(name.empty()||name.size()>80||name[0]=='.'||name.find("..")!=std::string::npos)return false;
        for(unsigned char c:name)if(c<33||c==127||c=='/'||c=='\\'||c==':')return false;
        return true;
    }
    bool write(const std::string& name,const std::string& data){
        if(!valid(name)||data.size()>maxSize||(files.size()>=64&&!files.count(name)))return false;
        size_t used=0;for(auto& file:files)if(file.first!=name)used+=file.second.size();
        if(used+data.size()>maxTotal)return false;
        if(!files.count(name)||files.at(name)!=data){files[name]=data;++revision;}
        return true;
    }
    std::string listing()const{
        if(files.empty())return "Файлов нет.\n";
        std::string text;
        for(auto& file:files)text+=file.first+"    "+std::to_string(file.second.size())+" байт\n";
        return text;
    }
};

struct LogEntry{
    Ns time=0;
    Ipv4 from;
    int priority=0;
    std::string message;
};

// NTP seconds and 32-bit fractional seconds, epoch 1900. Our deterministic lab
// clock starts on 2026-01-01. It is never applied to the user's computer.
struct NetworkClock {
    static constexpr uint32_t epoch=3976214400u;
    int64_t correction=0,offset=0,delay=0;
    uint8_t stratum=16,master=0;
    Ipv4 peer;
    uint64_t transmit=0;
    Ns sample=0;
    int64_t now(Ns simulation)const{return int64_t(simulation)+correction;}
    static uint64_t stamp(int64_t ns){
        int64_t whole=ns/int64_t(SEC),fraction=ns%int64_t(SEC);
        if(fraction<0){--whole;fraction+=int64_t(SEC);}
        return (uint64_t(epoch+whole)<<32)|((uint64_t(fraction)<<32)/SEC);
    }
    static int64_t read(uint64_t stamp){
        return (int64_t(stamp>>32)-epoch)*int64_t(SEC)+int64_t((uint64_t(uint32_t(stamp))*SEC+(1ull<<31))>>32);
    }
    static uint64_t get(const uint8_t* p){return (uint64_t(rd32(p))<<32)|rd32(p+4);}
    static void put(uint8_t* p,uint64_t t){wr32(p,uint32_t(t>>32));wr32(p+4,uint32_t(t));}
    std::string display(Ns simulation)const{
        int64_t ms=now(simulation)/int64_t(MS);
        ms=(ms%86400000+86400000)%86400000;
        std::ostringstream s;
        s<<std::setfill('0')<<std::setw(2)<<ms/3600000<<":"<<std::setw(2)<<ms/60000%60<<":"<<std::setw(2)<<ms/1000%60<<'.'<<std::setw(3)<<ms%1000;
        return s.str();
    }
    std::string status(Ns simulation)const{
        std::ostringstream s;
        s<<display(simulation)<<" UTC";
        if(master)s<<"\nИсточник NTP, stratum "<<int(master);
        else if(stratum<16)s<<"\nСинхронизация с "<<peer.str()<<", stratum "<<int(stratum)
            <<"\nСмещение "<<offset/1000.0<<" мкс, задержка "<<delay/1000.0<<" мкс";
        else s<<"\nНет синхронизации";
        return s.str()+"\n";
    }
};

class NetworkServices {
    using Bytes=std::vector<uint8_t>;
    using Datagram=UdpSock::Dgram;
    Engine* eng=nullptr;
    UdpStack* udp=nullptr;
    const void* owner=nullptr;
    std::function<Ipv4(Ipv4)> source;
    std::function<void(const std::string&)> log;
    std::function<std::string()> hostname;
    uint64_t polling=0,nonce=0;
    void print(const std::string& message){if(log)log(message);}
    void send(uint16_t port,Ipv4 remote,uint16_t target,const Bytes& payload,Ipv4 local={}){
        if(!udp)return;
        if(!local.v)local=source(remote);
        if(local.v)udp->sendTo(local,port,remote,target,payload.data(),payload.size());
    }
    template<typename Receiver> void listen(uint16_t port,Receiver receiver){
        if(!udp->socks.count(port))udp->bind(port);
        udp->socks[port].onReceive=receiver;
    }
    void ntpSocket(){
        listen(123,[this](const Datagram& d){
            auto& m=d.data;if(m.size()<48||!d.srcIp.v)return;
            int mode=m[0]&7,version=(m[0]>>3)&7;
            if(version<3||version>4)return;
            auto time=clock.now(eng->now());
            if(mode==3&&(clock.master||clock.stratum<16)){
                Bytes reply(48);reply[0]=uint8_t((version<<3)|4);reply[1]=clock.master?clock.master:clock.stratum;
                reply[2]=m[2];reply[3]=uint8_t(-20);
                wr32(reply.data()+12,clock.master?0x4c4f434c:clock.peer.v);
                NetworkClock::put(reply.data()+16,NetworkClock::stamp(time));
                NetworkClock::put(reply.data()+24,NetworkClock::get(m.data()+40));
                NetworkClock::put(reply.data()+32,NetworkClock::stamp(time));
                NetworkClock::put(reply.data()+40,NetworkClock::stamp(time));
                send(123,d.srcIp,d.srcPort,reply,d.dstIp);
                return;
            }
            if(mode!=4||d.srcPort!=123||d.srcIp!=clock.peer||!clock.transmit||m[0]>>6==3||!m[1]||m[1]>=16||
               NetworkClock::get(m.data()+24)!=clock.transmit)return;
            auto t1=NetworkClock::read(clock.transmit);
            auto t2=NetworkClock::read(NetworkClock::get(m.data()+32));
            auto t3=NetworkClock::read(NetworkClock::get(m.data()+40));
            if(t3<t2||time<t1||time-t1>int64_t(10*SEC)||t3-t2>time-t1)return;
            clock.offset=((t2-t1)+(t3-time))/2;clock.delay=time-t1-(t3-t2);
            clock.correction+=clock.offset;clock.transmit=0;
            clock.sample=eng->now();clock.stratum=uint8_t(m[1]+1);
            print(clock.status(eng->now()));
        });
    }
    void poll(uint64_t revision){
        if(revision!=polling||clock.peer.isZero())return;
        if(clock.sample&&eng->now()-clock.sample>192*SEC)clock.stratum=16;
        Bytes request(48);request[0]=0x23;request[2]=6;request[3]=uint8_t(-20);
        clock.transmit=NetworkClock::stamp(clock.now(eng->now()));
        NetworkClock::put(request.data()+40,clock.transmit);
        send(123,clock.peer,123,request);
        eng->scheduleFor(owner,4*SEC,[this,revision](){
            if(revision==polling&&clock.transmit){clock.transmit=0;print("NTP: нет ответа от "+clock.peer.str());}
        });
        eng->scheduleFor(owner,64*SEC,[this,revision](){poll(revision);});
    }
public:
    NetworkClock clock;
    VirtualFiles disk;
    Ipv4 collector;
    bool receiveLogs=false,tftpServer=false,writable=false;
    std::deque<LogEntry> messages;
    void attach(Engine* engine,const void* node,UdpStack& stack,std::function<Ipv4(Ipv4)> address,
                std::function<void(const std::string&)> report,std::function<std::string()> name){
        eng=engine;owner=node;udp=&stack;
        source=std::move(address);log=std::move(report);hostname=std::move(name);
    }
    void configureTime(uint8_t master,Ipv4 peer){
        if(!eng)return;
        ++polling;
        clock.master=master<16?master:0;
        clock.peer=peer;clock.transmit=0;clock.stratum=16;
        if(!clock.master&&!peer.v){udp->close(123);return;}
        ntpSocket();if(peer.v)eng->scheduleFor(owner,0,[this,revision=polling](){poll(revision);});
    }
    void collect(bool enabled){
        receiveLogs=enabled;
        if(!enabled){udp->close(514);return;}
        listen(514,[this](const Datagram& d){
            auto& bytes=d.data;if(bytes.size()<4||bytes.size()>2048||bytes.front()!='<')return;
            int priority=-1;
            const char* p=reinterpret_cast<const char*>(bytes.data());
            auto r=std::from_chars(p+1,p+bytes.size(),priority);
            if(r.ec!=std::errc{}||priority<0||priority>191||r.ptr==p+bytes.size()||*r.ptr!='>'||r.ptr>p+4)return;
            messages.push_back({eng->now(),d.srcIp,priority,std::string(r.ptr+1,p+bytes.size())});
            if(messages.size()>500)messages.pop_front();
        });
    }
    void syslog(Ipv4 to,const std::string& message,int severity=5){
        if(!udp||!to.v||severity<0||severity>7)return;
        std::string name=hostname();
        for(unsigned char c:name)if(c<33||c>126){name="-";break;}
        auto packet="<"+std::to_string(16*8+severity)+">1 - "+(name.empty()?"-":name)+" NetRunner - - - "+message.substr(0,1024);
        send(514,to,514,Bytes(packet.begin(),packet.end()));
    }
    std::string logText()const{
        if(messages.empty())return "Пока нет сообщений Syslog.\n";
        std::string text;
        for(auto& item:messages)text+=clock.display(item.time)+"   "+item.from.str()+"   <"+std::to_string(item.priority)+"> "+item.message+"\n";
        return text;
    }

private:
    // RFC 1350 octet transfers. One local transfer ID per session, distinct
    // from UDP/69, and exactly one unacknowledged block at a time.
    struct Transfer {
        Ipv4 local,peer;
        uint16_t port=0,remote=0,block=0;
        bool sending=false,client=false,done=false;
        std::string name,data;
        Bytes last;
        uint64_t generation=0;
        int retries=0;
    };
    std::map<uint16_t,Transfer> sessions;
    void closeTransfer(uint16_t port){
        udp->close(port);sessions.erase(port);
    }
    void tftpError(uint16_t port,Ipv4 ip,uint16_t remote,uint16_t code,const std::string& msg){
        Bytes e(4);wr16(e.data(),5);wr16(e.data()+2,code);
        e.insert(e.end(),msg.begin(),msg.end());e.push_back(0);
        send(port,ip,remote,e);
    }
    void transmit(Transfer& t){
        if(!t.done||!t.last.empty())send(t.port,t.peer,t.remote?t.remote:69,t.last,t.local);
        auto port=t.port;
        auto generation=t.generation=++nonce;
        eng->scheduleFor(owner,t.done?3*SEC:SEC,[this,port,generation](){
            auto it=sessions.find(port);
            if(it==sessions.end()||it->second.generation!=generation)return;
            auto& current=it->second;
            if(current.done||current.retries++>=5){
                if(!current.done&&current.client)print("TFTP: время ожидания истекло.");
                closeTransfer(port);return;
            }
            transmit(current);
        });
    }
    void ack(Transfer& t){
        t.last.assign(4,0);wr16(t.last.data(),4);wr16(t.last.data()+2,t.block);
        t.retries=0;transmit(t);
    }
    void data(Transfer& t){
        size_t begin=size_t(t.block)*512;
        if(begin>t.data.size())return;
        size_t size=std::min<size_t>(512,t.data.size()-begin);
        t.last.assign(size+4,0);
        wr16(t.last.data(),3);wr16(t.last.data()+2,++t.block);
        std::copy_n(t.data.data()+begin,size,t.last.data()+4);
        t.retries=0;transmit(t);
    }
    void process(uint16_t port,const Datagram& d){
        auto it=sessions.find(port);if(it==sessions.end()||d.data.size()<4)return;
        auto& t=it->second;auto op=rd16(d.data.data()),block=rd16(d.data.data()+2);
        if(d.srcIp!=t.peer||!d.srcPort||(t.remote&&d.srcPort!=t.remote)){
            if(op!=5)tftpError(port,d.srcIp,d.srcPort,5,"Unknown transfer ID");
            return;
        }
        if(op==5){
            if(t.client)print("TFTP: ошибка "+std::to_string(block)+" · "+std::string(d.data.begin()+4,std::find(d.data.begin()+4,d.data.end(),0)));
            closeTransfer(port);return;
        }
        if(t.sending&&op==4&&d.data.size()==4){
            if(block!=t.block)return;
            if(!t.remote)t.remote=d.srcPort;
            if(t.block&&t.last.size()<516){
                if(t.client)print("TFTP: отправлено "+std::to_string(t.data.size())+" байт · "+t.name);
                closeTransfer(port);return;
            }
            data(t);
        }else if(!t.sending&&op==3&&d.data.size()<=516){
            if(block==t.block&&t.block){send(port,t.peer,t.remote,t.last,t.local);return;}
            if(block!=t.block+1||t.done)return;
            if(!t.remote)t.remote=d.srcPort;
            t.data.append(d.data.begin()+4,d.data.end());
            bool last=d.data.size()<516;
            if(t.data.size()>VirtualFiles::maxSize||(last&&!disk.write(t.name,t.data))){
                tftpError(port,t.peer,t.remote,3,"Disk full");
                if(t.client)print("TFTP: нет места на диске.");
                closeTransfer(port);return;
            }
            t.block=block;t.done=last;
            if(last&&t.client)print("TFTP: получено "+std::to_string(t.data.size())+" байт · "+t.name);
            ack(t);
        }
    }
    Transfer* openSession(Ipv4 local,Ipv4 peer,uint16_t remote,const std::string& name,bool sending,bool client){
        if(sessions.size()>=48||!local.v)return nullptr;
        auto port=udp->ephemeralPort();if(!port)return nullptr;
        auto& t=sessions[port];t.name=name;t.sending=sending;t.client=client;
        t.local=local;t.port=port;t.remote=remote;t.peer=peer;
        listen(port,[this,port](const Datagram& d){process(port,d);});
        return &t;
    }
    void request(const Datagram& d){
        if(d.data.size()<6||d.data.size()>512||!d.srcPort||!d.srcIp.v||d.dstIp.isLimitedBroadcast())return;
        auto op=rd16(d.data.data());
        if(op!=1&&op!=2){if(op!=5)tftpError(69,d.srcIp,d.srcPort,4,"Expected RRQ or WRQ");return;}
        std::string request(d.data.begin()+2,d.data.end());
        auto sep=request.find('\0');if(sep==std::string::npos)return;
        auto second=request.find('\0',sep+1);if(second==std::string::npos)return;
        auto name=request.substr(0,sep),mode=request.substr(sep+1,second-sep-1);
        for(auto& c:mode)c=char(std::tolower(static_cast<unsigned char>(c)));
        if(mode!="octet"){tftpError(69,d.srcIp,d.srcPort,4,"Use octet mode");return;}
        if(!VirtualFiles::valid(name)||(op==2&&!writable)){tftpError(69,d.srcIp,d.srcPort,2,"Access violation");return;}
        if(op==1&&!disk.files.count(name)){tftpError(69,d.srcIp,d.srcPort,1,"File not found");return;}
        for(auto& [port,t]:sessions)if(!t.client&&t.peer==d.srcIp&&t.remote==d.srcPort&&t.name==name){
            send(port,t.peer,t.remote,t.last,t.local);return;
        }
        auto t=openSession(d.dstIp,d.srcIp,d.srcPort,name,op==1,false);
        if(!t){tftpError(69,d.srcIp,d.srcPort,0,"Server busy");return;}
        if(op==1){t->data=disk.files.at(name);data(*t);}
        else ack(*t);
    }
public:
    void serveFiles(bool enabled,bool allowWrites=false){
        tftpServer=enabled;writable=enabled&&allowWrites;
        if(enabled)listen(69,[this](const Datagram& d){request(d);});
        else udp->close(69);
        for(auto it=sessions.begin();it!=sessions.end();){
            auto& t=it->second;
            if(!t.client&&(!enabled||(!t.sending&&!writable))){udp->close(it->first);it=sessions.erase(it);}
            else ++it;
        }
    }
    std::string transfer(Ipv4 host,const std::string& name,bool upload){
        if(!udp||!host.v||host.octet(0)>=224||!VirtualFiles::valid(name))return "TFTP: проверьте адрес и имя файла.";
        if(upload&&!disk.files.count(name))return "TFTP: локальный файл не найден.";
        auto t=openSession(source(host),host,0,name,upload,true);
        if(!t)return "TFTP: проверьте IPv4, маршрут или число открытых передач.";
        if(upload)t->data=disk.files.at(name);
        t->last={0,uint8_t(upload?2:1)};
        t->last.insert(t->last.end(),name.begin(),name.end());
        t->last.insert(t->last.end(),{0,'o','c','t','e','t',0});
        transmit(*t);
        return "TFTP: "+std::string(upload?"отправка ":"загрузка ")+name;
    }
    void reset(){
        ++polling;++nonce;sessions.clear();messages.clear();
        clock.stratum=16;clock.transmit=0;clock.sample=0;clock.correction=0;
    }
    size_t transferCount()const{return sessions.size();}
};
} // namespace net
