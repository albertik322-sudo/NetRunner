// Persist only the operator's intent. Delegated addresses and their routes
// must be reacquired over the network when loading a saved project.
QString parsePool6(const Map& o,v6::Config& c){
    auto range=str(o,"pdPool").trimmed();
    if(range.isEmpty())return {};
    auto network=IP::parse(range.section('/',0,0).toStdString());
    bool ok=false;auto bits=range.section('/',1).toInt(&ok);
    if(!network||!ok)return "Укажите сеть целиком, например 2001:db8:500::/48.";
    c.pdPool={*network,bits,num(o,"pdLength",-1)};
    if(!c.pdPool.valid())return "Укажите сеть /32…/64 без номера узла. В пуле должно быть от 1 до 4096 блоков.";
    return {};
}
QString parsePrefix6(const Map& o,v6::Config& c,bool router){
    if(c.mode==v6::Off)return {};
    c.pdName=str(o,"pdName").trimmed().toUpper().toStdString();
    c.pdFrom=str(o,"pdFrom").trimmed().toUpper().toStdString();
    c.pdGuard=flag(o,"pdGuard");
    if(!router&&(!c.pdName.empty()||!c.pdFrom.empty()||c.pdGuard||!str(o,"pdPool").isEmpty()))
        return "Выдачу и получение блока настраивают на порту маршрутизатора.";
    if(!router)return {};
    auto err=parsePool6(o,c);if(!err.isEmpty())return err;
    if(c.pdPool.enabled())c.lifetime=uint32_t(num(o,"lifetime",3600));
    if(!c.pdName.empty()){
        c.pdHint=o.contains("pdHint")?num(o,"pdHint",-1):56;
        if(c.mode!=v6::Automatic&&c.mode!=v6::Managed)
            return "Для запроса блока выберите внешний порт DHCPv6-PD.";
    }
    if(!c.pdFrom.empty()){
        bool ok=false;auto index=str(o,"pdIndex").toUInt(&ok);
        if(!ok)return "Номер подсети нужно ввести в десятичной записи, начиная с нуля.";
        c.pdIndex=index;c.advertise=v6::Slaac;
        if(!str(o,"dns").isEmpty()){
            auto dns=IP::parse(str(o,"dns").toStdString());
            if(!dns||!dns->usable()||dns->local())return "Укажите адрес DNS, доступный во внутренней сети.";
            c.dns=*dns;
        }
    }
    return {};
}
void prefixSettings(Map& m,const v6::Config& c){
    if(c.pdPool.valid()){
        m["pdPool"]=qs(c.pdPool.str());m["pdLength"]=c.pdPool.length;
    }
    if(c.pdGuard)m["pdGuard"]=true;
    if(!c.pdName.empty()){m["pdName"]=qs(c.pdName);m["pdHint"]=c.pdHint;}
    if(!c.pdFrom.empty()){m["pdFrom"]=qs(c.pdFrom);m["pdIndex"]=qint64(c.pdIndex);}
}
List prefixBindings(const v6::Bindings& p,Ns now,int limit=256){
    List leases;
    for(auto& [key,v]:p.prefixes){
        if((v.expires&&v.expires<=now)||v.id.size()<4)continue;
        QByteArray raw(reinterpret_cast<const char*>(v.id.data()),int(v.id.size()-4));
        leases<<Map{{"block",v6str(key.first)+"/"+QString::number(key.second)},{"hop",v6str(v.via)},
            {"duid",QString::fromLatin1(raw.toHex(':'))},{"iaid",qint64(rd32(v.id.data()+v.id.size()-4))},
            {"seconds",v.expires?qint64((v.expires-now+SEC-1)/SEC):-1},{"offer",v.offered}};
        if(leases.size()>=limit)break;
    }
    return leases;
}
QStringList prefixLines(const QString& port,const v6::Bindings& p,Ns now){
    QStringList lines;
    for(auto row:prefixBindings(p,now,4096)){
        auto item=row.toMap();
        lines<<port+"  IA_PD  "+str(item,"block")+(str(item,"hop").isEmpty()?"":"  via "+str(item,"hop"))+
               "  "+str(item,"seconds")+" с"+(flag(item,"offer")?"  предложение":"")+
               "\n  DUID  "+str(item,"duid")+"  IAID  "+str(item,"iaid");
    }
    return lines;
}
