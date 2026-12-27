#include "Bridge.h"
#include <cmath>

namespace {
QString number(quint64 n){return QString::number(n);}
QString hexNum(quint32 n){return "0x"+QString::number(n,16).rightJustified(4,'0');}
struct Dissection {
    QString protocol="Ethernet",summary;
    List layers;
    bool full=false;
    void layer(QString name,QString fields,QString why){
        if(full)layers<<Map{{"name",name},{"fields",fields},{"why",why}};
    }
    #include "Packet6.inc"
    #include "PacketMpls.inc"
    #include "PacketOspf.inc"
    explicit Dissection(const Frame& f,bool detail=false):full(detail){
        auto eth=EthHdr::parse(f);if(!eth)return;
        auto p=f.data()+14;auto n=f.size()-14;
        int type=eth->ethertype;
        if(full)layer("2 · Ethernet",qs(eth->src.str())+" → "+qs(eth->dst.str())+"\nТип / длина  "+hexNum(type)+"    "+number(f.size())+" байт",
            eth->dst.isBroadcast()?"Широковещательный адрес. Кадр получат все порты этой VLAN, кроме входного.":"MAC-адреса определяют отправителя и получателя на этом участке сети.");
        if(type==ETH_VLAN&&n>=4){
            int vlan=rd16(p)&4095;type=rd16(p+2);n-=4;p+=4;
            layer("2 · IEEE 802.1Q","VLAN "+number(vlan)+"    Тип "+hexNum(type),"Тег указывает, к какой виртуальной сети относится кадр.");
        }
        if(eth->dst==l2::slow||eth->dst==l2::shared){
            auto v=l2::parse(*eth,f);
            if(auto x=l2::Exchange::decode(v)){
                protocol=v.pid==l2::lacp?"LACP":"PAgP";summary="Группа "+number(x->actor.key)+" · порт "+number(x->actor.port);
                if(full)layer("2 · "+protocol,qs(x->actor.system.str())+"    "+summary+"\nФлаги "+hexNum(x->actor.flags)+
                    "\nСосед  "+(x->partner.present()?qs(x->partner.system.str())+" · порт "+number(x->partner.port):QString("пока не подтверждён")),
                    "Коммутаторы сверяют идентификаторы партнёров. Совместимые линии работают как один логический канал.");
            }else if(auto x=l2::Trunk::decode(v)){
                protocol="DTP";summary=QStringList{"","trunk","access","desirable","auto"}.at(x->mode);
                if(full)layer("2 · DTP","Режим  "+summary+"\nДомен  "+qs(x->domain)+"\nТранк  "+(x->operational?"да":"нет"),
                    "Два порта auto останутся в режиме access. Запустить согласование может сосед desirable или trunk.");
            }else if(auto x=l2::Vtp::decode(v)){
                protocol="VTP";summary=qs(x->domain)+" · версия "+number(x->revision);
                if(full){
                    QString fields=x->code==1?"Частей  "+number(x->sequence):"Часть  "+number(x->sequence);
                    for(auto& [id,name]:x->vlans)fields+="\n"+number(id)+"   "+qs(name);
                    layer("2 · VTP v2",summary+"\n"+fields,"В пределах домена коммутаторы принимают более новую версию списка VLAN после получения всех частей.");
                }
            }
            return;
        }
        if(eth->dst==stpMulticast()&&n>=38){
            auto bp=StpBpdu::parse(p+3,n-3);if(!bp)return;
            protocol=bp->version==2?"RSTP":"STP";summary="BPDU · стоимость "+number(bp->rootPathCost);
            if(full)layer("2 · "+protocol,"Корень  "+QString::number(bp->rootId,16)+"\nМост    "+QString::number(bp->bridgeId,16)+"\nПорт    "+hexNum(bp->portId)+"    Цена "+number(bp->rootPathCost),"Мосты сравнивают путь к корню и блокируют лишние линии, чтобы не было петли.");
            return;
        }
        if(type==0x888e&&n>=99&&p[1]==3){
            protocol="EAPOL";
            auto info=rd16(p+5);
            int message=(info&128)?((info&256)?3:1):((info&512)?4:2);
            summary="WPA2 · "+number(message)+" из 4";
            if(full)layer("2 · EAPOL-Key",summary+"\nПовтор "+number(rd32(p+13))+"    MIC "+((info&256)?"есть":"нет"),
                QStringList{"","Точка доступа отправляет случайное значение.","Станция подтверждает владение общим ключом.","Точка подтверждает параметры соединения.","Станция готова передавать данные."}.at(message));
            return;
        }
        if(type==ETH_ARP){
            auto arp=ArpPkt::parse(p,n);if(!arp)return;protocol="ARP";
            bool request=arp->op==1;
            summary=request?"Кто имеет "+qs(arp->tpa.str())+"?":qs(arp->spa.str())+" · "+qs(arp->sha.str());
            if(full)layer("2 · ARP",QString(request?"Запрос (1)":"Ответ (2)")+"\n"+qs(arp->spa.str())+"   "+qs(arp->sha.str())+"\n"+qs(arp->tpa.str())+"   "+qs(arp->tha.str()),request&&!arp->spa.v?"Перед настройкой адреса клиент проверяет, свободен ли он. Если кто-то ответит, клиент сообщит серверу DHCP о конфликте.":request?"Отправитель ищет MAC следующего узла. Для другой подсети обычно нужен MAC шлюза.":"Узел сообщает свой MAC. Теперь отправитель может передать IP-пакет.");
            return;
        }
        if(type==ETH_IPV6){ip6(p,n);return;}
        if(type==mpls::etherType){labelled(p,n);return;}
        if(type==ETH_IPV4)ip4(p,n);
    }
    void ip4(const uint8_t* p,size_t n){
        protocol="IPv4";auto ip=Ipv4Hdr::parse(p,n);
        if(!ip||ip->totalLen>n||ip->totalLen<20){summary="Повреждён заголовок IPv4";return;}
        summary=qs(ip->src.str())+" → "+qs(ip->dst.str());
        if(full)layer("3 · IPv4",summary+"\nTTL "+number(ip->ttl)+"    ID "+number(ip->id)+"    Протокол "+number(ip->proto)+"\nДлина "+number(ip->totalLen)+"    Сумма "+hexNum(rd16(p+10))+" ✓",
            ip->proto==89?"OSPF работает на этом участке сети. TTL равен 1, поэтому пакет не покинет его.":ip->ttl==1?"На следующем маршрутизаторе срок жизни транзитного пакета истечёт.":"При пересылке маршрутизатор уменьшает TTL на 1 и обновляет контрольную сумму.");
        p+=20;n=ip->totalLen-20;
        if(ip->proto==1&&n>=8){
            protocol="ICMP";QString name=p[0]==8?"Эхо-запрос":p[0]==0?"Эхо-ответ":p[0]==11?"Время истекло":p[0]==3&&p[1]==4?"Нужна фрагментация · MTU "+number(rd16(p+6)):p[0]==3?"Узел или сеть недоступны":"Сообщение ICMP";
            summary=name+" · "+summary;
            if(full)layer("3 · ICMP",name+"\nТип "+number(p[0])+"    Код "+number(p[1])+"    Сумма "+hexNum(rd16(p+2))+
                ((p[0]==0||p[0]==8)?"\nID "+number(rd16(p+4))+"    Номер "+number(rd16(p+6)):QString()),
                p[0]==3&&p[1]==4?"Пакет больше MTU, а установленный DF запрещает фрагментацию. Проверьте согласование TCP MSS.":p[0]==8?"Ping ожидает ответ с тем же идентификатором и номером.":p[0]==0?"Ответ подтверждает, что есть путь к цели и обратно.":"ICMP сообщает отправителю о проблеме доставки.");
            return;
        }
        auto readEsp=[&](bool encap){
            protocol="ESP";
            if(n<36||n%4){summary="Неполный пакет ESP";return;}
            summary="SPI "+hexNum(rd32(p))+"   ·   SEQ "+number(rd32(p+4));
            if(encap)summary+="   ·   NAT-T";
            if(full)layer("3 · IPsec ESP",summary+"\nЗашифровано "+number(n-32)+" Б    Проверочная метка 16 Б",
                "SPI указывает принимающему маршрутизатору, какой сеанс использовать. Номер SEQ помогает распознать повтор. Чтобы увидеть исходные адреса, откройте пакет внутри площадки.");
            return;
        };
        if(ip->proto==50){readEsp(false);return;}
        if(ip->proto==47&&n>=4){
            protocol="GRE";summary="Туннель GRE";
            uint32_t key=0;auto off=vpn::greStart(p,n,key);if(!off)return;
            auto inner=Ipv4Hdr::parse(p+off,n-off);if(!inner)return;
            summary=ipText(inner->src)+" → "+ipText(inner->dst)+" · внутри GRE";
            layer("3 · GRE","Тип 0x0800    Заголовок "+number(off)+" Б"+(key?"    Ключ "+number(key):QString()),
                  "GRE помещает один пакет в другой. Ключ различает туннели, но не скрывает содержимое.");
            layer("3 · IPv4 внутри GRE",summary+"\nTTL "+number(inner->ttl)+"    Протокол "+number(inner->proto)+"    Длина "+number(inner->totalLen),
                "На внешнем участке провайдер доставляет пакет к адресу второго конца туннеля. Исходные адреса находятся внутри.");
            if(inner->proto==6&&n>=off+40){
                auto tcp=TcpHdr::parse(p+off+20,n-off-20);
                if(tcp)layer("4 · TCP внутри GRE",number(tcp->sport)+" → "+number(tcp->dport)+"\nSEQ "+number(tcp->seq)+
                    (tcp->mssOption()?"    MSS "+number(*tcp->mssOption()):QString()),"При входе в туннель маршрутизатор может уменьшить MSS в SYN, чтобы заголовки поместились в MTU.");
            }
            return;
        }
        if(ip->proto==eigrp::proto){
            protocol="EIGRP";auto msg=eigrp::Packet::parse(p,n);
            if(!msg){summary="Недопустимый пакет EIGRP";return;}
            summary=qs(msg->name())+"   ·   AS "+number(msg->asn);
            if(!msg->routes.empty())summary+="   ·   "+qs(eigrp::destination(msg->routes[0].prefix));
            if(!full)return;
            QString info=summary+"\nSEQ "+number(msg->sequence)+"    ACK "+number(msg->ack)+"    Сумма "+hexNum(rd16(p+2))+" ✓";
            if(msg->parameters)info+="\nУдержание "+number(msg->hold)+" с";
            int shown=0;
            for(auto& ad:msg->routes){
                if(++shown>12){info+="\nЕщё сетей "+number(msg->routes.size()-12);break;}
                info+="\n"+qs(eigrp::destination(ad.prefix))+"   ·   "+(ad.metric.reachable()?"RD "+number(ad.metric.value())+"    переходов "+number(ad.metric.hops):"недоступна");
            }
            layer("3 · EIGRP",info,msg->opcode==eigrp::query?"Маршрутизатор потерял предпочтительный путь и запрашивает у соседей сведения о сети.":
                msg->opcode==eigrp::reply?"Ответ сообщает доступный путь или подтверждает отсутствие маршрута.":
                msg->opcode==eigrp::update?"Сосед передаёт пути. К полученной метрике добавляется стоимость местного интерфейса с учётом самого медленного звена.":
                msg->ack?"Получатель подтверждает конкретный номер SEQ. Если подтверждение не придёт, отправитель повторит пакет.":
                "Приветствия обнаруживают соседей. Должны совпасть AS и коэффициенты метрики.");
            return;
        }
        if(ip->proto==89){ospf(p,n);return;}
        bool tcp=ip->proto==6;if((!tcp&&ip->proto!=17)||n<(tcp?20:8))return;
        protocol=tcp?"TCP":"UDP";
        auto src=rd16(p),dst=rd16(p+2);auto port=[&](int v){return src==v||dst==v;};
        if(tcp){
            QStringList flags;
            int bit=1;for(auto name:{"FIN","SYN","RST","PSH","ACK","URG"}){if(p[13]&bit)flags<<name;bit<<=1;}
            summary=flags.join(", ")+" · "+number(src)+" → "+number(dst);
        }
        if(full){
            QString detail=number(src)+" → "+number(dst);
            if(tcp){
                detail+="\nSEQ "+number(rd32(p+4))+"    ACK "+number(rd32(p+8))+"\nОкно "+number(rd16(p+14))+"    Флаги";
                int bit=1;for(auto name:{"FIN","SYN","RST","PSH","ACK","URG"}){if(p[13]&bit)detail+=" "+QString(name);bit*=2;}
            }else detail+="    Длина "+number(rd16(p+4));
            detail+="\nСумма "+hexNum(rd16(p+(tcp?16:6)));
            layer("4 · "+protocol,detail,tcp?((p[13]&2)?"SYN согласует начальные номера последовательности.":"ACK указывает следующий ожидаемый байт. Окно ограничивает объём неподтверждённых данных."):"Порты доставляют дейтаграмму нужной службе. UDP не подтверждает доставку.");
        }
        size_t offset=tcp?(p[12]>>4)*4:8;if(offset>n||offset<(tcp?20:8))return;p+=offset;n-=offset;
        const bool natt=!tcp&&port(4500);
        if(natt){
            if(n==1&&p[0]==0xff){
                protocol="NAT-T";summary="Поддержание записи NAT · 1 Б";
                layer("4 · NAT-T","UDP 4500    Содержимое FF","Когда данных нет, маленький пакет обновляет время записи на маршрутизаторе провайдера. Ответ не нужен. Доступность соседа проверяет DPD.");
                return;
            }
            if(n<4)return;
            if(rd32(p)){
                if(n>=36&&n%4==0){
                    layer("4 · NAT-T","ESP внутри UDP    SPI "+hexNum(rd32(p)),
                          "Сразу после UDP идёт ненулевой SPI. Так шлюз узнаёт защищённые данные. Дополнительный заголовок UDP занимает 8 байт.");
                    readEsp(true);
                }
                return;
            }
            layer("4 · NAT-T","Маркер IKE    00 00 00 00",
                  "На порту 4500 встречаются и служебные сообщения, и данные. Четыре нулевых байта перед заголовком указывают на IKEv2.");
            p+=4;n-=4;
        }
        if(!tcp&&(port(500)||natt)&&n>=28&&p[17]==0x20&&rd32(p+24)==n){
            protocol="IKEv2";
            summary=QString(p[18]==34?"IKE_SA_INIT":p[18]==35?"IKE_AUTH":p[18]==37?"INFORMATIONAL":"IKEv2")+
                (p[19]&32?" · ответ":" · запрос")+(natt?" · NAT-T":"");
            if(full){
                auto spi=[](const uint8_t* b){return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(b),8).toHex());};
                layer("7 · IKEv2",summary+"    ID "+number(rd32(p+20))+"\nSPI инициатора   "+spi(p)+"\nSPI ответчика    "+spi(p+8),
                    p[18]==34?"Стороны согласуют алгоритмы и передают открытые параметры обмена. При первом запросе SPI ответчика ещё неизвестен.":
                    p[18]==35?"Внутри защищённого сообщения стороны проверяют друг друга и согласуют сети, чей трафик нужно передавать через ESP.":
                    "Проверка доступности соседа внутри защищённого служебного канала. Ответ вернёт тот же номер сообщения.");
                if(p[18]==34){
                    bool srcTest=false,dstTest=false;
                    auto kind=p[16];
                    for(size_t at=28;kind&&at+4<=n;){
                        auto len=rd16(p+at+2);
                        if(len<4||at+len>n)break;
                        if(kind==41&&len==28){
                            srcTest|=rd32(p+at+4)==16388;
                            dstTest|=rd32(p+at+4)==16389;
                        }
                        kind=p[at];at+=len;
                    }
                    if(srcTest&&dstTest)layer("7 · Обнаружение NAT","NAT_DETECTION_SOURCE_IP\nNAT_DETECTION_DESTINATION_IP",
                        "Шлюз сверит отпечатки адресов и портов с тем, что получил. Если по дороге подменился адрес или порт, следующий обмен пойдёт через UDP 4500.");
                }
            }
            return;
        }
        if(port(646)&&n){distribution(p,n,tcp);return;}
        if(!tcp&&n>=32){
            auto off=vpn::modelOffset(p,n);
            int kind=vpn::wireType(p+off,n-off);
            if(kind){
                protocol=off?"AWG2":"WireGuard";
                auto size=n-off;
                summary=kind==1?"Инициатор · начало рукопожатия":kind==2?"Ответ на рукопожатие":kind==3?"Ответ Cookie":size==32?"Поддержание сеанса":"Защищённые данные";
                auto fields=summary+"\nТип "+number(kind)+"    Сообщение "+number(size)+" Б";
                if(off)fields+="\nУчебный заголовок "+number(off)+" Б";
                layer("VPN · "+protocol,fields,off?"Учебный профиль показывает влияние дополнительных байтов на MTU. Формат обёртки предназначен только для тренажёра.":kind<4?
                     "Соседи подтверждают ключи перед передачей. Внешние адреса и UDP-порты видны на линии.":
                     "Содержимое защищено. Чтобы посмотреть исходный пакет, откройте кадр на линии до туннеля или после выхода из него.");
                return;
            }
        }
        if(!tcp&&(port(161)||port(162))){
            auto packet=snmp::Message::read(p,n);if(!packet)return;
            protocol="SNMP";summary=qs(snmp::kind(packet->type))+" · "+QString::number(packet->id);
            if(!packet->fields.empty())summary+=" · "+qs(snmp::label(packet->fields.front().name));
            if(full){
                QString fields="SNMPv2c    "+summary+"\nГруппа    "+qs(packet->community);
                if(packet->type==snmp::Bulk)fields+="\nСтрок    "+number(packet->index);
                if(packet->type==snmp::Response&&packet->status)fields+="\nОшибка    "+number(packet->status);
                for(const auto& item:packet->fields){
                    auto key=qs(snmp::label(item.name));
                    fields+="\n"+key;
                    if(item.value.tag!=snmp::Null)fields+="   "+(item.value.tag==snmp::Object?qs(snmp::label(item.value.path)):
                        key.startsWith("ifPhysAddress")?QString::fromLatin1(QByteArray::fromStdString(item.value.bytes).toHex(':')):qs(item.value.show()));
                }
                layer("7 · SNMP",fields,packet->type==snmp::Trap?"Устройство само сообщает о событии на порт 162. Такой пакет не требует подтверждения.":
                    "Станция опрашивает агента на порту 161. Номер запроса связывает ответ с вопросом. В версии SNMPv2c имя группы передаётся открыто.");
            }
            return;
        }
#include "PacketEquipment.inc"
#include "PacketApplications.inc"
        if(tcp&&port(bgp::port)&&n>=19){
            int size=bgp::frameSize(p,n);if(size<19)return;
            protocol="BGP";
            auto code=p[18];p+=19;n=size_t(size-19);
            if(code==bgp::Open){
                bgp::Offer o;if(bgp::parseOpen(p,n,o))return;
                summary="OPEN · AS "+number(o.asn)+" · "+ipText(o.id);
                layer("7 · BGP",summary+"\nHold Time "+number(o.hold)+" с    AS4 "+(o.as4?"да":"нет")+"\nRoute Refresh "+(o.refresh?"да":"нет"),"Соседи сверяют номера AS и согласуют время ожидания. При несовпадении настроек сеанс закрывается.");
            }else if(code==bgp::Keepalive){
                summary="KEEPALIVE · "+ipText(ip->src);
                layer("7 · BGP",summary,"Маршрутизатор подтверждает готовность сеанса. Если долго нет сообщений, сосед снимет полученные маршруты.");
            }else if(code==bgp::Refresh){
                summary="ROUTE-REFRESH · AFI "+number(rd16(p))+" / SAFI "+number(p[3]);
                layer("7 · BGP",summary,"Сосед просит ещё раз передать разрешённые объявления. Сеанс TCP и доступные маршруты сохраняются.");
            }else if(code==bgp::Notification){
                summary="NOTIFICATION · "+number(p[0])+"/"+number(p[1]);
                layer("7 · BGP",summary,p[0]==6&&p[1]==1?"Сосед получил больше сетей, чем разрешает его лимит.":p[0]==2&&p[1]==2?"Номер AS в OPEN отличается от настроенного у соседа.":"Сеанс прекращён. Проверьте параметры соседей и таймеры.");
            }else{
                bgp::Delta d;if(!bgp::parseUpdate(p,n,d,true,false,true))return;
                if(!d.announce.empty()){
                    summary="UPDATE · "+qs(bgp::label(d.announce.front()));
                    QString fields=summary+"\nNEXT_HOP "+ipText(d.path.next)+"\nAS_PATH "+(d.path.as.empty()?"пуст":qs(d.path.pathText()))+
                        "\nMED "+number(d.path.med);
                    if(d.hasLocalPref)fields+="\nLOCAL_PREF "+number(d.path.localPref);
                    if(!d.path.communities.empty())fields+="\nCOMMUNITY "+qs(d.path.tags());
                    if(d.path.originator.v)fields+="\nORIGINATOR_ID "+ipText(d.path.originator);
                    if(!d.path.clusters.empty())fields+="\nCLUSTER_LIST "+qs(d.path.clusterText());
                    layer("7 · BGP",fields,d.path.originator.v?"Отражатель передал маршрут внутри AS. Идентификатор источника и цепочка кластеров позволяют остановить петлю.":"Сосед предлагает маршрут. Если своя AS уже встречается в AS_PATH, маршрут образует петлю и будет отклонён.");
                }else{
                    summary=d.withdraw.empty()?"UPDATE · конец таблицы":"UPDATE · отзыв "+qs(bgp::label(d.withdraw.front()));
                    layer("7 · BGP",summary,"Отзыв снимает путь через этого соседа. При наличии запасного маршрута сеть останется доступной.");
                }
            }
        }else if(!tcp&&(port(67)||port(68))){
            protocol="DHCP";auto d=DhcpPkt::parse(p,n);if(!d)return;
            QStringList types{"?","DISCOVER","OFFER","REQUEST","DECLINE","ACK","NAK","RELEASE","INFORM"};
            summary=types.value(d->msgType(),"?")+" · "+qs(d->chaddr.str());
            if(full){
                auto type=d->msgType();
                QString fields=summary+"\nxid   "+hexNum(d->xid);
                if(d->ciaddr.v)fields+="\nТекущий адрес   "+qs(d->ciaddr.str())+"    ciaddr";
                if(d->yiaddr.v)fields+="\nАдрес клиента   "+qs(d->yiaddr.str())+"    yiaddr";
                if(d->giaddr.v)fields+="\nРетранслятор   "+qs(d->giaddr.str())+"    giaddr";
                auto ipOption=[&](uint8_t code,QString name){
                    if(auto o=d->opt(code))fields+="\n"+name+"   "+qs(Ipv4(rd32(o->data())).str())+"   ("+number(code)+")";
                };
                auto timer=[&](uint8_t code,QString text){
                    if(auto value=d->number(code))fields+="\n"+text+"   "+number(*value)+" с   ("+number(code)+")";
                };
                ipOption(54,"Сервер");ipOption(50,"Запрошен");ipOption(1,"Маска");
                ipOption(3,"Шлюз");ipOption(6,"DNS");
                timer(51,"Аренда");timer(58,"Продление T1");timer(59,"Повторная привязка T2");
                QString why;
                switch(type){
                    case DHCP_DISCOVER:why="Клиент ищет сервер DHCP. Он ещё не знает своего адреса, поэтому рассылает запрос по всей локальной сети.";break;
                    case DHCP_OFFER:why="Сервер временно зарезервировал адрес. Если есть несколько предложений, клиент выберет одно из них.";break;
                    case DHCP_REQUEST:why=!d->ciaddr.v?"Клиент выбрал предложение. Опция 54 указывает выбранный сервер, а опция 50 содержит адрес клиента.":
                        (d->flags&0x8000)?"На T2 клиент обращается ко всем доступным серверам. Старый адрес действует до конца аренды.":
                        "Клиент продлевает аренду напрямую у сервера, который выдал адрес. Для этого важен обратный маршрут.";break;
                    case DHCP_DECLINE:why="На проверку ARP ответил другой узел. Клиент отказался от адреса, и сервер временно исключит его из выдачи.";break;
                    case DHCP_ACK:why=!d->yiaddr.v?"Сервер сообщает параметры сети клиенту с уже настроенным адресом.":
                        d->ciaddr.v?"Сервер подтвердил продление. Таймеры T1 и T2 начинают отсчёт заново.":
                        "Сервер подтвердил аренду. Клиент проверит адрес через ARP и начнёт им пользоваться, если нет конфликта.";break;
                    case DHCP_NAK:why="Сервер не подтвердил адрес. Клиенту нужно перестать им пользоваться и заново начать поиск.";break;
                    case DHCP_RELEASE:why="Клиент возвращает адрес до истечения срока аренды. Сервер сможет сразу предложить его другому устройству.";break;
                    case DHCP_INFORM:why="Адрес уже задан. Клиент запрашивает только параметры сети.";break;
                    default:why="Опция 53 определяет тип сообщения DHCP.";
                }
                if(d->giaddr.v)why+=" Поле giaddr указывает сеть за ретранслятором.";
                layer("7 · DHCP",fields,why);
            }
        }else if(!tcp&&port(53)){
            protocol="DNS";auto d=DnsMsg::parse(p,n);if(!d||d->questions.empty())return;
            summary=QString(d->qr?"Ответ · ":"Запрос · ")+qs(d->questions[0].name);
            layer("7 · DNS",summary+"\nID "+number(d->id)+"    Код "+number(d->rcode)+"    Ответов "+number(d->answers.size()),d->rcode==3?"У сервера нет такого имени. Проверьте зону.":"Имя сопоставляется с адресом. TTL записи задаёт время хранения в кэше.");
        }else if(!tcp&&port(hsrp::port)&&n==20){
            auto hm=hsrp::Packet::parse(p,n);if(!hm)return;
            protocol="HSRP";
            summary=qs(hsrp::opName(hm->op))+" · "+qs(hsrp::roleName(hm->role))+" · "+ipText(hm->vip);
            if(full)layer("7 · HSRP",summary+"\nГруппа "+number(hm->group)+"    Приоритет "+number(hm->priority)+
                "\nВиртуальный MAC "+qs(hsrp::virtualMac(hm->group).str())+"\nHello "+number(hm->hello)+" с    Hold "+number(hm->hold)+" с",
                hm->op==hsrp::Coup?"Сосед с более высоким приоритетом запрашивает роль активного шлюза.":hm->op==hsrp::Resign?
                "Активный маршрутизатор освобождает адрес. Резервный может сразу принять его.":"Маршрутизаторы следят за состоянием друг друга. Если активный шлюз перестанет отправлять Hello, резервный примет тот же IP и MAC.");
        }else if(!tcp&&port(123)&&n>=48){
            protocol="NTP";
            int mode=p[0]&7;
            summary=QString(mode==3?"Запрос":mode==4?"Ответ":"Служебное сообщение")+" · NTPv"+number((p[0]>>3)&7);
            if(full){
                QString timestamps;
                for(int i=1;i<=3;++i){
                    auto value=NetworkClock::get(p+16+8*i);
                    if(value)timestamps+="\n"+QString(i==1?"Отправлено клиентом":i==2?"Принято сервером":"Передано")+"  "+QString::number(NetworkClock::read(value)/1e9,'f',9);
                }
                layer("7 · NTP",summary+"    Stratum "+number(p[1])+timestamps,"Клиент использует четыре отметки времени. Вместе с моментом получения ответа они дают смещение часов и сетевую задержку.");
            }
        }else if(!tcp&&dst==514&&n>=4){
            protocol="Syslog";summary=QString::fromUtf8(reinterpret_cast<const char*>(p),qMin<size_t>(n,240));
            layer("7 · Syslog",summary,"Журнал получает сообщение по UDP. Число в угловых скобках кодирует источник и важность сообщения. Подтверждение не требуется.");
        }else if(!tcp&&n>=4&&(port(69)||(src>=32768&&dst>=32768&&rd16(p)>=3&&rd16(p)<=5&&n<=516))){
            int code=rd16(p);
            if(code>=1&&code<=5){
                protocol="TFTP";
                summary=QStringList{"","RRQ · чтение","WRQ · запись","DATA · данные","ACK · подтверждение","ERROR · ошибка"}.at(code);
                if(code<=2)summary+="  "+QString::fromUtf8(reinterpret_cast<const char*>(p+2),n-2).section(QChar(0),0,0);
                else summary+="  #"+number(rd16(p+2));
                if(code==3)summary+=" · "+number(n-4)+" Б";
                layer("7 · TFTP",summary,code<=2?"Запрос идёт на UDP 69. Сервер выделит отдельный порт для этой передачи.":code==5?"Сервер отклонил запрос. Проверьте имя и разрешение на запись.":"Получатель подтверждает номер каждого блока. Блок короче 512 байт завершает передачу.");
            }
        }else if(!tcp&&port(520)){
            protocol="RIP";layer("7 · RIPv2","Записей "+number(n>=4?(n-4)/20:0),"Маршрутизаторы обмениваются сетями и расстояниями в переходах.");
        }else if(tcp&&proxy::parse(p,n)){
            auto target=*proxy::parse(p,n);
            protocol="VLESS";summary="Прокси → "+ipText(target.ip)+":"+number(target.port);
            layer("7 · VLESS",summary+"\nВерсия 0   ·   TCP   ·   IPv4\nЗаголовок 26 Б   ·   данные "+number(n-proxy::headerSize)+" Б",
                  "Адрес в IPv4 ведёт на прокси. Здесь указан сам сайт. Прокси откроет к нему второе соединение TCP. В учебном профиле шифрование отключено.");
            if(n>=30&&std::equal(p+26,p+30,"GET "))layer("7 · HTTP",QString::fromUtf8(reinterpret_cast<const char*>(p+26),qMin<size_t>(n-26,150)).section("\r\n",0,0),"Запрос передаётся вместе с заголовком VLESS.");
        }else if(tcp&&n&&(port(80)||(n>=4&&std::equal(p,p+4,"GET "))||(n>=5&&std::equal(p,p+5,"HTTP/")))){
            protocol="HTTP";summary=QString::fromUtf8(reinterpret_cast<const char*>(p),qMin<size_t>(n,150)).section("\r\n",0,0);
            layer("7 · HTTP",summary,"Запрос и ответ идут через установленное соединение TCP.");
        }
    }
};
}
void Bridge::observe(int wire,const FrameSight& s){
    auto it=net_->cables.find(wire);if(it==net_->cables.end()||!s.frame)return;
    auto& link=*it->second.link;
    const auto id=++serial_;
    link.lookup=[this,wire](uint64_t seq){
        auto it=pendingFrames.find({wire,seq});
        return it==pendingFrames.end()?0:it->second;
    };
    auto label=[](Port* p){return qs(p->owner->hostname)+" · "+qs(p->name);};
    Dissection packet(*s.frame);
    Record r;
    r.a=s.dir?it->second.b:it->second.a;r.b=s.dir?it->second.a:it->second.b;
    r.wire=wire;r.dir=s.dir;r.sequence=s.serial;r.parent=s.parent;r.time=s.time;r.serial=id;
    r.copper=!link.air;r.metres=s.metres;
    r.serialization=s.serialization;r.propagation=s.propagation;r.queued=s.queued;
    // Time on screen is deliberately stretched. Base it on recorded propagation,
    // compress long paths, keep both endpoints legible, never change engine time.
    if(r.copper)r.visualMs=qRound(134.+1050.*(1.-std::exp(-double(s.propagation)/690.))
                                      +std::min(95.,std::log1p(double(s.serialization)/US)*15.)
                                      +180.*std::log1p(std::max(0.,r.metres-100.)/450.));
    r.from=label(link.end[s.dir]);r.to=label(link.end[1-s.dir]);r.protocol=packet.protocol;
    r.summary=packet.summary;r.bytes=*s.frame;r.decision="Кадр в пути. Продолжите симуляцию.";
    pendingFrames[{wire,s.serial}]=id;
    records.push_back(std::move(r));
    if(records.size()>2000){
        auto& first=records.front();pendingFrames.erase({first.wire,first.sequence});
        records.pop_front();
    }
    signalsPending=true;
    if(!paced_&&++burst<=24)emit frame(wire,s.dir,packet.protocol,id);
}
void Bridge::clearEvents(){records.clear();pendingFrames.clear();signalsPending=false;emit traffic();}
List Bridge::events(QString filter,int cable)const{
    List list;
    for(auto it=records.rbegin();it!=records.rend()&&list.size()<300;++it){
        if(paced_&&!it->received)continue;
        if(cable>0&&it->wire!=cable)continue;
        if(!filter.isEmpty()&&it->protocol!=filter)continue;
        list<<Map{{"serial",it->serial},{"proto",it->protocol},{"from",it->from},{"to",it->to},{"summary",it->summary},{"time",QString::number(double(it->time)/SEC,'f',6)},{"wire",it->wire}};
    }
    return list;
}
const Bridge::Record* Bridge::record(int id)const{
    if(records.empty()||id<records.front().serial||id>records.back().serial)return nullptr;
    return &records[size_t(id-records.front().serial)];
}
Map Bridge::hop(int id)const{
    auto item=record(id);if(!item)return {};
    auto& r=*item;
    Map data{{"serial",r.serial},{"wire",r.wire},{"a",r.a},{"b",r.b},{"parent",r.parent},{"proto",r.protocol},
             {"from",r.from},{"to",r.to},{"summary",r.summary},{"decision",r.decision},{"received",r.received},{"visualMs",r.visualMs}};
    if(r.copper)data.insert({{"metres",r.metres},{"propagationNs",qulonglong(r.propagation)},
                            {"serializationNs",qulonglong(r.serialization)},{"queuedNs",qulonglong(r.queued)}});
    if((r.protocol=="IKEv2"||r.protocol=="ESP"||r.protocol=="NAT-T")&&r.bytes.size()>=34){
        const size_t start=rd16(r.bytes.data()+12)==ETH_VLAN?18:14;
        if(auto h=Ipv4Hdr::parse(r.bytes.data()+start,r.bytes.size()-start)){
            data["source"]=ipText(h->src);data["destination"]=ipText(h->dst);
        }
    }
    return data;
}
Map Bridge::details(int id)const{
    for(auto& r:records)if(r.serial==id){
        Dissection p(r.bytes,true);
        // Link timing is simulator metadata. Keep it separate from protocol
        // headers, which map one-to-one to the bytes exported in a capture.
        Map timing;
        if(r.copper)timing={{"metres",r.metres},{"propagationNs",qulonglong(r.propagation)},
                             {"serializationNs",qulonglong(r.serialization)},{"queuedNs",qulonglong(r.queued)},
                             {"received",r.received}};
        List children;
        for(auto& c:records)if(c.parent==id)children<<Map{{"serial",c.serial},{"name",c.protocol+" → "+c.to}};
        auto bytes=QByteArray(reinterpret_cast<const char*>(r.bytes.data()),r.bytes.size());
        QString hex;
        for(int i=0;i<bytes.size();i+=16)hex+=QString::number(i,16).rightJustified(4,'0')+"   "+bytes.mid(i,16).toHex(' ')+"\n";
        return {{"serial",id},{"parent",r.parent},{"children",children},{"timing",timing},{"layers",p.layers},{"from",r.from},{"to",r.to},{"decision",r.decision},{"hex",hex},{"proto",r.protocol},{"time",QString::number(double(r.time)/SEC,'f',9)}};
    }
    return {};
}

