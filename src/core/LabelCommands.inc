// Static label operations use a compact NetTracer syntax. The same API backs
// the graphical editor, the running configuration and .ntt round trips.
{
    auto domain=[&r](Args& a,Cli&)->std::string{
        if(a[0]=="no")return r.removeDomain(a.back())?"":"% Уберите интерфейсы, маршруты и метки этой VRF.\n";
        return r.labels.add(a.back())?"":"% Имя VRF — до 24 латинских букв, цифр или знаков - и _.\n";
    };
    c.add({"vrf","definition","<имя>"},"изолированная таблица IPv4",domain,true,configs);
    c.add({"ip","vrf","<имя>"},"создать VRF",domain,true,configs);
    auto assign=[&r](Args& a,Cli& cli)->std::string{
        if(cli.range.size()>1)return "% Выберите один интерфейс.\n";
        return r.changeDomain(cli.configIfIndex,a.front()=="no"?"":a.back())?"":"% Проверьте имя VRF, пересечение сетей и режим MPLS, NAT, DHCP или HSRP.\n";
    };
    c.add({"ip","vrf","forwarding","<имя>"},"назначить порт таблице",assign,true,onlyIf);
    c.add({"ip","vrf","forwarding"},"no ip vrf forwarding возвращает порт в общую таблицу",
          [assign](Args& a,Cli& cli)->std::string{return a.front()=="no"?assign(a,cli):invalid;},true,onlyIf);
    c.add({"vrf","forwarding","<имя>"},"выбрать VRF",assign,true,onlyIf);
    c.add({"ip","route","vrf","<имя>","<сеть>","<маска>","<узел>"},"маршрут в отдельной VRF",[&r](Args& a,Cli&)->std::string{
        int pos=a[0]=="no"?1:0;
        auto net=Ipv4::parse(a[4+pos]),mask=Ipv4::parse(a[5+pos]),hop=Ipv4::parse(a[6+pos]);
        if(!net||!mask||!hop||maskLength(*mask)<0)return invalid;
        mpls::Route entry{a[3+pos],{*net,maskLength(*mask)},*hop,{}};
        if(pos)return r.labels.routes.erase({entry.vrf,entry.prefix})?"":invalid;
        return r.labels.route(entry)?"":invalid;
    },true,configs);
    auto transport=[&r](Args& a,Cli& cli)->std::string{
        if(cli.range.size()>1)return "% Выберите один транспортный интерфейс.\n";
        bool on=a.front()!="no";
        if(!r.setLabels(cli.configIfIndex,on,on&&a.back()=="ip"))return "% Порт магистрали должен быть в общей таблице.\n";
        return {};
    };
    c.add({"mpls","ip"},"пересылка меток и обмен LDP",transport,true,onlyIf);
    c.add({"mpls","static"},"пересылка по статическим меткам",transport,true,onlyIf);
    c.add({"mpls","ldp","router-id","<IPv4>"},"постоянный идентификатор LDP",[&r](Args& a,Cli&)->std::string{
        auto ip=Ipv4::parse(a.back());if(!ip||!mpls::hostIp(*ip))return invalid;
        r.ldpId=a[0]=="no"?Ipv4{}:*ip;if(r.ldpChanged)r.ldpChanged();return {};
    },true,configs);
    auto push=[&r](Args& a,Cli&)->std::string{
        int off=a[0]=="no"?1:0;
        auto table=a[2+off]=="global"?"":a[2+off];
        auto net=Ipv4::parse(a[3+off]);auto prefix=integer(a[4+off],0,32);if(!net||prefix<0)return invalid;
        if(off)return r.labels.routes.erase({table,{*net,prefix}})?"":invalid;
        if(a.size()!=7)return invalid;
        auto hop=Ipv4::parse(a[5]);if(!hop)return invalid;
        mpls::Route route{table,{*net,prefix},*hop,{}};
        if(a[6].empty()||a[6].back()==',')return invalid;
        std::istringstream stack(a[6]);std::string value;
        while(std::getline(stack,value,',')){
            int label=integer(value,0,mpls::limit);
            if(label<0)return invalid;
            route.labels.push_back(uint32_t(label));
        }
        return !route.labels.empty()&&r.labels.route(route)?"":invalid;
    };
    c.add({"mpls","push","<VRF|global>","<сеть>","<префикс>"},"удалить правило через no mpls push",push,true,configs);
    c.add({"mpls","push","<VRF|global>","<сеть>","<префикс>","<узел>","<метки>"},"добавить верхнюю метку или стек через запятую",push,true,configs);
    auto lfib=[&r](Args& a,Cli&)->std::string{
        int offset=a[0]=="no"?1:0;int input=integer(a[2+offset],16,mpls::limit);
        if(input<0)return invalid;
        if(offset)return r.labels.labels.erase(uint32_t(input))?"":invalid;
        if(a.size()<5)return invalid;
        mpls::Binding b;b.input=uint32_t(input);
        if(a[3]=="deliver"){
            b.action=mpls::Binding::Deliver;b.vrf=a[4]=="global"?"":a[4];
        }else{
            b.action=a[3]=="pop"?mpls::Binding::Pop:mpls::Binding::Swap;
            auto next=Ipv4::parse(a.back());if(!next)return invalid;
            b.next=*next;
            if(a[3]=="swap"){
                auto v=integer(a[4],0,mpls::limit);if(v<0)return invalid;
                b.output=uint32_t(v);
            }
        }
        return r.labels.bind(b)?"":invalid;
    };
    c.add({"mpls","label","<метка>"},"удалить правило через no mpls label",lfib,true,configs);
    c.add({"mpls","label","<метка>","swap","<выход>","<узел>"},"заменить верхнюю метку",lfib,false,configs);
    c.add({"mpls","label","<метка>","pop","<узел>"},"снять метку и передать соседу",lfib,false,configs);
    c.add({"mpls","label","<метка>","deliver","<VRF|global>"},"передать пакет таблице IPv4",lfib,false,configs);
    c.add({"show","vrf"},"интерфейсы и маршруты VRF",[&r](Args&,Cli&){return r.showVrf();});
    c.add({"show","ip","vrf"},"интерфейсы и маршруты VRF",[&r](Args&,Cli&){return r.showVrf();});
    c.add({"show","ip","route","vrf","<имя>"},"изолированная таблица IPv4",[&r](Args& a,Cli&){return r.showVrf(a.back());});
    c.add({"show","mpls","forwarding-table"},"действия по входным меткам",[&r](Args&,Cli&){return r.forwardingLabels();});
    c.add({"show","mpls","ldp","neighbor"},"соседи LDP",[&r](Args&,Cli&){return r.ldpNeighbors?r.ldpNeighbors():std::string("Нет активных соседей LDP.\n");});
}
