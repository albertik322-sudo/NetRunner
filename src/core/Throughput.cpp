#include "Throughput.h"
#include <limits>

namespace net::perf {
namespace {
Text byte(uint8_t kind){return Text(1,char(kind));}
constexpr Ns wait=7*SEC,pace=MS;
constexpr uint32_t udpConnect=0x39383736,udpReply=0x36373839;
}
Meter::~Meter(){
    lifetime.reset();
    clock.cancel(this);
    // Its host may already have destroyed a link. Do not send on teardown.
    if(sport)udp.close(sport);
    if(enabled)io.consume(port);
}
void Meter::clear(){
    ++generation;
    data.reset();ctrl.reset();sport=dport=0;
    previous=started=deadline=nextTick=nextProbe=firstPayload=lastDatagram=0;
    previousBytes=submitted=base=highest=expected=0;
    transit=0;gotStart=exchanged=false;
    local={};remote={};peer={};config={};client=false;
    cookie.clear();samples.clear();message.clear();seen.clear();
    state=Idle;
}
void Meter::reset(){
    // A restart is not a user cancellation. Forget pending socket identities
    // without injecting packets into the new IP stack.
    clock.cancel(this);
    if(enabled)io.consume(port);
    if(sport)udp.close(sport);
    enabled=false;clear();
}
bool Meter::listen(bool on){
    if(enabled==on)return true;
    if(!on){
        if(!client&&active())cancel();
        io.consume(port);enabled=false;return true;
    }
    auto live=std::weak_ptr<unsigned>(lifetime);
    if(!io.listen(port,[live,this](Stream& s,Stream::Event event){
        if(!live.expired())serve(s,event);
    }))return false;
    enabled=true;return true;
}
void Meter::announce(const Text& reason){
    message=reason;
    if(changed)changed();
}
void Meter::finish(Phase final,const Text& reason){
    if(!active())return;
    if(state==Measuring)record(true);
    state=final;++generation;nextTick=0;
    if(sport)udp.close(sport);
    sport=dport=0;
    if(data)data->close(final==Failed||final==Stopped);
    if(ctrl)ctrl->close(final==Failed);
    ctrl.reset();data.reset();seen.clear();announce(reason);
}
void Meter::fail(const Text& why){finish(Failed,why);}
void Meter::cancel(){
    if(!active())return;
    if(ctrl&&ctrl->ready)ctrl->write(byte(client?StopClient:StopServer));
    finish(Stopped,"Измерение остановлено.");
}
bool Meter::start(Ipv4 dst,Config cfg){
    if(active()||!dst.v||!cfg.valid())return false;
    clear();client=true;config=cfg;peer=dst;
    state=Connecting;deadline=clock.now()+wait;
    cookie=wire::cookie(clock.now(),++tests);
    auto live=std::weak_ptr<unsigned>(lifetime);
    ctrl=io.connect(peer,port,[this,live,gen=generation](Stream& s,Stream::Event event){
        if(!live.expired()&&generation==gen&&active())control(s,event);
    },50*SEC);
    if(!ctrl){fail("Нет маршрута к серверу. Проверьте адрес и шлюз.");return false;}
    arm(wait);return true;
}
void Meter::serve(Stream& s,Stream::Event event){
    if(&s==ctrl.get()){control(s,event);return;}
    if(&s==data.get()){stream(s,event);return;}
    if(event==Stream::Ready){s.timeout=50*SEC;return;}
    if(event!=Stream::Data||s.input.size()<wire::cookieSize)return;
    auto id=s.input.substr(0,wire::cookieSize);
    s.input.erase(0,wire::cookieSize);
    if(!enabled||!wire::validCookie(id)){s.close(true);return;}
    if(!active()){
        clear();cookie=id;ctrl=s.shared_from_this();peer=s.peer;
        io.tcp.noDelay(s.id);
        state=Negotiating;deadline=clock.now()+wait;arm(wait);
        ctrl->write(byte(Parameters));expected=Parameters;
        if(!s.input.empty())control(s,Stream::Data);
        return;
    }
    if(!client&&state==Opening&&!config.udp&&!data&&cookie==id&&peer==s.peer&&ctrl->local==s.local){
        if(!io.tcp.mark(s.id,config.dscp)){fail("Не удалось задать DSCP для потока TCP.");return;}
        if(sender()&&!io.tcp.algorithm(s.id,config.cubic)){fail("Не удалось выбрать режим TCP на сервере.");return;}
        data=s.shared_from_this();go();
        if(!s.input.empty())stream(s,Stream::Data);
    }else{
        s.write(byte(Denied));s.close();
    }
}
void Meter::control(Stream& s,Stream::Event event){
    if(event==Stream::Ready&&client){
        io.tcp.noDelay(s.id);
        state=Negotiating;expected=Parameters;deadline=clock.now()+wait;
        if(!s.write(cookie))fail("Не удалось начать обмен параметрами.");
        return;
    }
    if(event!=Stream::Data){
        if(state==Connecting)fail("Сервер не принял TCP 5201. Включите на нём приём iPerf3.");
        else if(state==Opening&&config.udp&&!dport)
            fail("TCP подключён, но нет подтверждения UDP 5201. Проверьте правила для UDP в обе стороны.");
        else if(state==Opening&&!config.udp)
            fail("Канал управления закрылся при открытии второго соединения TCP 5201.");
        else fail("Канал управления iPerf3 прерван.");
        return;
    }
    while(active()&&!s.input.empty()){
        auto kind=uint8_t(s.input[0]);
        if(kind==StopClient||kind==StopServer){finish(Stopped,"Второй узел остановил измерение.");return;}
        if(kind==Denied){fail("Сервер уже выполняет другое измерение.");return;}
        if((!client&&expected==Parameters)||(expected==Results&&(!client||exchanged))){
            Text json;auto n=wire::extract(s.input,json);
            if(!n)return;
            if(n<0||!acceptJson(json)){fail("Некорректное сообщение iPerf3.");return;}
        }else{
            s.input.erase(0,1);
            if(!expected||expected!=kind){fail("Нарушена последовательность обмена iPerf3.");return;}
            command(kind);
        }
    }
}
bool Meter::acceptJson(const Text& json){
    if(expected==Parameters){
        if(!wire::parameters(json,config))return false;
        if(config.udp&&!datagrams(port)){
            fail("Порт UDP 5201 занят другой службой.");return true;
        }
        state=Opening;deadline=clock.now()+wait;expected=0;
        ctrl->write(byte(Create));return true;
    }
    if(!wire::results(json,remote))return false;
    if(!client){
        ctrl->write(wire::results(local,sender(),!config.udp)+byte(Display));expected=Done;
    }else expected=Display;
    return true;
}
void Meter::command(uint8_t kind){
    switch(kind){
    case Parameters:
        ctrl->write(wire::parameters(config));expected=Create;break;
    case Create:open();break;
    case Start:gotStart=true;expected=Running;break;
    case Running:
        // The UDP confirmation can arrive after TCP on an asymmetric path.
        expected=0;
        if(!config.udp||dport)go();
        break;
    case End:exchange();break;
    case Results:
        exchanged=true;ctrl->write(wire::results(local,sender(),!config.udp));break;
    case Display:
        ctrl->write(byte(Done));finish(Complete,"Результаты получены.");break;
    case Done:finish(Complete,"Обмен результатами завершён.");break;
    default:fail("Неизвестный этап измерения.");break;
    }
}
void Meter::open(){
    state=Opening;expected=Start;deadline=clock.now()+wait;
    if(config.udp){
        if(!datagrams(udp.ephemeralPort())){fail("Нет свободного порта UDP.");return;}
        sendProbe();return;
    }
    auto live=std::weak_ptr<unsigned>(lifetime);
    data=io.connect(peer,port,[this,live,gen=generation](Stream& s,Stream::Event event){
        if(!live.expired()&&generation==gen&&active())stream(s,event);
    },50*SEC);
    if(!data)fail("Не удалось открыть второе соединение TCP для данных.");
}
void Meter::stream(Stream& s,Stream::Event event){
    if(event==Stream::Ready&&client){
        if(!io.tcp.mark(s.id,config.dscp)){fail("Не удалось задать DSCP для потока TCP.");return;}
        if(sender()&&!io.tcp.algorithm(s.id,config.cubic)){fail("Не удалось выбрать режим TCP.");return;}
        if(!s.write(cookie))fail("Не удалось привязать поток к измерению.");
    }else if(event==Stream::Data){
        if(sender()){fail("Данные пришли в неверном направлении.");return;}
        // In reverse mode the independent TCP data connection may deliver
        // some bytes before the control channel announces TEST_RUNNING.
        if(state==Measuring||state==Opening){
            if(!firstPayload&&!s.input.empty())firstPayload=clock.now();
            local.bytes+=s.input.size();
            if(state==Measuring&&client&&config.bytes&&local.bytes>=config.bytes)arm(1);
        }
        s.input.clear();
    }else if(state!=Finishing)fail("Поток данных TCP прерван.");
}
bool Meter::datagrams(uint16_t source){
    if(!source||!udp.bind(source,ctrl->local))return false;
    sport=source;
    auto& socket=udp.socks.at(source);socket.dscp=uint8_t(config.dscp);
    socket.onReceive=[this,live=std::weak_ptr<unsigned>(lifetime),gen=generation](auto& packet){
        if(!live.expired()&&generation==gen&&active())datagram(packet);
    };
    return true;
}
void Meter::sendProbe(){
    uint8_t bytes[4];wr32(bytes,udpConnect);
    udp.sendTo(ctrl->local,sport,peer,port,bytes,4);
    nextProbe=clock.now()+250*MS;arm(250*MS);
}
void Meter::datagram(const UdpSock::Dgram& pkt){
    if(pkt.srcIp!=peer||!pkt.srcPort||!ctrl||pkt.dstIp!=ctrl->local)return;
    const auto& b=pkt.data;
    if(b.size()==4){
        uint32_t type=rd32(b.data());
        if(!client&&type==udpConnect&&(!dport||dport==pkt.srcPort)){
            dport=pkt.srcPort;
            uint8_t reply[4];wr32(reply,udpReply);
            udp.sendTo(ctrl->local,sport,peer,dport,reply,4);
            if(state==Opening)go();
        }else if(client&&state==Opening&&type==udpReply&&pkt.srcPort==port){
            dport=port;nextProbe=0;
            if(gotStart&&!expected)go();
        }
        return;
    }
    // On a WMM link the first reverse UDP measurement can overtake
    // TEST_RUNNING or even the UDP confirmation. Count it on the already
    // bound measurement socket, but wait for both signals before starting.
    bool early=client&&config.reverse&&state==Opening&&pkt.srcPort==port;
    if(!early&&(state!=Measuring||pkt.srcPort!=dport))return;
    if(sender()||b.size()!=config.block)return;
    auto seq=rd32(b.data()+8);
    auto us=rd32(b.data()+4);
    Ns timestamp=rd32(b.data())*SEC+us*US;
    if(!seq||seq>100000||us>=1000000||timestamp>clock.now())return;
    if(!seen.insert(seq).second){++local.duplicates;return;}
    if(!firstPayload)firstPayload=clock.now();
    lastDatagram=clock.now();
    if(seq<highest)++local.late;
    highest=std::max(highest,seq);
    auto delay=int64_t(clock.now()-timestamp);
    // RFC 3550 A.8 as used by iperf: variation of consecutive transit times.
    if(local.packets)local.jitter+=(std::abs(double(delay-transit))/MS-local.jitter)/16.;
    transit=delay;
    ++local.packets;local.gaps=highest-local.packets;local.bytes+=b.size();
}
void Meter::go(){
    if(state!=Opening)return;
    if(!config.udp&&(!data||!data->ready)){fail("Соединение для данных не установлено.");return;}
    if(!client)ctrl->write(byte(Start)+byte(Running));
    expected=client?0:End;
    // Do not exclude bytes delivered before TEST_RUNNING from elapsed
    // time. Otherwise reverse goodput could exceed the bottleneck rate.
    state=Measuring;started=previous=firstPayload?firstPayload:clock.now();nextProbe=0;
    deadline=started+(config.seconds?config.seconds+10:45)*SEC;
    // The client has already written a cookie to the TCP data socket.
    period=config.bytes?5*MS:100*MS;
    base=client&&!config.udp?wire::cookieSize:0;
    arm(1);
}
void Meter::exchange(){
    if(state!=Measuring)return;
    record(true);state=Finishing;
    deadline=clock.now()+wait;
    expected=Results;ctrl->write(byte(client?End:Results));
    arm(wait);
}
void Meter::arm(Ns delay){
    auto when=clock.now()+std::max<Ns>(delay,1);
    if(!active()||(nextTick&&nextTick<=when))return;
    nextTick=when;
    clock.scheduleEpochFor(this,when-clock.now(),&generation,generation,[this,when]{
        if(nextTick==when){nextTick=0;tick();}
    });
}
void Meter::record(bool final){
    if(!started||state!=Measuring)return;
    auto now=clock.now();
    if(config.udp){
        // A retransmitted TEST_END travels on the independent TCP control
        // socket. Its RTO must not dilute the measured UDP data rate.
        const auto span=std::max<Ns>(config.seconds*SEC,lastDatagram-firstPayload);
        now=std::min(now,started+span);
    }
    local.span=std::max<Ns>(1,now-started);
    if(data&&!config.udp){
        auto it=io.tcp.conns.find(data->id);
        if(it!=io.tcp.conns.end()){
            auto& t=it->second;
            if(sender()){
                local.bytes=t.freshBytes>base?t.freshBytes-base:0;
                local.retries=t.repeatedSegments;local.repeatedBytes=t.repeatedBytes;
                local.cwnd=t.cwnd;local.peakWindow=t.peakCwnd;local.cuts=t.cuts;
                local.css=t.usesCubic&&t.cubic.passedCss;
            }
            local.marks=t.marked;local.ecn=t.ecnOk;local.reductions=t.reductions;
            local.rtt=std::max(0.,t.srtt);
        }
    }
    if(final&&!samples.empty()&&now-previous<period/10){
        samples.back().since=local.span;previous=now;
        // Tail of a queue can finish after the last scheduled sample.
        auto& last=samples.back();
        last.bytes+=local.bytes-previousBytes;
        last.cwnd=uint32_t(local.cwnd);last.rtt=local.rtt;
        Ns before=samples.size()>1?samples[samples.size()-2].since:0;
        last.mbps=8000.*last.bytes/(local.span-before);
        previousBytes=local.bytes;
    }
    if(now>previous&&(final||now-previous>=period)){
        auto delta=local.bytes>=previousBytes?local.bytes-previousBytes:0;
        samples.push_back({local.span,delta,8000.*delta/(now-previous),uint32_t(local.cwnd),local.rtt});
        // Keep the entire transfer on screen even when the bottleneck is
        // far slower than the nominal link speed. Merge adjacent buckets.
        if(samples.size()==400){
            Ns before=0;
            for(size_t i=0;i<200;++i){
                auto bytes=samples[i*2].bytes+samples[i*2+1].bytes;
                auto end=samples[i*2+1].since;
                samples[i]={end,bytes,8000.*bytes/(end-before),samples[i*2+1].cwnd,samples[i*2+1].rtt};
                before=end;
            }
            samples.resize(200);period*=2;
        }
        previous=now;previousBytes=local.bytes;
    }
}
void Meter::udpSend(){
    auto t=clock.now()-started;
    auto total=Ns(config.seconds)*SEC;
    if(t>=total)return;
    // Use the sequence number and elapsed virtual time as the pacing clock.
    // The fractional packet interval does not accumulate rounding errors.
    std::vector<uint8_t> body(config.block,0x6e);
    const auto bits=uint64_t(config.block)*8;
    auto due=[&]{return (local.packets*bits*SEC+config.rate-1)/config.rate;};
    while(due()<=t){
        wr32(body.data(),uint32_t(clock.now()/SEC));
        wr32(body.data()+4,uint32_t((clock.now()%SEC)/US));
        wr32(body.data()+8,uint32_t(++local.packets));
        udp.sendTo(ctrl->local,sport,peer,dport,body.data(),body.size());
        local.bytes+=body.size();
    }
    arm(std::min(total,due())-t);
}
void Meter::tcpSend(){
    auto it=io.tcp.conns.find(data->id);
    if(it==io.tcp.conns.end()||data->finished){fail("Поток TCP недоступен.");return;}
    auto& t=it->second;
    uint64_t cap=config.bytes?config.bytes:std::numeric_limits<uint64_t>::max();
    if(config.rate){
        auto until=clock.now()-started+pace;
        if(config.seconds)until=std::min(until,config.seconds*SEC);
        cap=std::min(cap,until*config.rate/(8*SEC));
    }
    if(submitted>=cap||t.sendBuf.size()>=65536)return;
    // Application buffers remain bounded even if the remote window closes.
    auto budget=std::min<uint64_t>(cap-submitted,65536-t.sendBuf.size());
    while(budget){
        auto n=std::min<uint64_t>(budget,config.block);
        if(!data->write(Text(size_t(n),'n'))){fail("Передача по TCP прервана.");return;}
        budget-=n;submitted+=n;
    }
}
bool Meter::drained()const{
    if(!data)return true;
    auto it=io.tcp.conns.find(data->id);
    return it!=io.tcp.conns.end()&&it->second.sendBuf.empty()&&it->second.sndUna==it->second.sndNxt;
}
void Meter::tick(){
    if(!active())return;
    auto now=clock.now();
    if(now>=deadline){
        if(state==Measuring)fail("Передача не завершилась. Проверьте путь и подтверждения от получателя.");
        else if(state==Opening&&config.udp)fail("Нет подтверждения UDP 5201. Проверьте правила для UDP в обе стороны.");
        else if(state==Opening)fail("Второе TCP-соединение не установлено. Проверьте правила на пути к серверу.");
        else if(state==Finishing)fail("Итоговый отчёт не дошёл. Проверьте обратный путь по TCP 5201.");
        else fail("Нет ответа на TCP 5201. Проверьте сервер, порт и правила сети.");
        return;
    }
    if(state!=Measuring){
        if(state==Opening&&nextProbe&&now>=nextProbe)sendProbe();
        arm(deadline-now);return;
    }
    const bool due=config.seconds&&now-started>=Ns(config.seconds)*SEC;
    if(sender()&&!due){
        if(config.udp)udpSend();else tcpSend();
    }
    if(state!=Measuring)return;
    record();
    if(client){
        if(config.udp&&due){exchange();return;}
        if(!config.udp){
            const auto sentAll=config.bytes?submitted>=config.bytes:due;
            const auto gotAll=config.bytes?local.bytes>=config.bytes:due;
            if(sender()?(sentAll&&drained()):gotAll){exchange();return;}
        }
    }
    // Packet pacing is finer than the statistics timer. Only active
    // sessions request wakeups; a listening server has no idle polling.
    Ns interval=sender()&&!config.udp?pace:std::min<Ns>(period,10*MS);
    if(config.seconds&&!due)interval=std::min(interval,config.seconds*SEC-(now-started));
    arm(interval);
}
} // namespace net::perf
