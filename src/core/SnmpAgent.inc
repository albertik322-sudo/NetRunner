namespace {
Oid system(int item){return {1,3,6,1,2,1,1,uint32_t(item),0};}
Oid iface(int item,int index){return {1,3,6,1,2,1,2,2,1,uint32_t(item),uint32_t(index)};}
Oid ext(int item,int index){return {1,3,6,1,2,1,31,1,1,1,uint32_t(item),uint32_t(index)};}
const Oid total={1,3,6,1,2,1,2,1,0},notification={1,3,6,1,6,3,1,1,4,1,0};
Oid trapCode(int code){return {1,3,6,1,6,3,1,1,5,uint32_t(code)};}
String bare(const Oid& name){
    static const std::map<Oid,String> sys={
        {system(1),"sysDescr"},{system(2),"sysObjectID"},{system(3),"sysUpTime"},{system(4),"sysContact"},
        {system(5),"sysName"},{system(6),"sysLocation"},{system(7),"sysServices"},{total,"ifNumber"},
        {notification,"snmpTrapOID"},{trapCode(1),"coldStart"},{trapCode(3),"linkDown"},{trapCode(4),"linkUp"}
    };
    if(auto it=sys.find(name);it!=sys.end())return it->second;
    if(name.size()==11&&name==iface(name[9],name[10])){
        switch(name[9]){
        case 1:return "ifIndex";
        case 2:return "ifDescr";
        case 3:return "ifType";
        case 4:return "ifMtu";
        case 5:return "ifSpeed";
        case 6:return "ifPhysAddress";
        case 7:return "ifAdminStatus";
        case 8:return "ifOperStatus";
        case 9:return "ifLastChange";
        case 10:return "ifInOctets";
        case 11:return "ifInUcastPkts";
        case 16:return "ifOutOctets";
        case 17:return "ifOutUcastPkts";
        }
    }
    if(name.size()==12&&name==ext(name[10],name[11])){
        switch(name[10]){
        case 1:return "ifName";
        case 6:return "ifHCInOctets";
        case 7:return "ifHCInUcastPkts";
        case 10:return "ifHCOutOctets";
        case 11:return "ifHCOutUcastPkts";
        case 15:return "ifHighSpeed";
        }
    }
    return {};
}
}
String label(const Oid& name){
    auto s=bare(name);if(s.empty())return dotted(name);
    if(s.substr(0,2)=="if"&&name!=total)s+="."+std::to_string(name.back());
    return s;
}
Service::Service(Node& n,Engine& e,UdpStack& u,std::function<Ipv4(Ipv4)> resolve):
    node(n),clock(e),udp(u),source(std::move(resolve)),started(e.now()){}
