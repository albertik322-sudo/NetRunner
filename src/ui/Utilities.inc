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
        if(task=="dns"){
            auto name=value.toStdString();
            if(!dnsValid(name))return "Укажите имя, например lab.local, или IPv4 для обратного поиска.";
            auto type=net::dnsType(str(options,"record").toStdString());
            if(!str(options,"record").isEmpty()&&(!type||type==RT_OPT))return "Выберите тип записи DNS.";
            cmd="nslookup ";
            if(type)cmd+="-type="+net::dnsType(type)+" ";
            if(flag(options,"tcp"))cmd+="-vc ";
            cmd+=name;
        }
        d.append(qs(cmd));
        return flagOnly(qs(hostCommand(*h,cmd)));
    }
    auto ip=Ipv4::parse(target.toStdString());
    if(!ip||!ipv4FieldError(target,32).isEmpty())return "Укажите IPv4 получателя, например 192.168.10.5.";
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
        auto block=num(options,"block",0),window=num(options,"window",0),timeout=num(options,"wait",0);
        if((options.contains("block")&&(block<8||block>65464))||(options.contains("window")&&(window<1||window>65535))||
           (options.contains("wait")&&(timeout<1||timeout>255)))return "Блок 8–65464 байт, окно 1–65535 блоков, ожидание 1–255 с.";
        if(task=="backup"&&!s->disk.write(file,d.running().toStdString()))return "Недостаточно места для копии.";
        if(task=="put"&&!s->disk.files.count(file))return "Нет такого файла. Проверьте раздел «Файлы».";
        return flagOnly(qs(s->transfer(*ip,file,task!="get",unsigned(block),unsigned(window),unsigned(timeout),flag(options,"tsize"))));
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
