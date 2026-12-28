if(op=="dhcp"&&words.value(2)=="client"&&words.value(3)=="pd"){
    if(words.value(4)=="hint"){
        if(str(cfg,"pdName").isEmpty()){append("% Сначала укажите имя блока в ipv6 dhcp client pd.");return true;}
        if(!remove&&(!words.value(5).startsWith("::/")||words.size()!=6)){
            append("% ipv6 dhcp client pd hint ::/<длина>");return true;
        }
        cfg["pdHint"]=remove?QString("0"):words.value(5).mid(3);
    }else if(remove){
        if(str(cfg,"pdName").isEmpty()||(words.size()>4&&str(cfg,"pdName")!=words.value(4).toUpper())){
            append("% На порту нет такого блока.");return true;
        }
        cfg.remove("pdName");cfg["mode"]=int(v6::Local);
    }else{
        if(words.size()!=5){append("% ipv6 dhcp client pd <имя>");return true;}
        if(num(cfg,"mode")==v6::Manual||!str(cfg,"pdFrom").isEmpty()){
            append("% Выберите внешний порт без ручного адреса или привязки к внутренней сети.");return true;
        }
        cfg["mode"]=int(v6::Automatic);cfg["pdName"]=words[4];cfg["advertise"]=0;
    }
    return apply(cfg);
}
if(op=="address"&&!words.value(2).isEmpty()&&!words.value(2).contains(':')&&
   (words.size()>=4||(remove&&!str(cfg,"pdFrom").isEmpty()))){
    auto suffix=IP::parse(words.value(3).section('/',0,0).toStdString());
    if(!remove&&(!suffix||words.size()!=4||words.value(3).section('/',1)!="64"||
       !suffix->network(32).empty()||rd32(suffix->b.data()+8)||rd32(suffix->b.data()+12)!=1)){
        append("% Для внутреннего порта используйте ipv6 address <имя> ::1:0:0:0:1/64.");return true;
    }
    if(remove&&str(cfg,"pdFrom")!=words[2].toUpper()){append("% На порту нет такого блока.");return true;}
    cfg["mode"]=int(v6::Local);cfg["pdFrom"]=remove?QString():words[2];
    cfg["pdIndex"]=remove?0:qint64(rd32(suffix->b.data()+4));
    cfg["advertise"]=int(remove?v6::None:v6::Slaac);
    return apply(cfg);
}
