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
        if(a[2]=="gre")t.kind=vpn::Kind::Gre;
        else if(a[2]=="wireguard")t.kind=vpn::Kind::WireGuard;
        else if(a[2]=="ipsec"){t.kind=vpn::Kind::Ipsec;t.listen=t.port=500;}
        else if(a[2]=="awg2")t.kind=vpn::Kind::AwgModel;
        else return invalid;
        t.source=Ipv4::parse(a[3]).value_or(Ipv4{});t.endpoint=Ipv4::parse(a[4]).value_or(Ipv4{});
        t.local=cidr(a[5]);t.remote=cidr(a[6]);t.pair=integer(a[7],0,2147483647);
        t.mtu=t.kind==vpn::Kind::Gre?1472:t.kind==vpn::Kind::AwgModel?1380:1420;
        auto fields=a.size();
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
    auto show=[&r](Args& a,Cli&)->std::string{
        std::ostringstream s;
        for(auto& [id,t]:r.tunnels){
            auto& cfg=t.cfg;auto& state=t.state;
            if(a[1]=="wireguard"&&cfg.kind!=vpn::Kind::WireGuard&&cfg.kind!=vpn::Kind::AwgModel)continue;
            if(a[1]=="crypto"&&cfg.kind!=vpn::Kind::Ipsec)continue;
            s<<"Tunnel"<<id<<"   "<<vpn::label(cfg.kind)<<"   "<<(!cfg.enabled?"выключен":!r.tunnelOnline(cfg)?"нет пути":state.ready?"есть связь":"нет обмена")
             <<"\n  "<<cfg.source.str()<<" → "<<cfg.endpoint.str()<<"\n  "<<cfg.local.str()<<" ↔ "<<cfg.remote.str()
             <<"   MTU "<<cfg.mtu<<"\n  TX "<<state.tx<<"   RX "<<state.rx<<"   отброшено "<<state.drops<<"\n";
            if(cfg.kind!=vpn::Kind::Gre){
                if(cfg.publicIp.v)s<<"  Адрес после NAT "<<cfg.publicIp.str()<<"\n";
                s<<"  UDP "<<(state.udpEsp()?4500:cfg.listen)<<" → "<<state.destPort(cfg)<<"   пара "<<cfg.pair<<"\n"
                 <<"  Внешний трафик TX "<<state.txBytes<<" Б   RX "<<state.rxBytes<<" Б   MTU пути "<<state.pathMtu(cfg)<<"\n";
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
