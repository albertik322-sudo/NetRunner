// OSPFv3 commands share the interface index and configuration context
// with IPv4. Process numbers are local, area and instance belong to a link.
if(router()&&cli){
    auto proc=ipv6?ipv6->ospf.get():nullptr;
    using Mode=Cli::Mode;
    bool running=proc&&proc->process;
    auto reject=[&](QString why){append("% "+why);return true;};
    if(text=="ipv6 ospf ?"||text=="show ipv6 ospf ?"||
       ((text=="?"||text=="help")&&cli->mode==Mode::Ospf6)){
        append("show ipv6 ospf [neighbor|database [external|inter-area-router|inter-area-prefix]|interface]\nshow ipv6 route ospf\n"
               "ipv6 router ospf <процесс>\n router-id <A.B.C.D>\n passive-interface <порт>\n"
               " area <область> stub\n area <область> default-cost <1–16777214>\n"
               " redistribute connected|static|bgp <AS> [metric <число>] [metric-type 1|2] [tag <число>]\n"
               " default-information originate [always] [metric <число>] [metric-type 1|2] [tag <число>]\n"
               "interface <порт>\n ipv6 enable\n ipv6 ospf <процесс> area <область> [instance <0–31>]\n"
               " ipv6 ospf network point-to-point|broadcast\n ipv6 ospf cost <1–65535>\n"
               " ipv6 ospf priority <0–255>\n ipv6 ospf hello-interval <секунды>\n"
               " ipv6 ospf dead-interval <секунды>\n ipv6 ospf retransmit-interval <секунды>");
        return true;
    }
    if(words.mid(0,3)==QStringList{"show","ipv6","ospf"}){
        if(!running){append("OSPFv3 выключен. Для запуска введите ipv6 router ospf 1 в режиме настройки.");return true;}
        auto view=process6(*this,true);
        QStringList result{"OSPFv3 "+str(view,"process")+"    Router ID "+str(view,"routerId")};
        auto part=words.value(3);
        if(part=="neighbor"||part=="neighbors"){
            for(auto raw:view["neighbors"].toList()){
                auto v=raw.toMap();
                result<<str(v,"id")+"   "+str(v,"state")+"/"+str(v,"role")+"   "+str(v,"port")+
                        "   Dead "+str(v,"seconds")+" с\n  "+str(v,"address")+"   ID "+str(v,"ifId");
            }
            if(result.size()==1)result<<"Пока нет соседей. Проверьте show ipv6 ospf interface.";
        }else if(part=="interface"){
            for(auto raw:view["lines"].toList()){
                auto v=raw.toMap();
                result<<str(v,"port")+"   "+str(v,"role")+"   Area "+str(v,"area")+"   Cost "+str(v,"actualCost")+
                        "   Instance "+str(v,"instance")+"\n  Hello "+str(v,"hello")+"   Dead "+str(v,"dead")+"   "+str(v,"address");
                if(flag(v,"stub"))result<<"  Stub   default-cost "+str(v,"defaultCost");
                if(!str(v,"dr").isEmpty())result<<"  DR "+str(v,"dr")+"   BDR "+str(v,"bdr");
                if(!str(v,"note").isEmpty())result<<"  "+str(v,"note");
            }
        }else if(part=="database"){
            auto filter=words.value(4);
            if(words.size()>5||(!filter.isEmpty()&&filter!="external"&&filter!="inter-area-router"&&filter!="inter-area-prefix"))
                return reject("Введите show ipv6 ospf database [external|inter-area-router|inter-area-prefix].");
            int matches=0;
            for(auto& [key,lsa]:proc->database){
                if(filter=="external"&&key.type!=v6::o6::externalType)continue;
                if(filter=="inter-area-router"&&key.type!=v6::o6::asbrType)continue;
                if(filter=="inter-area-prefix"&&key.type!=v6::o6::interType)continue;
                if(++matches>256)continue;
                auto v=databaseRow6(*proc,key,lsa,*this);
                result<<str(v,"area")+"   "+str(v,"type")+"   "+str(v,"id")+"   "+str(v,"router")+"   0x"+
                        str(v,"seq")+"   "+str(v,"age")+" с   "+str(v,"port");
                if(v.contains("description"))result<<"  "+str(v,"description");
            }
            result.insert(1,"LSA   "+QString::number(matches)+"   Область  Тип  ID  Источник  Seq  Возраст");
            if(matches>256)result<<"Показаны первые 256 записей.";
        }else if(part.isEmpty()){
            for(auto [area,cost]:proc->stubs()){
                auto name="  area "+QString::number(area);
                result<<name+" stub"<<name+" default-cost "+QString::number(cost);
            }
            auto current=exportsView6(*proc);
            for(auto it=current.begin();it!=current.end();++it){
                auto row=it.value().toMap();auto asn=str(row,"asn");
                result<<"  "+(it.key()=="default"?QString("default-information originate"):("redistribute "+it.key()))+
                    (asn.isEmpty()?QString{}:" "+asn)+(flag(row,"always")?" always":"")+
                    " metric "+str(row,"metric")+" metric-type "+str(row,"type")+
                    (row.contains("tag")?" tag "+str(row,"tag"):QString{});
            }
            result<<"Full   "+str(view,"full")+"    LSA   "+str(view,"total")+"    Пути   "+str(view,"paths")+
                    "\nРасчёты SPF   "+str(view,"spf")+"    Повторы   "+str(view,"retry");
        }else return reject("Введите show ipv6 ospf ? для списка команд.");
        append(result.join('\n'));return true;
    }
    if(cli->config()){
        bool undo=first=="no";auto w=words.mid(undo?1:0);
        if(w.mid(0,3)==QStringList{"ipv6","router","ospf"}){
            if(w.size()!=4)return reject("Укажите номер процесса OSPFv3.");
            bool ok=false;int number=w[3].toInt(&ok);
            if(!ok||number<1||number>65535)return reject("Номер процесса OSPFv3 от 1 до 65535.");
            if(running&&number!=proc->process)return reject("На узле уже работает другой процесс OSPFv3.");
            auto err=configure6({{"action","ospf"},{"scope","process"},{"process",number},{"remove",undo}});
            if(!err.isEmpty())return reject(err);
            cli->mode=undo?Mode::Config:Mode::Ospf6;return true;
        }
        if(cli->mode==Mode::Ospf6&&w.value(0)=="router-id"){
            if(!running)return reject("Сначала запустите процесс OSPFv3.");
            if(w.size()!=2||undo)return reject("Укажите уникальный Router ID, например 1.1.1.1.");
            return apply({{"action","ospf"},{"scope","process"},{"routerId",w[1]}});
        }
        if(cli->mode==Mode::Ospf6&&w.value(0)=="area"){
            if(!running)return reject("Сначала запустите процесс OSPFv3.");
            auto area=Router::parseArea(w.value(1).toStdString());
            if(!area)return reject("Укажите номер области, например 10 или 0.0.0.10.");
            if(!*area)return reject("Магистральную область 0 нельзя сделать тупиковой.");
            auto values=stubsView6(*proc);auto key=QString::number(*area);
            if((undo&&w.size()==2)||(w.size()==3&&w[2]=="stub")){
                if(undo)values.remove(key);else if(!values.contains(key))values[key]=1;
            }else if(w.value(2)=="default-cost"&&w.size()==(undo?3:4)){
                if(!values.contains(key))return reject("Сначала задайте area "+key+" stub.");
                if(undo)values[key]=1;else values[key]=w[3];
            }else return reject("Введите area "+key+" stub или area "+key+" default-cost <1–16777214>.");
            return apply({{"action","ospf"},{"scope","process"},{"stubs",values}});
        }
        if(cli->mode==Mode::Ospf6&&(w.value(0)=="redistribute"||w.value(0)=="default-information")){
            if(!running)return reject("Сначала запустите процесс OSPFv3.");
            bool def=w[0]=="default-information";
            auto key=def?QString("default"):w.value(1);
            if((def&&w.value(1)!="originate")||(!def&&key!="bgp"&&key!="connected"&&key!="static"))
                return reject("Введите redistribute connected, redistribute static, redistribute bgp <AS> или default-information originate.");
            Map values=exportsView6(*proc);int pos=2;Map row;
            if(key=="bgp"){
                if(!w.value(pos).size())return reject("Укажите номер локальной AS BGP.");
                row["asn"]=w[pos++];
            }
            if(undo){
                if(pos!=w.size()||!values.contains(key)||(key=="bgp"&&str(values[key].toMap(),"asn")!=str(row,"asn")))
                    return reject("Проверьте источник. Текущие параметры видны в show ipv6 ospf.");
                values.remove(key);
            }else{
                while(pos<w.size()){
                    QString option=w[pos++];
                    if(def&&option=="always"&&!row.contains(option)){row[option]=true;continue;}
                    if(option=="metric-type")option="type";
                    else if(option!="metric"&&option!="tag")return reject("Укажите metric, metric-type или tag.");
                    if(pos>=w.size()||row.contains(option))return reject("Укажите значение параметра один раз.");
                    row[option]=w[pos++];
                }
                values[key]=row;
            }
            return apply({{"action","ospf"},{"scope","process"},{"exports",values}});
        }
        bool passive=cli->mode==Mode::Ospf6&&w.value(0)=="passive-interface";
        if(passive||w.mid(0,2)==QStringList{"ipv6","ospf"}){
            if(!passive&&(cli->mode!=Mode::ConfigIf||cli->range.size()>1))return reject("Выберите один интерфейс.");
            int i=passive?resolvePort6(*this,{{"port",w.value(1)}}):cli->configIfIndex;
            if(i<0||i>=int(node->ports.size()))return reject("Проверьте имя интерфейса.");
            bool active=running&&proc->lines.count(i);
            Map cfg=line6(active?proc->lines.at(i).cfg:O6::Config{},i);
            cfg["action"]="ospf";cfg["scope"]="port";
            auto key=w.value(2);
            if(w.value(3)=="area"&&!passive){
                if(w.size()!=5&&(w.size()!=7||w[5]!="instance"))return reject("Введите ipv6 ospf 1 area 0.");
                auto area=Router::parseArea(w[4].toStdString());
                bool ok=false;int number=key.toInt(&ok);
                if(!ok||number<1||number>65535||!area)return reject("Проверьте номер процесса и области OSPFv3.");
                if(running&&number!=proc->process)return reject("Укажите номер работающего процесса OSPFv3.");
                if(undo&&(!active||proc->lines.at(i).cfg.area!=*area))return reject("Порт не входит в эту область.");
                cfg["area"]=w[4];cfg["process"]=number;cfg["remove"]=undo;
                if(w.size()==7)cfg["instance"]=w[6];
            }else if(!active)return reject("Включите IPv6 и укажите область порта командой ipv6 ospf 1 area 0.");
            else if(passive&&w.size()==2)cfg["passive"]=!undo;
            else if(key=="network"&&((undo&&w.size()==3)||(w.size()==4&&(w[3]=="broadcast"||w[3]=="point-to-point")))){
                cfg["point"]=!undo&&w.value(3)=="point-to-point";
            }else if(undo&&!passive&&w.size()==2)cfg["remove"]=true;
            else{
                auto name=Map{{"cost","cost"},{"priority","priority"},{"hello-interval","hello"},
                    {"dead-interval","dead"},{"retransmit-interval","retry"},{"instance","instance"}}.value(key).toString();
                if(name.isEmpty()||w.size()!=(undo?3:4))return reject("Введите ipv6 ospf ? для списка команд.");
                if(undo)cfg[name]=line6({},i)[name];else cfg[name]=w[3];
            }
            return apply(cfg);
        }
    }
}
