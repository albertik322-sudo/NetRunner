// Router's IPv4 VRF and MPLS forwarding plane. A routing-table lookup
// never falls back to the default table. An explicit label route is the
// only place where a customer prefix points at a transport next hop.
struct PathChoice {
    int out=-1;
    Ipv4 via;
    int length=-1;
    mpls::Route* rule=nullptr;
};
std::string vrfName(const std::string& table)const{return table.empty()?"global":table;}
bool changeDomain(int i,const std::string& table){
    if(i<0||i>=int(ifaces.size())||!labels.known(table))return false;
    auto& in=ifaces[i];
    if(in.vrf==table)return true;
    if(!table.empty()&&(wan.count(i)||in.leaseDistance!=254||in.gre||in.mpls||in.ldp||in.helper.v||natInside.count(i)||natOutside.count(i)))return false;
    for(const auto& [key,v]:standby)if(key.first==i&&!table.empty())return false;
    for(auto& f:ifaces)if(&f!=&in&&f.vrf==table&&f.ip.v&&in.ip.v&&
        !((in.ip.v^f.ip.v)&maskBits(std::min(in.prefixLen,f.prefixLen))))return false;
    in.vrf=table;in.arp.clear();in.arpPending.clear();
    waiters.erase(std::remove_if(waiters.begin(),waiters.end(),[i](auto& w){return w.ifIndex==i;}),waiters.end());
    restartRouting();return true;
}
bool removeDomain(const std::string& table){
    if(vpnPolicies.count(table))return false;
    for(auto& f:ifaces)if(f.vrf==table)return false;
    for(auto& [key,entry]:labels.routes)if(entry.vrf==table)return false;
    for(auto& [key,entry]:labels.labels)if(entry.vrf==table)return false;
    return labels.instances.erase(table)>0;
}
bool setLabels(int index,bool active,bool distribute){
    if(index<0||index>=int(ifaces.size())||(distribute&&!active))return false;
    auto& f=ifaces[index];
    if((!f.vrf.empty()||f.loopback||f.gre)&&active)return false;
    f.mpls=active;f.ldp=distribute;
    if(!active)waiters.erase(std::remove_if(waiters.begin(),waiters.end(),[index](auto& w){
        return w.ifIndex==index&&w.etherType==mpls::etherType;
    }),waiters.end());
    if(ldpChanged)ldpChanged();
    return true;
}
static void changeTtl(Bytes& bytes,uint8_t ttl){
    bytes[8]=ttl;wr16(bytes.data()+10,0);wr16(bytes.data()+10,ipChecksum(bytes.data(),20));
}
PathChoice tableLookup(const std::string& table,Ipv4 dst,const Route* globalRoute=nullptr){
    PathChoice choice;
    if(!labels.known(table))return choice;
    if(!table.empty()){
        int i=direct(dst,table);
        if(i>=0)choice={i,dst,ifaces[i].prefixLen,nullptr};
    }
    auto consider=[&](mpls::Route& route,bool dynamic){
        if(route.vrf!=table||!route.prefix.contains(dst)||route.prefix.length<=choice.length)return;
        if(globalRoute){
            if(route.prefix.length<globalRoute->prefixLen()||(globalRoute->connected&&route.prefix.length==globalRoute->prefixLen()))return;
            if(dynamic&&(globalRoute->nextHop!=route.next||globalRoute->prefixLen()!=route.prefix.length))return;
        }else if(dynamic)return;
        int port=direct(route.next,route.labels.empty()?table:"");
        if(port<0||ifaces[port].ip==route.next||(!route.labels.empty()&&!ifaces[port].mpls))return;
        choice={port,route.next,route.prefix.length,&route};
    };
    for(auto& [key,rule]:labels.routes)consider(rule,false);
    if(table.empty())for(auto& [key,rule]:labels.learned)consider(rule,true);
    else for(auto& [key,rule]:labels.vpnRoutes)if(key.first==table)consider(rule,false);
    return choice;
}
bool providerFilter(int input,int output,const Ipv4Hdr& h,const Bytes& payload){
    if(!aclCheckVec(output,false,payload))return false;
    if(!firewall.enabled||input<0)return true;
    auto now=eng?eng->now():0;
    firewall.expire(now);
    auto verdict=firewall.decide(fw::Flow::parse(securityZone(input),securityZone(output),
             h.src.str(),h.dst.str(),h.proto,payload.data()+20,h.totalLen-20),now);
    firewall.commit(verdict,now);
    if(!verdict.allow)decision=firewall.explain(verdict);
    return verdict.allow;
}
ip4::Reassembly labelFragments;
unsigned labelMtu(int out,size_t count)const{
    // The simulator's Ethernet payload budget includes every 4-byte shim.
    return ipMtu(out)-unsigned(4*count);
}
size_t labelWire(int out,Ipv4 next,const std::vector<mpls::Label>& stack,Bytes packet){
    if(stack.empty()){ipOut(out,next,packet);return 1;}
    if(!ifaces[out].mpls||stack.size()>mpls::maxStack)return 0;
    auto transmit=[&](Bytes piece){
        mpls::Packet frame{stack,std::move(piece)};
        auto wire=frame.wire();
        if(wire.empty()||wire.size()>ipMtu(out))return false;
        ipOut(out,next,wire,mpls::etherType);
        return true;
    };
    const auto mtu=labelMtu(out,stack.size());
    if(packet.size()<=mtu)return transmit(std::move(packet))?1:0;
    // RFC 3032 §3.4: each IPv4 fragment travels with the outgoing stack.
    auto pieces=ip4::split(packet,mtu);
    for(auto& piece:pieces)if(!transmit(std::move(piece)))return 0;
    fragmentsSent+=pieces.size();return pieces.size();
}
bool labelOutput(int in,const PathChoice& path,const Ipv4Hdr& h,Bytes packet,uint8_t ttl){
    if(path.out<0||packet.size()<20||!ttl)return false;
    changeTtl(packet,ttl);
    if(!providerFilter(in,path.out,h,packet))return false;
    if(path.rule&&!path.rule->labels.empty()){
        std::vector<mpls::Label> stack;
        for(auto n:path.rule->labels)stack.push_back({n,uint8_t(h.tos>>5),ttl});
        auto sent=labelWire(path.out,path.via,stack,std::move(packet));
        if(!sent){decision="MPLS · проверьте MTU и метки выходного порта.";return false;}
        path.rule->hits+=sent;
        decision="MPLS · Push "+mpls::list(path.rule->labels)+" · "+ports[path.out]->name+" → "+path.via.str()+".";
        if(sent>1)decision+=" Фрагментов "+std::to_string(sent)+".";
        if(!path.rule->vrf.empty())decision="VRF "+path.rule->vrf+" · "+decision;
    }else{
        if(path.rule)++path.rule->hits;
        decision="VRF "+vrfName(ifaces[path.out].vrf)+" · "+ports[path.out]->name+" → "+path.via.str()+".";
        ipOut(path.out,path.via,packet);
    }
    return true;
}
bool imposeLabel(int in,const std::string& table,const Ipv4Hdr& h,const uint8_t* p,const Route* selected){
    auto path=tableLookup(table,h.dst,selected);
    if(!path.rule||path.rule->labels.empty())return false;
    const auto mtu=labelMtu(path.out,path.rule->labels.size());
    if(h.totalLen>mtu&&(h.flagsFrag&ip4::df)){
        ++mtuErrors;
        if(table.empty())icmpSend(ICMP_DEST_UNREACH,4,h.src,p,uint16_t(mtu));
        decision="С метками MPLS пакет превышает MTU. Доступно "+std::to_string(mtu)+" байт.";
    }else labelOutput(in,path,h,Bytes(p,p+h.totalLen),uint8_t(h.ttl-1));
    return true;
}
void isolatedReply(const std::string& table,Ipv4 src,Ipv4 dst,Bytes pl){
    if(pl.size()<8||pl.size()>65515||!mpls::hostIp(dst))return;
    auto path=tableLookup(table,dst);
    if(path.out<0)return;
    if(!src.v)src=ifaces[path.out].ip;
    wr16(pl.data()+2,0);wr16(pl.data()+2,ipChecksum(pl.data(),pl.size()));
    Bytes pkt(20+pl.size());Ipv4Hdr h;
    h.ttl=255;h.flagsFrag=0;h.totalLen=uint16_t(pkt.size());h.src=src;h.dst=dst;h.id=ipIdCounterLocal++;h.proto=PROTO_ICMP;
    h.write(pkt.data());std::copy(pl.begin(),pl.end(),pkt.begin()+20);
    labelOutput(-1,path,h,std::move(pkt),255);
}
void isolatedIp(int in,const std::string& table,const Ipv4Hdr& h,const uint8_t* p){
    if(table.empty()||!labels.known(table)||!mpls::hostIp(h.src)||!mpls::hostIp(h.dst))return;
    // Keep local management and routing sockets in the global table.
    for(const auto& f:ifaces)if(f.vrf==table&&f.ip.v){
        if(isDirectedBroadcast(h.dst,f.ip,f.prefixLen))return;
        if(f.ip==h.dst){
            decision="Пакет к локальному адресу VRF "+table+".";
            if(h.proto==PROTO_ICMP&&h.totalLen>=28&&p[20]==ICMP_ECHO&&!ipChecksum(p+20,h.totalLen-20)){
                Bytes reply(p+20,p+h.totalLen);reply[0]=ICMP_ECHOREPLY;
                isolatedReply(table,h.dst,h.src,std::move(reply));
            }
            return;
        }
    }
    auto error=[&](uint8_t type,uint8_t code,uint16_t mtu=0){
        if(!ip4::mayReplyWithError(p))return;
        Bytes msg(8+std::min<int>(h.totalLen,28));
        msg[0]=type;msg[1]=code;wr16(msg.data()+6,mtu);
        std::copy_n(p,msg.size()-8,msg.begin()+8);
        Ipv4 from=in>=0&&ifaces[in].vrf==table?ifaces[in].ip:Ipv4{};
        if(!from.v)for(auto& f:ifaces)if(f.vrf==table&&f.ip.v){from=f.ip;break;}
        if(from.v)isolatedReply(table,from,h.src,std::move(msg));
    };
    if(!ipRouting){decision="Маршрутизация выключена.";return;}
    if(h.ttl<=1){error(ICMP_TIME_EXCEEDED,0);decision="VRF "+table+" · исчерпан TTL.";return;}
    auto path=tableLookup(table,h.dst);
    if(path.out<0){
        error(ICMP_DEST_UNREACH,ICMP_UNREACH_NET);decision="Нет маршрута в VRF "+table+". Другие таблицы изолированы.";return;
    }
    const auto mtu=labelMtu(path.out,path.rule?path.rule->labels.size():0);
    if(h.totalLen>mtu&&(h.flagsFrag&ip4::df)){++mtuErrors;error(ICMP_DEST_UNREACH,4,uint16_t(mtu));decision="Превышен MTU на выходе VRF "+table+".";return;}
    labelOutput(in,path,h,Bytes(p,p+h.totalLen),uint8_t(h.ttl-1));
}
void labelInput(int in,const uint8_t* p,size_t len){
    if(!ipRouting||in<0||!ifaces[in].mpls||!ifaces[in].vrf.empty()||!online(in)){
        decision="MPLS не включён на этом порту.";return;
    }
    auto frame=mpls::Packet::parse(p,len);
    if(!frame){decision="Неверный стек меток MPLS.";return;}
    auto& stack=frame->labels;auto& payload=frame->payload;
    auto top=stack.front();
    auto ip=Ipv4Hdr::parse(payload.data(),payload.size());
    if(!ip||ip->totalLen>payload.size()||!ip4::valid(*ip)){
        decision="MPLS · повреждён заголовок IPv4.";return;
    }
    payload.resize(ip->totalLen); // Ethernet padding is outside IP.
    mpls::Binding special;special.action=mpls::Binding::Deliver;
    auto binding=top.value==0?&special:labels.labels.count(top.value)?&labels.labels.at(top.value):
        labels.dynamic.count(top.value)?&labels.dynamic.at(top.value):
        labels.vpnBindings.count(top.value)?&labels.vpnBindings.at(top.value):nullptr;
    if(!binding){decision="В LFIB нет входной метки "+std::to_string(top.value)+".";return;}
    bool deliver=binding->action==mpls::Binding::Deliver;
    if(deliver&&stack.size()!=1){decision="Под сервисной меткой остались другие метки.";return;}
    bool local=deliver&&std::any_of(ifaces.begin(),ifaces.end(),[&](const auto& f){
        return f.vrf==binding->vrf&&f.ip==ip->dst&&f.ip.v;
    });
    if(ip4::fragmented(*ip)&&(local||firewall.enabled||!aclBind.empty())){
        // Identical IPs and IP IDs are valid in different customer VPNs.
        // Include the entire label context before transport-layer inspection.
        if(!eng)return;
        mpls::Stack context;
        for(auto& e:stack)context.push_back(e.value);
        auto result=labelFragments.input(*eng,this,in,*ip,payload.data(),{},context);
        if(result.status!=ip4::Reassembly::Result::Delivered){decision=result.explanation();return;}
        payload=std::move(result.packet);ip=Ipv4Hdr::parse(payload.data(),payload.size());if(!ip)return;
    }
    auto action="MPLS · "+std::to_string(top.value)+" ";
    if(deliver){
        ++binding->hits;
        if(top.ttl<=1&&!local){
            if(ip4::mayReplyWithError(payload.data())){
                auto body=mpls::errorMessage(*frame,ICMP_TIME_EXCEEDED,0);
                if(binding->vrf.empty())ipSendLocal(ip->src,PROTO_ICMP,body);
                else isolatedReply(binding->vrf,ifaces[in].ip,ip->src,std::move(body));
            }
            decision=action+"· исчерпан TTL сервисной метки.";return;
        }
        changeTtl(payload,top.ttl);ip->ttl=top.ttl;
        if(binding->vrf.empty())onIpv4(in,payload.data(),payload.size());
        else if(aclCheck(in,true,*ip,payload.data()))isolatedIp(in,binding->vrf,*ip,payload.data());
        decision=action+"→ "+vrfName(binding->vrf)+". "+decision;return;
    }
    int out=direct(binding->next);
    if(out<0||binding->next==ifaces[out].ip){decision=action+"· недоступен следующий узел.";return;}
    if(!aclCheck(in,true,*ip,payload.data()))return;
    const bool swap=binding->action==mpls::Binding::Swap;
    const auto mtu=labelMtu(out,stack.size()-(swap?0:1));
    const bool expired=top.ttl<=1,tooBig=ip->totalLen>mtu&&(ip->flagsFrag&ip4::df);
    uint8_t ttl=uint8_t(top.ttl-1);
    if(expired||tooBig){
        if(!ip4::mayReplyWithError(payload.data())){decision=action+"· нельзя отправить ошибку на ошибку ICMP.";return;}
        if(!expired)++mtuErrors;
        auto body=mpls::errorMessage(*frame,expired?ICMP_TIME_EXCEEDED:ICMP_DEST_UNREACH,
                                     expired?0:4,expired?0:uint16_t(mtu));
        // A core LSR need not know customer routes. Follow the same LSP to
        // the egress; there the service label supplies the return VRF.
        Ipv4Hdr h;h.src=ifaces[in].ip;h.dst=ip->src;h.proto=PROTO_ICMP;h.flagsFrag=0;
        h.id=ipIdCounterLocal++;h.ttl=ttl=255;h.totalLen=uint16_t(20+body.size());
        payload.resize(h.totalLen);h.write(payload.data());
        std::copy(body.begin(),body.end(),payload.begin()+20);ip=h;
        for(auto& label:stack)label.ttl=ttl;
        action+=expired?"· ICMP 11/0, исчерпан TTL · ":"· ICMP 3/4, MTU "+std::to_string(mtu)+" · ";
    }
    if(!providerFilter(in,out,*ip,payload))return;
    if(swap){
        stack.front()={binding->output,top.tc,ttl};
        action+="→ "+std::to_string(binding->output);
    }else{
        stack.erase(stack.begin());
        if(!stack.empty())stack.front().ttl=ttl;
        else changeTtl(payload,ttl);
        action+="→ Pop";
    }
    auto sent=labelWire(out,binding->next,stack,std::move(payload));
    if(!sent){decision="Проверьте MPLS и MTU выходного интерфейса.";return;}
    ++binding->hits;decision=action+" · TTL "+std::to_string(ttl)+" · "+ports[out]->name+".";
    if(sent>1)decision+=" Фрагментов "+std::to_string(sent)+".";
}
std::string showVrf(const std::string& name={})const{
    std::string s;
    for(auto& table:labels.instances){
        if(!name.empty()&&name!=table)continue;
        s+="VRF "+table+"\n";
        if(auto it=vpnPolicies.find(table);it!=vpnPolicies.end()){
            auto& policy=it->second;
            s+="  RD "+policy.rd.str()+"   RT import "+bgp::targetList(policy.imports)+"   RT export "+bgp::targetList(policy.exports)+"\n";
        }
        for(size_t i=0;i<ifaces.size();++i)if(ifaces[i].vrf==table){
            auto& in=ifaces[i];s+="  "+ports[i]->name+"   "+(in.ip.v?in.ip.str()+"/"+std::to_string(in.prefixLen):"—")+(online(int(i))?"  up\n":"  down\n");
        }
        for(const auto& [k,r]:labels.vpnRoutes)if(r.vrf==table)
            s+="  B "+r.prefix.str()+" via "+r.next.str()+" labels "+mpls::list(r.labels)+" (VPNv4)\n";
        for(const auto& [k,r]:labels.routes)if(r.vrf==table)
            s+="  "+r.prefix.str()+" via "+r.next.str()+(r.labels.empty()?"":" labels "+mpls::list(r.labels))+"\n";
    }
    return s.empty()?"Отдельных таблиц нет.\n":s;
}
std::string forwardingLabels()const{
    std::string s="Local   Action    Next hop / VRF   Packets\n";
    for(auto source:{&labels.labels,&labels.dynamic,&labels.vpnBindings})for(auto& [key,b]:*source){
        auto op=b.action==mpls::Binding::Swap?"Swap "+std::to_string(b.output):
            b.action==mpls::Binding::Pop?std::string("Pop"):std::string("Deliver");
        s+=std::to_string(key)+"   "+op+"   "+(b.next.v?b.next.str():vrfName(b.vrf))+"   "+std::to_string(b.hits)+"\n";
    }
    for(auto source:{&labels.routes,&labels.vpnRoutes})for(auto& [key,v]:*source)if(!v.labels.empty())
        s+=vrfName(v.vrf)+"  "+v.prefix.str()+"  Push "+mpls::list(v.labels)+"  "+v.next.str()+"   "+std::to_string(v.hits)+"\n";
    return s;
}