namespace {
struct WireFields{
    using Row=std::pair<QString,QString>;
    std::vector<Row> fields;
    void add(QString name,QString value){fields.emplace_back(std::move(name),std::move(value));}
    explicit WireFields(const Frame& f){
        auto eth=EthHdr::parse(f);if(!eth)return;
        auto p=f.data()+14;auto n=f.size()-14;
        int kind=eth->ethertype;
        add("MAC отправителя",qs(eth->src.str()));
        add("MAC получателя",qs(eth->dst.str()));
        if(kind==ETH_VLAN&&n>=4){
            add("VLAN",number(rd16(p)&4095));kind=rd16(p+2);n-=4;p+=4;
        }
        add("Тип Ethernet",hexNum(kind));
        add("Длина кадра",number(f.size())+" Б");
        if(kind==ETH_ARP){
            auto a=ArpPkt::parse(p,n);if(!a)return;
            add("ARP",a->op==1?"Запрос":"Ответ");
            add("Отправитель ARP",qs(a->spa.str()));add("Цель ARP",qs(a->tpa.str()));
            return;
        }
        if(kind==mpls::etherType){
            auto frame=mpls::Packet::parse(p,n);if(!frame)return;
            int k=0;
            add("Глубина стека",number(frame->labels.size()));
            for(auto l:frame->labels){
                auto index=number(++k);
                add("Метка "+index,number(l.value));add("TTL метки "+index,number(l.ttl));add("TC метки "+index,number(l.tc));
                p+=4;n-=4;
            }
        }else if(kind!=ETH_IPV4)return;
        auto ip=Ipv4Hdr::parse(p,n);if(!ip||ip->totalLen>n||ip->totalLen<20)return;
        add("IPv4 отправителя",qs(ip->src.str()));add("IPv4 получателя",qs(ip->dst.str()));
        add("TTL",number(ip->ttl));add("ID IPv4",number(ip->id));
        add("Протокол IP",number(ip->proto));add("Сумма IPv4",hexNum(rd16(p+10)));
        p+=20;n=ip->totalLen-20;
        if(ip->proto==1&&n>=8){
            add("Тип ICMP",number(p[0]));add("Код ICMP",number(p[1]));add("Сумма ICMP",hexNum(rd16(p+2)));
            if(p[0]==0||p[0]==8){add("ID ICMP",number(rd16(p+4)));add("Номер ICMP",number(rd16(p+6)));}
        }else if((ip->proto==6&&n>=20)||(ip->proto==17&&n>=8)){
            add("Порт отправителя",number(rd16(p)));add("Порт получателя",number(rd16(p+2)));
            if(ip->proto==6){add("SEQ",number(rd32(p+4)));add("ACK",number(rd32(p+8)));add("Флаги TCP",hexNum(p[13]));}
            add(ip->proto==6?"Сумма TCP":"Сумма UDP",hexNum(rd16(p+(ip->proto==6?16:6))));
        }
    }
    QString value(const QString& name)const{
        for(auto& row:fields)if(row.first==name)return row.second;
        return {};
    }
};
}
Map Bridge::compareFrames(int before,int after)const{
    const auto a=record(before),b=record(after);
    if(!a||!b||b->parent!=a->serial||b->a!=a->b)return {};
    WireFields left(a->bytes),right(b->bytes);
    QStringList names;
    for(auto& field:left.fields)names<<field.first;
    for(auto& field:right.fields)if(!names.contains(field.first))names<<field.first;
    List rows;int changed=0;
    for(auto& name:names){
        auto in=left.value(name),out=right.value(name);
        if(in!=out)++changed;
        rows<<Map{{"name",name},{"before",in},{"after",out},{"changed",in!=out}};
    }
    QString explanation;
    if(a->bytes.bytes==b->bytes.bytes)explanation="Кадр переслан без изменения байтов.";
    else if((a->protocol=="MPLS"||b->protocol=="MPLS")&&!left.value("ID IPv4").isEmpty()&&left.value("ID IPv4")==right.value("ID IPv4")){
        int n=left.value("Глубина стека").toInt(),m=right.value("Глубина стека").toInt();
        explanation=n<m?"Push. К пакету добавили метки. Верхняя указывает, как передать его дальше.":
            n>m?(m?"Pop. Верхнюю метку сняли. Теперь маршрут определяет следующая метка.":"Последнюю метку сняли. Пакет продолжает путь по IPv4."):
            "Swap. Вместо входящей метки "+left.value("Метка 1")+" узел поставил метку "+right.value("Метка 1")+" и уменьшил TTL.";
    }
    else if(!left.value("TTL").isEmpty()&&right.value("TTL").toInt()+1==left.value("TTL").toInt()&&
            !right.value("TTL").isEmpty()&&left.value("ID IPv4")==right.value("ID IPv4")&&a->protocol==b->protocol){
        explanation="Маршрутизатор уменьшил TTL на 1, обновил контрольную сумму IPv4 и создал кадр для следующего участка.";
        if(left.value("IPv4 отправителя")!=right.value("IPv4 отправителя")||left.value("IPv4 получателя")!=right.value("IPv4 получателя"))
            explanation+=" При трансляции изменился IP-адрес.";
    }else if(left.value("Тип ICMP")=="8"&&right.value("Тип ICMP")=="0")explanation="Узел сформировал эхо-ответ. Адреса поменялись местами, номер ICMP остался прежним.";
    else if(a->protocol!=b->protocol)explanation="Входящий кадр вызвал передачу другого протокола. Заголовки относятся к разным сообщениям.";
    else if(left.value("VLAN")!=right.value("VLAN"))explanation="При передаче с порта на порт изменился тег 802.1Q.";
    else explanation="Устройство сформировало новый кадр в ответ на входящий.";
    return {{"rows",rows},{"changed",changed},{"reason",explanation},{"node",a->to.section(" · ",0,0)},{"in",before},{"out",after}};
}
