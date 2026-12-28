// NetTracer's explicit site-to-site policy uses CIDR notation. It is an
// educational command, not vendor-specific production configuration.
{
    auto cidr=[](const std::string& value){
        auto slash=value.find('/');
        if(slash==std::string::npos)return vpn::Subnet{Ipv4(),-1};
        return vpn::Subnet{Ipv4::parse(value.substr(0,slash)).value_or(Ipv4(0xffffffff)),integer(value.substr(slash+1),1,32)};
    };
    c.add({"tunnel","<номер>"},"удалить политику командой no tunnel",[&r](Args& a,Cli&)->std::string{
        int id=integer(a.back(),1,64);
        if(id<=0||a.front()!="no")return "% Для новой линии укажите режим, адреса и сети через косую черту.\n";
        r.clearTunnel(id);return {};
    },true,configs);
    auto setup=[&r,cidr](Args& a,Cli&)->std::string{
        vpn::Config t;
        t.id=integer(a[1],1,64);
        if(a[2]=="routed-gre"){t.kind=vpn::Kind::Gre;t.routed=true;}
        else if(a[2]=="gre")t.kind=vpn::Kind::Gre;
        else if(a[2]=="wireguard")t.kind=vpn::Kind::WireGuard;
        else if(a[2]=="ipsec"){t.kind=vpn::Kind::Ipsec;t.listen=t.port=500;}
        else if(a[2]=="awg2")t.kind=vpn::Kind::AwgModel;
        else return invalid;
        t.source=Ipv4::parse(a[3]).value_or(Ipv4{});t.endpoint=Ipv4::parse(a[4]).value_or(Ipv4{});
        t.local=cidr(a[5]);t.remote=cidr(a[6]);t.pair=integer(a[7],0,2147483647);
        t.mtu=t.kind==vpn::Kind::Gre?1472:t.kind==vpn::Kind::AwgModel?1380:1420;
        auto fields=a.size();
        if(t.routed){
            if(fields==16){
                t.keepalive=integer(a[9],0,65535);t.retries=integer(a[10],1,255);
                t.mtu=integer(a[12],576,1476);
                int clamp=integer(a[14],0,1),enabled=integer(a[15],0,1);
                if(clamp<0||enabled<0)return invalid;
                t.clamp=clamp;t.enabled=enabled;
            }else if(fields!=8)return invalid;
            auto error=r.setTunnel(t);return error.empty()?"":"% "+error+"\n";
        }
        if(fields==10||fields==22){
            fields-=2;
            t.publicIp=Ipv4::parse(a.back()).value_or(Ipv4{});
            if(!t.publicIp.v)return invalid;
        }
        if(fields!=8){
            if(fields!=20)return invalid;
            t.listen=integer(a[9],1,65535);t.port=integer(a[10],1,65535);
            t.keepalive=integer(a[12],0,65535);t.mtu=integer(a[14],576,1476);t.padding=integer(a[16],8,192);
            int clamp=integer(a[18],0,1),enabled=integer(a[19],0,1);
            if(clamp<0||enabled<0)return invalid;
            t.clamp=clamp;t.enabled=enabled;
        }
        auto error=r.setTunnel(t);return error.empty()?"":"% "+error+"\n";
    };
    for(auto mode:{"wireguard","gre","awg2","ipsec"}){
        std::vector<std::string> spec={"tunnel","<номер>",mode,"<свой IP>","<IP соседа>","<своя сеть/префикс>","<удалённая сеть/префикс>","<пара>"};
        auto mapped=[&]{
            if(std::string(mode)=="gre")return;
            auto alias=spec;alias.insert(alias.end(),{"public-ip","<адрес после NAT>"});
            c.add(alias,"указать свой адрес после трансляции у провайдера",setup,false,configs);
        };
        c.add(spec,"соединить две площадки",setup,false,configs);mapped();
        spec.insert(spec.end(),{"ports","<приём>","<сосед>","keepalive","<секунды>","mtu","<байты>","padding","<байты>","flags","<MSS 0/1>","<вкл. 0/1>"});
        c.add(spec,"дополнительные настройки туннеля",setup,false,configs);mapped();
    }
    std::vector<std::string> spec={"tunnel","<номер>","routed-gre","<внешний IP>","<внешний IP соседа>","<адрес/префикс>","<сосед/префикс>","<ключ>"};
    c.add(spec,"создать GRE с двумя адресами в одной сети для маршрутизации",setup,false,configs);
    spec.insert(spec.end(),{"keepalive","<секунды>","<попытки>","mtu","<байты>","flags","<MSS 0/1>","<вкл. 0/1>"});
    c.add(spec,"интерфейс Tunnel с проверкой доступности соседа",setup,false,configs);
    c.add({"tunnel","<номер>","dscp","<класс>"},"внешний DSCP для GRE или ESP, inherit, ef, cs1 или 0–63",[&r](Args& a,Cli&)->std::string{
        auto it=r.tunnels.find(integer(a[1],1,64));
        if(it==r.tunnels.end()||!it->second.cfg.diffserv())return "% Укажите номер существующего туннеля GRE или IPsec.\n";
        auto& cfg=it->second.cfg;
        if(lower(a.back())=="inherit")cfg.dscp=-1;
        else{auto code=ds::parse(a.back());if(code<0)return invalid;cfg.dscp=code;}
        return {};
    },false,configs);
    auto keep=[&r](Args& a,Cli& cli)->std::string{
        int i=cli.configIfIndex;
        if(i<0||i>=int(r.ifaces.size()))return invalid;
        auto it=r.tunnels.find(r.ifaces[i].gre);
        if(it==r.tunnels.end()||it->second.iface!=i)return "% Выберите интерфейс Tunnel с адресами GRE.\n";
        auto& t=it->second;
        int interval=a.front()=="no"?0:a.size()==1?10:integer(a[1],1,65535);
        int tries=a.size()==3?integer(a.back(),1,255):3;
        if(interval<0||tries<1)return invalid;
        t.cfg.keepalive=interval;t.cfg.retries=tries;
        t.state.probeAt=0;t.state.missed=0;
        if(t.state.keepDown){t.state.keepDown=false;t.state.issue.clear();}
        r.refreshRoutingLinks();return {};
    };
    c.add({"keepalive"},"проверка GRE каждые 10 с, три попытки",keep,true,onlyIf);
    c.add({"keepalive","<секунды>"},"интервал проверки GRE",keep,false,onlyIf);
    c.add({"keepalive","<секунды>","<попытки>"},"интервал и число пропущенных ответов GRE",keep,false,onlyIf);
    auto show=[&r](Args& a,Cli&)->std::string{
        std::ostringstream s;
        for(auto& [id,t]:r.tunnels){
            auto& cfg=t.cfg;auto& state=t.state;
            if(a[1]=="wireguard"&&cfg.kind!=vpn::Kind::WireGuard&&cfg.kind!=vpn::Kind::AwgModel)continue;
            if(a[1]=="crypto"&&cfg.kind!=vpn::Kind::Ipsec)continue;
            s<<"Tunnel"<<id<<"   "<<vpn::label(cfg.kind)<<"   "<<(!cfg.enabled?"выключен":!r.tunnelOnline(cfg)?"нет пути":state.ready?"есть связь":"нет обмена")
             <<"\n  "<<cfg.source.str()<<" → "<<cfg.endpoint.str()<<"\n  "<<cfg.local.str()<<" ↔ "<<cfg.remote.str()
             <<"   MTU "<<cfg.mtu<<"\n  Внешний MTU "<<r.tunnelOuterMtu(t)<<"   Внутренний MTU "<<r.tunnelMtu(t)
             <<"   фрагментов "<<state.innerFragments<<"   DF "<<state.dfDrops<<"   обновлений PMTU "<<state.mtuUpdates
             <<"\n  TX "<<state.tx<<"   RX "<<state.rx<<"   отброшено "<<state.drops<<"\n";
            if(cfg.diffserv())s<<"  Внешний DSCP "<<(cfg.dscp<0?"inherit":ds::name(cfg.dscp))<<"\n";
            if(t.iface>=0){
                s<<"  GRE point-to-point  "<<(r.online(t.iface)?"up":"down")<<"   key "<<cfg.pair
                 <<"   рекурсивных маршрутов "<<state.recursive<<"\n";
                if(cfg.keepalive)s<<"  Keepalive "<<cfg.keepalive<<" с × "<<cfg.retries<<"   отправлено "<<state.probes
                    <<"   ответов "<<state.returned<<"   без ответа "<<state.missed<<"   отказов "<<state.lineFailures<<"\n";
                s<<"  Переслано проверок соседа "<<state.reflected<<"\n";
            }
            if(cfg.kind!=vpn::Kind::Gre){
                if(cfg.publicIp.v)s<<"  Адрес после NAT "<<cfg.publicIp.str()<<"\n";
                s<<"  UDP "<<(state.udpEsp()?4500:cfg.listen)<<" → "<<state.destPort(cfg)<<"   пара "<<cfg.pair<<"\n"
                 <<"  Внешний трафик TX "<<state.txBytes<<" Б   RX "<<state.rxBytes<<" Б   MTU пути "<<r.tunnelMtu(t)<<"\n";
                if(state.ready&&r.eng)s<<"  Последнее рукопожатие "<<(r.eng->now()-state.lastHandshake)/SEC<<" с назад\n";
            }
            if(cfg.kind==vpn::Kind::Ipsec){
                auto& sa=state.sa;
                if(state.udpEsp()||state.negotiatingNat())s<<"  NAT-T · UDP 4500  "<<(state.behindNat()?"NAT на нашей стороне":"NAT у соседа")
                  <<"   keepalive TX "<<state.natSent<<" RX "<<state.natReceived<<"\n";
                s<<"  Повторов IKE "<<sa.retries()<<"   таймаутов "<<sa.lost()<<"   обновлений SA "<<state.renewals
                 <<"   повторных пакетов отброшено "<<state.replayDrops<<"\n";
                s<<"  IKEv2  "<<sa.phase()<<"   ESP AES-256-GCM   SPI in "<<sa.spiIn()<<" out "<<sa.spiOut()
                 <<"\n  SEQ in "<<sa.inbound()<<" out "<<sa.outbound()<<"   очередь "<<sa.queued()<<"\n";
            }
            if(!state.issue.empty())s<<"  "<<state.issue<<"\n";
        }
        return s.str().empty()?"Туннели не настроены.\n":s.str();
    };
    c.add({"show","tunnels"},"состояние туннелей и переданные пакеты",show);
    c.add({"show","crypto","ikev2","sa"},"этап IKEv2, NAT-T и проверка доступности",show);
    c.add({"show","crypto","session"},"состояние IKEv2 и IPsec",show);
    c.add({"show","crypto","ipsec","sa"},"номера SPI и счётчики ESP",show);
    c.add({"show","wireguard"},"соседи WireGuard и время рукопожатия",show);
}
