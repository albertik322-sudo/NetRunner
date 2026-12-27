// Forwarding and ICMPv6 (RFC 8200, 4443). No off-machine sockets.
std::string Stack::status(int i)const{
    if(!enabled(i))return "IPv6 выключен.";
    auto& p=ports.at(i);
    if(!online(i))return "Нет связи. Проверьте кабель и состояние порта.";
    if(!p.note.empty())return p.note;
    auto& c=p.client;
    if(c.operation)return std::string("DHCPv6 · ")+dhcpName(c.operation);
    for(auto& a:p.addresses)if(a.state==Duplicate)return "Обнаружен конфликт адреса "+a.ip.str()+".";
    for(auto& a:p.addresses)if(a.state==Tentative)return "DAD · проверка адреса "+a.ip.str()+".";
    if(p.cfg.mode==Local)return "Доступна связь только в пределах канала.";
    if(p.cfg.mode==Automatic&&p.routers.empty()&&p.onlink.empty())return "Ожидается объявление маршрутизатора RA.";
    if(!forwarding&&p.cfg.gateway.empty()&&p.routers.empty()&&p.cfg.mode==Managed)
        return "Шлюз ещё не известен. Проверьте объявления RA на маршрутизаторе.";
    if(p.cfg.advertise&&forwarding)return "Отправляются объявления RA.";
    return "IPv6 настроен.";
}
void Stack::receive(int i,const uint8_t* b,size_t n,Mac src){
    if(!enabled(i)||!online(i))return;
    if(!ports.at(i).online)linksChanged();
    auto& f=ports.at(i);
    auto parsed=Header::parse(b,n);
    if(!parsed||!parsed->hops||parsed->src.multicast()||parsed->dst.empty()||parsed->dst.loop()||parsed->src.loop()){++discards;return;}
    auto& h=*parsed;auto p=b+40;n=h.length;
    bool multicast=h.dst.multicast();
    if(multicast&&!f.joined(h.dst,forwarding))return;
    bool local=multicast||f.owns(h.dst)||(!h.dst.local()&&owns(h.dst));
    if(h.src.empty()&&(h.next!=ICMP||n<8||(p[0]!=135&&p[0]!=133)))return;
    if(local){
        if(h.next==ICMP){
            if(n<4||h.sum(p,n)){++discards;node.decision="Ошибка контрольной суммы ICMPv6.";return;}
            if(p[0]>=133&&p[0]<=136){discovery(i,h,p,n,src);return;}
            if(n<8||multicast)return;
            if(p[0]==128&&!p[1]){
                Bytes msg(p,p+n);msg[0]=129;
                node.decision="ICMPv6 · эхо-запрос доставлен, отправляем ответ.";
                originate(h.src,msg,h.src.local()?i:-1,64,h.dst);
            }else echo(h,p,n);
        }else if(h.next==UDP){
            if(n<8||rd16(p+4)!=n||!rd16(p+6)||h.sum(p,n)){
                ++discards;node.decision="Неверная длина или контрольная сумма UDP.";return;
            }
            int sport=rd16(p),dport=rd16(p+2);
            if((sport==547&&dport==546)||(sport==546&&dport==547)){
                auto msg=Dhcp::parse(p+8,n-8);if(msg)dhcp(i,h,*msg,dport==547);
            }else if(!multicast)error(h,b,1,4);
        }else if(h.next!=59&&!multicast)error(h,b,4,1,6);
        return;
    }
    if(!forwarding||h.src.empty()||h.src.local()||h.dst.local()){
        ++discards;node.decision="Этот пакет IPv6 нельзя переслать за пределы канала.";return;
    }
    if(h.hops<=1){
        ++discards;node.decision="Закончился Hop Limit. Возвращаем ICMPv6 Time Exceeded.";error(h,b,3,0);return;
    }
    auto r=lookup(h.dst);
    if(!r){
        ++discards;node.decision="Нет маршрута IPv6. Возвращаем сообщение о недоступности.";error(h,b,1,0);return;
    }
    if(n+40>1500){
        ++discards;node.decision="Пакет больше MTU канала.";error(h,b,2,0,1500);return;
    }
    auto out=r->port;
    std::string reason;
    if(auto router=dynamic_cast<Router*>(&node);router&&router->firewall.enabled){
        auto& wall=router->firewall;wall.expire(now());
        auto flow=fw::Flow::parse(router->securityZone(i),router->securityZone(out),h.src.str(),h.dst.str(),h.next,p,n);
        if(h.next==ICMP&&n>=56&&p[0]>=1&&p[0]<=4){
            auto inner=Header::parse(p+8,n-8,true);
            if(inner&&inner->src==h.dst){
                auto original=fw::Flow::parse(flow.key.dst.zone,flow.key.src.zone,inner->src.str(),inner->dst.str(),
                                             inner->next,p+48,n-48,true);
                if(original.valid)flow.related=original.key;
            }
        }
        auto verdict=wall.decide(flow,now());wall.commit(verdict,now());
        reason=wall.explain(verdict);
        if(!verdict.allow){++discards;node.decision=reason;return;}
    }
    auto next=r->gateway.empty()?h.dst:r->gateway;
    Bytes wire(b,b+40+n);--wire[7];
    if(output(out,next,wire)){
        ++forwarded;
        node.decision=reason+" IPv6 · через "+node.ports[out]->name+" к "+next.str()+". Hop Limit "+std::to_string(wire[7])+".";
    }else{++discards;error(h,b,1,3);}
}
bool Stack::originate(Address dst,Bytes icmp,int port,uint8_t hops,Address src){
    auto r=lookup(dst,port);if(!r)return false;
    auto& iface=ports.at(r->port);
    if(src.empty())src=iface.source(dst);
    if(src.empty())return false;
    auto wire=Header{src,dst,ICMP,hops}.packet(std::move(icmp));
    if(owns(dst)){
        receive(r->port,wire.data(),wire.size(),node.ports[r->port]->mac);
        return true;
    }
    return output(r->port,r->gateway.empty()?dst:r->gateway,wire);
}
void Stack::error(const Header& old,const uint8_t* b,int type,int code,uint32_t info){
    if(!old.src.usable()||old.dst.multicast()||(old.next==ICMP&&old.length&&b[40]<128))return;
    Bytes icmp(8);icmp[0]=uint8_t(type);icmp[1]=uint8_t(code);wr32(icmp.data()+4,info);
    icmp.insert(icmp.end(),b,b+std::min<size_t>(1232,40+old.length));
    originate(old.src,icmp);
}
bool Stack::run(Address dst,int i,bool trace,int limit){
    if(!dst.usable()||limit<1||limit>255||ping.waiting||i< -1||(i>=0&&!enabled(i)))return false;
    ping={};ping.destination=dst;ping.port=i;ping.trace=trace;ping.limit=trace?1:limit;
    probe();return true;
}
void Stack::probe(){
    ping.waiting=true;ping.since=now();ping.seq=uint16_t(++serial);
    Bytes echo(40);echo[0]=128;wr16(echo.data()+4,0x4e54);wr16(echo.data()+6,ping.seq);
    for(int i=8;i<40;++i)echo[i]='a'+(i-8)%26;
    if(!originate(ping.destination,echo,ping.port,uint8_t(ping.limit))){
        std::string reason=ping.destination.local()&&ping.port<0?"Укажите порт для локального адреса":"Нет маршрута или готового адреса IPv6";
        answer(ping.seq,{},reason,false);
    }else if(ping.waiting)arm(3*SEC);
}
void Stack::answer(uint16_t seq,Address src,const std::string& reason,bool success,bool again){
    if(!ping.waiting||seq!=ping.seq)return;
    ping.waiting=false;ping.success=success;
    std::ostringstream s;
    if(ping.trace)s<<ping.limit<<"    ";
    if(!src.empty()){
        s.setf(std::ios::fixed);s.precision(3);
        s<<src.str()<<"    "<<(now()-ping.since)/double(MS)<<" мс   ";
    }
    s<<reason;ping.lines.push_back(s.str());
    if(log)log(s.str());
    if(again&&ping.trace&&ping.limit<20){++ping.limit;probe();}
}
void Stack::echo(const Header& h,const uint8_t* p,size_t size){
    if(!ping.waiting)return;
    if(p[0]==129&&!p[1]&&h.src==ping.destination&&rd16(p+4)==0x4e54){
        answer(rd16(p+6),h.src,"Ответ  ·  Hop Limit "+std::to_string(h.hops),true);
        node.decision="ICMPv6 · получен ответ на ping.";
    }else if(p[0]>=1&&p[0]<=4&&size>=56){
        auto old=Header::parse(p+8,size-8,true);
        if(!old||old->dst!=ping.destination||old->next!=ICMP||p[48]!=128||rd16(p+52)!=0x4e54)return;
        auto reason=p[0]==1?"Адрес недоступен":p[0]==2?"Превышен MTU":p[0]==3?"Лимит переходов":"Ошибка заголовка";
        answer(rd16(p+54),h.src,reason,false,p[0]==3);
    }
}
