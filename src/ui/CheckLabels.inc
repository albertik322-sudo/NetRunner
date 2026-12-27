// Check transport interfaces and the actual sequence of static forwarding
// entries without creating traffic or changing any label/packet counters.
{
    auto problem=[&](int owner,QString title,QString fix,QString part,QString extra={},QString port={}){
        QString key=QString::number(owner)+"#"+part+"#"+extra+"#"+port+"#"+title;
        if(!reported.insert(key).second)return;
        add(owner,title,fix,"protocols",port,2,part,extra,"mpls");
    };
    for(auto& [key,seg]:connected.segments){
        if(seg.gateways.size()!=2||!seg.hosts.empty()||!seg.extraAdapters.empty())continue;
        int a=seg.gateways[0].first,i=seg.gateways[0].second;
        int b=seg.gateways[1].first,j=seg.gateways[1].second;
        auto& fx=get(a)->router()->ifaces[i];auto& fy=get(b)->router()->ifaces[j];
        if(!fx.ldp&&!fy.ldp)continue;
        if(!fx.ldp){std::swap(a,b);std::swap(i,j);}
        auto left=get(a);auto right=get(b);auto x=left->router(),y=right->router();
        auto& in=x->ifaces[i];auto& out=y->ifaces[j];
        if(!in.ip.v||!out.ip.v)continue;
        if(x->direct(out.ip)!=i||y->direct(in.ip)!=j){
            add(a,"LDP · соседи в разных подсетях","Обмен требует прямой связи. У "+right->name()+" адрес "+ipText(out.ip)+"/"+QString::number(out.prefixLen)+". Проверьте адрес и маску.",
                "config",qs(x->ports[i]->name),2,"ip");continue;
        }
        if(!out.ldp){
            problem(b,"LDP включён только на "+left->name(),
                "На "+qs(y->ports[j]->name)+" выберите «MPLS и LDP», если метками должны обмениваться оба конца линии. Для ручной настройки отключите LDP и у соседа.",
                "port",out.vrf.empty()?"2":"",qs(y->ports[j]->name));
            continue;
        }
        if(!left->distribution||!right->distribution)continue;
        if(left->distribution->routerId().v&&left->distribution->routerId()==right->distribution->routerId()){
            problem(b,"LDP · совпадают идентификаторы","Назначьте уникальный IPv4. У "+left->name()+" такой же ID "+ipText(left->distribution->routerId())+".","id");
        }
    }
    int budget=20000;
    for(auto& [src,dev]:devices){
        auto first=dev.router();
        if(!first||!first->powered||list.size()>=150||budget<=0)continue;
        for(auto& [key,ingress]:first->labels.routes){
            if(budget<=0)break;
            auto prefix=qs(ingress.prefix.str());
            auto routeKey=qs(ingress.vrf)+"|"+prefix;
            int id=src;auto labels=ingress.labels;
            auto target=ingress.next;
            auto where=labels.empty()?ingress.vrf:std::string{};
            QString action="route",extra=routeKey;
            std::set<std::tuple<int,Ipv4,mpls::Stack>> visited;
            for(int hops=0;hops<64&&budget>0;++hops){
                --budget;
                auto d=get(id);auto r=d->router();
                if(!visited.emplace(id,target,labels).second){
                    problem(id,"MPLS · замкнутый путь к "+prefix,"Повторяется тот же стек на пути через "+ipText(target)+". Сверьте выходную метку и соседа.",action,extra);break;
                }
                int port=r->direct(target,where);
                if(port<0||r->ifaces[port].ip==target){
                    problem(id,"Нет перехода к "+ipText(target),"Для "+prefix+" укажите соседний адрес в подключённой сети. Проверьте кабель и таблицу.",action,extra);break;
                }
                if(labels.empty())break;
                auto name=qs(r->ports[port]->name);
                if(!r->ifaces[port].mpls){
                    problem(id,name+" · выход MPLS выключен","Путь к "+prefix+" требует передачи меток через "+name+". Включите MPLS на обоих концах линии.","port","1",name);break;
                }
                auto segment=lan[{id,-1-port}];if(!segment)break;
                int next=-1,in=-1;
                for(auto [peer,k]:segment->gateways){
                    if(peer==id)continue;
                    auto& f=get(peer)->router()->ifaces[k];
                    if(f.ip==target){next=peer;in=k;break;}
                }
                if(next<0){
                    problem(id,"Не найден сосед MPLS "+ipText(target),"Путь к "+prefix+" указывает на адрес вне этого канала. Проверьте IPv4 следующего узла и VLAN.",action,extra);break;
                }
                int previous=id;id=next;
                auto remote=get(id)->router();
                auto portName=qs(remote->ports[in]->name);
                if(!remote->ifaces[in].mpls){
                    problem(id,portName+" · приём MPLS выключен","Узел "+get(previous)->name()+" передаст метку "+QString::number(labels.front())+". Включите MPLS на входном порту.","port","1",portName);break;
                }
                auto top=labels.front();
                if(top==0)break;
                auto& table=remote->labels;
                auto binding=table.labels.count(top)?&table.labels.at(top):table.dynamic.count(top)?&table.dynamic.at(top):nullptr;
                if(!binding){
                    auto n=QString::number(top);
                    problem(id,"Нет правила для метки "+n,"С "+get(previous)->name()+" приходит метка "+n+" для "+prefix+". Сверьте её с соседом. Добавьте действие только для нужной сети.","binding",n,portName);break;
                }
                action="binding";extra=QString::number(top);
                if(binding->action==mpls::Binding::Deliver){
                    if(labels.size()>1)problem(id,"MPLS · преждевременный выход","За меткой "+extra+" остались другие метки. Проверьте порядок стека, переход к IPv4 возможен только после последней.",action,extra);
                    break;
                }
                if(binding->action==mpls::Binding::Swap)labels.front()=binding->output;
                else labels.erase(labels.begin());
                if(labels.empty())break;
                target=binding->next;
            }
        }
    }
}
