// Switch ingress inspection. VLAN/trunk membership has already been checked.
// A dynamic binding is learned from a solicited, trusted DHCPACK on this VLAN.
struct LeaseBinding {
    Mac mac;
    Ipv4 ip;
    uint16_t vlan=0;
    Port* port=nullptr;
    Ns expires=0; // 0 = configured static entry
};
struct PendingLease {
    Port* port;uint32_t xid;Ns expires;
    uint8_t phase=0;
    uint32_t requested=0,server=0;
    std::vector<uint8_t> stamp;
};
struct GuardEvent {
    Ns when=0;
    std::string feature,port,detail;
    uint16_t vlan=0;
    uint64_t count=0;
};
struct GuardCount {uint64_t dhcp=0,dai=0,source=0,guard=0;};
bool snooping=false,addCircuit=false;
uint64_t circuitAdds=0,circuitReturns=0,circuitSkipped=0;
std::set<uint16_t> snoopVlans,inspectVlans;
std::map<uint64_t,LeaseBinding> bindings;
std::map<uint64_t,PendingLease> requests;
std::map<Port*,GuardCount> blocked;
std::deque<GuardEvent> guardLog;
bool snoops(uint16_t vlan)const{return snooping&&snoopVlans.count(vlan);}
void guardNote(std::string name,Port& p,uint16_t vlan,const std::string& detail){
    auto now=eng?eng->now():0;
    decision=name+" · "+p.name+". "+detail;
    if(!guardLog.empty()){
        auto& last=guardLog.back();
        if(last.port==p.name&&last.feature==name&&last.vlan==vlan&&last.detail==detail&&last.when+SEC>=now){
            last.when=now;++last.count;return;
        }
    }
    if(guardLog.size()>=64)guardLog.pop_front();
    guardLog.push_back({now,std::move(name),p.name,detail,vlan,1});
}
void expireBindings(bool restart=false,Port* reset=nullptr){
    auto now=eng?eng->now():0;
    if(restart){guardLog.clear();blocked.clear();circuitAdds=circuitReturns=circuitSkipped=0;}
    auto expired=[&](Port* p,Ns deadline,uint16_t vlan){
        return restart||deadline<=now||p==reset||!carrier(*p)||!snoops(vlan);
    };
    for(auto it=bindings.begin();it!=bindings.end();){
        auto& b=it->second;
        if(b.expires&&expired(b.port,b.expires,b.vlan))it=bindings.erase(it);else ++it;
    }
    for(auto it=requests.begin();it!=requests.end();){
        auto& req=it->second;
        if(expired(req.port,req.expires,uint16_t(it->first>>48)))it=requests.erase(it);else ++it;
    }
}
bool setBinding(Port* port,Mac mac,Ipv4 ip,uint16_t vlan,bool remove=false){
    if(!port||mac.isZero()||mac.isMulticast()||!ip.v||ip.v>=0xe0000000||!vlan||vlan>4094)return false;
    auto key=macKey(vlan,mac);
    if(remove){
        auto it=bindings.find(key);
        if(it==bindings.end()||it->second.expires||it->second.ip!=ip||it->second.port!=port)return false;
        bindings.erase(it);return true;
    }
    if(!bindings.count(key)&&bindings.size()>=4096)return false;
    for(auto& [other,b]:bindings)if(b.vlan==vlan&&b.ip==ip&&other!=key)return false;
    bindings[key]={mac,ip,vlan,port,0};return true;
}
bool bound(Port& p,uint16_t vlan,Mac mac,Ipv4 ip)const{
    auto it=bindings.find(macKey(vlan,mac));
    if(it==bindings.end())return false;
    auto& b=it->second;
    return b.port==&p&&b.ip==ip&&(!b.expires||(snoops(vlan)&&eng&&b.expires>eng->now()));
}
// Cisco's default binary Circuit ID (vlan, module, port) and Remote ID
// (bridge MAC). A standalone simulated chassis has one module, numbered 0.
using AgentBytes=std::vector<uint8_t>;
AgentBytes circuit(Port& p,uint16_t vlan)const{
    auto modulePort=portId(&p);
    AgentBytes value{1,6,0,4,uint8_t(vlan>>8),uint8_t(vlan),uint8_t(modulePort>>8),uint8_t(modulePort),2,8,0,6};
    auto& remote=ports.front()->mac.b;
    value.insert(value.end(),remote.begin(),remote.end());
    return value;
}
struct RelayAction {
    Frame edited;
    Port* target=nullptr;
    bool upstream=false;
};
// Edit the DHCP option itself without regenerating BOOTP fields, changing
// TTL, mutating an already captured frame or losing the original VLAN tag.
static bool editAgent(const Frame& input,size_t header,const Ipv4Hdr& ip,const AgentBytes* add,RelayAction& action){
    if(input.size()<header+28||ip.totalLen<28||ip.totalLen>input.size()-header)return false;
    auto start=input.data()+header+28;
    if(rd16(start-4)<8||rd16(start-4)>ip.totalLen-20)return false;
    auto length=size_t(rd16(start-4))-8;
    size_t off=DhcpPkt::FIXED_LEN+4,first=0,last=0;
    while(off<length){
        if(start[off]==255)break;
        if(!start[off]){++off;continue;}
        if(off+2>length||off+2u+start[off+1]>length)return false;
        size_t after=off+2u+start[off+1];
        if(start[off]==82){first=off;last=after;}
        off=after;
    }
    if(off>=length||bool(add)==bool(first)||(add&&add->size()>255))return false;
    size_t newBytes=off+1+(add?2+add->size():0)-(last-first);
    // RFC 3046 section 2.1: leave the request unmodified at the MTU.
    if(newBytes>1472)return false;
    auto& out=action.edited.bytes;
    out.assign(input.data(),start+(add?off:first));
    if(add){
        out.push_back(82);out.push_back(uint8_t(add->size()));
        out.insert(out.end(),add->begin(),add->end());
    }else out.insert(out.end(),start+last,start+off);
    out.push_back(255);
    if(newBytes<300)out.resize(header+28+300,0);
    uint8_t* v4=out.data()+header;
    wr16(v4+2,uint16_t(out.size()-header));
    wr16(v4+10,0);wr16(v4+10,ipChecksum(v4,20));
    auto udp=v4+20;
    auto size=uint16_t(out.size()-header-20);
    wr16(udp+4,size);wr16(udp+6,0);
    wr16(udp+6,udpChecksumTx(ip.src,ip.dst,udp,size));
    action.upstream=add!=nullptr;
    return true;
}
bool inspectDhcp(Port& p,uint16_t vlan,const EthHdr& eth,const DhcpPkt& dhcp,bool reply,
                 const Frame& input,size_t header,const Ipv4Hdr& ip,RelayAction& result){
    auto& cfg=portCfg[&p];
    auto drop=[&](std::string reason){
        ++blocked[&p].dhcp;guardNote("DHCP Snooping",p,vlan,reason);return false;
    };
    if(reply&&!cfg.dhcpTrusted)return drop("Ответ DHCP с недоверенного порта отклонён.");
    if((reply&&dhcp.op!=2)||(!reply&&dhcp.op!=1)||dhcp.htype!=1||dhcp.hlen!=6||
       dhcp.chaddr.isMulticast()||dhcp.chaddr.isZero())return drop("Поля DHCP не соответствуют типу сообщения.");
    auto mac=dhcp.chaddr;
    auto key=macKey(vlan,mac);auto type=dhcp.msgType();
    if(reply?(type!=DHCP_OFFER&&type!=DHCP_ACK&&type!=DHCP_NAK):
          (type!=DHCP_DISCOVER&&type!=DHCP_REQUEST&&type!=DHCP_DECLINE&&type!=DHCP_RELEASE&&type!=DHCP_INFORM))
        return drop("Тип сообщения DHCP не соответствует направлению.");
    Ns now=eng?eng->now():0;
    auto echo=dhcp.option(82);
    if(!reply){
        if(!cfg.dhcpTrusted&&(mac!=eth.src||dhcp.giaddr.v||echo))
            return drop("Проверьте MAC клиента, адрес ретранслятора и наличие чужой опции 82.");
        if(cfg.dhcpTrusted)return true;
        AgentBytes stamp;
        if(addCircuit&&eth.dst.isBroadcast()&&ip.dst.isLimitedBroadcast()){
            stamp=circuit(p,vlan);
            if(editAgent(input,header,ip,&stamp,result))++circuitAdds;
            else{stamp.clear();++circuitSkipped;}
        }
        if(type==DHCP_RELEASE||type==DHCP_DECLINE){
            auto entry=bindings.find(key);
            if(entry!=bindings.end()&&entry->second.expires){
                if(entry->second.port!=&p)return drop("Аренда выдана через другой порт.");
                auto address=dhcp.ciaddr;
                if(type==DHCP_DECLINE){
                    const auto option=dhcp.opt(50);
                    if(!option||option->size()!=4)return drop("Не указан отклонённый адрес.");
                    address=Ipv4{rd32(option->data())};
                }
                if(address!=entry->second.ip)return drop("Указанный адрес не соответствует аренде.");
                bindings.erase(entry);
            }
            if(auto req=requests.find(key);req!=requests.end()&&req->second.port==&p)requests.erase(req);
        }else if(type==DHCP_REQUEST||!stamp.empty()){
            if(requests.size()>=4096)expireBindings();
            if(requests.size()>=4096&&!requests.count(key))return drop("Нет места для учёта новых запросов DHCP.");
            auto requested=dhcp.ciaddr.v?dhcp.ciaddr.v:dhcp.number(50).value_or(0);
            requests[key]={&p,dhcp.xid,now+30*SEC,type,requested,dhcp.number(54).value_or(0),std::move(stamp)};
        }
        return true;
    }
    auto req=requests.find(key);
    if(req==requests.end()||req->second.xid!=dhcp.xid||req->second.expires<=now||req->second.port==&p){
        if(echo&&addCircuit)return drop("Нет запроса для возврата опции 82 на клиентский порт.");
        return true;
    }
    auto& pending=req->second;
    if(echo&&!pending.stamp.empty()){
        if(*echo!=pending.stamp||*echo!=circuit(*pending.port,vlan))
            return drop("Опция 82 в ответе отличается от запроса. Проверьте коммутатор, VLAN и порт.");
        if(!editAgent(input,header,ip,nullptr,result))return drop("Не удалось снять опцию 82.");
        result.target=pending.port;++circuitReturns;
    }else if(echo&&addCircuit)return drop("Клиентский запрос не содержал опцию 82.");
    if(type==DHCP_OFFER||pending.phase==DHCP_INFORM)return true;
    if(pending.phase!=DHCP_REQUEST)return drop("Подтверждению DHCP не предшествовал Request.");
    if(pending.server&&pending.server!=dhcp.number(54).value_or(0))
        return drop("Ответ поступил от другого DHCP-сервера.");
    auto client=pending.port;
    auto addr=dhcp.yiaddr.v?dhcp.yiaddr:dhcp.ciaddr;
    if(type==DHCP_ACK&&pending.requested&&pending.requested!=addr.v)
        return drop("Подтверждённый адрес отличается от запрошенного.");
    auto previous=bindings.find(key);
    if(previous!=bindings.end()&&!previous->second.expires){requests.erase(req);return true;}
    if(type==DHCP_NAK){bindings.erase(key);requests.erase(req);return true;}
    auto lifetime=dhcp.number(51);
    if(!lifetime||!*lifetime||!addr.v||addr.v>=0xe0000000||!carrier(*client))return true;
    for(auto& [other,b]:bindings)if(other!=key&&b.vlan==vlan&&b.ip==addr&&(!b.expires||b.expires>now))
        return drop("Этот IPv4 уже закреплён за другим MAC в той же VLAN.");
    requests.erase(req);
    if(bindings.size()>=4096)expireBindings();
    if(bindings.size()<4096||bindings.count(key))
        bindings[key]={mac,addr,vlan,client,now+Ns(*lifetime)*SEC};
    return true;
}
// Guard trips change carrier, not the saved administrative setting.
// Recovery events are invalidated on a manual reset, reboot or policy edit.
struct Fault {
    std::string cause;
    uint16_t vlan;
    Ns due=0;
    uint64_t generation=0;
};
struct GuardRate {
    Ns first=0;
    unsigned accepted=0;
    bool admit(Ns now,unsigned maximum){
        if(!maximum)return true;
        if(!accepted||now-first>=SEC){first=now;accepted=0;}
        if(accepted>=maximum)return false;
        ++accepted;return true;
    }
};
std::map<Port*,Fault> faults;
std::map<Port*,GuardRate> dhcpMeter,arpMeter;
std::set<std::string> recover;
int recoveryTime=300;
static const std::set<std::string>& recoveryCauses(){
    static const std::set<std::string> types={"arp-inspection","bpduguard","dhcp-rate-limit","psecure-violation"};
    return types;
}
unsigned retryIn(const Fault& f)const{
    Ns now=eng?eng->now():0;
    return f.due>now?unsigned((f.due-now+SEC-1)/SEC):0;
}
uint64_t recoveryGeneration=0;
std::function<void(Port*)> guardChanged;
enum Validation { CheckSender=1,CheckReceiver=2,CheckAddresses=4 };
int arpChecks=CheckSender;
static unsigned arpLimit(const PortCfg& c){return c.daiPps>=0?unsigned(c.daiPps):c.arpTrusted?0:15;}
bool administrative(Port* p)const{return p->up||faults.count(p);}
void resetGuard(Port* p){
    dhcpMeter.erase(p);arpMeter.erase(p);
    faults.erase(p);
}
void guardLink(Port* p){
    if(guardChanged){guardChanged(p);return;}
    linksChanged();
    if(p->link){
        p->link->flush();
        auto other=p->link->end[1-p->linkEnd];
        if(other)other->owner->carrierChange();
    }
}
bool recoverPort(Port* p){
    auto it=faults.find(p);
    if(it==faults.end()||!powered)return false;
    guardNote("Восстановление",*p,it->second.vlan,"Повторное включение после "+it->second.cause+".");
    resetGuard(p);
    p->up=true;guardLink(p);
    return true;
}
void armRecovery(Port* p,Fault& fault){
    fault.generation=++recoveryGeneration;fault.due=0;
    if(!eng||!recover.count(fault.cause))return;
    fault.due=eng->now()+recoveryTime*SEC;
    eng->scheduleFor(this,recoveryTime*SEC,[this,name=p->name,generation=fault.generation](){
        auto candidate=port(name);
        auto it=faults.find(candidate);
        if(candidate&&it!=faults.end()&&it->second.generation==generation)recoverPort(candidate);
    });
}
void recoveryPolicy(std::set<std::string> allowed,int interval){
    bool changed=interval!=recoveryTime;
    auto previous=recover;
    recover=std::move(allowed);recoveryTime=interval;
    for(auto& [p,f]:faults)if(changed||previous.count(f.cause)!=recover.count(f.cause))armRecovery(p,f);
}
void disableGuard(Port* p,uint16_t vlan,const std::string& cause){
    if(!p->up)return;
    auto [saved,added]=faults.emplace(p,Fault{cause,vlan});
    if(!added)return;
    p->up=false;
    armRecovery(p,saved->second);
    if(log)log("%PM-4-ERR_DISABLE: "+cause+" · "+p->name);
    guardLink(p);
}
bool guardLimit(Port& p,uint16_t vlan,bool arp,unsigned rate){
    if(!rate||!eng)return true;
    auto& meter=arp?arpMeter[&p]:dhcpMeter[&p];
    if(meter.admit(eng->now(),rate))return true;
    if(arp)++blocked[&p].dai;else ++blocked[&p].dhcp;
    guardNote(arp?"DAI":"DHCP Snooping",p,vlan,
              "Превышен лимит "+std::to_string(rate)+" пакетов в секунду. Порт приостановлен.");
    disableGuard(&p,vlan,arp?"arp-inspection":"dhcp-rate-limit");
    return false;
}
bool inspectArp(Port& p,uint16_t vlan,const EthHdr& eth,const uint8_t* payload,size_t n){
    auto& cfg=portCfg.at(&p);
    if(!inspectVlans.count(vlan))return true;
    if(!guardLimit(p,vlan,true,arpLimit(cfg)))return false;
    if(cfg.arpTrusted)return true;
    auto drop=[&](std::string note){
        ++blocked[&p].dai;guardNote("DAI",p,vlan,note);return false;
    };
    auto arp=ArpPkt::parse(payload,n);
    if(!arp||(arp->op!=1&&arp->op!=2)||arp->sha.isMulticast()||arp->sha.isZero())
        return drop("Повреждён заголовок ARP.");
    if((arpChecks&CheckSender)&&arp->sha!=eth.src)
        return drop("MAC отправителя в Ethernet и ARP различаются.");
    if((arpChecks&CheckReceiver)&&arp->op==2&&arp->tha!=eth.dst)
        return drop("MAC получателя в Ethernet и ответе ARP различаются.");
    auto invalid=[](Ipv4 a){return !a.v||a.v==0xffffffffu||(a.v>>28)==14;};
    if((arpChecks&CheckAddresses)&&(invalid(arp->spa)||(arp->op==2&&invalid(arp->tpa))))
        return drop("Недопустимый IPv4 в ARP. Строгая проверка IP также отсекает пробы с 0.0.0.0.");
    if(!arp->spa.v&&arp->op==1&&arp->tpa.v&&eth.dst.isBroadcast())return true; // RFC 5227 probe
    if(bound(p,vlan,arp->sha,arp->spa))return true;
    return drop("Нет привязки "+arp->spa.str()+" к "+arp->sha.str()+" на этом порту.");
}
bool inspectIngress(Port& p,uint16_t vlan,const EthHdr& eth,uint16_t proto,const Frame& input,size_t header,RelayAction& result){
    auto payload=input.data()+header;
    auto n=input.size()-header;
    auto& cfg=portCfg[&p];
    if(proto==ETH_ARP)return inspectArp(p,vlan,eth,payload,n);
    if(proto!=ETH_IPV4||(!cfg.sourceGuard&&!snoops(vlan)))return true;
    auto ip=Ipv4Hdr::parse(payload,n);
    if(!ip||ip->totalLen>n||ip->totalLen<20)return false;
    if(ip->proto==PROTO_UDP&&!(ip->flagsFrag&0x1fff)&&ip->totalLen>=28){
        const auto udp=payload+20;uint16_t src=rd16(udp),dst=rd16(udp+2),size=rd16(udp+4);
        bool reply=src==67&&(dst==67||dst==68);
        if(reply||(src==68&&dst==67)){
            if(snoops(vlan)&&!guardLimit(p,vlan,false,cfg.dhcpPps))return false;
            if(size<8||size>ip->totalLen-20||(ip->flagsFrag&0x3fff)||
               (rd16(udp+6)&&udpChecksum(ip->src,ip->dst,udp,size)))return false;
            auto msg=DhcpPkt::parse(udp+8,size-8);
            if(!msg)return false;
            if(src==67&&dst==67&&msg->op==1){
                if(cfg.dhcpTrusted&&msg->giaddr.v)return true;
                ++blocked[&p].dhcp;guardNote("DHCP Snooping",p,vlan,"Неизвестный ретранслятор DHCP.");return false;
            }
            if(src==67&&dst==67&&msg->op==2&&msg->giaddr.v&&cfg.dhcpTrusted)return true;
            if(snoops(vlan))return inspectDhcp(p,vlan,eth,*msg,reply,input,header,*ip,result);
            if(!reply&&msg->op==1)return true; // unbound client requests
        }
    }
    if(cfg.sourceGuard&&!bound(p,vlan,eth.src,ip->src)){
        ++blocked[&p].source;
        guardNote("IP Source Guard",p,vlan,"Адрес "+ip->src.str()+" не закреплён за "+eth.src.str()+" на этом порту.");
        return false;
    }
    return true;
}
