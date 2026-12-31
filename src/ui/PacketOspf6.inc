void ospf6(const v6::Header& h,const uint8_t* p,size_t n){
    using namespace v6::o6;
    protocol="OSPFv3";
    if(n<16||p[0]!=3||p[1]<1||p[1]>5||rd16(p+2)!=n){summary="Повреждён заголовок OSPFv3";return;}
    auto identifier=[](uint32_t x){return qs(Ipv4(x).str());};
    auto type=p[1];
    summary=QString(messageName(type))+" · "+identifier(rd32(p+4));
    if(type==4&&n>=40)summary+=" · "+QString(lsaName(rd16(p+22)));
    if(!full)return;
    QString info=summary+"\nОбласть "+number(rd32(p+8))+"    Instance ID "+number(p[14])+
        "\nДлина "+number(n)+" Б    Сумма "+hexNum(rd16(p+12))+(h.sum(p,n)?" ✗":" ✓");
    p+=16;n-=16;
    static const char* const explain[]={"",
        "В Hello маршрутизатор называет себя и перечисляет тех, кого слышит. Соседи используют адрес канала fe80:: и не обязаны иметь общий глобальный префикс.",
        "Здесь только заголовки объявлений. Соседи сравнят номера версий. Если у соседа MTU больше допустимого на порту, синхронизация остановится.",
        "Для этих записей соседу нужна полная копия. Указаны тип, идентификатор и автор объявления.",
        "Router описывает связи, Network перечисляет участников общего сегмента. Intra-Area-Prefix привязывает сети IPv6 к этой карте. Link сообщает адрес следующего узла на одном канале.",
        "Сосед подтверждает полученные версии. Если ответ потеряется, отправитель повторит объявление."};
    if(type==1&&n>=20){
        info+="\nID порта "+number(rd32(p))+"    Приоритет "+number(p[4]);
        info+=(p[7]&2)?"\nE = 1   Внешние объявления разрешены":"\nE = 0   Внешние объявления не принимаются";
        info+="\nHello "+number(rd16(p+8))+" с    Dead "+number(rd16(p+10))+" с";
        info+="\nDR "+identifier(rd32(p+12))+"    BDR "+identifier(rd32(p+16));
        QStringList heard;
        for(size_t j=20;j+4<=n&&heard.size()<12;j+=4)heard<<identifier(rd32(p+j));
        info+="\nСоседи    "+(heard.isEmpty()?QString("пока не обнаружены"):heard.join(", "));
    }else if(type==2&&n>=12){
        info+="\nMTU "+number(rd16(p+4))+"   SEQ "+number(rd32(p+8))+"   Флаги "+
            QString(p[7]&4?"I":"–")+(p[7]&2?" M":" –")+(p[7]&1?" MS":" –");
        p+=12;n-=12;
    }else if(type==4&&n>=4){
        info+="\nОбъявлений  "+number(rd32(p));p+=4;n-=4;
    }
    if(type!=1){
        size_t step=type==3?12:20;
        for(int j=0;n>=step;++j){
            if(j>=12){info+="\nДругие записи видны в базе LSA.";break;}
            auto kind=rd16(p+2);
            size_t len=type==4?rd16(p+18):step;
            if(len<step||len>n){info+="\nНеверная длина записи";break;}
            info+="\n"+QString(lsaName(kind))+"   ID "+number(rd32(p+4))+"   от "+identifier(rd32(p+8));
            if(type!=3)info+="\nSEQ "+hexNum(rd32(p+12))+"   Возраст "+number(rd16(p))+" с"+(rd16(p)>=3600?"   Отзыв":"");
            if(type==4&&valid(p,len)){
                if(kind==routerType){
                    if(p[20]&2)info+="\nASBR · объявляет внешние сети";
                    if(p[20]&1)info+="\nABR · соединяет области";
                    for(size_t k=24;k+16<=len&&k<24+8*16;k+=16)
                        info+="\n  "+QString(p[k]==2?"К сети DR ":"К узлу ")+identifier(rd32(p+k+12))+"    Стоимость "+number(rd16(p+k+2));
                }else if(kind==networkType)info+="\nУчастников  "+number((len-24)/4);
                else if(kind==asbrType){
                    info+="\nК ASBR "+identifier(rd32(p+28))+"    Стоимость "+number(rd32(p+24)&infinity);
                }else if(kind==externalType){
                    v6::o6::External x;
                    if(v6::o6::external(p,len,x)){
                        info+="\nВнешняя сеть "+qs(x.prefix.net.str())+"/"+number(x.prefix.bits)+
                              (x.e2?"    E2  ":"    E1  ")+number(x.cost);
                        if(!x.forward.empty())info+="\nАдрес пересылки "+qs(x.forward.str());
                        if(x.tagged)info+="\nМетка "+number(x.tag);
                        if(x.prefix.metric)info+="\nСсылка на LSA "+hexNum(x.prefix.metric)+"    ID "+number(x.reference);
                    }
                }else{
                    if(kind==linkType)info+="\nАдрес канала  "+qs(v6::Address::read(p+24).str());
                    auto base=kind==linkType?44:kind==interType?24:32;
                    auto count=kind==linkType?rd32(p+40):kind==interType?1u:rd16(p+20);
                    int shown=0;
                    prefixes(p+base,len-base,count,[&](auto prefix){
                        if(++shown>12)return;
                        info+="\n  "+qs(prefix.net.str())+"/"+number(prefix.bits);
                        if(kind!=linkType)info+="   Стоимость "+number(kind==interType?(rd32(p+20)&0xffffff):prefix.metric);
                        if(prefix.flags&2)info+="   LA";
                    });
                }
            }else if(type==4)info+="\nПроверьте длину и контрольную сумму LSA.";
            p+=len;n-=len;
        }
    }
    layer("3 · OSPFv3",info,type==1&&n>=20&&!(p[7]&2)?
          "В тупиковой области у всех соседей бит E равен нулю. Через границу приходит маршрут ::/0. Если значения E различаются, соседство не установится.":
          explain[type]);
}
