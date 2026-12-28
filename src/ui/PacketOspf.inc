void ospf(const uint8_t* p,size_t n){
    protocol="OSPF";
    if(n<24||p[0]!=2||p[1]<1||p[1]>5||rd16(p+2)!=n){summary="Повреждён заголовок OSPF";return;}
    static const char* const names[]={"","Hello","Database Description","LS Request","LS Update","LS Ack"};
    static const char* const why[]={"",
        "Участник сообщает, кого уже слышит. Когда ваш Router ID появится в списке соседа, связь станет двусторонней.",
        "Соседи сверяют перечни объявлений. Номера версий помогают понять, какие сведения устарели и что запросить.",
        "Сосед запрашивает полные данные для отсутствующих или устаревших записей.",
        "Объявления описывают изменения в сети. Получатель проверит их, обновит карту области и пересчитает пути.",
        "Получатель подтверждает конкретные версии объявлений. Подтверждённую запись можно убрать из очереди повторной отправки."};
    auto addr=[](uint32_t x){return qs(Ipv4(x).str());};
    unsigned kind=p[1];summary=QString(names[kind])+" · "+addr(rd32(p+4));
    if(kind==4&&n>=52)summary+="   ·   "+qs(Router::ospfLsaName(p[31]));
    if(!full)return;
    QString info=summary+"\nОбласть "+number(rd32(p+8))+"    Длина "+number(n)+" Б    Сумма "+hexNum(rd16(p+12))+(ipChecksum(p,n)?" ✗":" ✓");
    p+=24;n-=24;
    if(kind==1&&n>=20){
        info+="\nМаска "+addr(rd32(p))+"    Приоритет "+number(p[7]);
        info+="\nHello "+number(rd16(p+4))+" с    Dead "+number(rd32(p+8))+" с    "+(p[6]&2?"Обычная область":p[6]&8?"NSSA   ·   N=1, E=0":"Тупиковая область");
        info+="\nDR "+addr(rd32(p+12))+"    BDR "+addr(rd32(p+16));
        QStringList heard;
        for(size_t j=20;j+4<=n&&heard.size()<12;j+=4)heard<<addr(rd32(p+j));
        info+="\nСоседи    "+(heard.isEmpty()?QString("пока не обнаружены"):heard.join(", "));
    }else if(kind==2&&n>=8){
        info+="\nMTU "+number(rd16(p))+"    SEQ "+number(rd32(p+4))+"    Флаги "+QString(p[3]&4?"I":"–")+(p[3]&2?" M":" –")+(p[3]&1?" MS":" –");
        info+="\n"+QString(p[3]&4?"Начало обмена. ":"")+(p[3]&1?"Ведущая сторона. ":"Ответ ведомой стороны. ")+(p[3]&2?"Список продолжится.":"Последняя часть.");
        p+=8;n-=8;
    }else if(kind==4&&n>=4){
        info+="\nОбъявлений  "+number(rd32(p));p+=4;n-=4;
    }
    if(kind!=1){
        size_t step=kind==3?12:20;
        for(int j=0;n>=step;++j){
            if(j==12){info+="\nОстальные записи видны в базе LSA.";break;}
            auto type=p[3];auto id=rd32(p+4);
            auto length=kind==4?size_t(rd16(p+18)):step;
            if(length<step||length>n){info+="\nНеверная длина записи";break;}
            info+="\n"+number(type)+" "+qs(Router::ospfLsaName(type))+"   ·   ID "+addr(id)+"   ·   Узел "+addr(rd32(p+8));
            if(kind!=3)info+="\nSEQ "+hexNum(rd32(p+12))+"    Возраст "+number(rd16(p))+" с"+(rd16(p)>=3600?"    Отзыв":"");
            if(kind==4&&length>=24){
                if(type==1){
                    info+="\nСвязей  "+number(rd16(p+22))+(p[20]&1?"    ABR":"")+(p[20]&2?"    ASBR":"")+(p[20]&16?"    Nt":"");
                    for(size_t k=24;k+12<=length&&k<24+12*8;k+=12){
                        auto target=rd32(p+k),mask=rd32(p+k+4);
                        auto detail=p[k+8]==3?"Сеть "+addr(target&mask)+"/"+QString::number(maskLength(Ipv4(mask))):
                            p[k+8]==2?"Сегмент DR "+addr(target):"К узлу "+addr(target);
                        info+="\n  "+detail+"   ·   стоимость "+number(rd16(p+k+10));
                    }
                }else if(type==2)info+="\nМаска "+addr(rd32(p+20))+"    Участников "+number((length-24)/4);
                else if(length>=28){
                    auto mask=rd32(p+20);
                    if(type!=4)info+="\nСеть "+addr(id&mask)+"/"+QString::number(maskLength(Ipv4(mask)));
                    if(type==5)info+=p[24]&128?"    E2":"    E1";
                    if(type==7)info+=p[24]&128?"    N2":"    N1";
                    info+="    Метрика "+number(rd32(p+24)&0xffffff);
                    if(type==7)info+=p[2]&8?"\nP=1    Разрешён перевод в LSA 5":"\nP=0    Остаётся в NSSA";
                    if((type==5||type==7)&&length>=36)
                        info+="\nForwarding Address    "+addr(rd32(p+28))+"    Tag "+number(rd32(p+32));
                }
            }
            p+=length;n-=length;
        }
    }
    layer("3 · OSPFv2",info,why[kind]);
}
