#pragma once
#include "Host.h"
#include "Router.h"
#include <memory>

namespace net {
// Small asynchronous application layer over the simulator's TCP stack.
// No system sockets, local files or wall-clock timers.
struct Stream:std::enable_shared_from_this<Stream> {
    enum Event { Ready, Data, Eof, Failed, Timeout };
    using Handler=std::function<void(Stream&,Event)>;
    Engine& clock;
    TcpStack& stack;
    std::shared_ptr<void> tag;
    uint32_t id;
    uint16_t port;
    Ipv4 local,peer;
    bool client,ready=false,finished=false,ending=false;
    Handler handler;
    std::string input;
    Ns timeout=20*SEC,last=0;
    Stream(Engine& timer,TcpStack& tcp,uint32_t ident,uint16_t p,bool outbound,Handler cb):clock(timer),stack(tcp),id(ident),port(p),client(outbound),handler(std::move(cb)){
        auto& t=stack.conns.at(id);local=t.localIp;peer=t.remoteIp;last=clock.now();
    }
    bool write(const std::string& data){
        if(finished||ending||data.empty())return false;
        last=clock.now();
        return stack.send(id,reinterpret_cast<const uint8_t*>(data.data()),data.size());
    }
    // Half-close after queuing the last byte. For a transfer which needs
    // positive confirmation, continue pumping until both FINs and their ACKs.
    void finishSending(){
        if(finished||ending)return;
        ending=true;stack.closeConn(id);
    }
    void close(bool abort=false){
        if(finished)return;
        finished=true;input.clear();
        if(abort)stack.abortConn(id);
        else stack.closeConn(id);
    }
    void poll(){
        auto& tcp=stack;
        auto it=tcp.conns.find(id);
        if(it==tcp.conns.end()){
            handler(*this,Failed);finished=true;return;
        }
        auto state=it->second.state;
        if(!ready&&(state==TcpState::Established||state==TcpState::CloseWait)){
            ready=true;handler(*this,Ready);
            if(finished)return;
        }
        while(!finished){
            auto bytes=tcp.recv(id,65536);if(bytes.empty())break;
            if(input.size()+bytes.size()>512*1024){handler(*this,Failed);close(true);break;}
            last=clock.now();input.append(reinterpret_cast<const char*>(bytes.data()),bytes.size());
            handler(*this,Data);
        }
        while(!finished){
            auto event=tcp.pollEvent(id);
            if(!event)break;
            if(event->kind==SockEvent::PeerClosed){
                if(!ending){handler(*this,Eof);close();}
            }else if(event->kind==SockEvent::Closed||event->kind==SockEvent::ConnRefused||
                     event->kind==SockEvent::Reset||event->kind==SockEvent::ConnUnreachable){
                handler(*this,Failed);close(true);
            }
        }
        if(!finished&&ending&&state==TcpState::TimeWait){handler(*this,Eof);close();}
    }
};

class StreamHub {
    Host* host=nullptr;
    Router* router=nullptr;
    std::unique_ptr<TcpStack> local;
    Node& owner;
    std::function<Ipv4(Ipv4)> resolve;
    Ns due=0;
    uint32_t epoch=0;
    void schedule(Ns when){
        if(!when||(due&&due<=when))return;
        due=std::max(when,clock.now()+1);
        auto gen=++epoch;
        clock.scheduleEpochFor(this,due-clock.now(),&epoch,gen,[this](){
            due=0;auto next=tcp.tick();pump();if(next)schedule(next);
        });
    }
    void wire(){
        if(host){host->wireStacks();return;}
        if(!router||tcp.output)return;
        if(!owner.ports.empty())tcp.clientPorts.seed(owner.ports.front()->mac,6,clock.now());
        tcp.now=[this]{return clock.now();};
        tcp.routeMtu=[this](Ipv4,Ipv4 dst){return router->localMtu(dst);};
        tcp.output=[this](Ipv4 dst,Ipv4 src,const std::vector<uint8_t>& data,ecn::Code code,uint8_t dscp){
            router->ipSendLocal(dst,PROTO_TCP,data,src,255,false,true,code,dscp);
        };
        tcp.wakeAt=[this](Ns when){schedule(when);};
    }
    std::map<uint16_t,Stream::Handler> servers;
    std::map<uint32_t,std::shared_ptr<Stream>> sessions;
    bool busy=false;
    void arm(const std::shared_ptr<Stream>& s){
        auto now=clock.now(),end=s->last+s->timeout;
        auto when=end>now?end-now:1;
        clock.scheduleFor(this,when,[this,weak=std::weak_ptr<Stream>(s)]{
            auto stream=weak.lock();
            if(!stream)return;
            auto current=sessions.find(stream->id);
            if(current==sessions.end()||current->second!=stream)return;
            if(stream->finished){sessions.erase(current);return;}
            if(stream->last+stream->timeout>clock.now()){arm(stream);return;}
            stream->handler(*stream,Stream::Timeout);stream->close(true);sessions.erase(stream->id);
        });
    }
    std::shared_ptr<Stream> attach(uint32_t id,uint16_t port,bool outbound,Stream::Handler cb,Ns timeout){
        if(!id||!tcp.conns.count(id))return {};
        auto s=std::make_shared<Stream>(clock,tcp,id,port,outbound,std::move(cb));
        sessions[id]=s;s->timeout=timeout;arm(s);return s;
    }
public:
    Engine& clock;
    TcpStack& tcp;
    StreamHub(Node& n,Engine& timer,TcpStack& stack,std::function<Ipv4(Ipv4)> resolver)
        :owner(n),resolve(std::move(resolver)),clock(timer),tcp(stack){}
    explicit StreamHub(Host& h):host(&h),owner(h),clock(*h.eng),tcp(h.tcp){h.serveExtras=[this]{pump();};}
    explicit StreamHub(Router& r):router(&r),local(std::make_unique<TcpStack>()),owner(r),clock(*r.eng),tcp(*local){
        r.serviceMtu=[this](Ipv4 dst,const uint8_t* q,size_t n,unsigned hint){
            tcp.tooBig(dst,q,n,hint);
        };
        r.serviceInput=[this](Ipv4 src,Ipv4 dst,const uint8_t* b,size_t n,ecn::Code code){
            wire();if(tcp.input(src,dst,b,n,code))pump();
        };
    }
    StreamHub(const StreamHub&)=delete;
    ~StreamHub(){clock.cancel(this);if(host)host->serveExtras={};if(router){router->serviceInput={};router->serviceMtu={};}}
    void reset(){clock.cancel(this);servers.clear();sessions.clear();busy=false;due=0;++epoch;if(local){auto next=tcp.clientPorts;*local=TcpStack();tcp.clientPorts=next;}}
    bool listening(uint16_t port)const{return servers.count(port)>0;}
    bool listen(uint16_t port,Stream::Handler cb){
        wire();
        if(!servers.count(port)&&!tcp.listen(port))return false;
        servers[port]=std::move(cb);return true;
    }
    // A one-shot passive listener closes only its listening socket.
    // The accepted stream must survive until its last byte is acknowledged.
    void consume(uint16_t port){servers.erase(port);tcp.listeners.erase(port);}
    void stopAccepted(uint16_t port){
        for(auto& [id,s]:sessions)if(s->port==port&&!s->client)s->close(true);
    }
    void stop(uint16_t port){
        if(!servers.erase(port))return;
        tcp.unlisten(port);stopAccepted(port);
    }
    std::shared_ptr<Stream> connect(Ipv4 dst,uint16_t port,Stream::Handler cb,Ns timeout=15*SEC,uint32_t opened=0){
        if(!owner.powered||!dst.v||!port||sessions.size()>=256)return {};
        wire();
        auto src=resolve?resolve(dst):host?host->sourceFor(dst):router->sourceFor(dst);if(!src.v)return {};
        if(opened){
            auto it=tcp.conns.find(opened);
            if(it==tcp.conns.end()||it->second.state!=TcpState::Established||it->second.remotePort!=port||
               it->second.localIp!=src||it->second.remoteIp!=dst)return {};
        }
        auto id=opened?opened:tcp.connect(src,dst,port);
        auto stream=attach(id,port,true,std::move(cb),timeout);
        if(opened&&stream)stream->poll();
        return stream;
    }
    void pump(){
        if(busy)return;
        busy=true;
        for(auto& [port,cb]:servers)while(auto client=tcp.accept(port)){
            if(sessions.size()>=256){tcp.abortConn(*client);continue;}
            attach(*client,port,false,cb,30*SEC);
        }
        std::vector<std::shared_ptr<Stream>> pending;
        for(auto& [id,s]:sessions)pending.push_back(s);
        for(auto& s:pending){
            if(!s->finished)s->poll();
            if(s->finished)sessions.erase(s->id);
        }
        busy=false;
    }
};
}
