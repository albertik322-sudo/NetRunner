// Application-level proxy configuration for the virtual browser. Only the
// classroom ID and rules are serialized. Never import an external profile.
Map Device::proxyState(bool detail)const{
    auto h=host();if(!h)return {};
    auto& service=h->webProxy;auto& p=service.profile;
    if(p.mode==proxy::Mode::Off)return {};
    List rules;
    for(const auto& r:p.rules){
        rules<<Map{{"cidr",qs(r.net.str())+"/"+QString::number(r.prefix)},
                   {"action",r.action==proxy::Path::Direct?"direct":r.action==proxy::Path::Deny?"deny":"via"}};
    }
    Map m{{"mode",p.mode==proxy::Mode::Server?"server":"client"},{"enabled",p.enabled},
          {"uuid",qs(proxy::userString(p.user))},{"relay",ipText(p.relay)},{"port",p.port},{"rules",rules}};
    if(detail)m.insert({{"completed",qint64(service.completed)},{"rejected",qint64(service.rejected)},
                        {"up",qint64(service.uploaded)},{"down",qint64(service.downloaded)},
                        {"status",qs(service.status)},{"active",int(service.relays.size())}});
    return m;
}
QString Device::configureProxy(const Map& v){
    auto h=host();if(!h)return "Выберите компьютер, ноутбук или сервер.";
    auto mode=str(v,"mode");
    proxy::Profile p;
    if(flag(v,"remove")&&v.value("op")=="proxy"){h->webProxy.apply(h->tcp,p);return {};}
    if(mode=="server"&&type=="server")p.mode=proxy::Mode::Server;
    else if(mode=="client")p.mode=proxy::Mode::Client;
    else return "Запустить службу прокси можно на сервере.";
    p.enabled=!v.contains("enabled")||flag(v,"enabled");
    auto user=proxy::parseUser(str(v,"uuid").toStdString());
    if(!user)return "Нужен UUID из 32 шестнадцатеричных цифр с дефисами. Создайте учебный UUID на сервере.";
    p.user=*user;
    auto port=num(v,"port");
    if(port<1||port>65535||port==80||port==443)return "Для прокси выберите порт от 1 до 65535, кроме 80 и 443. Например, 8443.";
    p.port=uint16_t(port);
    if(p.mode==proxy::Mode::Client){
        p.relay=address(str(v,"relay"));
        if(!proxy::valid(p.relay)||h->owns(p.relay)>=0)return "Укажите IPv4 другого устройства с настроенным прокси.";
    }
    auto rows=v.value("rules").toList();
    if(rows.size()>32)return "В одном профиле доступно 32 правила.";
    for(auto raw:rows){
        proxy::Rule r;
        auto row=raw.toMap();
        auto cidr=str(row,"cidr").split('/');
        auto who=QString("Правило %1. ").arg(p.rules.size()+1);
        auto ip=Ipv4::parse(cidr.first().toStdString());
        bool ok=false;r.prefix=cidr.value(1).toInt(&ok);
        if(!ip||!ok||cidr.size()!=2||r.prefix<0||r.prefix>32)return who+"Нужен адрес сети с префиксом. Например, 192.168.10.0/24.";
        r.net=Ipv4(ip->v&maskBits(r.prefix));
        if(r.net!=*ip)return who+"Адрес этой сети "+qs(r.net.str())+"/"+QString::number(r.prefix)+".";
        auto action=str(row,"action");
        if(action=="deny")r.action=proxy::Path::Deny;
        else if(action=="direct")r.action=proxy::Path::Direct;
        else if(action=="via"&&p.mode==proxy::Mode::Client)r.action=proxy::Path::Via;
        else return who+"Не выбрано действие.";
        for(size_t j=0;j<p.rules.size();++j){
            auto& prev=p.rules[j];
            if(prev.prefix<=r.prefix&&prev.matches(r.net))
                return who+"Уже есть более общее или такое же правило "+QString::number(j+1)+". Поставьте исключение выше.";
        }
        p.rules.push_back(r);
    }
    if(!h->stacksWired)h->wireStacks();
    auto& current=h->webProxy.profile;
    if(current.mode==p.mode&&current.enabled==p.enabled&&current.port==p.port&&current.user==p.user&&current.relay==p.relay){
        // Changes to the policy apply to new requests. Preserve active streams.
        current.rules=std::move(p.rules);
    }else h->webProxy.apply(h->tcp,p);
    return {};
}
