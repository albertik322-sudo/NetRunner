#include "Bridge.h"
#include "Transport6.h"

namespace {
bool loginName(const QString& name){
    static const QRegularExpression allowed(R"(\A[A-Za-z0-9._-]{1,24}\z)");
    return allowed.match(name).hasMatch();
}
bool teachingCode(const QString& value){
    static const QRegularExpression allowed(R"(\A[0-9]{4,8}\z)");
    return allowed.match(value).hasMatch();
}
bool siteName(const QString& v){
    if(Ipv4::parse(v.toStdString()))return true;
    if(auto addr=v6::Address::parse(v.toStdString());addr&&addr->usable())return true;
    static const QRegularExpression label(R"(\A[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\z)");
    static const QRegularExpression digits(R"(\A[0-9.]+\z)");
    if(v.size()>253||digits.match(v).hasMatch())return false;
    for(const auto& part:v.split('.'))if(!label.match(part).hasMatch())return false;
    return true;
}
bool peerAddress(const QString& value){
    auto ip=address(value);
    return ip.octet(0)>0&&ip.octet(0)<224&&ip.octet(0)!=127;
}
}

ApplicationServices* Device::applications(){
    if(!servicesStack())return nullptr;
    if(apps)return apps.get();
    if(host())attachStation();
    else if(!routedSockets)routedSockets=std::make_unique<StreamHub>(*router());
    apps=std::make_unique<ApplicationServices>(*node,host()?station->io:*routedSockets,servicesStack()->disk);
    apps->log=[this](const std::string& line){append(qs(line));};
    apps->command=[this]()->ApplicationServices::Command{
        std::shared_ptr<Cli> cli;
        if(auto r=router()){
            cli=std::make_shared<Cli>();setupRouterCli(*cli,*r);cli->mode=Cli::Mode::PrivExec;
        }
        // Each remote shell has a private CLI. Deliberately allow only status
        // queries on the simulated device. No shell or OS file lookup exists.
        return [this,cli](const std::string& text)->std::string{
            auto line=qs(text).simplified(),lower=line.toLower();
            if(lower=="help"||lower=="?"){
                std::string cmds="hostname   имя устройства\nwhoami   имя пользователя\ndir   список файлов\ntype <файл>   содержимое файла\n";
                return cmds+(cli?"show ip interface brief   адреса и состояние\nshow ip route   маршруты\nshow arp   соседи\nshow interfaces   счётчики портов\n":
                    "ipconfig   адрес и шлюз\nroute print   маршруты\narp -a   соседи\ntime   часы\n")+"exit   завершить сеанс";
            }
            if(lower=="hostname")return node->hostname;
            auto& disk=servicesStack()->disk;
            if(lower=="dir"||lower=="ls")return disk.listing();
            if(lower.startsWith("type ")||lower.startsWith("cat ")){
                auto file=line.section(' ',1).toStdString();
                if(!VirtualFiles::valid(file)||!disk.files.count(file))return "На устройстве нет такого файла. Введите dir.";
                return disk.files.at(file);
            }
            if(cli){
                if(lower=="ipconfig")lower="show ip interface brief";
                if(lower=="route print")lower="show ip route";
                if(lower=="arp -a")lower="show arp";
                if(lower=="show ip interface brief"||lower=="show ip route"||lower=="show interfaces"||lower=="show arp")
                    return cli->execute(lower.toStdString());
            }else{
                if(lower=="show ip interface brief"||lower=="show interfaces")lower="ipconfig";
                if(lower=="show ip route")lower="route print";
                if(lower=="show arp")lower="arp -a";
                if(lower=="ipconfig"||lower=="route print"||lower=="arp -a"||lower=="time")
                    return hostCommand(*host(),lower.toStdString());
            }
            return "Доступны только команды просмотра. Введите help.";
        };
    };
    return apps.get();
}

