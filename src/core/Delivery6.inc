// Forwarding and ICMPv6 (RFC 8200, 4443). No off-machine sockets.
std::string Stack::status(int i)const{
    if(!enabled(i))return "IPv6 выключен.";
    auto& p=ports.at(i);
    if(loopback(i))return online(i)?"Loopback /128. Для этого адреса кабель не нужен.":"Включите питание и интерфейс Loopback.";
    if(!online(i))return "Нет связи. Проверьте кабель и состояние порта.";
    if(!p.note.empty())return p.note;
    auto& c=p.client;
    if(c.operation)return std::string("DHCPv6 · ")+dhcpName(c.operation);
    for(auto& a:p.addresses)if(a.state==Duplicate)return "Обнаружен конфликт адреса "+a.ip.str()+".";
    for(auto& a:p.addresses)if(a.state==Tentative)return "DAD · проверка адреса "+a.ip.str()+".";
    if(!p.cfg.pdFrom.empty()){
        if(activeLan(p,now()))return "Объявляем "+p.lan.str()+(p.routed?" через SLAAC.":". У внешнего порта пока нет шлюза.");
        for(auto& [_,q]:ports)if(q.cfg.pdName==p.cfg.pdFrom&&q.client.pd.live(now()))
            return "Для этой подсети не хватает места в блоке "+q.client.pd.str()+". Уменьшите номер подсети.";
        return "Ждём блок «"+p.cfg.pdFrom+"» на внешнем порту.";
    }
    if(c.pd.live(now()))return "DHCPv6-PD · получен "+c.pd.str()+".";
    if(p.cfg.mode==Local)return "Доступна связь только в пределах канала.";
    if(p.cfg.mode==Automatic&&p.routers.empty()&&p.onlink.empty())return "Ожидается объявление маршрутизатора RA.";
    if(!forwarding&&p.cfg.gateway.empty()&&p.routers.empty()&&p.cfg.mode==Managed)
        return "Шлюз ещё не известен. Проверьте объявления RA на маршрутизаторе.";
    if(p.cfg.advertise&&forwarding)return "Отправляются объявления RA.";
    return "IPv6 настроен.";
}
bool Stack::permit(int i,bool inbound,const Header& h,const uint8_t* p,size_t size,std::string& reason){
    auto binding=access.bindings.find({i,inbound});
    if(binding==access.bindings.end())return true;
    auto& name=binding->second;
    auto& list=access.lists.at(name);
    auto decision=list.count(Flow6::read(h,p,size));
    if(decision.reason==Decision6::Empty)return true;
    std::string message="ACL IPv6 "+name+" · "+node.ports[i]->name+(inbound?" in · ":" out · ");
    message+=decision.reason==Decision6::Discovery?"разрешено обнаружение соседей.":
             decision.reason==Decision6::Deny?"неявный запрет.":
             "строка "+std::to_string(decision.sequence)+(decision.permit?" разрешает.":" запрещает.");
    if(decision.reason==Decision6::Rule){
        auto& e=list.entries.at(decision.sequence);
        if(e.log&&log&&(!e.logged||now()>=e.logged+SEC)){
            log(message+" "+h.src.str()+" → "+h.dst.str()+", "+Rule6::protoName(h.next));
            e.logged=std::max<Ns>(1,now());
        }
    }
    if(!reason.empty())reason+=" ";
    reason+=message;
    return decision.permit;
}
void Stack::receive(int i,const uint8_t* b,size_t n,Mac src,bool internal){
    if(!enabled(i)||!online(i))return;
    if(!ports.at(i).online)linksChanged();
    auto& f=ports.at(i);
    auto parsed=Header::parse(b,n);
    if(!parsed||parsed->src.multicast()||parsed->dst.empty()||parsed->dst.loop()||parsed->src.loop()){++discards;return;}
    auto& h=*parsed;auto p=b+40;n=h.length;
    if(!internal&&f.cfg.pdGuard&&!prefixAllowed(i,h.src,src))return;
    bool multicast=h.dst.multicast();
    if(multicast&&!f.joined(h.dst,forwarding)&&!(ospf&&ospf->joined(i,h.dst)))return;
    bool local=multicast||f.owns(h.dst)||(!h.dst.local()&&owns(h.dst));
    auto router=dynamic_cast<Router*>(&node);
    bool guard=router&&router->firewall.enabled;
    bool filter=router&&!internal&&access.bindings.count({i,true});
    if(router&&!internal&&!local&&!filter&&!access.bindings.empty()){
        auto route=lookup(h.dst);
        filter=route&&access.bindings.count({route->port,false});
    }
    FragmentQueue::Parts parts;
    Bytes rebuilt;
    auto policy=local?Chain::Destination:(guard||filter)?Chain::Inspect:Chain::Transit;
    auto chain=Chain::walk(b,40+n,policy);
    auto invalid=[&](){
        if(chain.ok())return false;
        ++discards;
        if(chain.problem>=0)error(i,h,b,4,chain.problem,chain.pointer);
        node.decision="IPv6 · пакет отброшен при разборе заголовка. Смещение "+std::to_string(chain.pointer)+" байт.";
        return true;
    };
    if(invalid())return;
    if(chain.count)++extensionPackets;
    if(chain.fragment&&(local||guard||filter)){
        auto status=fragments.accept(i,Bytes(b,b+40+n),now(),rebuilt,local?nullptr:&parts);
        if(status==FragmentQueue::Pending){
            arm(FragmentQueue::timeout);node.decision="IPv6 · ждём остальные части пакета.";return;
        }
        if(status!=FragmentQueue::Complete){
            ++discards;
            if(local){
                if(status==FragmentQueue::BadLength)error(i,h,b,4,0,4);
                else if(status==FragmentQueue::BadOffset)error(i,h,b,4,0,chain.fragment+2);
                else if(status==FragmentQueue::ShortFirst)error(i,h,b,4,3);
            }
            node.decision="IPv6 · фрагменты не прошли проверку.";return;
        }
        b=rebuilt.data();h=*Header::parse(b,rebuilt.size());p=b+40;n=h.length;
        ++reassembled;
        chain=Chain::walk(b,40+n,policy);
        if(invalid())return;
    }
    const auto raw=h;
    const auto wireSize=n+40;
    p=b+chain.at;n=wireSize-chain.at;
    h.next=chain.next;h.length=uint16_t(n);
    if(h.src.empty()&&(h.next!=ICMP||n<8||(p[0]!=135&&p[0]!=133)))return;
    std::string reason;
    if(filter&&!permit(i,true,h,p,n,reason)){
        ++discards;node.decision=reason;error(i,raw,b,1,1);return;
    }
    if(local){
        if(h.next==o6::protocol&&ospf){
            ospf->receive(i,h,p,n);
        }else if(h.next==ICMP){
            if(n<4||h.sum(p,n)){++discards;node.decision="Ошибка контрольной суммы ICMPv6.";return;}
            if(p[0]>=133&&p[0]<=136){discovery(i,h,p,n,src);return;}
            if(n<8||multicast)return;
            if(p[0]==128&&!p[1]){
                Bytes msg(p,p+n);msg[0]=129;
                node.decision="ICMPv6 · эхо-запрос доставлен, отправляем ответ.";
                originate(h.src,msg,h.src.local()?i:-1,64,h.dst,false,h.traffic);
            }else if(!endpoints||!endpoints->control(i,h,p,n))echo(h,p,n);
        }else if(h.next==UDP){
            if(n<8||rd16(p+4)!=n||!rd16(p+6)||h.sum(p,n)){
                ++discards;node.decision="Неверная длина или контрольная сумма UDP.";return;
            }
            int sport=rd16(p),dport=rd16(p+2);
            if(sport==547&&dport==547&&!multicast){
                if(n>8&&p[8]==12&&forwarding&&!f.cfg.relay.empty())relayForward(i,h,p+8,n-8,src,true);
                else relayAnswer(i,h,p+8,n-8);
            }else if(sport==546&&dport==547&&forwarding&&!f.cfg.relay.empty()&&h.dst==servers){
                relayForward(i,h,p+8,n-8,src,false);
            }else if((sport==547&&dport==546)||(sport==546&&dport==547)){
                auto msg=Dhcp::parse(p+8,n-8);if(msg)dhcp(i,h,*msg,dport==547,src);
            }else if(!multicast&&!sockets().input(i,h,p,n))error(i,raw,b,1,4);
        }else if(h.next==TCP&&!multicast){
            sockets().input(i,h,p,n);
        }else if(h.next==NoNext){
            node.decision="IPv6 · No Next Header. Полезной нагрузки для приложения нет.";
        }else if(!multicast){
            ++discards;error(i,raw,b,4,1,chain.field);
            node.decision="IPv6 · неизвестный Next Header, смещение "+std::to_string(chain.field)+" байт.";
        }
        return;
    }
    if(!forwarding||h.src.empty()||h.src.local()||h.dst.local()){
        ++discards;node.decision="Этот пакет IPv6 нельзя переслать за пределы канала.";return;
    }
    if(h.hops<=1){
        ++discards;node.decision="Закончился Hop Limit. Возвращаем ICMPv6 Time Exceeded.";error(i,raw,b,3,0);return;
    }
    auto r=lookup(h.dst);
    if(!r){
        ++discards;node.decision="Нет маршрута IPv6. Возвращаем сообщение о недоступности.";error(i,raw,b,1,0);return;
    }
    auto out=r->port;
    if(out==i&&f.cfg.pdGuard&&r->origin=='P'){
        auto old=f.prefixes.find({r->network,r->bits});
        if(old!=f.prefixes.end()&&old->second.mac==src){
            ++f.guardDrops;++discards;node.decision="DHCPv6-PD · пакет вернулся бы тому же отправителю.";
            error(i,raw,b,1,6);return;
        }
    }
    if(filter&&!permit(out,false,h,p,n,reason)){
        ++discards;node.decision=reason;error(i,raw,b,1,1);return;
    }
    auto mtu=ports.at(out).mtu;
    if(!parts.empty()){
        for(auto& fragment:parts){
            if(fragment[7]<=1||fragment.size()>mtu){
                auto original=Header::parse(fragment.data(),fragment.size());
                ++discards;
                if(fragment[7]<=1)error(i,*original,fragment.data(),3,0);
                else{++tooBig;error(i,*original,fragment.data(),2,0,mtu);}
                node.decision="IPv6 · один из фрагментов нельзя переслать.";
                return;
            }
        }
    }else if(wireSize>mtu){
        ++discards;++tooBig;node.decision="Пакет больше MTU канала. Отправлено Packet Too Big, MTU "+std::to_string(mtu)+".";
        error(i,raw,b,2,0,mtu);return;
    }
    if(guard){
        if((h.next==ICMP&&(n<8||h.sum(p,n)))||(h.next==UDP&&(n<8||!rd16(p+6)||rd16(p+4)!=n||h.sum(p,n)))||
           (h.next==6&&(n<20||h.sum(p,n)))){
            ++discards;node.decision="IPv6 · неверная длина или контрольная сумма транспорта.";return;
        }
        auto& wall=router->firewall;wall.expire(now());
        auto flow=fw::Flow::parse(router->securityZone(i),router->securityZone(out),h.src.str(),h.dst.str(),h.next,p,n);
        if(h.next==ICMP&&n>=56&&p[0]>=1&&p[0]<=4){
            auto inner=Header::parse(p+8,n-8,true);
            if(inner&&inner->src==h.dst){
                auto quoted=Chain::walk(p+8,n-8,Chain::Decode,true);
                size_t used=std::min(n-8,40u+size_t(inner->length));
                if(quoted.ok()&&quoted.next!=Fragment&&quoted.at<=used){
                    auto original=fw::Flow::parse(flow.key.dst.zone,flow.key.src.zone,inner->src.str(),inner->dst.str(),
                                                 quoted.next,p+8+quoted.at,used-quoted.at,true);
                    if(original.valid)flow.related=original.key;
                }
            }
        }
        auto verdict=wall.decide(flow,now());wall.commit(verdict,now());
        if(!reason.empty())reason+=" ";
        reason+=wall.explain(verdict);
        if(!verdict.allow){++discards;node.decision=reason;return;}
    }
    auto next=r->gateway.empty()?h.dst:r->gateway;
    if(!parts.empty()){
        for(auto& wire:parts){
            --wire[7];
            if(output(out,next,wire))++forwarded;else ++discards;
        }
        node.decision=reason+" IPv6 · сохранены границы фрагментов.";
        return;
    }
    Bytes wire(b,b+wireSize);--wire[7];
    if(output(out,next,wire)){
        ++forwarded;
        node.decision=reason+" IPv6 · через "+node.ports[out]->name+" к "+next.str()+". Hop Limit "+std::to_string(wire[7])+".";
    }else{++discards;error(i,raw,b,1,3);}
}
unsigned Stack::pathMtu(int i,Address dst)const{
    auto& port=ports.at(i);
    auto path=port.paths.find(dst);
    return path==port.paths.end()||path->second.expires<=now()?port.mtu:std::min(port.mtu,path->second.mtu);
}
void Stack::rememberMtu(int port,Address dst,unsigned mtu){
    auto& cache=ports.at(port).paths;
    if(cache.size()>=256&&!cache.count(dst))cache.erase(cache.begin());
    cache[dst]={mtu,now()+600*SEC};arm(600*SEC);
}
Address Stack::sourceFor(int output,Address dst)const{
    const auto& iface=ports.at(output);
    if(dst.local()||dst.multicast()||!forwarding)return iface.source(dst);
    // RFC 6724 §§4-5, RFC 7404: a router may originate a routed packet
    // through an unnumbered link using an address from another interface.
    // Prefer a usable address on the egress, then a stable /128.
    Address best;
    int score=-1;
    for(auto& [i,port]:ports)if(port.online){
        for(auto& a:port.addresses)if(a.ready()&&!a.ip.local()&&a.ip.usable()){
            int rank=(a.ip==dst?4096:0)+(a.state==Preferred?2048:0)+
                     (i==output?1024:0)+(loopback(i)?512:0)+common(a.ip,dst);
            if(rank>score){best=a.ip;score=rank;}
        }
    }
    return best;
}
bool Stack::originate(Address dst,Bytes icmp,int port,uint8_t hops,Address src,bool destinationOptions,uint8_t traffic){
    auto r=lookup(dst,port);if(!r)return false;
    if(src.empty())src=sourceFor(r->port,dst);
    if(src.empty())return false;
    if(ping.waiting&&icmp.size()>=8&&icmp[0]==128&&rd16(icmp.data()+4)==0x4e54&&
       dst==ping.destination&&rd16(icmp.data()+6)==ping.seq){
        ping.source=src;ping.egress=r->port;
    }
    Header header{src,dst,ICMP,hops};
    header.traffic=traffic;
    auto wire=header.packet(std::move(icmp));
    if(wire.empty())return false;
    if(destinationOptions){
        if(wire.size()>40+65535-8)return false;
        // Eight octets of Destination Options carrying a single PadN.
        // The ICMPv6 checksum excludes extension headers.
        wire[6]=DestOptions;
        wire.insert(wire.begin()+40,{ICMP,0,1,4,0,0,0,0});
        wr16(wire.data()+4,uint16_t(wire.size()-40));
    }
    if(owns(dst)){
        receive(r->port,wire.data(),wire.size(),node.ports[r->port]->mac,true);
        return true;
    }
    auto next=r->gateway.empty()?dst:r->gateway;
    auto mtu=pathMtu(r->port,dst);
    auto transmit=[&](const Bytes& part){
        if(!output(r->port,next,part))return false;
        if(part.size()>1280){
            auto chain=Chain::walk(part.data(),part.size(),Chain::Decode,true);
            if(chain.next==ICMP&&chain.hasHeader(part.data(),part.size())&&
               (part[chain.at]==128||part[chain.at]==129)){
                if(recentEcho.size()>=128)recentEcho.pop_front();
                auto p=part.data()+chain.at;
                recentEcho.push_back({src,dst,r->gateway,r->port,rd16(part.data()+4),rd32(p),rd32(p+4),
                                     chain.fragment?rd32(part.data()+chain.fragment+4):0,now()+60*SEC});
            }
        }
        return true;
    };
    if(wire.size()<=mtu)return transmit(wire);
    auto parts=FragmentQueue::split(wire,mtu,++fragmentId);
    if(parts.empty())return false;
    ++fragmented;
    for(auto& part:parts)if(!transmit(part))return false;
    return true;
}
void Stack::error(int input,const Header& old,const uint8_t* b,int type,int code,uint32_t info){
    if(!old.src.usable()||(old.dst.multicast()&&type!=2&&!(type==4&&code==2)))return;
    size_t size=40u+old.length;
    auto chain=Chain::walk(b,size,Chain::Decode,true);
    if(chain.ok()&&chain.next==ICMP&&chain.at<size&&(b[chain.at]<128||b[chain.at]==137))return;
    // RFC 4443 §2.4(f) token bucket: ten errors in a burst, ten per
    // simulated second thereafter. Echo replies and ND do not spend tokens.
    errorBudget=std::min(SEC,errorBudget+(now()-errorMark));errorMark=now();
    if(errorBudget<100*MS){++limitedErrors;return;}
    errorBudget-=100*MS;
    if(type==4)++parameterProblems;
    Bytes icmp(8);icmp[0]=uint8_t(type);icmp[1]=uint8_t(code);wr32(icmp.data()+4,info);
    icmp.insert(icmp.end(),b,b+std::min<size_t>(1232,40+old.length));
    auto src=!old.dst.multicast()&&owns(old.dst)?old.dst:Address{};
    originate(old.src,icmp,old.src.local()?input:-1,64,src);
}
bool Stack::run(Address dst,int i,bool trace,int limit,int size,bool destinationOptions,uint8_t traffic){
    if(!dst.usable()||size<0||size>(destinationOptions?65519:65527)||limit<1||limit>255||ping.waiting||i< -1||(i>=0&&!enabled(i)))return false;
    ping={};ping.destinationOptions=destinationOptions;ping.destination=dst;ping.port=i;ping.trace=trace;ping.limit=trace?1:limit;ping.size=size;
    ping.traffic=traffic;
    probe();return true;
}
bool Stack::sendEcho(Address dst,uint16_t id,uint16_t sequence,const Bytes& data,int port,uint8_t hops,bool destinationOptions,uint8_t traffic){
    if(!dst.usable()||data.size()>(destinationOptions?65519u:65527u)||!hops||port< -1||(port>=0&&!enabled(port)))return false;
    Bytes echo(data.size()+8);echo[0]=128;wr16(echo.data()+4,id);wr16(echo.data()+6,sequence);
    std::copy(data.begin(),data.end(),echo.begin()+8);
    return originate(dst,std::move(echo),port,hops,{},destinationOptions,traffic);
}
void Stack::probe(){
    ping.waiting=true;ping.since=now();ping.seq=uint16_t(++serial);
    ping.nd=ping.elapsed=0;ping.source={};ping.egress=-1;
    Bytes data(size_t(ping.size));
    for(size_t i=0;i<data.size();++i)data[i]='a'+i%26;
    if(!sendEcho(ping.destination,0x4e54,ping.seq,data,ping.port,uint8_t(ping.limit),ping.destinationOptions,ping.traffic)){
        std::string reason=ping.destination.local()&&ping.port<0?"Укажите порт для локального адреса":"Нет маршрута или готового адреса IPv6";
        answer(ping.seq,{},reason,false);
    }else if(ping.waiting)arm(3*SEC);
}
void Stack::answer(uint16_t seq,Address src,const std::string& reason,bool success,bool again){
    if(!ping.waiting||seq!=ping.seq)return;
    ping.waiting=false;ping.success=success;ping.elapsed=now()-ping.since;
    std::ostringstream s;
    if(ping.trace)s<<ping.limit<<"    ";
    if(!src.empty()){
        s.setf(std::ios::fixed);s.precision(3);
        s<<src.str()<<"    "<<durationRu(ping.elapsed)<<"   ";
    }
    s<<reason;
    if(success&&ping.nd)s<<"  (из них NDP "<<durationRu(ping.nd)<<")";
    ping.lines.push_back(s.str());
    if(log)log(s.str());
    if(again&&ping.trace&&ping.limit<20){++ping.limit;probe();}
}
void Stack::echo(const Header& h,const uint8_t* p,size_t size){
    if(onEchoReply&&p[0]==129&&!p[1])onEchoReply(h.src,p,size);
    if(!ping.waiting&&p[0]!=2)return;
    if(p[0]==129&&!p[1]&&size==size_t(ping.size)+8&&h.src==ping.destination&&h.dst==ping.source&&
       rd16(p+4)==0x4e54&&rd16(p+6)==ping.seq){
        for(size_t i=8;i<size;++i)if(p[i]!=uint8_t('a'+(i-8)%26))return;
        answer(rd16(p+6),h.src,"Ответ  ·  Hop Limit "+std::to_string(h.hops)+"  ·  "+std::to_string(ping.size)+" байт",true);
        node.decision="ICMPv6 · получен ответ на ping.";
    }else if(p[0]>=1&&p[0]<=4&&size>=56){
        auto old=Header::parse(p+8,size-8,true);
        if(!old||old->src!=h.dst||!owns(old->src))return;
        auto chain=Chain::walk(p+8,size-8,Chain::Decode,true);
        const size_t at=8+chain.at;
        if(!chain.ok()||chain.next!=ICMP||size<at+8||40u+old->length<chain.at+8)return;
        if(p[0]==2){
            unsigned mtu=rd32(p+4);
            if(p[1]||mtu<1280||mtu>=40u+old->length)return;
            while(!recentEcho.empty()&&recentEcho.front().expires<=now())recentEcho.pop_front();
            auto id=chain.fragment?rd32(p+8+chain.fragment+4):0;
            auto hit=std::find_if(recentEcho.begin(),recentEcho.end(),[&](const EchoRecord& seen){
                return seen.src==old->src&&seen.dst==old->dst&&seen.typeSum==rd32(p+at)&&
                       seen.idSeq==rd32(p+at+4)&&seen.length==old->length&&seen.fragment==id;
            });
            if(hit==recentEcho.end())return;
            auto route=lookup(old->dst,hit->port);
            if(!route||route->gateway!=hit->gateway||mtu>=pathMtu(hit->port,hit->dst))return;
            rememberMtu(hit->port,hit->dst,mtu);recentEcho.erase(hit);
            if(p[at]==129){
                node.decision="ICMPv6 · обратный путь допускает "+std::to_string(mtu)+" байт. Следующий ответ учтёт MTU.";
                return;
            }
        }
        if(!ping.waiting||old->dst!=ping.destination||old->src!=ping.source||p[at]!=128||rd16(p+at+4)!=0x4e54||rd16(p+at+6)!=ping.seq)return;
        std::string reason=p[0]==1?(p[1]==1?"Передача запрещена политикой":"Адрес недоступен"):p[0]==2?"Превышен MTU":p[0]==3?
            (p[1]?"Не получены все фрагменты":"Лимит переходов"):"Ошибка заголовка";
        if(p[0]==2){
            auto mtu=rd32(p+4);
            reason="Packet Too Big  ·  MTU "+std::to_string(mtu)+" байт. Повторите ping с учётом MTU пути.";
        }
        answer(ping.seq,h.src,reason,false,p[0]==3&&!p[1]);
    }
}
