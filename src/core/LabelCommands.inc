// Static label operations use a compact NetTracer syntax. The same API backs
// the graphical editor, the running configuration and .ntt round trips.
{
    auto domain=[&r](Args& a,Cli& cli)->std::string{
        if(a[0]=="no")return r.removeDomain(a.back())?"":"% Уберите интерфейсы, маршруты, метки и настройки VPNv4 этой VRF.\n";
        if(!r.labels.add(a.back()))return "% Имя VRF — до 24 латинских букв, цифр или знаков - и _.\n";
        cli.mode=Mode::Vrf;cli.context=a.back();return {};
    };
    c.add({"vrf","definition","<имя>"},"изолированная таблица IPv4",domain,true,configs);
    c.add({"ip","vrf","<имя>"},"создать VRF",domain,true,configs);
    constexpr int onlyVrf=1<<int(Mode::Vrf);
    c.add({"rd","<администратор:номер>"},"уникальный идентификатор маршрутов этой VRF",[&r](Args& a,Cli& cl)->std::string{
        auto rd=bgp::routeTag(a.back());
        if(!rd)return "% Проверьте RD. Пример 65000:101 или 10.1.1.1:101.\n";
        bgp::VpnPolicy rule;
        if(r.vpnPolicies.count(cl.context))rule=r.vpnPolicies.at(cl.context);
        rule.rd=*rd;
        return r.vpnConfigure(cl.context,&rule)?"":"% Выберите отдельный RD для каждой VRF на этом маршрутизаторе.\n";
    },false,onlyVrf);
    c.add({"rd"},"no rd отключает VPNv4 в этой VRF",[&r](Args& a,Cli& cl)->std::string{
        return a.front()=="no"&&r.vpnConfigure(cl.context,nullptr)?"":invalid;
    },true,onlyVrf);
    for(auto dir:{"import","export","both"})c.add({"route-target",dir,"<администратор:номер>"},"фильтр обмена маршрутами VPNv4",[&r](Args& a,Cli& cl)->std::string{
        auto target=bgp::routeTag(a.back());if(!target)return invalid;
        auto found=r.vpnPolicies.find(cl.context);
        if(found==r.vpnPolicies.end())return "% Сначала назначьте RD, например rd 65000:101.\n";
        auto next=found->second;
        auto edit=[&](bgp::Targets& set){if(a.front()=="no")set.erase(*target);else set.insert(*target);};
        auto& op=a[a.size()-2];
        if(op!="export")edit(next.imports);
        if(op!="import")edit(next.exports);
        return r.vpnConfigure(cl.context,&next)?"":"% Не больше 64 RT в каждом направлении.\n";
    },true,onlyVrf);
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
    auto ldpTimer=[&r](Args& a,Cli&)->std::string{
        bool reset=a.front()=="no";
        auto offset=reset?1:0;
        bool discovery=a[2+offset]=="discovery",period=discovery&&a[4+offset]=="interval";
        int value=reset?(period?5:discovery?15:30):integer(a.back(),period?1:3,65535);
        if(value<0)return invalid;
        (period?r.ldpHelloInterval:discovery?r.ldpHelloHold:r.ldpSessionHold)=uint16_t(value);
        if(r.ldpChanged)r.ldpChanged();
        return {};
    };
    c.add({"mpls","ldp","discovery","hello","interval","<сек>"},"период Hello по UDP",ldpTimer,true,configs);
    c.add({"mpls","ldp","discovery","hello","holdtime","<сек>"},"срок соседства от последнего Hello",ldpTimer,true,configs);
    c.add({"mpls","ldp","holdtime","<сек>"},"срок сессии без сообщений по TCP",ldpTimer,true,configs);
    auto resetTimer=[ldpTimer](Args& a,Cli& cli)->std::string{return a.front()=="no"?ldpTimer(a,cli):invalid;};
    c.add({"mpls","ldp","discovery","hello","interval"},"период по умолчанию",resetTimer,true,configs);
    c.add({"mpls","ldp","discovery","hello","holdtime"},"срок соседства по умолчанию",resetTimer,true,configs);
    c.add({"mpls","ldp","holdtime"},"срок сессии по умолчанию",resetTimer,true,configs);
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