Map Device::applicationInfo(bool detail)const{
    if(!servicesStack())return {};
    ApplicationServices::Settings c;
    if(apps)c=apps->settings;
    if(!detail&&!c.ssh&&!c.telnet&&!c.ftp&&!c.https&&c.username=="student"&&c.pin=="2406"&&c.names.empty()&&
       !c.writable&&c.certificate==0&&c.days==180)return {};
    Map m{{"ssh",c.ssh},{"telnet",c.telnet},{"ftp",c.ftp},{"writable",c.writable},{"https",c.https},
        {"certificate",c.certificate},{"days",c.days},{"names",qs(c.names)},{"username",qs(c.username)},{"pin",qs(c.pin)}};
    if(!detail)return m;
    m["supported"]=secure::supported;
    m["pending"]=!pendingLogin.isEmpty();
    if(!apps)return m;
    m["fingerprint"]=qs(apps->fingerprint());
    m["requests"]=qulonglong(apps->requests);m["logins"]=qulonglong(apps->logins);
    m["sent"]=qulonglong(apps->filesSent);m["received"]=qulonglong(apps->filesReceived);
    const auto& t=apps->terminal;
    m["terminal"]=Map{{"active",t.active},{"ready",t.ready},{"ask",t.ask},{"secure",t.encryption},
        {"address",ipText(t.peer)},{"previous",qs(t.previous)},{"known",t.verified},{"proof",qs(t.proof)},{"algorithm",qs(t.algorithm)},{"state",qs(t.state)}};
    const auto& f=apps->transfer;
    QStringList names;for(const auto& name:f.names)names.append(qs(name));
    m["transfer"]=Map{{"busy",f.busy},{"success",f.success},{"address",ipText(f.peer)},{"action",qs(f.action)},{"count",qulonglong(f.count)},
        {"file",qs(f.name)},{"state",qs(f.state)},{"reply",qs(f.reply)},{"names",names}};
    return m;
}
Map Bridge::applicationInfo(int id)const{
    auto d=net_->get(id);return d?d->applicationInfo(true):Map{};
}

QString Device::configureApps(const Map& o){
    auto action=str(o,"action");if(!servicesStack())return "Здесь нет сетевых приложений.";
    if(action=="settings"){
        if(type!="server"&&!router())return "Службы можно открыть на сервере или маршрутизаторе.";
        ApplicationServices::Settings s;if(apps)s=apps->settings;
        auto get=[&](QString key,bool fallback){return o.contains(key)?flag(o,key):fallback;};
        s.https=get("https",s.https);s.ftp=get("ftp",s.ftp);s.writable=get("writable",s.writable);
        s.ssh=get("ssh",s.ssh);s.telnet=get("telnet",s.telnet);
        if(type!="server"&&(s.https||s.ftp||s.writable))return "Для сайта и FTP добавьте сервер.";
        auto user=o.contains("username")?str(o,"username"):qs(s.username);
        auto pin=o.contains("pin")?str(o,"pin"):qs(s.pin);
        if(!loginName(user))return "Для имени возьмите до 24 латинских букв, цифры и знаки . _ -";
        if(!teachingCode(pin))return "Придумайте учебный код из 4–8 цифр. Настоящие пароли не нужны.";
        s.username=user.toStdString();s.pin=pin.toStdString();
        if(o.contains("certificate"))s.certificate=num(o,"certificate",-1);
        if(o.contains("days"))s.days=num(o,"days",-1);
        if(s.certificate<0||s.certificate>3||s.days<1||s.days>3650)return "Срок сертификата от 1 до 3650 дней. Проверьте тип и срок.";
        if(o.contains("names")){
            auto raw=str(o,"names").toLower();if(raw.size()>4096)return "Слишком длинный список имён.";
            auto names=raw.split(QRegularExpression("[,;\\s]+"),Qt::SkipEmptyParts);names.removeDuplicates();
            if(names.size()>16)return "Сертификат поддерживает до 16 адресов.";
            for(const auto& name:names)if(!siteName(name))return "Проверьте имя сайта, IPv4 или IPv6 в сертификате. Пример — portal.test, 2001:db8::2";
            s.names=names.join(',').toStdString();
        }
        if(s.https&&s.names.empty())return "Для HTTPS укажите имя сайта или IP сервера. Их можно перечислить через запятую.";
        if(o.contains("page")&&(type!="server"||o["page"].toString().toUtf8().size()>32000))return "На страницу можно записать до 32 КБ.";
        auto a=applications();
        if(!a->apply(std::move(s)))return "Служба не запустилась. Проверьте занятые порты и настройки ключей.";
        if(o.contains("page")){
            service["page"]=o["page"].toString();
            host()->httpServer.pages["/"]=o["page"].toString().toStdString();
        }
        if(ipv6&&ipv6->activeSockets())ipv6->sockets().services();
        return {};
    }
    if(!node->powered)return "Сначала включите устройство.";
    if(action=="disconnect"){
        if(apps&&apps->terminal.active)apps->leave();
        pendingLogin.clear();return {};
    }
    if(action=="trust"||action=="reject"){
        if(!apps||!apps->verifyHost(action=="trust"))return "Сейчас нет запроса на проверку ключа.";
        return {};
    }
    if(action!="login"&&action!="list"&&action!="get"&&action!="put")return "Неизвестная операция.";
    auto target=str(o,"address"),user=str(o,"username"),pin=str(o,"pin");
    if(!peerAddress(target))return "Укажите IPv4 удалённого устройства на схеме.";
    if(!loginName(user)||!teachingCode(pin))return "Введите имя и учебный код из 4–8 цифр. Их задают в службах удалённого устройства.";
    auto dst=address(target);
    auto a=applications();
    if(action=="login"){
        if(a->terminal.active)return "Сначала завершите текущий сеанс командой exit.";
        if(!a->login(dst,flag(o,"secure"),user.toStdString(),pin.toStdString()))return "Не удалось открыть сеанс. Проверьте IPv4 и маршрут.";
    }else{
        auto name=str(o,"file").toStdString();
        if(a->transfer.busy)return "Дождитесь окончания передачи.";
        if(action!="list"&&!VirtualFiles::valid(name))return "Укажите имя файла без пробелов и пути.";
        if(action=="put"&&!a->files.files.count(name))return "Файла нет на этом устройстве. Сначала создайте его в разделе «Файлы».";
        if(!a->ftp(dst,user.toStdString(),pin.toStdString(),action.toStdString(),name))
            return "Не удалось подключиться к FTP. Проверьте IPv4 и маршрут.";
    }
    pendingLogin.clear();return {};
}

