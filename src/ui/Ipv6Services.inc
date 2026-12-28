// Terminal applications share the simulated resolver and sockets with the
// browser. An IPv6 destination and the IP version of its DNS server are
// independent. nslookup -6 pins DNS itself to IPv6, -type sets the QTYPE.
namespace {
using Found6=std::function<void(IP)>;
void resolveHost6(Device& d,QString host,Found6 action){
    auto h=d.host();
    if(!d.ipv6||d.ipv6->ports.empty()){d.append("Включите IPv6 на сетевой карте.");return;}
    auto& t=d.ipv6->sockets();
    auto done=[&d,weak=std::weak_ptr<unsigned>(t.lifetime),action](auto& answer){
        if(weak.expired())return;
        auto a=d.ipv6->sockets().firstAddress(answer);
        if(!a.empty())action(a);
        else d.append(answer.status=="NOERROR"?"Нет подходящего адреса. Проверьте запись AAAA и маршрут IPv6.":qs(answer.message()));
    };
    if(t.resolve(host.toStdString(),RT_AAAA,done))return;
    if(!h->resolverAddress().v){d.append("Проверьте адрес DNS-сервера и связь с ним.");return;}
    h->wireStacks();h->dns.server=h->resolverAddress();
    h->dns.lookup(host.toStdString(),RT_AAAA,done);
}
QString reverse6(IP a){
    static constexpr char hex[]="0123456789abcdef";
    QString out;out.reserve(72);
    for(auto i=a.b.rbegin();i!=a.b.rend();++i){
        out+=hex[*i&15];out+='.';out+=hex[*i>>4];out+='.';
    }
    return out+"ip6.arpa";
}
void lookup6(Device& d,const QStringList& words){
    const QString usage="nslookup -6 [-vc] [-norecurse] [-type=A|AAAA|CNAME|NS|MX|TXT|PTR|SOA] <имя или адрес> [DNS-сервер IPv6]";
    QString name;
    uint16_t type=0;
    bool stream=false,recurse=true;
    IP ns;
    for(auto word:words.mid(1)){
        if(word=="-6")continue;
        if(word=="-vc"||word=="-tcp")stream=true;
        else if(word=="-norecurse"||word=="-norec")recurse=false;
        else if(word.startsWith("-type=")||word.startsWith("-q=")){
            type=dnsType(word.section('=',1).toStdString());
            if(!type||type==RT_OPT)return d.append(usage);
        }else if(word.startsWith('-'))return d.append(usage);
        else if(name.isEmpty())name=word;
        else if(ns.empty()){
            auto server=IP::parse(word.toStdString());
            if(!server||!server->usable())return d.append(usage);
            ns=*server;
        }else return d.append(usage);
    }
    if(!type||type==RT_PTR){
        if(auto ip=IP::parse(name.toStdString())){type=RT_PTR;name=reverse6(*ip);}
        else if(auto v4=Ipv4::parse(name.toStdString())){
            type=RT_PTR;name=QString("%1.%2.%3.%4.in-addr.arpa").arg(v4->octet(3)).arg(v4->octet(2)).arg(v4->octet(1)).arg(v4->octet(0));
        }
    }
    if(!type)type=RT_AAAA;
    if(name.isEmpty()||(name!="."&&!dnsValid(name.toStdString())))return d.append(usage);
    auto& t=d.ipv6->sockets();int zone=-1;
    auto r=t.resolver();
    if(ns.empty()){
        if(!r)return d.append("Укажите DNS-сервер IPv6 в настройках сетевой карты или после имени.");
        ns=r->first;zone=r->second;
    }
    auto peer=t.endpoint(ns,zone);
    if(!t.source(peer).v)return d.append("Нет маршрута IPv6 до DNS-сервера "+v6str(ns)+".");
    t.dns.server=peer;
    t.dns.lookup(name.toStdString(),type,[&d,name,ns,type](auto& answer){
        QStringList lines{"Сервер   "+v6str(ns)+(answer.tcp?"  TCP/53":"  UDP/53"),"Имя   "+name+"   "+qs(dnsType(type))};
        for(auto& rr:answer.records)
            lines<<qs(dnsType(rr.type))+"   "+qs(rr.text())+"   TTL "+QString::number(rr.ttl)+" с";
        if(answer.status!="NOERROR")lines<<qs(answer.message());
        d.append(lines.join('\n'));
    },stream,false,recurse);
    t.dns.server=r?t.endpoint(r->first,r->second):Ipv4();
}
void curl6(Device& d,QString command){
    const QString usage="curl -6 [-I | -i] [-r 0-127] http://[2001:db8::1]/ или https://portal.test";
    auto words=command.simplified().split(' ');QString url;http::Options opts;bool include=false;
    for(int i=1;i<words.size();++i){
        const auto& w=words[i];
        if(w=="-6")continue;
        if(w=="-I"||w=="--head")opts.head=include=true;
        else if(w=="-i"||w=="--include")include=true;
        else if((w=="-r"||w=="--range")&&i+1<words.size()){
            opts.range=words[++i].toStdString();
            if(opts.range.size()<2||opts.range.find_first_not_of("0123456789-")!=std::string::npos||
               std::count(opts.range.begin(),opts.range.end(),'-')!=1)return d.append(usage);
        }else if(!w.startsWith('-')&&url.isEmpty())url=w;
        else return d.append(usage);
    }
    QUrl u(url.contains("://")?url:"http://"+url);
    auto name=u.host().toStdString();auto literal=IP::parse(name);
    if(!u.isValid()||url.size()>2048||!u.userInfo().isEmpty()||(u.scheme()!="http"&&u.scheme()!="https")||
       (literal?!literal->usable():name.empty()||!dnsValid(name)||Ipv4::parse(name).has_value())||
       u.port(80)<1||u.port(80)>65535||(opts.head&&!opts.range.empty()))return d.append(usage);
    if(d.host()->webProxy.profile.is(proxy::Mode::Client))return d.append("Для этого профиля прокси требуется адрес IPv4.");
    auto get=[&d,u,name,opts,include](IP addr){
        auto path=u.path().isEmpty()?QString("/"):u.path(QUrl::FullyEncoded);
        if(u.hasQuery())path+="?"+u.query(QUrl::FullyEncoded);
        auto show=[&d,include](bool ok,const std::string& data){
            auto split=data.find("\r\n\r\n");
            auto start=ok&&!include&&split!=std::string::npos?split+4:0;
            d.append(qs(data.substr(start,16384))+(data.size()>start+16384?"\n…":""));
        };
        auto& t=d.ipv6->sockets();
        if(u.scheme()=="https"){
            d.applications()->browse(t.endpoint(addr),uint16_t(u.port(443)),name,path.toStdString(),
                [show](bool ok,const auto& data,const auto&){show(ok,data);},opts,&t.streams);
        }else t.get(addr,uint16_t(u.port(80)),name,path.toStdString(),show,opts,false);
    };
    if(literal)get(*literal);else resolveHost6(d,u.host(),get);
}
bool terminalSockets6(Device& d,QString command,const QStringList& words){
    if(words.isEmpty())return false;
    bool enabled=d.ipv6&&!d.ipv6->ports.empty();
    auto h=d.host();auto active=enabled?d.ipv6->activeSockets():nullptr;
    auto cmd=words.first();
    if(active&&cmd=="ipconfig"&&words.size()==2){
        if(words[1]=="/flushdns"){active->dns.cache.clear();return false;}
        if(words[1]=="/displaydns"){
            d.append("IPv4\n"+qs(h->dns.display())+"IPv6\n"+qs(active->dns.display()));return true;
        }
    }
    bool sixOnly=enabled&&h->targetFor().isZero();
    bool stat=(cmd=="netstat"||cmd=="ss")&&words.contains("-6");
    bool curl=cmd=="curl"&&(sixOnly||words.contains("-6")||command.contains('['));
    bool ns=cmd=="nslookup"&&(words.contains("-6")||words.last().contains(':')||
            (enabled&&!h->resolverAddress().v&&!Ipv4::parse(words.last().toStdString())&&d.ipv6->sockets().resolver()));
    if(!stat&&!curl&&!ns)return false;
    if(!enabled)d.append("Сначала включите IPv6 на сетевой карте.");
    else if(stat)d.append(qs(d.ipv6->sockets().state()));
    else if(curl)curl6(d,command);
    else lookup6(d,words);
    return true;
}
}
