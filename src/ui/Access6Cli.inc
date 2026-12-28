if(router()&&cli){
    auto args=words;
    auto reject=[&](QString why){append("% "+why);return true;};
    using Mode=Cli::Mode;
    if(text=="ipv6 access-list ?"||text=="show ipv6 access-list ?"||
       (cli->mode==Mode::Acl6&&(text=="?"||text=="help"))){
        append("ipv6 access-list <имя>\n [номер] permit|deny ipv6|icmp|tcp|udp|ospf <откуда> <куда> [параметры]\n"
               "  Адрес  any, host 2001:db8::1 или 2001:db8:20::/64\n"
               "  Порты TCP и UDP после адреса  eq, neq, lt, gt, range\n"
               "  ICMP  echo-request, echo-reply, packet-too-big, nd-ns, nd-na, тип и код\n"
               "  Параметры  established, dscp, flow-label, log, sequence\n"
               "  no <номер>   удалить строку\n"
               "На порту  ipv6 traffic-filter <имя> in|out\n"
               "show ipv6 access-list [имя]\nclear ipv6 access-list [имя]");
        return true;
    }
    if((first=="show"||first=="clear")&&args.value(1)=="ipv6"&&
       (args.value(2)=="access-list"||args.value(2)=="access-lists")){
        if(args.size()>4)return reject("Укажите одно имя списка.");
        if(first=="clear"&&cli->mode==Mode::UserExec)return reject("Сначала введите enable.");
        auto selected=args.value(3).toUpper();QStringList lines;
        if(ipv6)for(auto& [key,filter]:ipv6->access.lists){
            auto name=qs(key);
            if(!selected.isEmpty()&&name!=selected)continue;
            if(first=="clear"){
                filter.clear();lines<<name+"   счётчики обнулены";continue;
            }
            lines<<"IPv6 access list "+name;
            bool active=false;
            for(auto& [n,r]:filter.entries){
                auto suffix=r.remark.empty()?"   ("+QString::number(r.hits)+" совп.)":"";
                lines<<"  "+QString::number(n)+" "+qs(r.text())+suffix;
                active|=r.remark.empty();
            }
            if(active)lines<<"  permit icmp any any nd-ns / nd-na   ("+QString::number(filter.discovery)+")"
                           <<"  deny ipv6 any any   ("+QString::number(filter.implicitDeny)+")";
            else lines<<"  Пока нет правил. Трафик проходит.";
            for(auto& [port,s]:ipv6->access.bindings)if(s==key)
                lines<<"  "+qs(node->ports.at(port.first)->name)+(port.second?" in":" out");
        }
        append(lines.isEmpty()?"Нет списков IPv6.":lines.join('\n'));return true;
    }
    if(cli->config()){
        bool undo=args.value(0)=="no";if(undo)args.removeFirst();
        if(args.value(0)=="ipv6"&&args.value(1)=="access-list"){
            if(args.size()!=3)return reject("ipv6 access-list <имя>");
            auto name=args[2].toUpper();
            if(!undo&&(!ipv6||!ipv6->access.lists.count(name.toStdString()))){
                auto err=configure6({{"action","filter"},{"edit","create"},{"name",name}});
                if(!err.isEmpty())return reject(err);
            }
            if(undo){
                auto err=configure6({{"action","filter"},{"edit","drop"},{"name",name}});
                if(!err.isEmpty())return reject(err);
                cli->mode=Mode::Config;cli->context.clear();
            }else{
                cli->mode=Mode::Acl6;cli->context=name.toStdString();
            }
            return true;
        }
        if(args.value(0)=="ipv6"&&args.value(1)=="traffic-filter"){
            if(cli->mode!=Mode::ConfigIf||cli->range.size()>1)return reject("Выберите один интерфейс.");
            if(args.size()!=4||(args[3]!="in"&&args[3]!="out"))return reject("ipv6 traffic-filter <имя> in|out");
            return apply({{"action","filter"},{"edit","bind"},{"index",cli->configIfIndex},{"name",args[2]},
                          {"in",args[3]=="in"},{"remove",undo}});
        }
        if(cli->mode==Mode::Acl6&&first!="exit"&&first!="end"&&first!="interface"&&first!="int"&&first!="show"){
            if(undo){
                if(args.value(0)=="sequence")args.removeFirst();
                if(args.size()!=1)return reject("Для удаления строки укажите no <номер>.");
                return apply({{"action","filter"},{"edit","delete"},{"sequence",args.value(0)},{"name",qs(cli->context)}});
            }
            return apply({{"action","filter"},{"edit","add"},{"line",command.simplified()},{"name",qs(cli->context)}});
        }
    }
}
