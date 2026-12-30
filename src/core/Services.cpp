#include "Services.h"
#include <cmath>
#include <ctime>
namespace net {

int64_t NetworkClock::now(Ns simulation)const{
    int64_t age=int64_t(simulation)-int64_t(anchor);
    auto drift=age/1000000*driftPpm+age%1000000*driftPpm/1000000;
    // At most 500 ppm. Continue to advance while applying a negative correction.
    auto max=std::max<int64_t>(0,age/2000);
    return int64_t(simulation)+correction+drift+std::clamp(targetSlew,-max,max);
}
void NetworkClock::changeDrift(Ns at,int ppm){
    correction=now(at)-int64_t(at);anchor=at;targetSlew=0;
    driftPpm=std::clamp(ppm,-100,100);
}
void NetworkClock::clearSamples(){
    samples.clear();transmit=sample=selected=reach=0;stratum=16;
    offset=delay=rootDelay=0;jitter=uncertainty=0;
}
void NetworkClock::miss(){
    ++missed;
    if(samples.size()>=8)samples.pop_front();
    samples.push_back({0,0,0,16,0});
    if(!reach){stratum=16;selected=0;rootDelay=0;samples.clear();}
}
void NetworkClock::observe(Ns at,int64_t deviation,int64_t roundTrip,uint8_t level,int64_t dispersion,int64_t upstreamDelay){
    ++accepted;reach|=1;sample=at;
    if(samples.size()>=8)samples.pop_front();
    // Store absolute estimates relative to the engine, NOT offsets relative
    // to an already adjusted local clock. An older sample must not step twice.
    auto applied=now(at)-int64_t(at);
    samples.push_back({at,deviation+applied,roundTrip,level,dispersion,upstreamDelay});
    const Sample* best=nullptr;
    unsigned count=0;
    for(auto& row:samples)if(row.stratum<16){
        if(!best||row.delay<=best->delay)best=&row;
        ++count;
    }
    if(!best)return;
    double variance=0;
    for(auto& row:samples)if(row.stratum<16){
        double delta=double(row.estimate-best->estimate);
        variance+=delta*delta;
    }
    jitter=count>1?std::sqrt(variance/(count-1)):0;
    uncertainty=best->dispersion+double(at-best->time)*0.000015;
    if(selected&&best->time<=selected)return;
    selected=best->time;delay=best->delay;offset=best->estimate-applied;
    // RFC 5905 §11.2. Keep the peer RTT separate for filtering and display.
    rootDelay=best->upstreamDelay+delay;
    bool first=stratum==16;
    stratum=uint8_t(best->stratum+1);
    correction=applied;anchor=at;targetSlew=0;
    if(first||std::abs(offset)>int64_t(125*MS)){
        correction+=offset;
        if(!first){auto saved=*best;samples.clear();samples.push_back(saved);}
    }else targetSlew=offset;
}
std::string NetworkClock::status(Ns simulation)const{
    std::ostringstream s;s<<display(simulation)<<" UTC";
    if(master)s<<"\nИсточник NTP, stratum "<<int(master);
    else if(stratum<16)s<<"\nСинхронизация с "<<peer.str()<<", stratum "<<int(stratum)
        <<"\nСмещение "<<offset/1000.0<<" мкс, задержка "<<delay/1000.0<<" мкс"
        <<"\nДо источника и обратно (Root Delay) "<<rootDelay/1e6<<" мс"
        <<"\nДжиттер "<<jitter/1000.0<<" мкс";
    else s<<"\nНет синхронизации";
    if(peer.v)s<<"\nReach "<<std::oct<<int(reach)<<std::dec<<"   Ответов "<<accepted<<"   Пропусков "<<missed;
    if(driftPpm)s<<"\nДрейф "<<driftPpm<<" ppm";
    return s.str()+"\n";
}
std::string NetworkClock::association(Ns simulation)const{
    if(!peer.v)return "Сервер NTP не задан.\n";
    std::ostringstream s;
    s<<"   Сервер      st   when   poll   reach   delay   offset   jitter (мс)\n"
     <<(stratum<16?"*  ":"   ")<<peer.str()<<"    "<<(stratum<16?int(stratum)-1:16)<<"   "
     <<(sample?std::to_string((simulation-sample)/SEC):"-")<<"    64    "<<std::oct<<int(reach)<<std::dec
     <<"    "<<delay/1e6<<"   "<<offset/1e6<<"   "<<jitter/1e6<<"\n";
    return s.str();
}
std::string NetworkClock::timestamp(Ns simulation)const{
    // Pure conversion of the simulated UTC time. No system time or timezone.
    int64_t ns=now(simulation);int64_t secs=ns/int64_t(SEC);
    int64_t fraction=ns%int64_t(SEC);
    if(fraction<0){--secs;fraction+=int64_t(SEC);}
    std::time_t value=std::time_t(int64_t(epoch)-2208988800ll+secs);
    std::tm utc{};
#ifdef _WIN32
    if(gmtime_s(&utc,&value))return "-";
#else
    if(!gmtime_r(&value,&utc))return "-";
#endif
    std::ostringstream s;
    s<<std::put_time(&utc,"%Y-%m-%dT%H:%M:%S")<<'.'<<std::setfill('0')<<std::setw(6)<<fraction/1000<<"Z";
    return s.str();
}
void NetworkServices::ntpSocket(uint16_t port){
    listen(port,[this,port](const Datagram& d){
        auto& m=d.data;if(m.size()<48||!d.srcIp.v||!d.srcPort||d.dstIp.isLimitedBroadcast())return;
        int mode=m[0]&7,version=(m[0]>>3)&7;
        if(version<3||version>4)return;
        auto at=eng->now();auto time=clock.now(at);
        if(mode==3&&port==123&&(clock.master||clock.stratum<16)){
            Bytes reply(48);reply[0]=uint8_t((version<<3)|4);reply[1]=clock.master?clock.master:clock.stratum;
            reply[2]=m[2];reply[3]=uint8_t(-20);
            if(!clock.master){
                wr32(reply.data()+4,uint32_t(std::clamp(std::round(clock.rootDelay*(65536.0/SEC)),0.0,4294967295.0)));
                auto uncertainty=clock.uncertainty+double(at-clock.sample)*0.000015;
                wr32(reply.data()+8,uint32_t(std::clamp(std::ceil(uncertainty*(65536.0/SEC)),1.0,4294967295.0)));
            }
            wr32(reply.data()+12,clock.master?0x4c4f434c:clock.peer.v);
            NetworkClock::put(reply.data()+16,NetworkClock::stamp(clock.master?time:time-int64_t(at-clock.selected)));
            NetworkClock::put(reply.data()+24,NetworkClock::get(m.data()+40));
            NetworkClock::put(reply.data()+32,NetworkClock::stamp(time));
            NetworkClock::put(reply.data()+40,NetworkClock::stamp(time));
            send(123,d.srcIp,d.srcPort,reply,d.dstIp);
            return;
        }
        if(mode!=4)return;
        auto t2bits=NetworkClock::get(m.data()+32),t3bits=NetworkClock::get(m.data()+40);
        if(port!=ntpClientPort||d.srcPort!=123||d.srcIp!=clock.peer||!clock.transmit||
           m[0]>>6==3||!m[1]||m[1]>=16||
           !t2bits||!t3bits||NetworkClock::get(m.data()+24)!=clock.transmit||
           (m[1]>1&&rd32(m.data()+12)==d.dstIp.v)){
            ++clock.rejected;return;
        }
        auto t1=NetworkClock::read(clock.transmit);
        auto t2=NetworkClock::read(t2bits),t3=NetworkClock::read(t3bits);
        const uint64_t root=rd32(m.data()+4),spread=rd32(m.data()+8);
        // RFC 5905 packet test. Reject root delay/2 + dispersion >= MAXDISP
        // (16 seconds). Compare in doubled 16.16 units without rounding.
        if(root+2*spread>=32*65536||t3<t2||time<t1||time-t1>int64_t(4*SEC)||t3-t2>time-t1){
            ++clock.rejected;return;
        }
        clock.transmit=0;
        auto delta=time-t1-(t3-t2);
        int64_t dispersion=int64_t(spread*SEC/65536)+2000;
        clock.observe(at,((t2-t1)+(t3-time))/2,delta,m[1],dispersion,int64_t(root*SEC/65536));
        print(clock.status(at));
    });
}
void NetworkServices::poll(uint64_t revision){
    if(revision!=polling||clock.peer.isZero())return;
    clock.reach=uint8_t(clock.reach<<1);
    // RFC 9109. Each mode-3 request uses a dedicated simulated client port.
    // Leave it open until the response deadline to absorb late duplicates.
    ntpClientPort=udp->ephemeralPort();
    if(ntpClientPort){
        auto local=source(clock.peer);
        ntpSocket(ntpClientPort);
        udp->socks.at(ntpClientPort).bindIp=local;
        Bytes request(48);request[0]=0x23;request[2]=6;request[3]=uint8_t(-20);
        clock.transmit=NetworkClock::stamp(clock.now(eng->now()));
        NetworkClock::put(request.data()+40,clock.transmit);
        send(ntpClientPort,clock.peer,123,request,local);
        eng->scheduleFor(owner,4*SEC,[this,revision](){
            if(revision!=polling)return;
            bool missed=clock.transmit!=0;
            closeNtpClient();
            if(missed){clock.miss();print("NTP: нет ответа от "+clock.peer.str());}
        });
    }else{
        clock.miss();print("NTP: нет свободного порта клиента.");
    }
    eng->scheduleFor(owner,64*SEC,[this,revision](){poll(revision);});
}
const char* LogEntry::level(int severity){
    static constexpr const char* names[]={"Emergency","Alert","Critical","Error","Warning","Notice","Info","Debug"};
    return severity>=0&&severity<8?names[severity]:"?";
}
std::optional<LogEntry> LogEntry::decode(const uint8_t* data,size_t n){
    if(n<4||n>2048||data[0]!='<')return {};
    auto bytes=reinterpret_cast<const char*>(data);
    auto end=bytes+n;
    LogEntry item;
    auto r=std::from_chars(bytes+1,end,item.priority);
    if(r.ec!=std::errc{}||item.priority<0||item.priority>191||r.ptr==end||*r.ptr!='>'||r.ptr>bytes+4||
       (r.ptr>bytes+2&&bytes[1]=='0')||bytes[1]=='-')return {};
    const char* p=r.ptr+1;
    if(p==end)return {};
    if(*p<'0'||*p>'9'){
        item.message.assign(p,end);
        return item; // Legacy BSD header or a bare local payload.
    }
    auto token=[&](size_t limit,std::string& value){
        auto first=p;
        while(p<end&&*p!=' '){
            if(*p<33||*p>126)return false;
            ++p;
        }
        if(p==first||p==end||size_t(p-first)>limit)return false;
        value.assign(first,p);++p;return true;
    };
    std::string version,process,id;
    if(!token(3,version)||version!="1"||!token(32,item.stamp)||!token(255,item.device)||
       !token(48,item.app)||!token(128,process)||!token(32,id)||p>=end)return {};
    if(item.stamp!="-"&&(item.stamp.size()<20||item.stamp[4]!='-'||item.stamp[7]!='-'||item.stamp[10]!='T'))return {};
    if(*p=='-')++p;
    else if(*p=='['){
        do{
            ++p;bool quoted=false,closed=false;
            while(p!=end){
                char c=*p++;
                if(c=='\\'&&quoted){if(p==end)return {};++p;continue;}
                if(c=='"')quoted=!quoted;
                if(c==']'&&!quoted){closed=true;break;}
            }
            if(!closed)return {};
        }while(p<end&&*p=='[');
    }else return {};
    if(p<end&&*p++!=' ')return {};
    if(end-p>=3&&std::memcmp(p,"\xef\xbb\xbf",3)==0)p+=3;
    item.modern=true;item.message.assign(p,end);
    return item;
}
void NetworkServices::collect(bool enabled){
    receiveLogs=enabled;
    if(!enabled){udp->close(514);return;}
    listen(514,[this](const Datagram& d){
        auto item=LogEntry::decode(d.data.data(),d.data.size());
        if(!item){++invalidLogs;return;}
        item->time=eng->now();item->from=d.srcIp;item->received=clock.display(item->time);
        ++logCounts[size_t(item->severity())];
        messages.push_back(std::move(*item));
        if(messages.size()>500)messages.pop_front();
    });
}
void NetworkServices::syslog(Ipv4 to,const std::string& message,int severity,int facility){
    if(!udp||!to.v||severity<0||severity>7||facility<0||facility>23)return;
    std::string name=hostname();
    if(name.size()>255)name="-";
    for(unsigned char c:name)if(c<33||c>126){name="-";break;}
    auto packet="<"+std::to_string(facility*8+severity)+">1 "+clock.timestamp(eng->now())+" "+
        (name.empty()?"-":name)+" NetRunner - - - ";
    auto n=std::min<size_t>(message.size(),1024);
    while(n&&n<message.size()&&(uint8_t(message[n])&0xc0)==0x80)--n;
    if(std::any_of(message.begin(),message.begin()+n,[](unsigned char c){return c>=128;}))packet+="\xef\xbb\xbf";
    packet+=message.substr(0,n);
    send(514,to,514,Bytes(packet.begin(),packet.end()));
}
std::string NetworkServices::logText()const{
    if(messages.empty())return "Пока нет сообщений Syslog.\n";
    std::string text;
    for(auto& item:messages){
        text+=item.received+"   "+item.from.str()+"   <"+std::to_string(item.priority)+"> "+
            LogEntry::level(item.severity())+" ";
        if(item.modern)text+=item.device+" "+item.app+" "+item.stamp+" ";
        text+=item.message+"\n";
    }
    return text;
}
} // namespace net
