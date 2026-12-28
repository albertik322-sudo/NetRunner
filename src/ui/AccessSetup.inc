namespace {
struct AccessEditor {
    Router& r;
    static QString scope(Ipv4 ip,Ipv4 wild){
        if(wild.isLimitedBroadcast())return {};
        if(!wild.v)return qs(ip.str());
        int bits=maskLength(Ipv4(~wild.v));
        return qs(ip.str())+(bits>=0?"/"+QString::number(bits):" "+qs(wild.str()));
    }
    static bool scope(QString raw,Ipv4& ip,Ipv4& wild){
        auto s=raw.simplified();
        if(s.isEmpty()||s=="*"||s.toLower()=="any"||s.toLower()=="все"){
            ip={};wild=Ipv4(0xffffffff);return true;
        }
        auto sep=s.contains('/')?'/':' ';
        auto parts=s.split(sep);
        if(parts.size()>2)return false;
        auto base=Ipv4::parse(parts[0].toStdString());if(!base)return false;
        wild=Ipv4();
        if(parts.size()==2){
            if(sep=='/'){
                int n=integer(parts[1].toStdString(),0,32);if(n<0)return false;
                wild=Ipv4(~maskBits(n));
            }else{
                auto mask=Ipv4::parse(parts[1].toStdString());if(!mask)return false;
                wild=*mask;
            }
        }
        ip=Ipv4(base->v&~wild.v);return true;
    }
    static QString readRule(const Map& v,bool extended,AclEntry& e){
        e.remark=str(v,"remark").simplified().toStdString();
        if(!e.remark.empty()){
            if(e.remark.find_first_of("?\r\n")!=std::string::npos||e.remark.size()>256||splitWords(e.remark).size()>54)
                return "Сократите комментарий и уберите вопросительные знаки.";
            return {};
        }
        if(!scope(str(v,"source"),e.src,e.srcWild))return "Укажите адрес источника, подсеть вида 10.1.0.0/24 или оставьте поле пустым.";
        if(!v.contains("permit")||v["permit"].typeId()!=QMetaType::Bool)return "Выберите действие правила.";
        e.permit=flag(v,"permit");e.log=flag(v,"log");
        if(!extended)return {};
        if(!scope(str(v,"destination"),e.dst,e.dstWild))return "Проверьте адрес назначения. Можно указать IPv4, сеть с префиксом или адрес с wildcard через пробел.";
        int proto=aclProtocolNumber(lower(str(v,"protocol").toStdString()));
        if(proto<0)return "Выберите протокол или введите его номер от 1 до 255.";
        e.proto=uint8_t(proto);
        auto tag=lower(str(v,"dscp").simplified().toStdString());
        if(!tag.empty()){
            if(tag.rfind("precedence ",0)==0){
                e.precedence=ds::precedence(tag.substr(11));
                if(e.precedence<0)return "Укажите precedence от 0 до 7.";
            }else{
                e.dscp=ds::parse(tag);
                if(e.dscp<0)return "Введите DSCP от 0 до 63, обозначение EF, AF41 или precedence 5.";
            }
        }
        if(proto==PROTO_ICMP&&!str(v,"icmp").isEmpty()){
            e.icmpType=aclIcmpNumber(lower(str(v,"icmp").toStdString()));
            if(e.icmpType<0)return "Проверьте тип ICMP.";
            if(!str(v,"code").isEmpty()){
                e.icmpCode=num(v,"code",-1);
                if(e.icmpCode<0||e.icmpCode>255)return "Код ICMP должен быть от 0 до 255.";
            }
        }
        if(proto==PROTO_TCP)e.established=flag(v,"established");
        auto port=[&](QString key,int& op,uint16_t& first,uint16_t& last){
            op=num(v,key+"Op",v.contains(key+"Op")?-1:0);
            if(!op)return true;
            if(op<1||op>5)return false;
            int n=num(v,key,-1),m=op==4?num(v,key+"End",-1):n;
            if(n<0||n>65535||m>65535||m<n||(op==2&&n==65535)||(op==3&&!n))return false;
            first=uint16_t(n);if(op==4)last=uint16_t(m);
            return true;
        };
        if(proto==PROTO_TCP||proto==PROTO_UDP){
            if(!port("sport",e.srcPortOp,e.srcPort,e.srcPort2)||!port("dport",e.dstPortOp,e.dstPort,e.dstPort2))
                return "Укажите порты от 0 до 65535 и проверьте границы диапазона.";
        }
        return {};
    }
    static Map probe(const Acl& list,const Map& v){
        AclFlow f;f.src=address(str(v,"source"));f.dst=address(str(v,"destination"));
        int proto=aclProtocolNumber(lower(str(v,"protocol").toStdString()));
        if(!f.src.v||!f.dst.v||proto<=0)return {{"error","Для пробы нужны IPv4 отправителя и получателя и конкретный протокол."}};
        f.proto=uint8_t(proto);
        auto tag=str(v,"dscp");
        if(!tag.isEmpty()&&(f.dscp=ds::parse(tag.toStdString()))<0)return {{"error","Укажите DSCP от 0 до 63 или обозначение, например EF."}};
        if(proto==PROTO_TCP||proto==PROTO_UDP){
            int sport=num(v,"sport",-1),dport=num(v,"dport",-1);
            if(sport<0||sport>65535||dport<0||dport>65535)return {{"error","Проверьте номера обоих портов."}};
            f.sport=uint16_t(sport);f.dport=uint16_t(dport);
            if(proto==PROTO_TCP)f.flags=flag(v,"ack")?TCP_ACK:TCP_SYN;
        }
        if(proto==PROTO_ICMP){
            f.icmpType=aclIcmpNumber(lower(str(v,"icmp").toStdString()));f.icmpCode=num(v,"code",0);
            if(f.icmpType<0||f.icmpCode<0||f.icmpCode>255)return {{"error","Проверьте тип и код ICMP."}};
        }
        auto result=list.check(f);
        int seq=result.index>=0?list.seq(result.index):0;
        return {{"permit",result.permit},{"sequence",seq},{"empty",result.empty},
                {"text",seq?qs(aclLine(list.entries[result.index],list.extended)):QString()}};
    }
    Map state(QString name,const Map& query)const{
        int k=r.findAcl(name.toStdString());
        if(!query.isEmpty()){
            if(k<0)return {};
            auto& list=r.acls[k];
            if(str(query,"mode")=="counters"){
                List hits;for(auto& e:list.entries)hits<<qulonglong(e.hits);
                return {{"hits",hits},{"implicitHits",qulonglong(list.implicitHits)}};
            }
            if(str(query,"mode")=="probe")return probe(list,query);
            return {};
        }
        QStringList names;
        for(auto& list:r.acls)if(!list.name.empty())names<<qs(list.name);
        if(names.empty())return {{"names",names}};
        if(k<0)k=r.findAcl(names.first().toStdString());
        auto& list=r.acls.at(k);
        List ports,entries;QStringList bound;
        for(int i=0;i<int(r.ports.size());++i){
            auto label=qs(r.ports[i]->name);
            Map port{{"name",label},{"ip",ipText(r.ifaces[i].ip)}};
            for(bool inbound:{true,false}){
                auto b=r.aclBind.find({i,inbound});
                if(b==r.aclBind.end())continue;
                port[inbound?"in":"out"]=qs(r.acls.at(b->second).name);
                if(b->second==k)bound<<label+(inbound?" · вход":" · выход");
            }
            ports<<port;
        }
        int filters=0,suggestion=-1;
        bool ambiguous=false;
        for(int i=0;i<int(list.entries.size());++i){
            auto& e=list.entries[i];
            int shadow=list.shadow(i);
            if(e.remark.empty()){
                ++filters;
                if(!e.srcWild.isLimitedBroadcast()&&shadow<0){
                    int j=r.direct(e.src);
                    if(j<0||(e.srcWild.v&r.ifaces[j].mask.v)||(suggestion>=0&&suggestion!=j)||r.isOwnAddress(e.src))
                        ambiguous=true;
                    else suggestion=j;
                }
            }
            entries<<Map{{"sequence",list.seq(i)},{"permit",e.permit},{"protocol",qs(aclProtocol(e.proto))},
                         {"source",scope(e.src,e.srcWild)},{"destination",scope(e.dst,e.dstWild)},
                         {"sportOp",e.srcPortOp},{"sport",e.srcPort},{"sportEnd",e.srcPort2},
                         {"dportOp",e.dstPortOp},{"dport",e.dstPort},{"dportEnd",e.dstPort2},
                         {"dscp",e.precedence>=0?"precedence "+QString::number(e.precedence):e.dscp>=0?qs(ds::name(e.dscp)):QString()},
                         {"established",e.established},{"log",e.log},{"remark",qs(e.remark)},
                         {"icmp",e.icmpType>=0?qs(aclIcmp(e.icmpType)):QString()},
                         {"code",e.icmpCode>=0?QString::number(e.icmpCode):QString()},
                         {"text",qs(aclLine(e,list.extended))},{"shadow",shadow>=0?list.seq(shadow):0}};
        }
        return {{"suggested",ambiguous||suggestion<0?QString():qs(r.ports[suggestion]->name)},{"names",names},{"name",qs(list.name)},{"extended",list.extended},{"entries",entries},{"ports",ports},
                {"bound",bound},{"nat",list.name==r.natList},{"filters",filters}};
    }
    QString change(const Map& v){
        auto name=str(v,"name").toStdString();int k=r.findAcl(name);
        QString action=str(v,"action");
        if(action=="create"){
            if(k>=0)return "Этот список уже существует.";
            int kind=aclKind(name);
            if(kind<0)return "Укажите имя без пробелов или допустимый номер ACL.";
            if(kind!=2&&kind!=int(flag(v,"extended")))return "Для стандартного списка подходят номера 1–99 и 1300–1999, для расширенного 100–199 и 2000–2699.";
            Acl list;list.name=name;list.extended=flag(v,"extended");
            if(kind!=2)list.number=integer(name,1,2699);
            if(flag(v,"echo")){
                auto from=address(str(v,"source")),to=address(str(v,"destination"));
                if(!list.extended||!from.v||!to.v||from==to)return "Для примера нужны расширенный ACL и два разных адреса IPv4.";
                AclEntry deny;deny.permit=false;deny.proto=PROTO_ICMP;deny.src=from;deny.dst=to;deny.dstWild={};deny.icmpType=8;
                AclEntry allow;allow.srcWild=Ipv4(0xffffffff);
                list.insert(deny);list.insert(allow);
            }
            if(r.storeAcl(std::move(list))<0)return "На маршрутизаторе уже 512 списков.";
            return {};
        }
        if(k<0)return "Список удалён. Выберите другой ACL.";
        auto& current=r.acls[k];
        if(action=="remove"){
            if(r.natList==name)return "Список выбирает адреса для NAT. Сначала измените правило трансляции.";
            for(auto& [b,i]:r.aclBind)if(i==k)return "Сначала снимите список со всех портов во вкладке «Порты».";
            r.removeAcl(k);return {};
        }
        if(action=="bind"){
            int i=portIndex(r,str(v,"port").toStdString());QString dir=str(v,"direction");
            if(i<0||(dir!="in"&&dir!="out"))return "Выберите порт и направление.";
            auto key=std::make_pair(i,dir=="in");
            auto it=r.aclBind.find(key);
            int old=it==r.aclBind.end()?-1:it->second;
            if(flag(v,"off")){
                if(old!=k)return "На порту выбран другой ACL.";
                r.aclBind.erase(it);
            }else{
                if(old>=0&&old!=k&&str(v,"replace")!=qs(r.acls[old].name))return "На порту уже действует другой ACL. Подтвердите его замену.";
                r.aclBind[key]=k;
            }
            return {};
        }
        if(action=="clear"){current.clearCounters();return {};}
        if(name==r.natList&&!flag(v,"aware"))return "Этот список также задаёт источники NAT. Подтвердите, что проверили влияние на трансляцию.";
        int seq=num(v,"sequence",0),i=current.findSequence(seq);
        if(seq&&(i<0||str(v,"before")!=qs(aclLine(current.entries[i],current.extended))))
            return "Порядок или содержание правил изменились. Откройте правило заново.";
        if(action=="move"){
            int step=num(v,"step");
            if(i<0||(step!=1&&step!=-1)||i+step<0||i+step>=int(current.entries.size()))return "Переместить правило в этом направлении нельзя.";
            int a=current.seq(i),b=current.seq(i+step);
            std::swap(current.entries[i],current.entries[i+step]);
            current.entries[i].sequence=a;current.entries[i+step].sequence=b;
        }else if(action=="delete"){
            if(i<0)return "Выберите правило.";
            current.entries.erase(current.entries.begin()+i);
        }else if(action=="save"){
            AclEntry e;
            if(auto error=readRule(v,current.extended,e);!error.isEmpty())return error;
            if(!str(v,"order").isEmpty()){
                e.sequence=num(v,"order",-1);
                if(e.sequence<=0)return "Задайте положительный номер правила или оставьте поле пустым.";
            }else if(i>=0)e.sequence=seq;
            auto next=current;
            if(i>=0)next.entries.erase(next.entries.begin()+i);
            if(!next.insert(e))return "Номер занят или превышен лимит правил. Укажите свободный номер от 1 до 2147483647.";
            if(i<0&&flag(v,"otherwise")&&!e.permit&&current.entries.empty()){
                AclEntry allow;allow.srcWild=Ipv4(0xffffffff);
                if(!next.insert(allow))return "Не хватает места для разрешающего правила.";
            }
            current=std::move(next);
        }else return "Выберите действие со списком.";
        return {};
    }
};
}
Map Device::accessInfo(QString name,const Map& query)const{
    auto r=router();return r?AccessEditor{*r}.state(name,query):Map{};
}
