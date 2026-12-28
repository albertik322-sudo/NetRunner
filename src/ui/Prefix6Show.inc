if(text=="show ipv6 dhcp interface"||text=="show ipv6 general-prefix"){
    bool general=text.endsWith("general-prefix");
    QStringList lines;
    auto view=ip6Info(true);
    for(auto raw:view["ports"].toList()){
        auto item=raw.toMap();
        if(!str(item,"pdName").isEmpty()){
            lines<<str(item,"pdName")+"    "+str(item,"port")+"    "+
                (str(item,"block").isEmpty()?str(item,"status"):str(item,"block"));
            if(!general&&!str(item,"block").isEmpty())
                lines<<"  Preferred  "+str(item,"pdPreferred")+" с    Valid  "+str(item,"pdValid")+
                    " с    T1  "+str(item,"t1")+" с    T2  "+str(item,"t2")+" с";
        }
        if(!str(item,"pdFrom").isEmpty())
            lines<<"  "+str(item,"pdFrom")+"    "+str(item,"port")+"    "+
                (str(item,"subnet").isEmpty()?str(item,"status"):str(item,"subnet"));
        if(!general&&!str(item,"pdPool").isEmpty())
            lines<<str(item,"port")+"    "+str(item,"pdPool")+"    /"+str(item,"pdLength")+"    IA_PD  "+str(item,"pdCount");
        if(!general&&flag(item,"pdGuard"))
            lines<<"  Проверка префикса    отброшено  "+str(item,"pdDrops");
        if(!general&&!str(item,"relay").isEmpty())lines<<str(item,"port")+"    Relay  "+str(item,"relay");
    }
    append(lines.isEmpty()?"Нет записей DHCPv6-PD.":lines.join('\n'));return true;
}
