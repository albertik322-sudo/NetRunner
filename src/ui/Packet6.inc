void ip6(const uint8_t* b,size_t n){
    protocol="IPv6";
    auto header=v6::Header::parse(b,n);
    if(!header){summary="Повреждён заголовок IPv6";return;}
    auto& h=*header;auto p=b+40;n=h.length;
    summary=qs(h.src.str())+" → "+qs(h.dst.str());
    if(full)layer("3 · IPv6",summary+"\nHop Limit  "+number(h.hops)+"    Next Header  "+number(h.next)+
        "\nДанные  "+number(n)+" байт    Метка потока  "+number(h.label)+"\nКласс трафика  "+number(h.traffic),
        h.dst.multicast()?"Адрес группы. На этом участке сообщение получат подписанные узлы. Широковещания в IPv6 нет.":
        h.dst.local()?"Локальный адрес действует в пределах одного канала. Маршрутизатор не передаёт этот пакет дальше.":
        "Hop Limit уменьшается на единицу на каждом маршрутизаторе. Получив пакет с единицей, следующий маршрутизатор сообщит об исчерпанном лимите.");
    if((h.next!=58&&h.next!=17)||n<8)return;
    const auto checksum=full?(h.sum(p,n)?"ошибка":"верна"):"";
    if(h.next==58){
        int type=p[0];bool nd=type>=133&&type<=136;protocol=nd?"NDP":"ICMPv6";
        bool dad=type==135&&h.src.empty();
        QString name,help,extra;
        switch(type){
        case 133:name="RS · поиск маршрутизатора";help="Компьютер просит ближайший маршрутизатор рассказать о сети. Получатели — маршрутизаторы этого канала.";break;
        case 134:name="RA · объявление сети";help="Из адреса отправителя узнаём шлюз. Флаг A даёт возможность получить адрес через SLAAC. Флаг M указывает на DHCPv6, O — на дополнительные настройки.";break;
        case 135:name=dad?"NS · проверка DAD":"NS · поиск соседа";
            help=dad?"Устройство ещё не использует адрес, поэтому отправитель — ::. Если придёт ответ, адрес уже занят.":
                "Узел узнаёт MAC по IPv6-адресу следующего участника. Запрос отправляется в специальную группу или уже известному соседу.";break;
        case 136:name="NA · ответ соседа";help="Участник сообщает, какому MAC соответствует адрес. Для ещё проверяемого адреса это означает конфликт.";break;
        case 128:name="Эхо-запрос";help="По идентификатору и номеру запроса отправитель узнает свой ответ.";break;
        case 129:name="Эхо-ответ";help="Получатель вернул данные запроса. Для связи нужен рабочий маршрут в обе стороны.";break;
        case 1:name="Адрес недоступен";help="Цель недоступна. Код 0 означает отсутствие маршрута, код 4 — закрытый порт.";break;
        case 2:name="Пакет слишком большой";extra="\nMTU   "+number(rd32(p+4));help="Маршрутизаторы IPv6 не разбивают пакет. Отправитель должен уменьшить размер данных.";break;
        case 3:name="Исчерпан Hop Limit";help="Адрес отправителя показывает один из переходов трассировки.";break;
        default:name="ICMPv6";help="Служебное сообщение сети.";
        }
        summary=name;
        if((type==135||type==136)&&n>=24){
            auto a=qs(v6::Address::read(p+8).str());extra="\nЦель  "+a;summary+="  "+a;
            if(type==136)extra+="\nR  "+number(!!(p[4]&128))+"    S  "+number(!!(p[4]&64))+"    O  "+number(!!(p[4]&32));
        }
        if(type==128||type==129){summary+="  № "+number(rd16(p+6));extra="\nID  "+number(rd16(p+4))+"   № "+number(rd16(p+6));}
        if(!full)return;
        if(type==134&&n>=16)extra="\nM  "+number(!!(p[5]&128))+"    O  "+number(!!(p[5]&64))+"\nВремя жизни шлюза  "+number(rd16(p+6))+" с";
        if(nd)for(size_t off=type==133?8:type==134?16:24;off+2<=n;){
            auto v=p+off;size_t len=v[1]*8;if(!len||off+len>n)break;
            if((v[0]==1||v[0]==2)&&len==8){
                Mac mac;std::copy_n(v+2,6,mac.b.begin());extra+="\nMAC  "+qs(mac.str());
            }
            if(v[0]==3&&len==32)extra+="\nПрефикс  "+qs(v6::Address::read(v+16).str())+"/"+number(v[2])+
                "   L  "+number(!!(v[3]&128))+"   A  "+number(!!(v[3]&64))+"\nДействует  "+number(rd32(v+4))+" с   Предпочтителен  "+number(rd32(v+8))+" с";
            if(v[0]==5&&len==8)extra+="\nMTU  "+number(rd32(v+4));
            if(v[0]==25&&len>=24)extra+="\nDNS  "+qs(v6::Address::read(v+8).str());
            off+=len;
        }
        layer(nd?"3 · NDP / ICMPv6":"3 · ICMPv6",name+"\nТип  "+number(type)+"    Код  "+number(p[1])+
              "\nКонтрольная сумма  "+hexNum(rd16(p+2))+"   "+checksum+extra,help);
    }else{
        int a=rd16(p),z=rd16(p+2);protocol="UDP";
        if(full)layer("4 · UDP",number(a)+" → "+number(z)+"    Длина  "+number(rd16(p+4))+
                 "\nКонтрольная сумма  "+hexNum(rd16(p+6))+"   "+(!rd16(p+6)?"отсутствует":checksum),
                 "Для этой передачи по IPv6 контрольная сумма UDP обязательна.");
        if(!((a==546&&z==547)||(a==547&&z==546)))return;
        protocol="DHCPv6";auto msg=v6::Dhcp::parse(p+8,n-8);if(!msg)return;auto& m=*msg;
        summary=QString::fromLatin1(v6::dhcpName(m.type));if(!m.ip.empty())summary+="   "+qs(m.ip.str());
        if(!full)return;
        auto raw=[](const v6::Bytes& v){return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(v.data()),int(v.size())).toHex(':'));};
        QString fields=summary+"\nТранзакция  "+hexNum(m.xid)+"\nDUID клиента  "+raw(m.client);
        if(!m.server.empty())fields+="\nDUID сервера  "+raw(m.server);
        if(m.ia)fields+="\nIAID  "+number(m.iaid);
        if(m.valid)fields+="\nT1  "+number(m.t1)+" с    T2  "+number(m.t2)+" с\nАдрес действует  "+number(m.valid)+" с";
        if(!m.dns.empty())fields+="\nDNS  "+qs(m.dns.str());
        if(m.status)fields+="\nКод ошибки  "+number(m.status);
        layer("7 · DHCPv6",fields,m.type==1?"Клиент ищет сервер, который выдаёт адреса.":m.type==2?"Сервер предлагает свободный адрес. Клиенту ещё предстоит запросить его.":
              m.type==3?"Клиент выбрал предложение. Теперь сервер может закрепить адрес.":m.type==9?"Проверка DAD обнаружила конфликт. Клиент отклоняет адрес.":
              m.type==11?"У клиента уже есть адрес. Он запрашивает дополнительные сведения.":"Обмен настройками IPv6. Шлюз по умолчанию клиент узнаёт отдельно из объявления RA.");
    }
}
