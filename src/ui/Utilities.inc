// Typed in-simulator operations. Do not feed user text to the CLI parser.
QString Device::utility(const Map& options){
    auto& d=*this;
    auto s=d.servicesStack();auto h=d.host();auto r=d.router();
    if(!s)return "Нужен узел или маршрутизатор.";
    if(!d.node->powered)return "Сначала включите питание.";
    auto task=str(options,"task"),value=str(options,"value"),target=str(options,"target");
    auto flagOnly=[&](QString text){d.append(text);return QString{};};
    if(h)h->wireStacks();else r->wireServices();
    if(task=="ntp-off"){
        if(flag(d.service,"ntp"))return "Отключите источник времени в разделе «Службы».";
        s->configureTime(0,{});return flagOnly("NTP · сверка отключена.");
    }
    if(task=="master"&&r){
        auto level=num(options,"level",-1);
        if(level<1||level>15)return "Укажите уровень источника времени от 1 до 15.";
        s->configureTime(uint8_t(level),{});
        return flagOnly("NTP · включён источник времени.");
    }
    if(task=="log-off"&&r){s->collector={};return flagOnly("Syslog · отправка событий отключена.");}
    if(h&&(task=="arp"||task=="routes"||task=="ipconfig"||task=="dns")){
        std::string cmd=task=="arp"?"arp -a":task=="routes"?"route print":task=="ipconfig"?"ipconfig":"nslookup "+value.toStdString();
        if(task=="dns"&&(!dnsName(value)||value.size()>253))return "Укажите доменное имя, например lab.local.";
        d.append(qs(cmd));
        return flagOnly(qs(hostCommand(*h,cmd)));
    }
    auto ip=Ipv4::parse(target.toStdString());
    if(!ip||!fieldError(target,32).isEmpty())return "Укажите IPv4 получателя, например 192.168.10.5.";
    if(h&&!h->targetFor(*ip).v&&task!="route")return "Проверьте адрес сетевой карты и маршрут к получателю.";
    if(task=="ntp"){
        if(flag(d.service,"ntp"))return "Сервер уже раздаёт время. Сначала выключите NTP в его службах.";
        s->configureTime(0,*ip);return flagOnly("NTP · источник времени "+target+".");
    }
    if(task=="collector"&&r){s->collector=*ip;return flagOnly("Syslog · события будут отправлены на "+target+".");}
    if(task=="log"){
        int severity=num(options,"severity",5);
        if(value.isEmpty()||value.toUtf8().size()>1024||severity<0||severity>7)return "Введите сообщение до 1024 байт и выберите важность.";
        s->syslog(*ip,value.toStdString(),severity);return flagOnly("Syslog · отправлено без подтверждения. Откройте журнал получателя.");
    }
    if(task=="get"||task=="put"||(task=="backup"&&r)){
        auto file=value.toStdString();
        if(!VirtualFiles::valid(file))return "Укажите имя файла без разделителей пути и пробелов.";
        if((task=="backup"||task=="get")&&s->disk.files.count(file)&&!flag(options,"overwrite"))
            return "Файл уже есть на виртуальном диске. Разрешите замену или укажите другое имя.";
        if(task=="backup"&&!s->disk.write(file,d.running().toStdString()))return "Недостаточно места для копии.";
        if(task=="put"&&!s->disk.files.count(file))return "Нет такого файла. Проверьте раздел «Файлы».";
        return flagOnly(qs(s->transfer(*ip,file,task!="get")));
    }
    if(task=="ping"){
        d.append("ping "+target);
        if(h)d.append(qs(hostCommand(*h,"ping "+ip->str())));else r->ping(*ip);
        return {};
    }
    if((task=="trace"||task=="route")&&h){
        std::string cmd=(task=="trace"?"tracert ":"route get ")+ip->str();
        d.append(qs(cmd));return flagOnly(qs(hostCommand(*h,cmd)));
    }
    return "Проверьте выбранное действие.";
}