Service::~Service(){
    clock.cancel(this);
    if(port)udp.close(port);
    if(options.enabled)udp.close(161);
    if(options.receiver)udp.close(162);
}
uint32_t Service::time(Ns since)const{return uint32_t((since-started)/(10*MS));}
std::map<Oid,Value> Service::snapshot()const{
    std::map<Oid,Value> values;
    String model=node.kind==Node::Kind::Router?"Router":node.kind==Node::Kind::Switch?"Bridge":
        node.kind==Node::Kind::Server?"Server":"Host";
    values.emplace(system(1),Value("NetRunner "+model+" · SNMPv2c"));
    values.emplace(system(2),Value(Oid{1,3,6,1,4,1,32473,1,uint32_t(node.kind)+1}));
    values.emplace(system(3),Value(TimeTicks,time(clock.now())));
    values.emplace(system(4),Value(options.contact));
    values.emplace(system(5),Value(node.hostname));
    values.emplace(system(6),Value(options.location));
    values.emplace(system(7),Value(Integer,node.kind==Node::Kind::Router?4:node.kind==Node::Kind::Switch?2:72));
    values.emplace(total,Value(Integer,node.ports.size()));
    int i=0;
    for(const auto& pp:node.ports){
        const auto& p=*pp;++i;
        auto at=[&](int oid,Value v){values.emplace(iface(oid,i),std::move(v));};
        auto extra=[&](int oid,Value v){values.emplace(ext(oid,i),std::move(v));};
        at(1,Value(Integer,i));at(2,Value(p.name));at(3,Value(Integer,p.radio?71:6));
        at(4,Value(Integer,1500));at(5,Value(Gauge,std::min<uint64_t>(p.speed,UINT32_MAX)));
        at(6,Value(String(reinterpret_cast<const char*>(p.mac.b.data()),6)));
        at(7,Value(Integer,p.up?1:2));at(8,Value(Integer,node.carrier(p)?1:2));
        auto last=links.find(i);at(9,Value(TimeTicks,last==links.end()?0:time(last->second.second)));
        at(10,Value(Counter,uint32_t(p.rxBytes)));at(11,Value(Counter,uint32_t(p.rxUnicast)));
        at(16,Value(Counter,uint32_t(p.txBytes)));at(17,Value(Counter,uint32_t(p.txUnicast)));
        extra(1,Value(p.name));extra(6,Value(Counter64,p.rxBytes));extra(10,Value(Counter64,p.txBytes));
        extra(7,Value(Counter64,p.rxUnicast));extra(11,Value(Counter64,p.txUnicast));
        extra(15,Value(Gauge,(p.speed+500000)/1000000));
    }
    return values;
}
Message Service::response(const Message& q)const{
    Message out;out.type=Response;out.id=q.id;out.community=q.community;
    if(q.type==Set){
        out.fields=q.fields;
        if(!out.fields.empty()){out.status=17;out.index=1;}
        return out;
    }
    auto mib=snapshot();
    auto next=[&](const Oid& path){
        auto it=mib.upper_bound(path);
        if(it==mib.end())return Var{path,Value(End)};
        return Var{it->first,it->second};
    };
    if(q.type==Bulk){
        size_t fixed=std::min(q.fields.size(),size_t(q.status));
        for(size_t i=0;i<fixed;++i)out.fields.push_back(next(q.fields[i].name));
        std::vector<Var> row(q.fields.begin()+fixed,q.fields.end());
        for(int pass=0;pass<q.index&&!row.empty()&&out.fields.size()<128;++pass){
            bool done=true;
            for(auto& var:row){
                var=next(var.name);out.fields.push_back(var);
                if(var.value.tag!=End)done=false;
                if(out.fields.size()>=128)break;
            }
            if(done)break;
        }
    }else{
        for(auto& f:q.fields){
            if(q.type==GetNext)out.fields.push_back(next(f.name));
            else{
                auto it=mib.find(f.name);
                if(it!=mib.end())out.fields.push_back({it->first,it->second});
                else{
                    bool instance=false;
                    for(auto& [key,v]:mib){
                        if(f.name.size()>=key.size()-1&&std::equal(key.begin(),key.end()-1,f.name.begin())){
                            instance=true;break;
                        }
                    }
                    out.fields.push_back({f.name,Value(instance?NoInstance:NoObject)});
                }
            }
        }
    }
    // Fit a single datagram into a normal 1500-byte Ethernet path.
    auto wire=out.encode();
    if(wire.size()>1400||wire.empty()){
        if(q.type==Bulk){
            size_t lo=0,hi=out.fields.size();
            Message partial=out;
            while(lo<hi){
                size_t mid=(lo+hi+1)/2;
                partial.fields.assign(out.fields.begin(),out.fields.begin()+mid);
                auto size=partial.encode().size();
                if(size&&size<=1400)lo=mid;else hi=mid-1;
            }
            out.fields.resize(lo);
        }else{out.fields.clear();out.status=1;}
    }
    return out;
}
void Service::emitPacket(Ipv4 src,uint16_t sport,Ipv4 dst,uint16_t dport,const Bytes& data){
    if(node.powered&&src.v&&dst.v&&!data.empty())udp.sendTo(src,sport,dst,dport,data.data(),data.size());
}
void Service::onAgent(const UdpSock::Dgram& d){
    if(!node.powered||!options.enabled)return;
    auto msg=Message::read(d.data.data(),d.data.size());
    if(!msg){++bad;return;}
    uint32_t mask=options.prefix?(0xffffffffU<<(32-options.prefix)):0;
    if(msg->community!=options.community||((options.source.v^d.srcIp.v)&mask)){++filtered;return;}
    if(msg->type!=Get&&msg->type!=GetNext&&msg->type!=Bulk&&msg->type!=Set)return;
    ++accepted;
    auto reply=response(*msg);
    emitPacket(d.dstIp,161,d.srcIp,d.srcPort,reply.encode());
}
void Service::wire(){
    if(!node.powered)return;
    if(options.enabled){
        udp.bind(161);udp.socks[161].onReceive=[this](auto& d){onAgent(d);};
    }
    if(options.receiver){
        udp.bind(162);udp.socks[162].onReceive=[this](auto& d){onNotification(d);};
    }
}
void Service::configure(AgentOptions config){
    if(config.prefix<0||config.prefix>32)return;
    bool cold=!options.enabled&&config.enabled;
    if(options.enabled&&!config.enabled)udp.close(161);
    if(options.receiver&&!config.receiver)udp.close(162);
    options=std::move(config);
    if(cold){started=clock.now();links.clear();accepted=bad=filtered=0;}
    wire();linksChanged(false);
    if(cold&&node.powered&&options.target.v)clock.scheduleFor(this,SEC,[this]{sendNotice(1,0);});
}
void Service::reboot(){
    stop();clock.cancel(this);notices.clear();results.clear();chart.clear();state.clear();port=0;
    started=clock.now();links.clear();accepted=bad=filtered=lost=replies=sent=0;
    wire();linksChanged(false);
    if(node.powered&&options.enabled&&options.target.v)clock.scheduleFor(this,SEC,[this]{sendNotice(1,0);});
}
void Service::linksChanged(bool notify){
    if(!options.enabled)return;
    int index=0;
    for(auto& p:node.ports){
        ++index;bool online=node.carrier(*p);
        auto [it,inserted]=links.emplace(index,std::make_pair(online,started));
        if(!inserted&&it->second.first!=online){
            it->second={online,clock.now()};
            if(notify)sendNotice(online?4:3,index);
        }
    }
}
void Service::sendNotice(int code,int idx){
    if(!node.powered||!options.enabled||!options.target.v)return;
    Ipv4 src=source(options.target);if(!src.v)return;
    Message msg;msg.type=Trap;msg.community=options.community;
    if(next==INT32_MAX)next=1;
    msg.id=next++;
    msg.fields.push_back({system(3),Value(TimeTicks,time(clock.now()))});
    msg.fields.push_back({notification,Value(trapCode(code))});
    if(idx>0&&size_t(idx)<=node.ports.size()){
        auto& p=*node.ports[idx-1];
        msg.fields.push_back({iface(1,idx),Value(Integer,idx)});
        msg.fields.push_back({iface(7,idx),Value(Integer,p.up?1:2)});
        msg.fields.push_back({iface(8,idx),Value(Integer,node.carrier(p)?1:2)});
        msg.fields.push_back({ext(1,idx),Value(p.name)});
    }
    ++sent;
    emitPacket(src,161,options.target,162,msg.encode());
}
void Service::onNotification(const UdpSock::Dgram& d){
    if(!node.powered||!options.receiver)return;
    auto msg=Message::read(d.data.data(),d.data.size());
    if(!msg||msg->type!=Trap||msg->community!=options.community||msg->fields.size()<2)return;
    auto& head=msg->fields[0];auto& code=msg->fields[1];
    if(head.name!=system(3)||head.value.tag!=TimeTicks||code.name!=notification||code.value.tag!=Object)return;
    int what=0;for(int k:{1,3,4})if(code.value.path==trapCode(k))what=k;
    if(!what)return;
    Notice evt{clock.now(),d.srcIp,what,0,{}};
    if(msg->fields.size()>=5){
        auto& pos=msg->fields[2];
        if(pos.value.number>65535||pos.name!=iface(1,int(pos.value.number)))return;
        evt.index=int(pos.value.number);
        if(msg->fields.size()>=6&&msg->fields[5].name==ext(1,evt.index))evt.name=msg->fields[5].value.bytes.substr(0,64);
    }
    notices.push_front(evt);
    if(notices.size()>64)notices.pop_back();
}
