void ip6(const uint8_t* b,size_t n){
    protocol="IPv6";
    auto header=v6::Header::parse(b,n);
    if(!header){summary="Повреждён заголовок IPv6";return;}
    auto& h=*header;auto p=b+40;n=h.length;
    summary=qs(h.src.str())+" → "+qs(h.dst.str());
    if(full)layer("3 · IPv6",summary+"\nHop Limit  "+number(h.hops)+"    Next Header  "+number(h.next)+
        "\nДанные  "+number(n)+" байт    Метка потока  "+number(h.label)+"\nКласс трафика  "+number(h.traffic)+ecnFields(h.traffic),
        h.dst.multicast()?"Адрес группы. На этом участке сообщение получат подписанные узлы. Широковещания в IPv6 нет.":
        h.dst.local()?"Локальный адрес действует в пределах одного канала. Маршрутизатор не передаёт этот пакет дальше.":
        "Hop Limit уменьшается на единицу на каждом маршрутизаторе. Получив пакет с единицей, следующий маршрутизатор сообщит об исчерпанном лимите.");
    if(v6::Chain::extension(h.next)){
        auto chain=v6::Chain::walk(b,n+40);
        if(!chain.ok()){
            summary="IPv6 · ошибка заголовка со смещением "+number(chain.pointer);
            if(full)layer("3 · Расширения IPv6",summary,"Смещение считается от начала основного заголовка IPv6.");
            return;
        }
        if(full)for(size_t at=40,kind=h.next;at<chain.at;){
            auto length=8u*(1u+b[at+1]);
            auto label=kind==v6::Routing?"Routing":kind==v6::HopOptions?"Hop-by-Hop":"Destination Options";
            QString desc="Смещение  "+number(at)+" Б    Размер  "+number(length)+" Б\nNext Header  "+number(b[at]);
            if(kind==v6::Routing)desc+="\nТип  "+number(b[at+2])+"    Segments Left  "+number(b[at+3]);
            else for(size_t opt=at+2;opt<at+length;){
                if(!b[opt]){desc+="\nPad1";++opt;continue;}
                if(opt+1>=at+length||opt+2+b[opt+1]>at+length){desc+="\nОшибка длины параметра";break;}
                auto name=b[opt]==1?QString("PadN"):kind==v6::HopOptions&&b[opt]==5?QString("Router Alert"):"Тип "+hexNum(b[opt]);
                desc+="\n"+name+"    "+number(b[opt+1])+" Б";opt+=2+b[opt+1];
            }
            layer(QString("3 · ")+label,desc,kind==v6::DestOptions?
                "Адресат читает эти параметры. PadN заполняет место до границы 8 байт. Сумма TCP, UDP или ICMPv6 считается без этого заголовка.":
                kind==v6::HopOptions?"Параметры для обработки по пути. Этот заголовок может идти только сразу после основного заголовка IPv6.":
                "При нуле в Segments Left пакет уже у конечного получателя. Промежуточные точки маршрута здесь не задаются.");
            kind=b[at];at+=length;
        }
        h.next=chain.next;p=b+chain.at;n-=chain.at-40;h.length=uint16_t(n);
    }
    if(h.next==v6::o6::protocol){ospf6(h,p,n);return;}
    if(h.next==v6::NoNext){summary+=" · No Next Header";return;}
    if(h.next==44&&n>=8){
        unsigned offset=rd16(p+2)&0xfff8u;
        bool more=p[3]&1;
        summary="IPv6 · фрагмент с "+number(offset)+" · "+number(n-8)+" байт";
        if(full)layer("3 · IPv6 Fragment",summary+"\nID  "+hexNum(rd32(p+4))+"    Next Header  "+number(p[0])+
            "\nСмещение  "+number(offset)+" байт    M  "+number(more?1:0),
            more?"Пакет разделил отправитель. Следующие части придут с тем же ID. Контрольная сумма проверяется после сборки.":
            offset?"Последняя часть. Получатель сможет собрать пакет, когда получит все байты.":"Единственная часть с заголовком фрагментации.");
        return;
    }
    if(h.next==v6::TCP||(h.next==v6::UDP&&n>=8&&
       !((rd16(p)==546&&rd16(p+2)==547)||(rd16(p)==547&&(rd16(p+2)==546||rd16(p+2)==547))))){
        transport(p,n,nullptr,&h);return;
    }
    if((h.next!=58&&h.next!=17)||n<8)return;
    const auto checksum=full?(h.sum(p,n)?"ошибка":"верна"):"";
    if(h.next==58){
        int type=p[0];bool nd=type>=133&&type<=136;protocol=nd?"NDP":"ICMPv6";
        bool dad=type==135&&h.src.empty();
        QString name,help,extra;
        switch(type){
        case 133:name="RS · поиск маршрутизатора";help="Компьютер просит ближайший маршрутизатор рассказать о сети. Получатели — маршрутизаторы этого канала.";break;
        case 134:name="RA · объявление сети";help="Из адреса отправителя узнаём шлюз. Флаг A даёт возможность получить адрес через SLAAC. Флаг M указывает на DHCPv6, O — на дополнительные настройки.";break;
        case 135:name=dad?"NS · проверка DAD":h.dst.multicast()?"NS · поиск соседа":"NS · проверка соседа";
            help=dad?"Устройство ещё не использует адрес, поэтому отправитель — ::. Если придёт ответ, адрес уже занят.":
                h.dst.multicast()?"Узел узнаёт MAC по IPv6-адресу следующего участника. Запрос отправляется в специальную группу.":
                "MAC уже известен. Узел спрашивает соседа напрямую, чтобы убедиться, что он по-прежнему доступен.";break;
        case 136:name="NA · ответ соседа";help=n==24&&(p[4]&64)?
                "Сосед подтвердил доступность. MAC уже был в таблице, поэтому в ответе его можно не повторять.":
                "Участник сообщает, какому MAC соответствует адрес. Для ещё проверяемого адреса это означает конфликт.";break;
        case 128:name="Эхо-запрос";help="По идентификатору и номеру запроса отправитель узнает свой ответ.";break;
        case 129:name="Эхо-ответ";help="Получатель вернул данные запроса. Для связи нужен рабочий маршрут в обе стороны.";break;
        case 1:name="Адрес недоступен";help="Цель недоступна. Код 0 означает отсутствие маршрута, код 4 — закрытый порт.";break;
        case 2:name="Пакет слишком большой";extra="\nMTU   "+number(rd32(p+4));help="Маршрутизаторы IPv6 не разбивают пакет. Отправитель должен уменьшить размер данных.";break;
        case 3:name=p[1]?"Истекло время сборки":"Исчерпан Hop Limit";help=p[1]?"Получатель ждал недостающие части пакета 60 секунд.":"Адрес отправителя показывает один из переходов трассировки.";break;
        case 4:name="Ошибка параметра IPv6";extra="\nСмещение  "+number(rd32(p+4))+" Б";
            help=p[1]==1?"Неизвестный Next Header. Смещение указывает на поле, где записан номер протокола.":
                p[1]==2?"Неизвестный обязательный параметр. Смещение указывает на его тип.":
                p[1]==3?"В первом фрагменте должны уместиться все заголовки вплоть до транспортного.":
                "Получатель не смог разобрать заголовок. Смещение указано в байтах от начала IPv6.";break;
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
        if(type==134&&n>=16){
            auto pref=(p[5]>>3)&3;
            extra+="\nПриоритет  "+QString(pref==1?"высокий":pref==3?"низкий":"обычный");
            if(rd32(p+8))extra+="\nДоступность  "+number(rd32(p+8))+" мс";
            if(rd32(p+12))extra+="\nПовтор NS  "+number(rd32(p+12))+" мс";
        }
        if(nd)for(size_t off=type==133?8:type==134?16:24;off+2<=n;){
            auto v=p+off;size_t len=v[1]*8;if(!len||off+len>n)break;
            if((v[0]==1||v[0]==2)&&len==8){
                Mac mac;std::copy_n(v+2,6,mac.b.begin());extra+="\nMAC  "+qs(mac.str());
            }
            if(v[0]==3&&len==32)extra+="\nПрефикс  "+qs(v6::Address::read(v+16).str())+"/"+number(v[2])+
                "   L  "+number(!!(v[3]&128))+"   A  "+number(!!(v[3]&64))+"\nДействует  "+number(rd32(v+4))+" с   Предпочтителен  "+number(rd32(v+8))+" с";
            if(v[0]==5&&len==8)extra+="\nMTU  "+number(rd32(v+4));
            if(dad&&v[0]==14&&len==8){
                extra+="\nМетка проверки (Nonce)  "+
                       QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(v+2),6).toHex(' '));
                help+=" По этой метке устройство узнает собственный запрос, если тот вернётся по петле. Тогда оно повторит проверку.";
            }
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
        if(!((a==546&&z==547)||(a==547&&(z==546||z==547))))return;
        auto raw=[](const v6::Bytes& v){return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(v.data()),int(v.size())).toHex(':'));};
        protocol="DHCPv6";auto body=p+8;size_t bytes=n-8;
        v6::Bytes nested;
        QString prefix;
        if(a==547&&z==547){
            for(unsigned level=0;level<=v6::Relay::limit;++level){
                auto r=v6::Relay::parse(body,bytes);if(!r)return;
                auto name=QString::fromLatin1(v6::dhcpName(r->type));
                prefix+=name+"  →  ";
                if(full){
                    QString fields="Переходов  "+number(r->hops)+"\nLink-address  "+qs(r->link.str())+"\nPeer-address  "+qs(r->peer.str());
                    if(!r->interfaceId.empty())fields+="\nInterface-Id  "+raw(r->interfaceId);
                    if(r->linkLayer.size()==8&&rd16(r->linkLayer.data())==1)
                        fields+="\nMAC клиента  "+raw(r->linkLayer).mid(6);
                    layer("7 · DHCPv6 · "+name,fields,r->type==12?
                        "Агент переносит исходный запрос к серверу. Внутренний Link-address указывает, из какой сети выдать адрес.":
                        "Агент снимает один заголовок и возвращает вложенный ответ через нужный порт.");
                }
                nested=std::move(r->inner);body=nested.data();bytes=nested.size();
                if(body[0]!=12&&body[0]!=13)break;
            }
        }
        auto msg=v6::Dhcp::parse(body,bytes);if(!msg)return;auto& m=*msg;
        summary=prefix+QString::fromLatin1(v6::dhcpName(m.type));if(!m.ip.empty())summary+="   "+qs(m.ip.str());
        if(!m.pd.empty()){
            summary+="   IA_PD";
            if(!m.pd.front().prefixes.empty()){
                auto& net=m.pd.front().prefixes.back();
                summary+="  "+(net.network.empty()?"/"+number(net.bits):qs(net.str()));
            }else if(m.pd.front().status==6)summary+="  NoPrefixAvail";
        }
        if(!full)return;
        auto duration=[](uint32_t seconds){
            return seconds==0xffffffffu?QString("без ограничения"):number(seconds)+" с";
        };
        auto status=[](uint16_t code){
            auto text=number(code);
            switch(code){
            case 1:return text+" · UnspecFail · сервер не выполнил запрос";
            case 2:return text+" · NoAddrsAvail · нет свободных адресов";
            case 3:return text+" · NoBinding · сервер не нашёл аренду";
            case 4:return text+" · NotOnLink · адрес из другой сети";
            case 6:return text+" · NoPrefixAvail · нет свободного блока";
            default:return text;
            }
        };
        const bool response=m.type==2||m.type==7;
        const bool changed=!m.withdrawn.empty()&&m.messageStatus!=1&&!m.status;
        const bool lost=m.status==3||std::any_of(m.pd.begin(),m.pd.end(),[](auto& ia){return ia.status==3;});
        QString explanation;
        if(m.messageStatus==1)explanation="Сервер не обработал запрос. Клиент подождёт до следующей попытки.";
        else if(m.type==7&&lost)explanation="Сервер не нашёл запись об аренде. Если это ответ на Renew или Rebind, клиент повторно запросит аренду через Request.";
        else if(changed)explanation="Сервер отозвал прежний адрес и выдал новый. Перед использованием клиент проверит его на дубликаты.";
        else if(m.type==7&&!m.ip.empty()&&!m.valid&&!m.status&&!m.addressStatus)
            explanation="Сервер отозвал этот адрес. Клиент перестанет им пользоваться.";
        QString fields=summary+"\nТранзакция  "+hexNum(m.xid);
        if(!m.client.empty())fields+="\nDUID клиента  "+raw(m.client);
        if(!m.server.empty())fields+="\nDUID сервера  "+raw(m.server);
        if(m.messageStatus)fields+="\nСтатус сообщения  "+status(m.messageStatus);
        if(m.ia){
            fields+="\nIA_NA    IAID "+number(m.iaid);
            if(response&&(m.t1||m.t2))fields+="    T1 "+duration(m.t1)+"    T2 "+duration(m.t2);
            if(m.status)fields+="\nСтатус IA_NA  "+status(m.status);
            if(m.addressStatus)fields+="\nСтатус IAADDR  "+status(m.addressStatus);
            if(!m.withdrawn.empty()){
                fields+="\nIAADDR  "+qs(m.withdrawn.str())+"    Срок действия 0 с";
                fields+=changed?"\nНовый IAADDR  ":"\nIAADDR  ";
                fields+=qs(m.ip.str());
            }
            if(response&&!m.ip.empty()){
                if(m.valid)fields+="\nПредпочтителен "+duration(m.preferred)+"    Адрес действует  "+duration(m.valid);
                else if(m.type==7)fields+="\nСрок действия адреса  0 с";
            }
        }
        if(!m.dns.empty())fields+="\nDNS  "+qs(m.dns.str());
        if(m.preference>=0)fields+="\nПриоритет сервера  "+number(m.preference);
        if(m.elapsed>=0)fields+="\nС начала обмена  "+number(m.elapsed*10)+" мс";
        if(m.solMax)fields+="\nМаксимальный интервал Solicit  "+duration(m.solMax);
        if(m.infoMax)fields+="\nМаксимальный интервал Information-request  "+duration(m.infoMax);
        if(!m.pd.empty()){
            for(auto& ia:m.pd){
                fields+="\nIA_PD    IAID "+number(ia.iaid);
                if(response&&(ia.t1||ia.t2))fields+="    T1 "+duration(ia.t1)+"    T2 "+duration(ia.t2);
                if(ia.status)fields+="\nСтатус IA_PD  "+status(ia.status);
                for(auto& net:ia.prefixes){
                    fields+="\nIA Prefix    "+qs(net.str());
                    if(response&&net.valid)fields+="\nПредпочтителен "+duration(net.preferred)+"    Действует "+duration(net.valid);
                    else if(m.type==7&&!net.valid)fields+="    Срок действия 0 с";
                }
            }
            layer("7 · DHCPv6-PD",fields,!explanation.isEmpty()?explanation:
                m.type==1?"Роутер запрашивает блок для своих внутренних сетей. Сервер может предложить другую длину.":
                m.type==2?"Предложение ещё не даёт права раздавать адреса. Дождитесь Request и Reply.":
                m.type==5?"Маршрутизатор продлевает срок у прежнего сервера.":m.type==6?"Срок T2 истёк или связь восстановилась. Запрос может принять другой сервер.":
                m.type==8?"Маршрутизатор возвращает блок провайдеру.":"Из полученного блока роутер выделяет по /64 для своих портов. Шлюз определяется отдельно по RA.");
            return;
        }
        layer("7 · DHCPv6",fields,!explanation.isEmpty()?explanation:
              m.type==1?"Клиент ищет сервер, который выдаёт адреса.":m.type==2?"Сервер предлагает свободный адрес. Клиенту ещё предстоит запросить его.":
              m.type==3?"Клиент выбрал предложение. Теперь сервер может закрепить адрес.":m.type==9?"Проверка DAD обнаружила конфликт. Клиент отклоняет адрес.":
              m.type==11?"У клиента уже есть адрес. Он запрашивает дополнительные сведения.":"Обмен настройками IPv6. Шлюз по умолчанию клиент узнаёт отдельно из объявления RA.");
    }
}
