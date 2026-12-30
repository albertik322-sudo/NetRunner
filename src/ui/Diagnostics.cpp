#include "Network.h"
#include "NatSourceAdvice.h"
#include "Domains.h"
#include "Ospf6.h"
#include <QSet>

List Network::issues(){
    List list;
    auto add=[&](int id,QString headline,QString fix,QString section="config",QString port="",int severity=2,QString part="",QString extra="",QString protocol=""){
        if(list.size()<150)list<<Map{{"id",id},{"name",get(id)?get(id)->name():QString("Линия")},{"title",headline},{"fix",fix},{"section",section},{"port",port},{"severity",severity},{"part",part},{"extra",extra},{"protocol",protocol}};
    };
    if(devices.empty()){
        add(0,"Схема пуста","Перетащите ПК из левой панели или откройте готовую сеть.","library","",1);
        return list;
    }
    for(auto& [id,c]:cables)if(!c.link->signal){
        add(id,get(c.a)->name()+" ↔ "+get(c.b)->name()+" · линия отключена",
            "Выберите кабель и нажмите «Восстановить линию». Настройки портов сохранены.","wire");
    }else if(!c.link->reach()){
        add(id,"Превышено ограничение 100 м","Включён контроль длины витой пары. Разделите линию коммутатором или проверьте длину в свойствах кабеля.","wire");
    }else if(!c.link->air){
        const auto a=c.link->end[0],b=c.link->end[1];
        if(c.link->profile.mismatch()){
            const auto half=get(a->halfDuplex()?c.a:c.b),full=get(a->halfDuplex()?c.b:c.a);
            add(id,"Режимы дуплекса не совпадают",
                half->name()+" ждёт свободной линии, а "+full->name()+" может начать передачу в любой момент. В «Параметрах линии» выберите полный дуплекс с обеих сторон.","wire");
        }
        const auto overflow=[](Port* p){return p->txDrops>p->earlyDrops+p->retryDrops;};
        if(overflow(a)||overflow(b))
            add(id,"Очередь порта переполнялась","На "+qs((overflow(a)?a:b)->name)+" закончились места в очереди. Проверьте согласованную скорость и уменьшите нагрузку.","wire","",1);
        if(a->earlyDrops||b->earlyDrops)
            add(id,"RED отбрасывал кадры","Очередь накапливалась слишком быстро. Сравните скорость портов. При поддержке ECN часть потерь можно заменить сигналом о перегрузке.","wire","",1);
        if((a->rxErrors||b->rxErrors)&&c.link->profile.berExponent&&!c.link->profile.mismatch())
            add(id,"Ошибки приёма Ethernet","Часть кадров отброшена при проверке FCS. Откройте «Параметры линии» и проверьте выбранный уровень помех.","wire");
    }
#include "CheckDomains.inc"
    std::map<Ipv4,int> assigned;
    std::map<v6::Address,int> assigned6;
    std::map<Node*,int> byNode;
    for(auto& [id,d]:devices){
        byNode[d.node.get()]=id;
        if(d.node->powered&&d.ipv6)for(const auto& [i,port]:d.ipv6->ports){
            if(bgp::global6(port.cfg.ip))assigned6.emplace(port.cfg.ip,id);
            for(const auto& a:port.addresses)if(a.ready()&&bgp::global6(a.ip))assigned6.emplace(a.ip,id);
        }
        auto record=[&](Ipv4 ip,QString port,int n){
            if(!ip.v||!d.node->powered)return;
            auto seg=lan[{id,n}];
            auto key=std::make_pair(seg,ip);
            if(seg&&seen.count(key)){
                add(id,"Адрес "+ipText(ip)+" повторяется","Этот же адрес у "+get(seen.at(key))->name()+". Выберите свободный адрес в той же подсети.","config",port,2,"ip");
            }else if(seg)seen[key]=id;
            assigned.emplace(ip,id);
        };
        if(auto h=d.host())for(int i=0;i<h->adapterCount();++i)record(h->adapter(i).ip,qs(h->nic(i).name),i);
        if(auto r=d.router())for(int i=0;i<int(r->ifaces.size());++i)record(r->ifaces[i].ip,qs(r->ports[i]->name),-1-i);
    }
#include "CheckLabels.inc"
#include "CheckOspf.inc"
    // A real, direct link is evidence of the intended neighbour. Do not
    // guess pairings by address across potentially disjoint VLANs or VPNs.
    for(const auto& [_,line]:cables){
        auto left=get(line.a),right=get(line.b);
        auto a=left->router(),b=right->router();
        if(!a||!b||!line.link->signal||!line.link->reach())continue;
        int i=a->ifIndexOf(*line.link->end[0]),j=b->ifIndexOf(*line.link->end[1]);
        if(i<0||j<0||!a->online(i)||!b->online(j))continue;
        auto& local=a->ifaces[i];auto& remote=b->ifaces[j];
        if(!local.ip.v||!remote.ip.v)continue;
        auto protocol=[&](QString kind,QString label,QString fix){
            if(list.size()>=150)return;
            add(line.a,kind.toUpper()+" · "+label,fix+" Второй конец линии у "+right->name()+" "+qs(b->ports[j]->name)+".","protocols",qs(a->ports[i]->name));
            auto m=list.last().toMap();m["protocol"]=kind;m["part"]="ports";list.last()=m;
        };
        bool matching=a->direct(remote.ip)==i&&b->direct(local.ip)==j;
        auto area=a->areaFor(i,a->ospfNetworks),other=b->areaFor(j,b->ospfNetworks);
        bool adjacency=a->ospfId&&b->ospfId&&area&&other&&!a->passiveOspf.count(i)&&!b->passiveOspf.count(j);
        bool peers=a->eigrpLink(i)&&b->eigrpLink(j);
        if(!matching&&(adjacency||peers)){
            add(line.a,"Адреса соседей из разных подсетей","Сверьте маску и IPv4 на обоих концах линии. У "+right->name()+" "+ipText(remote.ip)+"/"+QString::number(remote.prefixLen)+".","config",qs(a->ports[i]->name));
            continue;
        }
        if(adjacency){
            if(local.mask!=remote.mask)add(line.a,"OSPF · разные маски","Для обмена Hello укажите одинаковые маски на обоих концах линии. У "+right->name()+" префикс /"+QString::number(remote.prefixLen)+".","config",qs(a->ports[i]->name));
        }
        if(peers&&a->eigrpAs!=b->eigrpAs)
            protocol("eigrp","разные номера AS","Для соседства номера AS должны совпадать. Сейчас выбраны "+QString::number(a->eigrpAs)+" и "+QString::number(b->eigrpAs)+".");
        if(peers&&a->eigrpAs==b->eigrpAs)for(auto router:{a,b}){
            int index=router==a?i:j;
            auto ti=router->eigrpTimers(index);
            if(ti.hold>ti.hello||list.size()>=150)continue;
            add(router==a?line.a:line.b,"EIGRP · короткий Hold",
                "На этом порту Hello уходит раз в "+QString::number(ti.hello)+" с, а сосед ждёт всего "+QString::number(ti.hold)+
                " с. Он может потерять маршрут. В разделе «Метрика и таймеры» поставьте Hold больше Hello, обычно втрое.",
                "protocols",qs(router->ports[index]->name));
            auto m=list.last().toMap();m["protocol"]="eigrp";m["part"]="ports";list.last()=m;
        }
    }
    std::map<Ipv4,int> virtuals;
    for(auto& [id,d]:devices)if(auto r=d.router();r&&r->powered){
        for(auto& [num,t]:r->tunnels){
            auto& c=t.cfg;if(!c.enabled)continue;
            auto problem=[&](QString summary,QString fix){
                if(list.size()>=150)return;
                add(id,"Tunnel"+QString::number(num)+" · "+summary,fix,"protocols");
                auto m=list.last().toMap();m["protocol"]="tunnel";m["part"]="tunnel";m["extra"]=QString::number(num);list.last()=m;
            };
            int peerId=assigned.count(c.endpoint)?assigned[c.endpoint]:0;
            // A public endpoint may be the provider's PAT address. Resolve
            // the actual peer by its declared identity and mirror selectors.
            for(auto& [otherId,other]:devices)if(otherId!=id&&other.router()&&other.router()->powered){
                for(auto& [_,back]:other.router()->tunnels)
                    if(back.cfg.publicIp.v&&back.cfg.publicIp==c.endpoint&&back.cfg.endpoint==c.identity()&&
                       back.cfg.local==c.remote&&back.cfg.remote==c.local)peerId=otherId;
            }
            auto peer=peerId?get(peerId)->router():nullptr;
            if(t.iface>=0&&!r->ports.at(t.iface)->up)problem("порт отключён","Включите Tunnel"+QString::number(num)+" в разделе портов или командой no shutdown.");
            else if(t.iface>=0&&r->eng&&t.state.retryAt>r->eng->now())
                problem("рекурсия GRE","Направьте трафик к "+ipText(c.endpoint)+"/32 через шлюз провайдера. Таймер даст линии включиться после пересчёта.");
            else if(!r->tunnelOnline(c))problem("внешний путь недоступен","Проверьте адрес "+ipText(c.source)+" и маршрут до "+ipText(c.endpoint)+".");
            else if(!peer)problem("нет второго конца","Нужен включённый маршрутизатор с адресом "+ipText(c.endpoint)+".");
            else{
                bool pair=false,enabled=false;
                for(auto& [_,u]:peer->tunnels)if(c.matches(u.cfg)){pair=true;enabled|=u.cfg.enabled&&(u.iface<0||peer->ports.at(u.iface)->up);}
                if(!pair)problem("нет парной настройки","В "+get(peerId)->name()+" поменяйте местами сети, адреса и порты. Номер пары и профиль должны совпадать.");
                else if(!enabled)problem("сосед выключил туннель","Откройте настройки VPN на "+get(peerId)->name()+" и включите туннель.");
                else if(!t.state.issue.empty())problem("потери",qs(t.state.issue));
                else if(!c.clamp&&c.mtu<1500&&list.size()<150){
                    add(id,"Tunnel"+QString::number(num)+" · размер сегментов TCP","MTU туннеля "+QString::number(c.mtu)+" байт. Обычно размер подбирается по ICMP. Если большие страницы зависают, проверьте ip unreachables со стороны сервера или включите ограничение TCP MSS.","protocols","",1);
                    auto m=list.last().toMap();m["protocol"]="tunnel";m["part"]="mss";m["extra"]=QString::number(num);list.last()=m;
                }
            }
        }
        QString bgpTarget;
        auto bgpIssue=[&](QString label,QString fix,QString part={}){
            if(list.size()>=150)return;
            add(id,"BGP · "+label,fix,"protocols");
            auto issue=list.last().toMap();issue["protocol"]="bgp";issue["part"]=part.isEmpty()?(bgpTarget.isEmpty()?"networks":"peer"):part;issue["extra"]=bgpTarget;list.last()=issue;
        };
        if(r->bgpAs&&!r->bgpRid().v)
            bgpIssue("задайте Router ID","Без IPv4 на портах укажите отдельный номер. Например, 192.0.2.1 для первого узла и 192.0.2.2 для второго. Назначать их портам не нужно.","process");
        for(auto& [addr,p]:r->bgpPeers){
            bgpTarget=ipText(addr);
            int peerId=addr.native()?(assigned6.count(addr.ip6)?assigned6.at(addr.ip6):0):
                (assigned.count(addr.ip)?assigned.at(addr.ip):0);
            auto peer=peerId?get(peerId)->router():nullptr;
            if(p.capabilityBlocked)bgpIssue("нет общего семейства IPv6",qs(p.session.reason),"sessions");
            else if(p.limitReached)bgpIssue("превышен лимит сетей от "+ipText(addr),"Уменьшите число объявлений на соседнем узле или увеличьте лимит в политике соседа. Затем перезапустите сеанс.");
            else if(!p.inbound.empty()&&!r->bgpFilters.count(p.inbound))bgpIssue("нет входного списка "+qs(p.inbound),"Создайте список во вкладке «Фильтры». Пока список отсутствует, все пути от "+ipText(addr)+" отклоняются.");
            else if(!p.outbound.empty()&&!r->bgpFilters.count(p.outbound))bgpIssue("нет выходного списка "+qs(p.outbound),"Создайте список во вкладке «Фильтры». Сейчас сосед "+ipText(addr)+" не получает объявления.");
            else if(p.ipv6&&((!p.inbound6.empty()&&!r->bgp6Filters.count(p.inbound6))||(!p.outbound6.empty()&&!r->bgp6Filters.count(p.outbound6))))
                bgpIssue("нет списка IPv6","Откройте «Фильтры» → IPv6 и создайте список, выбранный для "+ipText(addr)+".");
            else if(addr.native()&&!p.ipv6)bgpIssue("выключен обмен IPv6","Нажмите «Обновить соседа» для "+bgpTarget+". В CLI используйте address-family ipv6 unicast и neighbor "+bgpTarget+" activate.");
            else if(!peer)bgpIssue(ipText(addr)+" не найден","Проверьте питание соседа и адрес на его порту.");
            else if(p.asn!=peer->bgpAs)bgpIssue("не совпадает AS соседа",peer->bgpAs?
                "На "+get(peerId)->name()+" настроена AS "+QString::number(peer->bgpAs)+". Сверьте её с настройкой соседа "+ipText(addr)+".":"На "+get(peerId)->name()+" ещё не настроен BGP.");
            else if(p.asn==r->bgpAs&&r->bgpRid()==peer->bgpRid())bgpIssue("совпали Router ID","Укажите разные идентификаторы на этом устройстве и у соседа "+ipText(addr)+".");
            else if(auto src=r->bgpLocal(addr,p.asn==r->bgpAs);!src.present())
                bgpIssue("нет пути к "+ipText(addr),p.asn==r->bgpAs||p.routed()?
                    "Проверьте исходный порт и добавьте маршрут до соседа через статику или внутренний протокол. Одного маршрута по умолчанию недостаточно.":
                    "Для прямого соединения укажите адрес в той же подсети. Если между вами есть маршрутизатор, задайте число переходов eBGP с обеих сторон.");
            else if(!peer->bgpPeers.count(src))bgpIssue("нет обратной настройки","В списке соседей "+get(peerId)->name()+" нужен адрес "+ipText(src)+" с AS "+QString::number(r->bgpAs)+".");
            else if(p.ipv6&&!peer->bgpPeers.at(src).ipv6)
                bgpIssue("IPv6 не согласован","На "+get(peerId)->name()+" откройте соседа "+ipText(src)+" и включите обмен IPv6.");
            else if(p.ipv6&&p.asn!=r->bgpAs&&r->bgpRequirePolicy&&(p.inbound6.empty()||p.outbound6.empty()))
                bgpIssue("нет явной политики IPv6","В настройках "+ipText(addr)+" задайте оба списка IPv6. Для IPv4 применяются отдельные правила.");
            else if(p.passive&&peer->bgpPeers.at(src).passive)bgpIssue("оба соседа ждут подключения","Выключите пассивный режим хотя бы на одном маршрутизаторе.");
            else if(p.gtsm&&p.ttlDrops&&p.session.state!=bgp::Established)bgpIssue(addr.native()?"Hop Limit ниже порога":"TTL ниже порога","Убедитесь, что оба соседа используют TTL Security. Проверьте число переходов. Для прямого соединения укажите 1, через один маршрутизатор 2.");
            else if(!addr.native()&&r->bgpRequirePolicy&&p.asn!=r->bgpAs&&(p.inbound.empty()||p.outbound.empty()))
                bgpIssue("нет явной политики для "+ipText(addr),"Назначьте "+QString(p.inbound.empty()?"входной":"выходной")+" список. В строгом режиме каждое направление должно быть разрешено отдельно.");
            else if(p.session.state!=bgp::Established&&!p.session.reason.empty()&&engine.now()>5*SEC)bgpIssue(ipText(addr)+" не отвечает",qs(p.session.reason));
            else for(auto& [key,path]:p.session.received)if(r->bgpPermits(p,key,true)&&!r->bgpGateway(path.next,p.asn==r->bgpAs||p.routed()).v){
                bgpIssue("недоступен NEXT_HOP",qs(bgp::label(key))+" получена от "+ipText(addr)+". Проверьте путь к "+ipText(path.next)+" или включите next-hop-self на стороне iBGP.");break;
            }
            if(p.session.ipv6)for(auto& [key,path]:p.session.received6)if(r->bgp6Permits(p,key,true)&&!r->bgp6Table.count(key)){
                bool resolved=false;auto why=r->bgp6Why(key,addr,&resolved);
                if(!resolved){
                    bgpIssue("недоступен NEXT_HOP IPv6",qs(key.str())+" от "+ipText(addr)+". "+qs(why),"paths6");
                    break;
                }
            }
        }
        bgpTarget.clear();
        if(!r->bgp6Networks.empty()){
            std::set<bgp::Prefix6> present;
            if(r->bgp6Inventory)for(auto& route:r->bgp6Inventory())present.insert({route.network,route.bits});
            for(auto& key:r->bgp6Networks)if(!present.count(key))
                bgpIssue(qs(key.str())+" не объявляется","Включите IPv6 и пересылку. Сверьте префикс порта или маршрута с объявлением BGP.","networks6");
        }
        for(auto key:r->bgpNetworks)if(!r->bgpOriginates(key))
            bgpIssue(qs(bgp::label(key))+" не объявляется","Нужен подключённый или изученный вне BGP маршрут с той же сетью и длиной префикса. Проверьте линию и маску.");
        for(const auto& [key,g]:r->standby){
            auto name=qs(r->ports[key.first]->name);
            if(!g.vip.v||!r->standbyUsable(key.first,g)){
                add(id,name+" · группа HSRP не работает","Проверьте линию и адрес шлюза. Он должен принадлежать подсети этого порта.","protocols",name,2,"group","","hsrp");
                continue;
            }
            if(assigned.count(g.vip))add(id,"Конфликт с виртуальным IP","Адрес "+ipText(g.vip)+" занят устройством "+get(assigned.at(g.vip))->name()+". Выберите свободный адрес группы.","protocols",name,2,"group","","hsrp");
            if(g.mismatch.v)add(id,"Разные версии HSRP","Проверьте порт "+name+" и соседа "+ipText(g.mismatch)+". Выберите одну версию HSRP на обоих портах.","protocols",name,2,"group","","hsrp");
            if(g.disagreement.v)add(id,"Группа HSRP объявляет разные адреса","У соседа "+ipText(g.disagreement)+", здесь "+ipText(g.vip)+". Сверьте номер группы и виртуальный IP.","protocols",name,2,"group","","hsrp");
            if(g.state==hsrp::Active){
                if(virtuals.count(g.vip))add(id,"Два активных шлюза","Адрес "+ipText(g.vip)+" одновременно обслуживают два маршрутизатора. Сверьте группы и прохождение Hello.","protocols",name,2,"group","","hsrp");
                virtuals[g.vip]=id;
                if(!g.backup.v&&engine.now()>g.lastChange+2*g.lifetimeNs())add(id,"Шлюз работает без резерва","Добавьте ту же группу HSRP на втором маршрутизаторе в этой VLAN.","protocols",name,1,"group","","hsrp");
            }
        }
    }
    assigned.insert(virtuals.begin(),virtuals.end());
    std::map<std::pair<SwitchL2*,int>,std::vector<std::pair<Device*,int>>> accessHosts;
    for(auto& [id,d]:devices){
        if(!d.node->powered){add(id,"Питание выключено","Откройте корпус и включите питание.","physical");continue;}
        if(d.ipv6)for(auto& [idx,p]:d.ipv6->ports){
            if(!p.online)continue;
            auto nic=qs(d.node->ports[idx]->name);
            for(auto& a:p.addresses)if(a.state==v6::Duplicate){
                add(id,nic+" · занят адрес IPv6 "+qs(a.ip.str()),a.origin==v6::Static?
                    "Замените IPv6-адрес этого порта на свободный и примените настройки. Проверьте раздел «Сводка».":
                    "Проверка DAD обнаружила совпадение. Проверьте адреса и выдачу DHCPv6 на этом канале.",
                    "ipv6",nic,2,a.origin==v6::Static?"address":"status");
            }
            if(auto proc=d.ipv6->ospf.get();proc&&proc->lines.count(idx)){
                auto& l=proc->lines.at(idx);
                if(!d.ipv6->forwarding)add(id,nic+" · OSPFv3 остановлен",
                    "Чтобы передавать маршруты, включите пересылку IPv6 на вкладке «Пути».","ipv6",nic,2,"routes");
                else if(!l.note.empty())add(id,nic+" · OSPFv3",qs(l.note),"protocols",nic,2,"neighbors","","ospf6");
            }
            if(p.cfg.advertise&&!d.ipv6->forwarding)add(id,nic+" · объявления RA отключены",
                "На вкладке «Пути» включите пересылку IPv6 или уберите объявление сети.","ipv6",nic,2,"routes");
            if(!p.cfg.relay.empty()&&!p.link().empty()&&d.ipv6->forwarding&&!d.ipv6->lookup(p.cfg.relay))
                add(id,nic+" · нет пути к DHCPv6","Добавьте маршрут до "+qs(p.cfg.relay.str())+" и проверьте обратный путь к агенту.","ipv6",nic,2,"routes");
            if(p.client.tries>=3&&(p.client.operation==1||p.client.operation==3))
                add(id,nic+" · DHCPv6 не выдаёт адрес","Проверьте выдачу на шлюзе. Для удалённого сервера нужен пул с префиксом сети клиента и обратный маршрут к агенту. Нажмите «Запросить».","ipv6",nic,1,"status");
            else if(p.cfg.mode==v6::Automatic&&p.solicitations>=3&&p.onlink.empty()&&p.routers.empty())
                add(id,nic+" · нет объявлений IPv6","Проверьте, что порт маршрутизатора объявляет сеть, затем нажмите «Запросить».","ipv6",nic,1,"status");
        }
        if(auto h=d.host();h&&h->dnsServerOn&&h->dnsServer.mode!=DnsServer::Recursive){
            // Warn about incomplete zones without making previously saved
            // exercises unreadable. A target may belong to another authority.
            const auto& ns=h->dnsServer;
            std::set<std::string> aliases,addresses;
            for(const auto& rr:ns.zone){
                if(rr.type==RT_CNAME)aliases.insert(rr.name);
                if(rr.type==RT_A||rr.type==RT_AAAA)addresses.insert(rr.name);
            }
            for(const auto& rr:ns.zone){
                if(list.size()>=150)break;
                if(rr.type!=RT_NS&&rr.type!=RT_MX&&rr.type!=RT_SRV)continue;
                size_t pos=rr.type==RT_SRV?6:rr.type==RT_MX?2:0;
                auto name=dnsReadName(rr.rdata.data(),rr.rdata.size(),pos);
                if(!name||name->empty()||addresses.count(*name)||!ns.inZone(*name))continue;
                QString label=qs(dnsType(rr.type))+" "+qs(rr.name);
                if(aliases.count(*name)){
                    add(id,label+" указывает на псевдоним",
                        "Вместо CNAME "+qs(*name)+" укажите в записи "+label+" имя узла с адресом A или AAAA.",
                        "services","",1,"dns");
                }else if(rr.type==RT_SRV){
                    DnsMsg referral;
                    if(ns.sendsReferral(*name,referral))continue;
                    add(id,label+" без адреса сервера",
                        "Клиент узнает порт, но не найдёт адрес. Добавьте запись A или AAAA для "+qs(*name)+
                        " или исправьте имя узла в SRV.","services","",1,"dns");
                }
            }
        }
        bool plugged=false;
        for(auto& p:d.node->ports){
            if(!p->link)continue;
            plugged=true;auto name=qs(p->name);
            if(auto s=d.sw();s&&s->faults.count(p.get())){
                const auto& f=s->faults.at(p.get());auto retry=s->retryIn(f);
                QString what=f.cause=="arp-inspection"?"лимит ARP":f.cause=="dhcp-rate-limit"?"лимит DHCP":
                             f.cause=="bpduguard"?"BPDU Guard":"Port Security";
                add(id,name+" · сработала защита",what+", VLAN "+QString::number(f.vlan)+". Сверьте правила и журнал. "+
                    (retry?"Повторное включение через "+QString::number(retry)+" с.":QString("Устраните причину и нажмите «Включить порт».")),
                    "protection",name,2,"rules");continue;
            }
            if(!p->up){
                add(id,name+" отключён","Включите порт и примените настройки. Команда в режиме интерфейса no shutdown.","config",name,2,"power");continue;
            }
            if(auto s=d.sw()){
                auto& cfg=s->portCfg[p.get()];
                if(cfg.group&&!s->selected(p.get())&&s->carrier(*p))
                    add(id,name+" ожидает EtherChannel","Сравните режимы и VLAN портов. Для LACP нужен хотя бы один active, для PAgP нужен desirable. Подождите несколько секунд.","config",name,2,"lacp");
                if(cfg.stormPps&&s->members.at(p.get()).drops)
                    add(id,name+" ограничивает широковещательные кадры","Посмотрите show storm-control. Проверьте петли и значение кадров в секунду.","config",name,1,"lacp");
                QStringList blockedVlans,conflicts;
                if(s->perVlan)for(auto& [vid,_]:s->vlans){
                    if(s->inconsistent(s->logical(p.get()),vid))conflicts<<QString::number(vid);
                    else if(s->portState(p.get(),vid)==StpPortState::Blocking)blockedVlans<<QString::number(vid);
                }
                if(!conflicts.empty())add(id,name+" • несовпадение BPDU в VLAN "+conflicts.join(", "),
                    "Проверьте режим порта и native VLAN на обоих концах. После исправления дождитесь повторного выбора дерева.","config",name,2,"stp");
                else if(!blockedVlans.empty())add(id,name+" • резерв для VLAN "+blockedVlans.join(", "),
                    "Это защита от петли. Остальные VLAN могут использовать этот же порт. Сравните вывод show spanning-tree root.","table",name,1);
                else if(!s->perVlan&&s->stpState[p.get()]==StpPortState::Blocking)
                    add(id,name+" заблокирован STP","Это защита от петли. Проверьте резервные линии и корневой мост.","table",name,1);
                if(cfg.mode==SwitchL2::PortMode::Access&&!s->vlans.count(cfg.accessVlan))add(id,name+" ссылается на удалённую VLAN","Назначьте существующую VLAN.","config",name);
                auto peer=p->link->end[1-p->linkEnd];
                if(auto other=dynamic_cast<SwitchL2*>(peer->owner);other && byNode[other]>id){
                    auto& remote=other->portCfg[peer];
                    if(cfg.dynamic=="auto"&&remote.dynamic=="auto")
                        add(id,"Оба порта DTP в режиме auto","Для согласования транка укажите desirable на одной стороне.","config",name,1);
                    if(cfg.mode!=remote.mode)add(id,"Режимы порта не совпадают","Проверьте Access / Trunk на "+name+" и "+qs(other->hostname)+" "+qs(peer->name)+".","config",name);
                    else if(cfg.mode==SwitchL2::PortMode::Trunk&&cfg.nativeVlan!=remote.nativeVlan)
                        add(id,"Разные Native VLAN","Задайте одинаковую нетегированную VLAN на обоих концах транка.","config",name);
                }
            }
            if(auto r=d.router()){
                int i=r->ifIndexOf(*p);bool address=r->ifaces[i].ip.v;
                if(d.ipv6)for(auto& [idx,_]:d.ipv6->ports)if(r->physical(idx)==i)address=true;
                for(auto& in:r->ifaces)if(in.parent==i&&in.vlan&&in.ip.v)address=true;
                for(auto& [k,w]:r->wan)if(r->physical(k)==i&&r->ports[k]->up)address=true;
                if(!address)add(id,"На "+name+" нет IPv4","Задайте адрес шлюза этой сети или настройте подынтерфейсы.","config",name);
            }
        }
        if(d.radioClient()&&d.radio.enabled&&d.radio.state!="Подключено"){
            if(d.radio.joining)continue;
            add(id,d.radio.state.isEmpty()?"Wi-Fi не подключён":d.radio.state,"Проверьте SSID, режим защиты, учебный ключ и зону покрытия.","radio");continue;
        }
        if(!plugged&&d.type=="ap")continue;
        if(!plugged){add(id,"Нет кабеля","Выберите «Кабель», затем это устройство и второй конец линии.","cable");continue;}
        if(auto r=d.router()){
            for(auto& [i,w]:r->wan){
                if(!r->online(i))continue;
                auto port=qs(r->ports[i]->name);
                auto& c=w.client;
                if(w.released)add(id,"Адрес "+port+" освобождён","Нажмите «Запросить адрес» на этом порту.","config",port,1,"dhcp");
                else if(!w.issue.empty())add(id,"Не удалось применить аренду на "+port,qs(w.issue),"config",port,2,"dhcp");
                else if(c.state==DhcpClient::State::Declined)
                    add(id,"Адрес "+ipText(c.offered)+" уже занят","Клиент сообщил о конфликте. Проверьте адреса в пуле провайдера.","config",port,2,"dhcp");
                else if(c.attempts>=2&&(c.state==DhcpClient::State::Selecting||c.state==DhcpClient::State::Requesting))
                    add(id,"Нет ответа DHCP на "+port,"Проверьте VLAN до провайдера, свободные адреса в пуле и разрешение UDP 67 и 68.","config",port,2,"dhcp");
            }
            if((r->nat.dynamic()||!r->nat.staticNat.empty()||!r->nat.forwards.empty())&&(r->natInside.empty()||r->natOutside.empty()))
                add(id,"Не указаны стороны NAT","На вкладке «Порты» отметьте внутренний и внешний интерфейсы.","config","",2,"nat");
            if(auto advice=patAdvice(*r);!advice.isEmpty())
                add(id,"PAT пропускает внутреннюю сеть без трансляции",str(advice,"message")+
                    " Выберите «Использовать "+str(advice,"network")+"».","protocols","",2,"","","nat");
            if(r->nat.exhausted)add(id,"Исчерпан ресурс NAT","Проверьте свободные адреса пула. Для общего адреса выберите PAT. Потерь с начала работы "+QString::number(r->nat.exhausted)+".","protocols","",1,"","","nat");
            for(auto& rt:r->staticRoutes)if(r->direct(rt.nextHop)<0)add(id,"Нет пути к "+qs(rt.nextHop.str()),"Следующий узел должен находиться в подключённой сети. Проверьте порт и маску.","routes");
            std::set<int> examined;
            for(auto& [binding,k]:r->aclBind)if(k>=0&&k<int(r->acls.size())&&examined.insert(k).second){
                auto& acl=r->acls[k];
                auto report=[&](QString title,QString reason){
                    if(list.size()>=150)return;
                    add(id,"ACL "+qs(acl.name)+" · "+title,reason,"protocols",qs(r->ports[binding.first]->name),1);
                    auto issue=list.last().toMap();issue["protocol"]="acl";issue["acl"]=qs(acl.name);list.last()=issue;
                };
                if(std::none_of(acl.entries.begin(),acl.entries.end(),[](auto& e){return e.remark.empty();}))
                    report("нет правил","Пустой список пропускает пакеты. После добавления первого правила начнёт действовать неявный запрет.");
                else for(int j=0;j<int(acl.entries.size());++j)if(int earlier=acl.shadow(j);earlier>=0){
                    report("правило "+QString::number(acl.seq(j))+" недостижимо","Сначала сработает правило "+QString::number(acl.seq(earlier))+". Проверьте порядок и сравните результат во вкладке «Проба».");break;
                }
            }
        }
        auto h=d.host();if(!h)continue;
        bool hasGateway=false;
        for(int i=0;i<h->adapterCount();++i)if(h->adapter(i).gateway.v&&h->carrier(h->nic(i)))hasGateway=true;
        for(int i=0;i<h->adapterCount();++i){
            auto& nic=h->nic(i);if(!nic.link||nic.linkEnd<0)continue;
            auto& a=h->adapter(i);
            auto port=qs(nic.name);
            auto issue=[&](QString title,QString reason,int level=2,QString part="ip",QString extra=""){
                add(id,(d.modules?port+" · ":"")+title,reason,"config",port,level,part,extra);
            };
            const auto* seg=lan[{id,i}];
            if(!a.ip.v){
                if(h->dhcpServerOn&&h->dhcpPort==i){
                    issue("У DHCP-сервера нет IPv4","Без собственного адреса сервер не ответит на запросы. Выберите «Вручную», задайте свободный IPv4 вне диапазона выдачи и укажите префикс сети. Нажмите «Применить» и повторите запрос на ПК.");
                    continue;
                }
                if(!a.dhcpClientOn){
                    if(d.ipv6&&d.ipv6->enabled(i))continue;
                    issue("Не задан IPv4","Укажите адрес и префикс или запросите адрес по DHCP.");
                    continue;
                }
                auto& client=a.dhcpClient;
                if(client.state==DhcpClient::State::Probing)continue;
                if(client.state==DhcpClient::State::Declined){
                    issue("Адрес DHCP занят","На пробу "+ipText(client.offered)+" уже ответило другое устройство. Проверьте статические адреса в диапазоне выдачи. Клиент повторит запрос автоматически.",1,"dhcp");
                    continue;
                }
                bool reportedPool=false;
                bool onlyUnnumbered=seg&&!dhcpAnswers[seg].empty()&&!relayed.count(seg);
                if(seg)for(auto [server,pool]:dhcpAnswers[seg]){
                    // Report the missing address once on the serving NIC, not on every client.
                    if(get(server)->host()&&!pool->serverIp.v)continue;
                    onlyUnnumbered=false;
                    if(get(server)->host()&&((pool->serverIp.v^pool->poolStart.v)&pool->mask.v)&&!relayed.count(seg)){
                        if(reported.insert("subnet"+QString::number(server)).second)
                            add(server,"Пул DHCP в другой подсети","У сервера "+ipText(pool->serverIp)+", а выдача начинается с "+ipText(pool->poolStart)+". Для прямой выдачи выберите адрес и пул одной сети. Для клиентов за маршрутизатором настройте DHCP Relay на их шлюзе.","services","",2,"dhcp");
                        reportedPool=true;continue;
                    }
                    if(pool->availableCount(engine.now())>0||pool->leases.count(nic.mac))continue;
                    if(reported.insert("pool"+QString::number(server)).second){
                        bool router=get(server)->router()!=nullptr;
                        add(server,"Нет свободных адресов DHCP","На запрос от "+d.name()+" · "+port+
                            " нечего предложить. Проверьте сроки аренды и границы пула "+ipText(pool->poolStart)+" — "+ipText(pool->poolEnd)+".",
                            router?"protocols":"services","",2,router?"leases":"dhcp","",router?"dhcp":"");
                    }
                    reportedPool=true;
                }
                if(!reportedPool&&!onlyUnnumbered){
                    bool absent=seg&&dhcpAnswers[seg].empty()&&!relayed.count(seg);
                    issue(absent?"В этом сегменте нет DHCP":"Нет ответа DHCP",absent?
                          "Включите выдачу адресов на сервере этой VLAN. Если сервер в другой сети, настройте ретранслятор на шлюзе.":
                          "Проверьте пул DHCP, защиту порта и VLAN. Затем нажмите «Запросить адрес».",2,"dhcp");
                }
                continue;
            }
            auto peer=nic.link->end[1-nic.linkEnd];
            if(auto sw=dynamic_cast<SwitchL2*>(peer->owner)){
                auto& cfg=sw->portCfg[peer];
                int vlan=cfg.mode==SwitchL2::PortMode::Trunk?cfg.nativeVlan:cfg.accessVlan;
                accessHosts[{sw,vlan}].emplace_back(&d,i);
            }
            if(auto other=dynamic_cast<Host*>(peer->owner);other&&id<byNode.at(other)){
                auto& b=other->adapter(other->adapterIndex(peer->name));
                if(b.ip.v&&(!a.subnet(b.ip)||!b.subnet(a.ip)))issue("ПК находятся в разных подсетях","Для прямого соединения проверьте маски и сетевую часть адресов обоих узлов.");
            }
            auto candidate=seg?onlyGateway(seg,a):Ipv4{};
            auto gatewayIssue=[&](QString title,QString reason,int severity=2){
                auto address=candidate.v&&candidate!=a.gateway&&!a.dhcpClientOn?ipText(candidate):QString();
                if(!address.isEmpty())reason+=" В этом сегменте подходит "+address+".";
                if(a.dhcpClientOn)reason+=" Шлюз пришёл по DHCP. Исправьте параметр пула и обновите аренду.";
                issue(title,reason,severity,"gateway",address);
            };
            if(a.gateway.v){
                if(!a.subnet(a.gateway))gatewayIssue("Шлюз вне подсети","Проверьте префикс и адрес шлюза.");
                else if(seg&&localRouters[seg].count(a.gateway)){}
                else if(!assigned.count(a.gateway))gatewayIssue("Шлюз "+ipText(a.gateway)+" не найден","Назначьте адрес порту маршрутизатора или исправьте шлюз ПК.");
                else if(!get(assigned[a.gateway])->router())gatewayIssue("Шлюз не маршрутизирует","Укажите адрес интерфейса маршрутизатора в сети ПК.");
                else if(seg)gatewayIssue("Нет прямой связи со шлюзом","Адрес "+ipText(a.gateway)+" есть на схеме. Проверьте VLAN, состояние порта и маршрутизацию.");
            }else if(!hasGateway&&candidate.v&&!(a.dhcpClientOn&&a.dhcpClient.usable()&&!a.dhcpClient.routes.empty()))gatewayIssue("Не задан шлюз","Для выхода в другие подсети укажите шлюз.",1);
            if(a.dhcpClientOn&&a.dhcpClient.usable())for(const auto& row:a.dhcpClient.routes){
                if(!row.gateway.v||row.gateway==a.gateway||
                   (seg&&localRouters[seg].count(row.gateway)))continue;
                if(!assigned.count(row.gateway)||!get(assigned[row.gateway])->router()||seg){
                    issue("Недоступен шлюз "+ipText(row.gateway)+" из опции 121",
                          "Для сети "+ipText(row.network)+"/"+QString::number(row.bits)+
                          " нужен соседний маршрутизатор. Проверьте VLAN и параметр «Маршруты DHCP» в пуле.",2,"gateway");
                    break;
                }
            }
            if(a.dnsServerAddr.v){
                auto addr=a.dnsServerAddr;
                auto it=assigned.find(addr);
                auto server=it==assigned.end()?nullptr:get(it->second);
                auto local=seen.find({seg,addr});if(seg&&local!=seen.end())server=get(local->second);
                if(server&&server->type=="server"&&server->host()&&!server->host()->dnsServerOn){
                    if(reported.insert("dns"+QString::number(server->id)).second)
                        add(server->id,"Служба DNS выключена",d.name()+" использует "+ipText(addr)+
                            ". Включите ответы DNS и проверьте список имён. Если выбран другой сервер, исправьте адрес на "+d.name()+".","services","",1,"dns");
                }else if(!server||!server->host()||!server->host()->dnsServerOn){
                    auto& choices=resolvers[seg];
                    QString replacement=choices.size()==1&&!a.dhcpClientOn?ipText(*choices.begin()):QString();
                    issue("Служба DNS не найдена","По адресу "+ipText(addr)+" нет активного DNS. "+(a.dhcpClientOn?
                         "Проверьте адрес DNS в пуле DHCP.":"Укажите адрес работающего сервера имён."),1,"dns",replacement);
                }
            }
        }
    }
    for(auto& [group,hosts]:accessHosts)for(auto& [other,peers]:accessHosts){
        if(group.first!=other.first||group.second>=other.second)continue;
        for(auto [h,i]:hosts)for(auto [p,j]:peers)if(h->host()->adapter(i).subnet(p->host()->adapter(j).ip)){
            auto& nic=p->host()->nic(j);
            auto port=nic.link->end[1-nic.linkEnd];
            add(byNode.at(group.first),"Одна IP-сеть в разных VLAN",
                h->name()+" в VLAN "+QString::number(group.second)+", "+p->name()+" в VLAN "+QString::number(other.second)+". Для прямой связи назначьте одну VLAN.","config",qs(port->name));
            break;
        }
    }
    return list;
}

