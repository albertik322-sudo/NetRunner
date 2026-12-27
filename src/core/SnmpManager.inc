void Service::stop(){
    ++session;++cycle;pending=polling=false;
    if(port)udp.close(port);
    port=0;
}
bool Service::query(Ipv4 dst,const String& group,Oid o,Tag type,int rows){
    if(!node.powered||!dst.v||group.empty()||group.size()>64||o.empty()||
       (type!=Get&&type!=GetNext&&type!=Bulk)||rows<1||rows>64)return false;
    stop();target=dst;
    request=Message{};request.type=type;
    request.community=group;request.index=type==Bulk?rows:0;
    request.fields={{std::move(o),Value(Null)}};
    results.clear();sample();return true;
}
bool Service::start(Ipv4 dst,const String& group,int index,int seconds){
    if(!node.powered||!dst.v||group.empty()||group.size()>64||index<1||index>65535||seconds<1||seconds>3600)return false;
    stop();target=dst;
    interval=seconds;ifIndex=index;polling=true;
    request=Message{};request.community=group;
    for(auto& o:{system(3),system(5),total,ext(1,index),iface(7,index),iface(8,index),ext(6,index),ext(10,index),ext(15,index)})
        request.fields.push_back({o,Value(Null)});
    lost=replies=0;chart.clear();results.clear();
    sample();return true;
}
void Service::sample(){
    if(!node.powered){stop();return;}
    if(!port){
        port=udp.ephemeralPort();
        if(!port||!udp.bind(port)){port=0;stop();state="Нет свободного порта UDP.";return;}
        udp.socks[port].onReceive=[this](auto& d){onManager(d);};
    }
    if(next==INT32_MAX)next=1;
    request.id=next++;
    ++cycle;pending=true;
    if(chart.empty())state="Ожидание ответа…";
    attempt(0);
}
void Service::attempt(int count){
    auto src=source(target);
    if(!src.v){finish(false,"Нет пути к узлу. Проверьте адрес и шлюз.");return;}
    auto data=request.encode();
    if(data.empty()||data.size()>1400){finish(false,"Запрос превышает размер пакета.");return;}
    auto token=cycle;
    emitPacket(src,port,target,161,data);
    clock.scheduleFor(this,750*MS,[this,token,count]{
        if(token!=cycle||!pending)return;
        if(!count)attempt(1);
        else finish(false,"Нет ответа. Проверьте путь, группу и доступ к UDP 161.");
    });
}
void Service::onManager(const UdpSock::Dgram& d){
    if(!pending||d.srcIp!=target||d.srcPort!=161)return;
    auto msg=Message::read(d.data.data(),d.data.size());
    if(!msg||msg->type!=Response||msg->id!=request.id||msg->community!=request.community)return;
    if(msg->status){finish(false,msg->status==1?"Слишком большой ответ. Запросите меньше строк.":"Агент вернул ошибку "+std::to_string(msg->status)+".");return;}
    if(request.type==Get){
        if(msg->fields.size()!=request.fields.size())return;
        for(size_t i=0;i<msg->fields.size();++i)if(msg->fields[i].name!=request.fields[i].name)return;
    }
    results=std::move(msg->fields);finish(true);
}
void Service::finish(bool ok,const String& message){
    pending=false;good=ok;
    if(ok)++replies;else ++lost;
    state=ok?"Получен ответ":message;
    if(!polling){stop();return;}
    Point p;p.when=clock.now();
    if(ok){
        auto v=[&](size_t i)->const Value&{return results[i].value;};
        p.uptime=uint32_t(v(0).number);p.host=v(1).bytes;p.ports=uint32_t(v(2).number);
        if(v(3).tag==Octets&&v(6).tag==Counter64&&v(7).tag==Counter64){
            p.valid=true;p.name=v(3).bytes;p.admin=int(v(4).number);p.oper=int(v(5).number);
            p.rx=v(6).number;p.tx=v(7).number;p.mbps=uint32_t(v(8).number);
            if(!chart.empty()&&chart.back().valid){
                const auto& prev=chart.back();
                if(p.when>prev.when&&p.uptime>=prev.uptime&&p.rx>=prev.rx&&p.tx>=prev.tx){
                    double duration=double(p.when-prev.when)/SEC;
                    p.inBps=8.0*(p.rx-prev.rx)/duration;p.outBps=8.0*(p.tx-prev.tx)/duration;
                }
            }
        }else{good=false;state="Нет порта с таким номером. Всего интерфейсов — "+std::to_string(p.ports)+".";}
    }
    chart.push_back(p);while(chart.size()>90)chart.pop_front();
    auto token=session;
    clock.scheduleFor(this,Ns(interval)*SEC,[this,token]{if(token==session&&polling)sample();});
}