bool Device::terminalApps(QString input){
    if(!servicesStack())return false;
    auto line=input.simplified();auto cmd=line.section(' ',0,0).toLower();
    if(apps&&apps->terminal.active){
        auto& term=apps->terminal;
        if(line=="disconnect"){apps->leave();return true;}
        if(term.ask){
            if(line=="yes"||line=="no"||line=="да"||line=="нет")apps->verifyHost(line=="yes"||line=="да");
            return true;
        }
        if(!term.ready){if(line=="exit")apps->leave();return true;}
        if(!apps->line(input.toStdString()))apps->leave();
        return true;
    }
    if(pendingLogin.isEmpty()){
        if(cmd!="ssh"&&cmd!="telnet"&&cmd!="ftp")return false;
        auto target=line.section(' ',1,1);
        auto verb=line.section(' ',2,2);
        auto parts=line.count(' ');
        if(target.count('@')>1||!loginName(target.contains('@')?target.section('@',0,0):"student")||
           !peerAddress(target.section('@',-1))||
           (cmd!="ftp"?parts!=1:!((verb=="list"&&parts==2)||((verb=="get"||verb=="put")&&parts==3)))){
            append(cmd=="ftp"?"Пример — ftp student@10.1.0.2 list, ftp 10.1.0.2 get notes.txt или ftp 10.1.0.2 put notes.txt":
                    "Пример — "+cmd+" student@10.1.0.2");return true;
        }
        if(history.empty()||history.back()!=line){history<<line;if(history.size()>100)history.removeFirst();}
        append(line);pendingLogin=line;
        append("Введите только учебный код из настроек службы. Для отмены введите exit.");
        return true;
    }
    auto spec=std::exchange(pendingLogin,QString());
    if(line=="exit"||line=="cancel")return true;
    auto remote=spec.section(' ',1,1),app=spec.section(' ',0,0).toLower();
    auto error=configureApps({{"action",app=="ftp"?spec.section(' ',2,2):"login"},{"address",remote.section('@',-1)},
        {"username",remote.contains('@')?remote.section('@',0,0):"student"},{"pin",line},
        {"secure",app=="ssh"},{"file",spec.section(' ',3)}});
    if(!error.isEmpty())append(error);
    return true;
}
