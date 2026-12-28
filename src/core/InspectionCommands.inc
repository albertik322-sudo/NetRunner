// Switch security controls. Trust for ARP and DHCP is intentionally separate.
{
    cli.add({"ip","dhcp","snooping"},"включить проверку сообщений DHCP",[&sw](Args& a,Cli&){
        sw.snooping=a.front()!="no";sw.expireBindings();return std::string{};
    },true,configs);
    cli.add({"ip","dhcp","snooping","information","option"},"добавлять опцию 82 с VLAN, портом и MAC коммутатора",[&sw](Args& a,Cli&){
        sw.addCircuit=a.front()!="no";return std::string{};
    },true,configs);
    auto vlanSet=[&sw](Args& a,Cli&)->std::string{
        std::set<uint16_t> ids;
        if(!parseVlans(a.back(),ids)||ids.empty())return "% Укажите номера VLAN, например 1,10-12.\n";
        bool remove=a.front()=="no";
        auto& current=a[remove?2:1]=="dhcp"?sw.snoopVlans:sw.inspectVlans;
        for(auto vlan:ids){
            if(remove)current.erase(vlan);else current.insert(vlan);
        }
        sw.expireBindings();return {};
    };
    cli.add({"ip","dhcp","snooping","vlan","<список>"},"проверять ответы DHCP в выбранных VLAN",vlanSet,true,configs);
    cli.add({"ip","arp","inspection","vlan","<список>"},"проверять соответствие ARP таблице привязок",vlanSet,true,configs);
    cli.add({"ip","source","binding","<MAC>","vlan","<номер>","<IPv4>","interface","<порт>"},"статическая привязка узла к порту",[&sw](Args& a,Cli&)->std::string{
        int off=a.front()=="no";
        auto mac=Mac::parse(a[3+off]);auto ip=Ipv4::parse(a[6+off]);
        auto vlan=integer(a[5+off],1,4094),port=portIndex(sw,a.back());
        if(!mac||lower(a[3+off])!=mac->str()||!ip||vlan<1||port<0)return invalid;
        if(!sw.setBinding(sw.ports[port].get(),*mac,*ip,uint16_t(vlan),off))return "% Проверьте адреса и существующие привязки.\n";
        return {};
    },true,configs);
    auto trust=[&sw](Args& a,Cli& c)->std::string{
        auto indexes=c.range.empty()?std::vector<int>{c.configIfIndex}:c.range;
        int off=a.front()=="no";
        for(auto i:indexes)if(i<0||i>=int(sw.ports.size()))return invalid;
        for(auto i:indexes){
            auto& cfg=sw.portCfg.at(sw.ports[i].get());
            if(a[off+1]=="dhcp")cfg.dhcpTrusted=!off;
            else if(a[off+1]=="arp")cfg.arpTrusted=!off;
            else cfg.sourceGuard=!off;
        }
        return {};
    };
    cli.add({"ip","dhcp","snooping","trust"},"принимать ответы сервера с этого порта",trust,true,onlyIf);
    cli.add({"ip","arp","inspection","trust"},"пропускать ARP с доверенной линии",trust,true,onlyIf);
    cli.add({"ip","verify","source"},"проверять отправителя IPv4 по привязкам",trust,true,onlyIf);
    auto rateLimit=[&sw](Args& a,Cli& c)->std::string{
        bool off=a.front()=="no",arp=a[1+int(off)]=="arp";
        const auto& suffix=a.back();
        int n=(arp&&suffix=="none")?0:integer(suffix,1,2048);
        if(n<0&&!(off&&(suffix=="rate"||suffix=="limit")))return "% Лимит от 1 до 2048 пакетов в секунду.\n";
        auto indexes=c.range.empty()?std::vector<int>{c.configIfIndex}:c.range;
        for(auto i:indexes)if(i<0||i>=int(sw.ports.size()))return invalid;
        for(auto i:indexes){
            auto p=sw.ports[i].get();auto& cfg=sw.portCfg.at(p);
            if(arp){cfg.daiPps=off?-1:n;sw.arpMeter.erase(p);}
            else {cfg.dhcpPps=off?0:n;sw.dhcpMeter.erase(p);}
        }
        return {};
    };
    cli.add({"ip","dhcp","snooping","limit","rate","<1-2048>"},"лимит DHCP в пакетах в секунду",rateLimit,true,onlyIf);
    cli.add({"ip","dhcp","snooping","limit","rate"},"с no снять лимит DHCP",rateLimit,true,onlyIf);
    cli.add({"ip","arp","inspection","limit","rate","<1-2048>"},"лимит ARP в пакетах в секунду",rateLimit,true,onlyIf);
    cli.add({"ip","arp","inspection","limit","none"},"не ограничивать частоту ARP",rateLimit,true,onlyIf);
    cli.add({"ip","arp","inspection","limit"},"с no вернуть стандартный лимит ARP",rateLimit,true,onlyIf);
    cli.add({"ip","arp","inspection","limit","rate"},"с no вернуть стандартный лимит ARP",rateLimit,true,onlyIf);
    for(int flags=0;flags<=7;++flags){
        std::vector<std::string> command={"ip","arp","inspection","validate"};
        if(flags&SwitchL2::CheckSender)command.push_back("src-mac");
        if(flags&SwitchL2::CheckReceiver)command.push_back("dst-mac");
        if(flags&SwitchL2::CheckAddresses)command.push_back("ip");
        cli.add(command,"сверять MAC отправителя, MAC получателя или адреса IPv4 в ARP",[&sw,flags](Args& a,Cli&)->std::string{
            if(!flags&&a.front()!="no")return "% Выберите src-mac, dst-mac или ip.\n";
            sw.arpChecks=a.front()=="no"?0:flags;return {};
        },true,configs);
    }
    for(auto cause:{"all","arp-inspection","bpduguard","dhcp-rate-limit","psecure-violation"}){
        cli.add({"errdisable","recovery","cause",cause},"повторно включать порт при этой причине",[&sw](Args& a,Cli&){
            auto allowed=sw.recover;
            if(a.back()=="all"){
                if(a.front()=="no")allowed.clear();else allowed=SwitchL2::recoveryCauses();
            }else if(a.front()=="no")allowed.erase(a.back());else allowed.insert(a.back());
            sw.recoveryPolicy(allowed,sw.recoveryTime);return std::string{};
        },true,configs);
    }
    auto interval=[&sw](Args& a,Cli&)->std::string{
        int n=a.front()=="no"?300:integer(a.back(),30,86400);
        if(n<30)return "% Интервал от 30 до 86400 секунд.\n";
        sw.recoveryPolicy(sw.recover,n);return {};
    };
    cli.add({"errdisable","recovery","interval","<30-86400>"},"задержка до включения порта в секундах",interval,true,configs);
    cli.add({"errdisable","recovery","interval"},"с no вернуть интервал по умолчанию",interval,true,configs);
    cli.add({"show","errdisable","recovery"},"отключённые порты и автоматическое восстановление",[&sw](Args&,Cli&){
        std::ostringstream o;
        for(const auto& type:SwitchL2::recoveryCauses())o<<type<<"   "<<(sw.recover.count(type)?"on":"off")<<"\n";
        o<<"Интервал "<<sw.recoveryTime<<" с\nПорт    Причина    VLAN    До включения\n";
        for(auto& port:sw.ports)if(auto f=sw.faults.find(port.get());f!=sw.faults.end()){
            auto left=sw.retryIn(f->second);
            o<<port->name<<"    "<<f->second.cause<<"    "<<f->second.vlan<<"    "<<(left?std::to_string(left)+" с":"вручную")<<"\n";
        }
        return o.str();
    });
    auto bindingTable=[&sw](Args&,Cli&){
        sw.expireBindings();
        std::ostringstream o;
        o<<"MAC                IPv4             VLAN    Порт       Аренда\n";
        for(auto& [key,b]:sw.bindings)o<<std::left<<std::setw(19)<<b.mac.str()<<std::setw(17)<<b.ip.str()<<std::setw(8)<<b.vlan<<std::setw(11)<<b.port->name
         <<(!b.expires?"постоянная":std::to_string((b.expires-(sw.eng?sw.eng->now():0))/SEC)+" с")<<"\n";
        return o.str();
    };
    cli.add({"show","ip","dhcp","snooping","binding"},"адреса, привязанные к портам",bindingTable);
    cli.add({"show","ip","source","binding"},"динамические и статические привязки",bindingTable);
    auto status=[&sw](Args&,Cli&){
        std::ostringstream o;
        o<<"DHCP Snooping "<<(sw.snooping?"включён":"выключен")<<"   VLAN "<<(sw.snoopVlans.empty()?"нет":vlanList(sw.snoopVlans))
         <<"\nOption 82 "<<(sw.addCircuit?"on":"off")<<"   Inserted "<<sw.circuitAdds
         <<"   Returned "<<sw.circuitReturns<<"   MTU skips "<<sw.circuitSkipped
         <<"\nПроверки ARP "<<(sw.arpChecks&SwitchL2::CheckSender?"src-mac ":"")<<(sw.arpChecks&SwitchL2::CheckReceiver?"dst-mac ":"")
         <<(sw.arpChecks&SwitchL2::CheckAddresses?"ip":"")<<(sw.arpChecks?"":"нет")
         <<"\nDAI   VLAN "<<(sw.inspectVlans.empty()?"нет":vlanList(sw.inspectVlans))<<"\n";
        for(auto& p:sw.ports){
            auto& config=sw.portCfg.at(p.get());auto& cnt=sw.blocked[p.get()];
            if(!config.dhcpTrusted&&!config.arpTrusted&&!config.sourceGuard&&!p->link&&!config.dhcpPps&&config.daiPps<0&&!cnt.dhcp&&!cnt.dai&&!cnt.source)continue;
            o<<p->name<<"  DHCP "<<(config.dhcpTrusted?"trust":"check")<<"  ARP "<<(config.arpTrusted?"trust":"check")
             <<"  Лимит DHCP "<<(config.dhcpPps?std::to_string(config.dhcpPps):"нет")<<"  ARP "
             <<(sw.arpLimit(config)?std::to_string(sw.arpLimit(config)):"нет")
             <<"  IPSG "<<(config.sourceGuard?"on":"off")<<"  Отброшено DHCP "<<cnt.dhcp<<" / ARP "<<cnt.dai<<" / IP "<<cnt.source<<"\n";
        }
        return o.str();
    };
    cli.add({"show","ip","dhcp","snooping"},"проверка DHCP по VLAN и доверенные порты",status);
    cli.add({"show","ip","arp","inspection"},"состояние DAI и отклонённые пакеты",status);
    cli.add({"show","ip","arp","inspection","interfaces"},"ограничения ARP на портах",status);
    cli.add({"show","ip","verify","source"},"состояние IP Source Guard",status);
    cli.add({"show","security","events"},"журнал блокировок",[&sw](Args&,Cli&){
        std::ostringstream o;
        for(auto& e:sw.guardLog)o<<e.when/MS<<" мс  "<<e.port<<"   "<<e.feature<<"   "<<e.detail<<"   ×"<<e.count<<"\n";
        return o.str();
    });
}
