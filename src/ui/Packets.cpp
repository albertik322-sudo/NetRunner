#include "Bridge.h"
#include "Ospf6Wire.h"
#include <algorithm>
#include <cmath>

namespace {
QString number(quint64 n){return QString::number(n);}
QString hexNum(quint32 n){return "0x"+QString::number(n,16).rightJustified(4,'0');}
QString exchangeLabel(const trace::Exchange& key){
    using E=trace::Exchange;
    if(key.kind==E::Arp)return "ARP   "+qs(key.requester.str())+"  →  "+qs(key.b.ip.str());
    if(key.kind==E::Neighbor)return "NDP   "+(key.a.ip6.empty()?QString("DAD"):qs(key.a.ip6.str()))+"  →  "+qs(key.b.ip6.str());
    if(key.kind==E::Lease){
        if(!key.six)return "DHCP   "+qs(key.requester.str())+"   ·   xid "+hexNum(key.id);
        auto duid=QByteArray(reinterpret_cast<const char*>(key.duid.data()),int(key.duid.size())).toHex(':');
        return "DHCPv6   "+QString::fromLatin1(duid)+"   ·   xid "+hexNum(key.id);
    }
    auto describe=[&](const E::End& end){
        auto ip=key.six?qs(end.ip6.str()):qs(end.ip.str());
        if(key.echo())return ip;
        if(key.six)ip="["+ip+"]";
        return ip+":"+number(end.port);
    };
    QString name=key.echo()?(key.six?"ICMPv6":"ICMP"):key.protocol==6?"TCP":"UDP";
    if(key.kind==E::Dns)name="DNS "+hexNum(key.id);
    auto text=name+"   "+describe(key.a)+"  ↔  "+describe(key.b);
    if(key.echo())text+="   ·   ID "+number(key.id)+"   № "+number(key.seq);
    return text;
}
QString ecnName(uint8_t tos){
    switch(ecn::get(tos)){
    case ecn::Ect0:return "ECT(0)";
    case ecn::Ect1:return "ECT(1)";
    case ecn::Ce:return "CE";
    default:return "Not-ECT";
    }
}
QString ecnFields(uint8_t tos){
    return "\nDSCP "+number(tos>>2)+"    ECN "+number(tos&3)+"  ·  "+ecnName(tos)+
           (ecn::get(tos)==ecn::Ce?"    Очередь перегружена":"");
}
QString tcpHint(uint8_t flags,ecn::Code code){
    if(flags&TCP_SYN){
        if((flags&TCP_ECN)==TCP_ECN&&!(flags&TCP_ACK))
            return "В первом SYN флаги ECE и CWR предлагают ECN. Пока никто не сообщал о перегрузке.";
        if((flags&TCP_ECN)==TCP_ECE&&(flags&TCP_ACK))
            return "В SYN-ACK флаг ECE подтверждает поддержку ECN. Теперь данные можно помечать при перегрузке.";
        return "SYN согласует начальные номера последовательности.";
    }
    if(code==ecn::Ce)
        return "В очереди пакету поставили отметку CE. Получатель сообщит о перегрузке флагом ECE в подтверждении.";
    if((flags&TCP_ECN)==TCP_ECN)
        return "CWR сообщает об уменьшении своего окна. В обратном направлении ECE предупреждает собеседника о перегрузке.";
    if(flags&TCP_ECE)
        return "Получатель заметил отметку CE. Он повторяет ECE, пока отправитель не подтвердит уменьшение окна флагом CWR.";
    if(flags&TCP_CWR)
        return "Отправитель уменьшил окно перегрузки. Флаг CWR в первых новых данных сообщает об этом получателю.";
    return "ACK указывает следующий ожидаемый байт. Окно ограничивает объём неподтверждённых данных.";
}
struct Dissection {
    QString protocol="Ethernet",summary;
    List layers;
    bool full=false,savedTftp=false;
    TftpTrace* trace=nullptr;
    int wire=0,vlan=0;
    Ns when=0;
    void layer(QString name,QString fields,QString why){
        if(full)layers<<Map{{"name",name},{"fields",fields},{"why",why}};
    }
    #include "PacketThroughput.inc"
    #include "PacketOspf6.inc"
    #include "Packet6.inc"
    #include "PacketMpls.inc"
    #include "PacketOspf.inc"
    #include "PacketGre.inc"
    explicit Dissection(const Frame& f,bool detail=false,bool tftp=false,TftpTrace* flows=nullptr,int link=0,Ns time=0)
        :full(detail),savedTftp(tftp),trace(flows),wire(link),when(time){
        auto eth=EthHdr::parse(f);if(!eth)return;
        auto p=f.data()+14;auto n=f.size()-14;
        int type=eth->ethertype;
        if(full)layer("2 · Ethernet",qs(eth->src.str())+" → "+qs(eth->dst.str())+"\nТип / длина  "+hexNum(type)+"    "+number(f.size())+" байт",
            eth->dst.isBroadcast()?"Широковещательный адрес. Кадр получат все порты этой VLAN, кроме входного.":"MAC-адреса определяют отправителя и получателя на этом участке сети.");
        if(type==ETH_VLAN&&n>=4){
            vlan=rd16(p)&4095;type=rd16(p+2);n-=4;p+=4;
            layer("2 · IEEE 802.1Q","VLAN "+number(vlan)+"    Тип "+hexNum(type),"Тег указывает, к какой виртуальной сети относится кадр.");
        }
        if(eth->dst==l2::slow||eth->dst==l2::shared){
            auto v=l2::parse(*eth,f);
            if(auto x=l2::Exchange::decode(v)){
                protocol=v.pid==l2::lacp?"LACP":"PAgP";summary="Группа "+number(x->actor.key)+" · порт "+number(x->actor.port);
                if(full){
                    auto state=[](const l2::Endpoint& e){
                        QStringList labels;auto f=e.flags;
                        labels<<(f&1?"active":"passive")<<(f&2?"fast":"normal");
                        if(f&4)labels<<"Aggregation";
                        if(f&8)labels<<"Sync";
                        if(f&16)labels<<"Collecting";
                        if(f&32)labels<<"Distributing";
                        if(f&64)labels<<"Defaulted";
                        if(f&128)labels<<"Expired";
                        return "\n"+labels.join(" · ")+"\nПриоритет системы  "+number(e.systemPriority)+"    Порта  "+number(e.portPriority);
                    };
                    auto info=qs(x->actor.system.str())+"    "+summary+"\nФлаги "+hexNum(x->actor.flags);
                    if(v.pid==l2::lacp)info+=state(x->actor);
                    else info+=QString(x->actor.flags&1?" · 30 с":" · 1 с")+(x->actor.flags&2?" · auto":" · desirable")+(x->actor.flags&4?" · согласовано":"");
                    info+="\nСосед  "+(x->partner.present()?qs(x->partner.system.str())+" · порт "+number(x->partner.port):QString("пока не подтверждён"));
                    if(v.pid==l2::lacp&&x->partner.present())info+=state(x->partner);
                    layer("2 · "+protocol,info,v.pid==l2::lacp?
                        "Fast просит соседа передавать сведения каждую секунду. Sync означает согласование. Collecting разрешает приём данных, Distributing — отправку.":
                        "Коммутаторы сверяют идентификаторы партнёров. Совместимые линии работают как один логический канал.");
                }
            }else if(auto x=l2::Trunk::decode(v)){
                protocol="DTP";summary=QStringList{"","trunk","access","desirable","auto"}.at(x->mode);
                if(full)layer("2 · DTP","Режим  "+summary+"\nДомен  "+qs(x->domain)+"\nТранк  "+(x->operational?"да":"нет"),
                    "Два порта auto останутся в режиме access. Запустить согласование может сосед desirable или trunk.");
            }else if(auto x=l2::Vtp::decode(v)){
                protocol="VTP";summary=qs(x->domain)+(x->code==3?" · запрос базы":" · версия "+number(x->revision));
                if(full){
                    QString fields=x->code==3?"Запрос объявлений · начало  "+number(x->startValue):
                        x->code==1?x->sequence?"Частей  "+number(x->sequence):QString("Сводка без списка VLAN"):"Часть  "+number(x->sequence);
                    for(auto& [id,name]:x->vlans)fields+="\n"+number(id)+"   "+qs(name);
                    layer("2 · VTP v2",summary+"\n"+fields,"В пределах домена коммутаторы принимают более новую версию списка VLAN после получения всех частей.");
                }
            }
            return;
        }
        auto pvst=l2::parsePvst(*eth,f);
        if(pvst||(eth->dst==stpMulticast()&&n>=7&&rd16(p)==0x4242&&p[2]==3)){
            const auto body=pvst?pvst->bpdu:p+3;
            auto size=pvst?pvst->size:n-3;
            auto vlan=pvst?"VLAN "+number(pvst->origin)+" · ":QString();
            if(pvst)layer("2 · PVST+","Cisco SNAP 0x010b    VLAN источника "+number(pvst->origin)+
                (pvst->tag?"    Тег "+number(pvst->tag):QString("    Кадр без тега")),
                "Коммутатор сверяет номер VLAN в BPDU с входной VLAN. Для кадра без тега важна настройка native VLAN.");
            if(body[2]==0&&body[3]==0x80){
                protocol=pvst?"PVST+":"STP";summary=vlan+"TCN · изменение топологии";
                if(full)layer("2 · STP",summary,"Мост сообщает корневому мосту, что путь изменился. Ближайший назначенный мост подтверждает получение флагом TCA.");
                return;
            }
            auto bp=StpBpdu::parse(body,size);if(!bp)return;
            protocol=pvst?(bp->version==2?"Rapid PVST+":"PVST+"):(bp->version==2?"RSTP":"STP");
            summary=vlan+"BPDU · стоимость "+number(bp->rootPathCost);
            if(bp->proposal)summary+=" · Proposal";
            if(bp->agreement)summary+=" · Agreement";
            if(bp->tc)summary+=" · TC";
            if(bp->tcAck)summary+=" · TCA";
            if(full){
                QString report="Корень  "+QString::number(bp->rootId,16)+"\nМост    "+QString::number(bp->bridgeId,16)+
                    "\nПорт    "+hexNum(bp->portId)+"    Цена "+number(bp->rootPathCost);
                if(bp->version==2){
                    report+="\nРоль    "+QStringList{"не указана","Alternate / Backup","Root","Designated"}.at(bp->role)+
                        "    "+(bp->forward?"Forwarding":bp->learn?"Learning":"Discarding");
                }
                report+="\nВозраст "+QString::number(bp->messageAge/256.)+" из "+QString::number(bp->maxAge/256.)+
                    " с    Hello "+QString::number(bp->helloTime/256.)+" с    Forward delay "+QString::number(bp->forwardDelay/256.)+" с\n"+summary;
                layer("2 · "+protocol,report,bp->proposal?"Мост предлагает быстро открыть путь. Сосед сначала блокирует несовместимые пути, чтобы исключить петлю.":
                    bp->agreement?"Сосед подтвердил синхронизацию. Назначенный порт может начать пересылку, не дожидаясь двух таймеров.":
                    "Мосты сравнивают путь к корню и блокируют лишние линии, чтобы не было петли.");
            }
            return;
        }
        if(type==6&&n>=6&&eth->dst.isBroadcast()&&p[0]==0&&p[1]==1&&p[2]==0xaf&&p[3]==0x81){
            protocol="LLC";summary="XID · станция подключилась к точке доступа";
            if(full)layer("2 · IEEE 802.2 LLC",summary+"\nMAC станции   "+qs(eth->src.str()),
                "Точка сообщает сети, через какой порт теперь доступен клиент. Коммутаторы обновят таблицы ещё до первого пакета с ноутбука.");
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
            bool announcement=request&&arp->spa.v&&arp->spa==arp->tpa;
            const bool validation=request&&arp->spa.v&&!announcement&&!eth->dst.isMulticast();
            if(announcement)summary="Объявление · "+qs(arp->spa.str());
            else if(request&&!arp->spa.v)summary="Проверка · "+qs(arp->tpa.str());
            else if(validation)summary="Проверка соседа · "+qs(arp->tpa.str());
            else if(request)summary="Кто имеет "+qs(arp->tpa.str())+"?";
            else summary=qs(arp->spa.str())+" · "+qs(arp->sha.str());
            if(full){
                QString why;
                if(announcement)why="Узел сообщает соседям, какой MAC теперь соответствует его IP. Соседи могут обновить устаревшие записи ARP.";
                else if(request&&!arp->spa.v)why="Перед настройкой адреса клиент проверяет, свободен ли он. Если кто-то ответит, клиент сообщит серверу DHCP о конфликте.";
                else if(validation)why="MAC уже есть в таблице. Запрос отправлен только этому соседу, чтобы проверить, доступен ли он по прежнему адресу.";
                else if(request)why="Отправитель ищет MAC следующего узла. Для другой подсети обычно нужен MAC шлюза.";
                else why="Узел сообщает свой MAC. Теперь отправитель может передать IP-пакет.";
                layer("2 · ARP",QString(request?"Запрос (1)":"Ответ (2)")+"\n"+qs(arp->spa.str())+"   "+qs(arp->sha.str())+"\n"+qs(arp->tpa.str())+"   "+qs(arp->tha.str()),why);
            }
            return;
        }
        if(type==ETH_IPV6){ip6(p,n);return;}
        if(type==mpls::etherType){labelled(p,n);return;}
        if(type==ETH_IPV4)ip4(p,n);
    }
    void readEsp(const uint8_t* p,size_t n,bool encap){
        protocol="ESP";
        if(n<36||n%4){summary="Неполный пакет ESP";return;}
        summary="SPI "+hexNum(rd32(p))+"   ·   SEQ "+number(rd32(p+4));
        if(encap)summary+="   ·   NAT-T";
        if(full)layer("3 · IPsec ESP",summary+"\nЗашифровано "+number(n-32)+" Б    Проверочная метка 16 Б",
            "SPI указывает принимающему маршрутизатору, какой сеанс использовать. Номер SEQ помогает распознать повтор. Чтобы увидеть исходные адреса, откройте пакет внутри площадки.");
    }
    void ip4(const uint8_t* p,size_t n){
        protocol="IPv4";auto ip=Ipv4Hdr::parse(p,n);
        if(!ip||ip->totalLen>n||ip->totalLen<20){summary="Повреждён заголовок IPv4";return;}
        summary=qs(ip->src.str())+" → "+qs(ip->dst.str());
        if(ip4::fragmented(*ip)){
            summary="Фрагмент IPv4 · "+summary+" · ID "+number(ip->id)+" · с байта "+number(ip4::start(*ip));
            if(full)layer("3 · IPv4",summary+"\nTTL "+number(ip->ttl)+"    Протокол "+number(ip->proto)+
                "    MF "+number((ip->flagsFrag&ip4::mf)?1:0)+"    Данные "+number(ip->totalLen-20)+" Б"+
                "\nСмещение "+number(ip->flagsFrag&ip4::offsetMask)+" × 8 байт    Сумма "+hexNum(rd16(p+10))+" ✓"+ecnFields(ip->tos),
                "У частей одной дейтаграммы одинаковые адреса, протокол и ID. Получатель раскладывает части по смещениям. У последней части MF равен нулю.");
            return;
        }
        if(full)layer("3 · IPv4",summary+"\nTTL "+number(ip->ttl)+"    ID "+number(ip->id)+"    Протокол "+number(ip->proto)+"    DF "+number(ip->flagsFrag&ip4::df?1:0)+ecnFields(ip->tos)+"\nДлина "+number(ip->totalLen)+"    Сумма "+hexNum(rd16(p+10))+" ✓",
            ip->proto==89?"OSPF работает на этом участке сети. TTL равен 1, поэтому пакет не покинет его.":ip->ttl==1?"На следующем маршрутизаторе срок жизни транзитного пакета истечёт.":"При пересылке маршрутизатор уменьшает TTL на 1 и обновляет контрольную сумму.");
        p+=20;n=ip->totalLen-20;
        if(ip->proto==1&&n>=8){
            protocol="ICMP";QString name=p[0]==8?"Эхо-запрос":p[0]==0?"Эхо-ответ":p[0]==11?(p[1]==1?"Истекло время сборки IPv4":"Исчерпан TTL"):p[0]==3&&p[1]==3?"Порт недоступен":p[0]==3&&p[1]==2?"Протокол недоступен":p[0]==3&&p[1]==4?"Нужна фрагментация · MTU "+number(rd16(p+6)):p[0]==3?"Узел или сеть недоступны":"Сообщение ICMP";
            summary=name+" · "+summary;
            auto labels=qs(mpls::quotedLabels(p,n));
            if(!labels.isEmpty())summary+=" · MPLS "+labels;
            if(full)layer("3 · ICMP",name+"\nТип "+number(p[0])+"    Код "+number(p[1])+"    Сумма "+hexNum(rd16(p+2))+
                ((p[0]==0||p[0]==8)?"\nID "+number(rd16(p+4))+"    Номер "+number(rd16(p+6)):QString())+(labels.isEmpty()?QString():"\nВходные метки MPLS   "+labels),
                p[0]==3&&p[1]==4?"Пакет больше MTU, а установленный DF запрещает фрагментацию. Проверьте согласование TCP MSS.":p[0]==8?"Ping ожидает ответ с тем же идентификатором и номером.":p[0]==0?"Ответ подтверждает, что есть путь к цели и обратно.":"ICMP сообщает отправителю о проблеме доставки.");
            return;
        }
        if(ip->proto==50){readEsp(p,n,false);return;}
        if(ip->proto==47){gre(p,n);return;}
        if(ip->proto==eigrp::proto){
            protocol="EIGRP";auto msg=eigrp::Packet::parse(p,n);
            if(!msg){summary="Недопустимый пакет EIGRP";return;}
            summary=qs(msg->name())+"   ·   AS "+number(msg->asn);
            if(!msg->routes.empty())summary+="   ·   "+qs(eigrp::destination(msg->routes[0].prefix));
            if(!full)return;
            QString info=summary+"\nSEQ "+number(msg->sequence)+"    ACK "+number(msg->ack)+"    Сумма "+hexNum(rd16(p+2))+" ✓";
            if(msg->goodbye())info+="\nK1–K5 равны 255";
            else if(msg->parameters)info+="\nУдержание "+number(msg->hold)+" с";
            if(msg->stub)info+=msg->stub&eigrp::receiveOnly?"\nФилиал · только приём":"\nФилиал · подключённые сети";
            int shown=0;
            for(auto& ad:msg->routes){
                if(++shown>12){info+="\nЕщё сетей "+number(msg->routes.size()-12);break;}
                info+="\n"+qs(eigrp::destination(ad.prefix))+"   ·   "+(ad.metric.reachable()?"RD "+number(ad.metric.value())+"    переходов "+number(ad.metric.hops):"недоступна");
                if(ad.flags&eigrp::active)info+="    ·    ACTIVE";
            }
            layer("3 · EIGRP",info,msg->goodbye()?"Сосед завершает работу. Пути через него будут удалены сразу, без ожидания Hold.":
                msg->opcode==eigrp::siaQuery?"Обычный ответ задержался. Маршрутизатор уточняет, продолжает ли сосед поиск пути к этой сети.":
                msg->opcode==eigrp::siaReply?"При отметке ACTIVE сосед ещё ищет путь. Это продлевает ожидание. Завершить его может обычный REPLY.":
                msg->opcode==eigrp::query?"Маршрутизатор потерял предпочтительный путь и запрашивает у соседей сведения о сети.":
                msg->opcode==eigrp::reply?"Ответ сообщает доступный путь или подтверждает отсутствие маршрута.":
                msg->opcode==eigrp::update?"Сосед передаёт пути. К полученной метрике добавляется стоимость местного интерфейса с учётом самого медленного звена.":
                msg->ack?"Получатель подтверждает конкретный номер SEQ. Если подтверждение не придёт, отправитель повторит пакет.":
                "Приветствия обнаруживают соседей. Должны совпасть AS и коэффициенты метрики.");
            return;
        }
        if(ip->proto==89){ospf(p,n);return;}
        if(ip->proto==6||ip->proto==17)transport(p,n,&*ip,nullptr);
    }
    void transport(const uint8_t* p,size_t n,const Ipv4Hdr* ip,const v6::Header* ip6){
        const bool tcp=(ip6?ip6->next:ip->proto)==6;
        if(n<(tcp?20:8))return;
        protocol=tcp?"TCP":"UDP";
        auto src=rd16(p),dst=rd16(p+2);auto port=[&](int v){return src==v||dst==v;};
        if(tcp){
            QStringList flags;
            int bit=1;for(auto name:{"FIN","SYN","RST","PSH","ACK","URG","ECE","CWR"}){if(p[13]&bit)flags<<name;bit<<=1;}
            summary=flags.join(", ")+" · "+number(src)+" → "+number(dst);
        }
        if(full){
            QString detail=number(src)+" → "+number(dst);
            if(tcp){
                detail+="\nSEQ "+number(rd32(p+4))+"    ACK "+number(rd32(p+8))+"\nПоле окна "+number(rd16(p+14))+"    Флаги";
                int bit=1;for(auto name:{"FIN","SYN","RST","PSH","ACK","URG","ECE","CWR"}){if(p[13]&bit)detail+=" "+QString(name);bit*=2;}
                if(auto header=TcpHdr::parse(p,n)){
                    if(auto mss=header->mssOption())detail+="\nMSS "+number(*mss)+" байт";
                    if(header->sackPermitted())detail+="    SACK разрешён";
                    if(auto shift=header->windowScale()){
                        detail+="\nWS "+number(*shift)+"    следующие окна × "+number(1u<<std::min<int>(*shift,14));
                        if(header->flags&TCP_SYN)detail+="    для SYN × 1";
                    }
                    if(auto time=header->timestamp())
                        detail+="\nTSval "+number(time->first)+"    TSecr "+number(time->second)+"    отметка и эхо";
                    for(auto [first,next]:header->sacks())
                        detail+="\nSACK  "+number(first)+" → "+number(next)+"    ещё "+number(next-first)+" байт дошло за пропуском";
                }
                detail+="\nСумма "+hexNum(rd16(p+16))+((ip6?ip6->sum(p,n):tcpChecksum(ip->src,ip->dst,p,n))?" · ошибка":" ✓");
            }else{
                auto count=rd16(p+4);
                detail+="    Длина "+number(count)+"\nСумма "+hexNum(rd16(p+6));
                if(count<8||count>n||(ip6&&count!=n))detail+=" · неверная длина";
                else if(!rd16(p+6))detail+=ip6?" · ошибка, для IPv6 обязательна":" · проверка отключена";
                else detail+=(ip6?ip6->sum(p,count):udpChecksum(ip->src,ip->dst,p,count))?" · ошибка":" ✓";
            }
            layer("4 · "+protocol,detail,tcp?tcpHint(p[13],ecn::get(ip6?ip6->traffic:ip->tos)):"Порты доставляют дейтаграмму нужной службе. UDP не подтверждает доставку.");
        }
        if(!tcp){if(rd16(p+4)<8||rd16(p+4)>n)return;n=rd16(p+4);}
        size_t offset=tcp?(p[12]>>4)*4:8;if(offset>n||offset<(tcp?20:8))return;p+=offset;n-=offset;
        if(!tcp&&ip&&n>=4&&(full?savedTftp:trace&&trace->observe(wire,vlan,when,*ip,src,dst,p,n))){
            int code=rd16(p);
            if(code>=1&&code<=6){
                protocol="TFTP";
                summary=QStringList{"","RRQ · чтение","WRQ · запись","DATA · данные","ACK · подтверждение","ERROR · ошибка","OACK · параметры"}.at(code);
                QString options;
                if(code<=2||code==6){
                    auto fields=QString::fromUtf8(reinterpret_cast<const char*>(p+2),n-2).split(QChar(0));
                    if(code<=2){
                        summary+="  "+fields.value(0);
                        if(full)options+="\nРежим  "+fields.value(1);
                    }
                    for(int i=code==6?0:2;i+1<fields.size();i+=2)
                        options+="\n"+fields[i]+"   "+fields[i+1];
                }else summary+="  #"+number(rd16(p+2));
                if(code==3)summary+=" · "+number(n-4)+" Б";
                layer("7 · TFTP",summary+options,code<=2?"Запрос идёт на UDP 69. Сервер выделит отдельный порт. В режиме octet байты передаются как есть, а netascii приводит переносы строк к общему формату.":
                      code==5?"Передача прервана. Проверьте имя файла, параметры и разрешение на запись.":
                      code==6?"Сервер подтвердил параметры. При чтении клиент ответит ACK 0, при записи отправит первый блок.":
                      "Номер ACK подтверждает все полученные подряд блоки. Блок короче согласованного размера завершает передачу. Без согласования это 512 байт.");
            }
            return;
        }
        if(port(perf::port)&&n){performance(p,n,tcp);if(protocol=="iPerf3")return;}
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
                    readEsp(p,n,true);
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
                layer("7 · SNMP",fields,packet->type==snmp::Inform?"Получатель подтверждает событие ответом с тем же номером запроса. При потере ответа агент повторит отправку.":
                    packet->type==snmp::Trap?"Устройство само сообщает о событии на порт 162. Такой пакет не требует подтверждения.":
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
                QStringList families;
                if(o.ipv4)families<<"IPv4 unicast";
                if(o.ipv6)families<<"IPv6 unicast";
                if(o.vpnv4)families<<"VPNv4";
                layer("7 · BGP",summary+"\nHold Time "+number(o.hold)+" с    AS4 "+(o.as4?"да":"нет")+"\nRoute Refresh "+(o.refresh?"да":"нет")+
                    (families.isEmpty()?QString{}:"\nMP-BGP   "+families.join(" + ")),ip6?
                    "TCP работает по IPv6. Четыре числа в Router ID обозначают узел BGP, даже когда у него нет адреса IPv4.":
                    "Соседи сверяют номера AS и согласуют время ожидания. При несовпадении настроек сеанс закрывается.");
            }else if(code==bgp::Keepalive){
                summary="KEEPALIVE · "+(ip6?qs(ip6->src.str()):ipText(ip->src));
                layer("7 · BGP",summary,"Маршрутизатор подтверждает готовность сеанса. Если долго нет сообщений, сосед снимет полученные маршруты.");
            }else if(code==bgp::Refresh){
                summary="ROUTE-REFRESH · AFI "+number(rd16(p))+" / SAFI "+number(p[3]);
                layer("7 · BGP",summary,"Сосед просит ещё раз передать разрешённые объявления. Сеанс TCP и доступные маршруты сохраняются.");
            }else if(code==bgp::Notification){
                summary="NOTIFICATION · "+number(p[0])+"/"+number(p[1]);
                layer("7 · BGP",summary,p[0]==6&&p[1]==7?"Соседи открыли два соединения TCP. Этот дубль закрыт. Проверьте оставшийся сеанс в разделе BGP.":p[0]==6&&p[1]==1?"Сосед получил больше сетей, чем разрешает его лимит.":p[0]==2&&p[1]==7?"Для сеанса не хватает нужной возможности BGP. Сравните семейства маршрутов в двух сообщениях OPEN.":p[0]==2&&p[1]==2?"Номер AS в OPEN отличается от настроенного у соседа.":"Сеанс прекращён. Проверьте параметры соседей и таймеры.");
            }else{
                bgp::Delta d;if(!bgp::inspectUpdate(p,n,d))return;
                if(!d.announce6.empty()||!d.withdraw6.empty()){
                    bool reach=!d.announce6.empty();
                    auto& prefixes=reach?d.announce6:d.withdraw6;
                    summary=QString(reach?"UPDATE · IPv6 ":"UPDATE · отзыв IPv6 ")+qs(prefixes.front().str());
                    QString fields=QString(reach?"MP_REACH_NLRI":"MP_UNREACH_NLRI")+"    AFI 2 / SAFI 1\nIPv6 unicast   "+number(prefixes.size());
                    for(auto& prefix:prefixes)fields+="\n"+qs(prefix.str());
                    if(reach){
                        fields+="\nNEXT_HOP "+qs(d.global6.str());
                        if(!d.local6.empty())fields+="\nLink-local "+qs(d.local6.str());
                        fields+="\nAS_PATH "+(d.path.as.empty()?QString("пуст"):qs(d.path.pathText()))+"   MED "+number(d.path.med);
                        if(d.hasLocalPref)fields+="\nLOCAL_PREF "+number(d.path.localPref);
                        if(!d.path.communities.empty())fields+="\nCOMMUNITY "+qs(d.path.tags());
                        if(d.path.originator.v)fields+="\nORIGINATOR_ID "+ipText(d.path.originator)+"\nCLUSTER_LIST "+qs(d.path.clusterText());
                    }
                    layer("7 · BGP",fields,d.invalid6||d.treatAsWithdraw?"Атрибуты не прошли проверку. Путь отозван.":reach?
                        ip6?"Сообщение BGP и данные идут по IPv6. Глобальный адрес указывает следующий узел. Второй адрес действителен только на общем канале.":
                        "IPv4 доставляет сообщение BGP. Сами данные пойдут по IPv6, если есть путь к NEXT_HOP. Адрес link-local действителен только на общем канале.":
                        "Сосед снимает путь IPv6. Обмен IPv4 в том же сеансе продолжается.");
                }else if(!d.vpnAnnounce.empty()){
                    auto& [key,service]=d.vpnAnnounce.front();
                    summary="UPDATE · VPNv4 "+qs(bgp::label(key.prefix));
                    auto fields=summary+"\nMP_REACH_NLRI    AFI 1 / SAFI 128\nRD "+qs(key.rd.str())+
                        "\nRT "+qs(bgp::targetList(d.path.targets))+"\nNEXT_HOP "+ipText(d.vpnNext)+
                        "\nМетка VPN "+number(service)+"    LOCAL_PREF "+number(d.path.localPref);
                    if(d.path.originator.v)fields+="\nORIGINATOR_ID "+ipText(d.path.originator)+"\nCLUSTER_LIST "+qs(d.path.clusterText());
                    layer("7 · BGP",fields,d.vpnInvalid||d.treatAsWithdraw?"Атрибуты не прошли проверку.":
                          "RD различает одинаковые подсети. Маршрут попадёт в таблицу клиента, если совпадает RT импорта и есть путь по меткам до удалённого края.");
                }else if(!d.vpnWithdraw.empty()){
                    summary="UPDATE · отзыв VPNv4 "+qs(d.vpnWithdraw.front().str());
                    layer("7 · BGP",summary+"\nMP_UNREACH_NLRI    AFI 1 / SAFI 128","Сосед снимает путь к указанному префиксу с этим RD. Такая же сеть у другого клиента остаётся доступной.");
                }else if(!d.announce.empty()){
                    summary="UPDATE · "+qs(bgp::label(d.announce.front()));
                    QString fields=summary+"\nNEXT_HOP "+ipText(d.path.next);
                    if(d.restoredAs4){
                        fields+="\nAS_PATH "+qs(bgp::Path::sequenceText(d.wirePath))+
                            "\nAS4_PATH "+qs(bgp::Path::sequenceText(d.path.as,d.path.as.size()-d.restoredAs4))+
                            "\nПуть после восстановления   "+qs(d.path.pathText());
                    }else fields+="\nAS_PATH "+(d.path.as.empty()?QString("пуст"):qs(d.path.pathText()));
                    if(d.path.aggregator)fields+="\nAGGREGATOR "+number(d.path.aggregator->first)+"   "+ipText(d.path.aggregator->second);
                    fields+="\nMED "+number(d.path.med);
                    if(d.hasLocalPref)fields+="\nLOCAL_PREF "+number(d.path.localPref);
                    if(!d.path.communities.empty())fields+="\nCOMMUNITY "+qs(d.path.tags());
                    if(d.path.originator.v)fields+="\nORIGINATOR_ID "+ipText(d.path.originator);
                    if(!d.path.clusters.empty())fields+="\nCLUSTER_LIST "+qs(d.path.clusterText());
                    layer("7 · BGP",fields,d.treatAsWithdraw?"Атрибуты не прошли проверку. Путь отозван.":d.restoredAs4?
                        "В двухбайтовом поле большой номер AS заменяют на 23456 (AS_TRANS). Атрибут AS4_PATH возвращает полные номера. Новые переходы в начале пути сохраняются.":
                        d.path.originator.v?"Отражатель передал маршрут внутри AS. Идентификатор источника и цепочка кластеров позволяют остановить петлю.":"Сосед предлагает маршрут. Если своя AS уже встречается в AS_PATH, маршрут образует петлю и будет отклонён.");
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
                if(d->op==1)fields+="    secs   "+number(d->secs);
                if(type==DHCP_DISCOVER||type==DHCP_REQUEST)
                    fields+=(d->flags&0x8000)?"\nBROADCAST   1 · клиент просит ответ всем":
                                              "\nBROADCAST   0 · клиент может принять адресный ответ";
                if(d->option(61))fields+="\nИдентификатор клиента (61)   "+qs(d->chaddr.str());
                if(auto relay=d->option(82)){
                    fields+="\nДанные ретранслятора (82)";
                    for(size_t pos=0;pos+2<=relay->size();){
                        auto sub=(*relay)[pos],bytes=(*relay)[pos+1];pos+=2;
                        if(pos+bytes>relay->size())break;
                        auto p=relay->data()+pos;
                        if(sub==1&&bytes&&std::all_of(p,p+bytes,[](uint8_t c){return c>=32&&c<=126;}))
                            fields+="\nCircuit ID   "+QString::fromLatin1(reinterpret_cast<const char*>(p),bytes);
                        if(sub==1&&bytes==6&&p[0]==0&&p[1]==4)
                            fields+="\nCircuit ID   VLAN "+number(rd16(p+2))+"   модуль "+number(p[4])+"   порт "+number(p[5]);
                        if(sub==2&&bytes==8&&p[0]==0&&p[1]==6){Mac m;std::copy_n(p+2,6,m.b.begin());fields+="\nRemote ID   "+qs(m.str());}
                        if(sub==2&&bytes==6){Mac m;std::copy_n(p,6,m.b.begin());fields+="\nRemote ID   "+qs(m.str());}
                        pos+=bytes;
                    }
                }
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
                ipOption(3,"Шлюз");ipOption(6,"DNS");ipOption(28,"Широковещательный адрес подсети");
                if(d->asksFor(121))fields+="\nКлиент запрашивает маршруты (121)";
                if(auto m=d->option(57);m&&m->size()==2)fields+="\nМаксимальный размер (57)   "+number(rd16(m->data()))+" байт";
                if(d->option(121)){
                    fields+="\nМаршруты (121)";
                    auto list=d->routes();
                    if(!list)fields+="   ошибка в списке маршрутов";
                    else{
                        for(auto& row:*list)fields+="\n"+qs(row.network.str())+"/"+number(row.bits)+
                            (row.gateway.v?"  →  "+ipText(row.gateway):QString("   напрямую"));
                        if(d->option(3))fields+="\nПри опции 121 клиент игнорирует шлюз из опции 3.";
                    }
                }
                timer(51,"Аренда");timer(58,"Продление T1");timer(59,"Повторная привязка T2");
                QString why;
                switch(type){
                    case DHCP_DISCOVER:why="Клиент ищет сервер DHCP. Он ещё не знает своего адреса, поэтому рассылает запрос по всей локальной сети.";break;
                    case DHCP_OFFER:why="Сервер временно зарезервировал адрес. Если есть несколько предложений, клиент выберет одно из них.";break;
                    case DHCP_REQUEST:why=!d->ciaddr.v&&!d->option(54)?"Клиент снова подключился и просит подтвердить прежний адрес. Подтвердить его может любой сервер с записью об аренде.":!d->ciaddr.v?"Клиент выбрал предложение. Опция 54 указывает выбранный сервер, а опция 50 содержит адрес клиента.":
                        (d->giaddr.v||(ip&&ip->dst.isLimitedBroadcast()))?"На T2 клиент обращается ко всем доступным серверам. Старый адрес действует до конца аренды.":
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
                if(ip&&d->yiaddr.v&&!d->ciaddr.v&&ip->dst==d->yiaddr&&(type==DHCP_OFFER||type==DHCP_ACK))
                    why+=" IP ещё не настроен, но MAC клиента уже известен из запроса. Поэтому ответ можно доставить только ему.";
                if(d->giaddr.v)why+=" Поле giaddr указывает сеть за ретранслятором.";
                layer("7 · DHCP",fields,why);
            }
        }else if(port(DNS_PORT)&&n){
            protocol="DNS";
            if(tcp){
                // TCP is a stream. Show a framed message only when it fits
                // this segment. The receiving socket reassembles the rest.
                if(n<2||rd16(p)>n-2){
                    summary="DNS · часть потока TCP";
                    layer("7 · DNS",summary+"\nДанных "+number(n)+" байт",
                          "Ответ большой или разделён на несколько сегментов. Приложение соберёт данные по номерам TCP.");
                    return;
                }
                n=rd16(p);p+=2;
            }
            auto d=DnsMsg::parse(p,n);if(!d||d->questions.empty()){
                summary=tcp?"DNS · продолжение потока TCP":"DNS · неверный формат";return;
            }
            auto& q=d->questions.front();
            bool referral=false;
            for(auto& rr:d->authorities)if(rr.type==RT_NS)referral=true;
            summary=QString(referral?"Делегирование · ":d->qr?"Ответ · ":"Запрос · ")+qs(dnsType(q.type))+" "+(q.name.empty()?".":qs(q.name));
            if(d->tc)summary+=" · TC";
            if(tcp)summary+=" · TCP";
            if(!full)return;
            auto info=summary+"\nID "+number(d->id)+"    Код "+number(d->rcode)+"    Ответов "+number(d->answers.size())+
                "\nAA "+number(d->aa)+"    TC "+number(d->tc)+"    RD "+number(d->rd)+"    RA "+number(d->ra);
            if(!tcp)info+="\nПредел UDP "+number(d->udpSize())+" байт";
            int rows=0;
            for(auto& rr:d->answers){
                if(rows++==6){info+="\n…";break;}
                info+="\n"+qs(rr.name)+"   "+qs(dnsType(rr.type))+"   "+qs(rr.text()).left(160)+"   TTL "+number(rr.ttl)+" с";
            }
            for(auto& rr:d->authorities){
                if(auto ttl=rr.negativeTtl())info+="\nSOA "+(rr.name.empty()?QString("."):qs(rr.name))+"    Ответ хранится "+number(*ttl)+" с";
                if(rr.type==RT_NS&&rows++<8)
                    info+="\nЗона "+qs(rr.name)+"    NS "+qs(rr.text())+"   TTL "+number(rr.ttl)+" с";
            }
            for(auto& rr:d->additionals)
                if((rr.type==RT_A||rr.type==RT_AAAA)&&rows++<12)
                    info+=QString(referral?"\nАдрес NS   ":"\nДополнительно   ")+qs(rr.name)+"   "+qs(dnsType(rr.type))+
                          "   "+qs(rr.text())+"   TTL "+number(rr.ttl)+" с";
            layer("7 · DNS",info,d->tc?"Ответ не помещается в одну дейтаграмму. Клиент повторит запрос по TCP 53.":
                d->rcode==3?"NXDOMAIN. Сервер не нашёл такого имени. Проверьте написание и зону.":
                d->rcode==2?"SERVFAIL. Проверьте цепочку CNAME и доступность следующих DNS-серверов.":
                d->rcode==5?"REFUSED. Сервер не обслуживает этот запрос. Проверьте его роль и имя зоны.":
                referral?"NS указывает сервер следующей зоны. Дополнительный адрес помогает связаться с ним. Адрес самого сайта ещё не известен.":
                !d->qr&&!d->rd?"Запрос без рекурсии. Сервер может вернуть запись из своей зоны или направить к следующему серверу.":
                d->qr&&d->ra&&!d->aa&&!d->answers.empty()?"Рекурсивный сервер нашёл ответ или взял его из кэша. На сервере выполните dnsstat, чтобы увидеть шаги поиска.":
                d->qr&&d->answers.empty()&&!d->rcode?"Имя существует, но записи этого типа нет. Так отличается NODATA от NXDOMAIN.":
                q.type==RT_SRV?"В записи SRV указаны приоритет, вес, порт и имя узла. Сначала пробуют меньший приоритет. При равном приоритете больший вес повышает шанс выбора. Точка вместо имени означает, что служба недоступна.":
                "TTL записи задаёт время хранения в кэше. Запрос nslookup позволяет проверить ответ сервера напрямую.");
        }else if(!tcp&&port(hsrp::port)&&(n==20||n==42||n==52)){
            auto hm=hsrp::Packet::parse(p,n);if(!hm)return;
            protocol="HSRP";
            summary=qs(hsrp::opName(hm->op))+" · "+qs(hsrp::roleName(hm->role))+" · "+ipText(hm->vip);
            if(full)layer("7 · HSRPv"+number(hm->version),summary+"\nГруппа "+number(hm->group)+"    Приоритет "+number(hm->priority)+
                "\nВиртуальный MAC "+qs(hsrp::virtualMac(hm->group,hm->version).str())+
                (hm->version==2?"\nПорт отправителя "+qs(hm->identifier.str()):QString())+
                "\nHello "+number(hm->version==2?hm->helloMs:hm->helloMs/1000)+(hm->version==2?" мс":" с")+
                "    Hold "+number(hm->version==2?hm->holdMs:hm->holdMs/1000)+(hm->version==2?" мс":" с"),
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
                QString fields=summary+"    Stratum "+number(p[1])+"    LI "+number(p[0]>>6)+
                    "\nPoll 2^"+QString::number(int(int8_t(p[2])))+" с    Precision 2^"+QString::number(int(int8_t(p[3])))+" с";
                if(mode==4){
                    fields+="\nRoot Delay  "+QString::number(rd32(p+4)*1000.0/65536,'f',3)+" мс";
                    if(ip&&p[1]>1&&p[1]<16)fields+="    Reference ID  "+ipText(Ipv4(rd32(p+12)));
                }
                layer("7 · NTP",fields+timestamps,mode==3?
                    "Клиент открывает временный порт и обращается к серверу на UDP 123. Ответ придёт на порт запроса.":
                    "Четыре отметки времени позволяют оценить смещение часов и задержку. Root Delay показывает путь от сервера до источника времени и обратно. Клиент добавляет к нему задержку своего участка.");
            }
        }else if(!tcp&&dst==514&&n>=4){
            protocol="Syslog";
            auto item=LogEntry::decode(p,n);
            if(!item){summary="Неверный формат Syslog";return;}
            summary=QString(LogEntry::level(item->severity()))+" · "+qs(item->message).left(200);
            if(full)layer("7 · Syslog","PRI "+number(item->priority)+"   Facility "+number(item->facility())+
                "   Severity "+number(item->severity())+"\n"+qs(item->device)+"   "+qs(item->app)+
                "   "+qs(item->stamp)+"\n"+summary,
                "PRI равен номеру источника × 8 плюс уровень важности. Ноль — авария, семь — отладка. UDP не подтверждает доставку.");
        }else if(!tcp&&port(520)){
            protocol="RIP";summary=n&&p[0]==1?"RIPv2 · запрос":"RIPv2 · ответ";
            if(full){
                QString report=summary;
                if(n==24&&p[0]==1&&!rd16(p+4)&&rd32(p+20)==16)report+="\nЗапрошены все сети";
                else for(size_t k=4;k+20<=n&&k<504;k+=20){
                    if(rd16(p+k)!=2)continue;
                    auto net=rd32(p+k+4),mask=rd32(p+k+8);
                    report+="\n"+qs(Ipv4(net).str())+(net&&!mask?QString(" · без маски"):"/"+number(eigrp::prefixLength(mask)));
                    auto metric=rd32(p+k+16);
                    report+="   "+(metric==16?QString("16 · недоступна"):number(metric));
                    if(rd32(p+k+12))report+="   через "+ipText(Ipv4(rd32(p+k+12)));
                    if(rd16(p+k+2))report+="   метка "+number(rd16(p+k+2));
                }
                layer("7 · RIPv2",report,"Метрика показывает расстояние в переходах. Значение 16 исключает этот путь. Так маршрутизатор может сообщить соседу, что сам получил маршрут через него.");
            }
        }else if(tcp&&proxy::parse(p,n)){
            auto target=*proxy::parse(p,n);
            protocol="VLESS";summary="Прокси → "+ipText(target.ip)+":"+number(target.port);
            layer("7 · VLESS",summary+"\nВерсия 0   ·   TCP   ·   IPv4\nЗаголовок 26 Б   ·   данные "+number(n-proxy::headerSize)+" Б",
                  "Адрес в IPv4 ведёт на прокси. Здесь указан сам сайт. Прокси откроет к нему второе соединение TCP. В учебном профиле шифрование отключено.");
            if(n>=30&&std::equal(p+26,p+30,"GET "))layer("7 · HTTP",QString::fromUtf8(reinterpret_cast<const char*>(p+26),qMin<size_t>(n-26,150)).section("\r\n",0,0),"Запрос передаётся вместе с заголовком VLESS.");
        }else if(tcp&&n&&(port(80)||(n>=4&&std::equal(p,p+4,"GET "))||
                         (n>=5&&(std::equal(p,p+5,"HEAD ")||std::equal(p,p+5,"HTTP/"))))){
            protocol="HTTP";auto line=QString::fromUtf8(reinterpret_cast<const char*>(p),qMin<size_t>(n,900));
            bool header=line.startsWith("HTTP/")||line.startsWith("GET ")||line.startsWith("HEAD ");
            summary=header?line.section("\r\n",0,0):"Данные HTTP · "+number(n)+" Б";
            if(full)layer("7 · HTTP",header?line.section("\r\n\r\n",0,0):summary,
                line.startsWith("HEAD ")&&line.contains("\r\nRange:",Qt::CaseInsensitive)?
                    "Для HEAD сервер игнорирует Range и возвращает заголовки без тела. Content-Length показывает размер всей страницы.":
                line.startsWith("HEAD ")?"Клиент запрашивает заголовки. По Content-Length можно узнать размер страницы, не скачивая её.":
                line.startsWith("HTTP/1.1 304")?"Содержимое сохранилось у клиента. Сервер сверил ETag и подтвердил, что копия актуальна.":
                line.startsWith("HTTP/1.1 412")?"Условие запроса не выполнено. Например, метка If-Match больше не совпадает с версией файла на сервере.":
                line.contains("If-None-Match:")?"Браузер просит передать страницу, только если её версия изменилась.":
                line.startsWith("HTTP/1.1 206")?"Ответ содержит только запрошенный диапазон байтов.":
                "Запрос и ответ идут через установленное соединение TCP. Content-Length считает байты содержимого.");
        }
    }
};
}
#include "ProbeTiming.inc"

void Bridge::observe(int wire,const FrameSight& s){
    auto it=net_->cables.find(wire);if(it==net_->cables.end()||!s.frame)return;
    auto& link=*it->second.link;
    const auto id=++serial_;
    link.lookup=[this,wire](uint64_t seq){
        auto it=pendingFrames.find({wire,seq});
        return it==pendingFrames.end()?0:it->second;
    };
    auto label=[](Port* p){return qs(p->owner->hostname)+" · "+qs(p->name);};
    Dissection packet(*s.frame,false,false,&tftpTrace,wire,s.time);
    Record r;
    r.a=s.dir?it->second.b:it->second.a;r.b=s.dir?it->second.a:it->second.b;
    r.wire=wire;r.dir=s.dir;r.sequence=s.serial;r.parent=s.parent;r.time=s.time;r.serial=id;
    r.copper=!link.air;r.metres=s.metres;r.band=s.band;
    r.protection=s.protection;r.requests=s.requests;r.hidden=s.hidden;r.captured=s.captured;r.foreign=s.foreign;
    r.ack=s.ack;r.attempts=s.attempts;r.collisions=s.collisions;r.group=s.group;r.lost=s.lost;r.access=s.access;
    r.serialization=s.serialization;r.propagation=s.propagation;r.queued=s.queued;
    // Time on screen is deliberately stretched. Base it on recorded propagation,
    // compress long paths, keep both endpoints legible, never change engine time.
    if(r.copper)r.visualMs=qRound(134.+1050.*(1.-std::exp(-double(Link::copperDelay(s.metres))/690.))
                                      +std::min(1100.,185.*std::log1p(double(r.transit())/MS))
                                      +std::min(95.,std::log1p(double(s.serialization)/US)*15.)
                                      +180.*std::log1p(std::max(0.,r.metres-100.)/450.));
    r.from=label(link.end[s.dir]);r.to=label(link.end[1-s.dir]);r.protocol=packet.protocol;
    r.summary=packet.summary;r.bytes=*s.frame;r.decision="Кадр в пути. Продолжите симуляцию.";
    pendingFrames[{wire,s.serial}]=id;
    records.push_back(std::move(r));
    const auto* sent=&records.back();
    if(captureOrder.empty()||captureOrder.back()->time<=sent->time)captureOrder.push_back(sent);
    else{
        auto pos=std::upper_bound(captureOrder.begin(),captureOrder.end(),sent->time,
                                  [](Ns t,const Record* v){return t<v->time;});
        captureOrder.insert(pos,sent);
    }
    if(records.size()>size_t(keepFrames))trimTrace();
    signalsPending=true;
    if(!paced_&&++burst<=24)emit frame(wire,s.dir,packet.protocol,id);
}
void Bridge::trimTrace(){
    // A delayed radio observation can be inserted earlier in capture time.
    // On a capacity change, remove all affected pointers in one pass.
    if(records.size()<=size_t(keepFrames))return;
    if(records.size()==size_t(keepFrames)+1&&captureOrder.front()==&records.front())captureOrder.pop_front();
    else{
        const int cutoff=records[records.size()-size_t(keepFrames)].serial;
        auto stale=[cutoff](const Record* entry){return entry->serial<cutoff;};
        captureOrder.erase(std::remove_if(captureOrder.begin(),captureOrder.end(),stale),captureOrder.end());
    }
    while(records.size()>size_t(keepFrames)){
        auto& first=records.front();pendingFrames.erase({first.wire,first.sequence});
        records.pop_front();++expiredFrames;
    }
}
bool Bridge::setTraceLimit(int frames){
    if(frames!=2000&&frames!=10000&&frames!=50000)return false;
    if(frames==keepFrames)return true;
    keepFrames=frames;trimTrace();emit traceLimitChanged();emit traffic();return true;
}
QString Bridge::setTraceMask(Map fields){
    trace::Selector mask;
    auto read=[&](QString k){return str(fields,k).trimmed().toStdString();};
    auto error=mask.set(read("address"),read("port"),read("dscp"),read("vlan"),
                        fields.contains("direction")?num(fields,"direction",-1):0,flag(fields,"ce"));
    switch(error){
        case trace::Selector::Endpoint:return "Укажите IPv4, IPv6, сеть с префиксом или MAC вида 02:00:00:00:00:01.";
        case trace::Selector::Port:return "Для порта нужен номер от 0 до 65535.";
        case trace::Selector::Class:return "Для DSCP введите число от 0 до 63 или имя, например EF, CS1, AF41.";
        case trace::Selector::Tag:return "Укажите номер в теге VLAN от 0 до 4094.";
        case trace::Selector::Direction:return "Выберите адрес или порт для проверки направления.";
        case trace::Selector::Valid:break;
    }
    const auto layer=fields.contains("layer")?num(fields,"layer",-1):0;
    if(layer<0||layer>trace::Selector::Labels)return "Выберите заголовок из списка.";
    mask.layer=trace::Selector::Layer(layer);
    fields.remove("exchangeLabel");
    const auto serial=fields.contains("exchange")?num(fields,"exchange",-1):0;
    if(serial){
        // Keep a value, never a pointer into the bounded capture ring.
        if(serial==num(fields_,"exchange")&&selector.exchange)mask.exchange=selector.exchange;
        else if(auto frame=record(serial))mask.exchange=trace::Selector::identify(frame->bytes);
        if(!mask.exchange)return "Для этого кадра обмен не найден. Выберите запрос или ответ из журнала.";
        fields["exchangeLabel"]=exchangeLabel(*mask.exchange);
    }
    if(!mask.active())fields.clear();
    if(fields_!=fields){
        selector=mask;fields_=fields;hold=0;
        emit traceFilterChanged();
    }
    return {};
}
void Bridge::clearEvents(){
    tftpTrace.clear();captureOrder.clear();records.clear();pendingFrames.clear();
    signalsPending=false;expiredFrames=0;emit traffic();
}
List Bridge::events(QString filter,int cable)const{
    return readTrace(filter,cable,0,false).value("rows").toList();
}
Map Bridge::tracePage(int page)const{
    return readTrace(filterProtocol,filterWire,std::clamp(page,0,(keepFrames-1)/300),true);
}
Map Bridge::readTrace(const QString& filter,int cable,int page,bool applyMask)const{
    List list;bool more=false;
    int skip=page*300;
    for(auto pos=captureOrder.rbegin();pos!=captureOrder.rend();++pos){
        const auto* it=*pos;
        if(paced_&&!it->received)continue;
        if(cable>0&&it->wire!=cable)continue;
        if(!filter.isEmpty()&&it->protocol!=filter)continue;
        if(applyMask&&!selector.matches(it->bytes))continue;
        if(skip){--skip;continue;}
        if(list.size()==300){more=true;break;}
        list<<Map{{"serial",it->serial},{"proto",it->protocol},{"from",it->from},{"to",it->to},{"summary",it->summary},{"time",QString::number(double(it->time)/SEC,'f',6)},{"wire",it->wire}};
    }
    return {{"rows",list},{"more",more}};
}
const Bridge::Record* Bridge::record(int id)const{
    if(records.empty()||id<records.front().serial||id>records.back().serial)return nullptr;
    return &records[size_t(id-records.front().serial)];
}
Map Bridge::hop(int id)const{
    auto item=record(id);if(!item)return {};
    auto& r=*item;
    Map data{{"serial",r.serial},{"wire",r.wire},{"a",r.a},{"b",r.b},{"parent",r.parent},{"proto",r.protocol},
             {"from",r.from},{"to",r.to},{"summary",r.summary},{"decision",r.decision},{"finished",r.received},{"received",r.received&&!r.lost},{"visualMs",r.visualMs}};
    data.insert({{"metres",r.metres},{"propagationNs",qulonglong(r.propagation)},
                            {"radio",!r.copper},{"attempts",int(r.attempts)},{"lost",r.lost},
                            {"serializationNs",qulonglong(r.serialization)},{"queuedNs",qulonglong(r.queued)}});
    if(r.transit())data["transitNs"]=qulonglong(r.transit());
    if(auto lookup=r.bytes.resolution;lookup.elapsed){
        data["resolutionNs"]=qulonglong(lookup.elapsed);
        data["resolution"]=lookup.ndp?"NDP":"ARP";
    }
    if((r.protocol=="IKEv2"||r.protocol=="ESP"||r.protocol=="NAT-T"||r.protocol=="GRE")&&r.bytes.size()>=34){
        const size_t start=rd16(r.bytes.data()+12)==ETH_VLAN?18:14;
        if(auto h=Ipv4Hdr::parse(r.bytes.data()+start,r.bytes.size()-start)){
            data["source"]=ipText(h->src);data["destination"]=ipText(h->dst);
            if(r.protocol=="GRE"&&h->totalLen>=24&&start+h->totalLen<=r.bytes.size()){
                auto gre=r.bytes.data()+start+20;uint32_t key=0;
                if(vpn::greStart(gre,h->totalLen-20,key,rd16(gre+2)))data["greKey"]=key;
            }
        }
    }
    return data;
}
Map Bridge::details(int id)const{
    if(auto item=record(id)){
        const auto& r=*item;
        Dissection p(r.bytes,true,r.protocol=="TFTP");
        // Link timing is simulator metadata. Keep it separate from protocol
        // headers, which map one-to-one to the bytes exported in a capture.
        Map timing;
        timing={{"metres",r.metres},{"propagationNs",qulonglong(r.propagation)},
                             {"radio",!r.copper},{"attempts",int(r.attempts)},{"ackNs",qulonglong(r.ack)},
                             {"collisions",int(r.collisions)},{"group",r.group},{"lost",r.lost},
                             {"serializationNs",qulonglong(r.serialization)},{"queuedNs",qulonglong(r.queued)},
                             {"finished",r.received},{"received",r.received&&!r.lost}};
        if(r.transit())timing["transitNs"]=qulonglong(r.transit());
        if(auto lookup=r.bytes.resolution;lookup.elapsed){
            timing["resolutionNs"]=qulonglong(lookup.elapsed);
            timing["resolution"]=lookup.ndp?"NDP":"ARP";
            if(record(lookup.learnedFrom))timing["resolvedBy"]=lookup.learnedFrom;
        }
        if(!r.copper){
            timing["access"]=qs(phy::accessName(r.access));
            timing["rtsNs"]=qulonglong(r.protection);timing["rtsTries"]=int(r.requests);
            timing["hidden"]=int(r.hidden);timing["captured"]=r.captured;
            if(r.foreign.overlaps){
                auto ap=net_->get(r.foreign.ap),tx=net_->get(r.foreign.transmitter);
                timing["otherAP"]=ap?ap->name():QString::number(r.foreign.ap);
                timing["otherTx"]=tx?tx->name():QString::number(r.foreign.transmitter);
                timing["otherCount"]=int(r.foreign.overlaps);timing["otherLosses"]=int(r.foreign.failures);
                timing["otherNs"]=qulonglong(r.foreign.time);
                timing["otherMin"]=r.foreign.minSinr;
                timing["otherLock"]=r.foreign.locked;
            }
        }
        if(r.copper&&r.band>=0)timing["band"]=r.band;
        if(r.copper)timing["fcs"]=QString::number(phy::fcs(r.bytes.data(),r.bytes.size()),16).rightJustified(8,'0').toUpper();
        List children;
        for(auto c:captureOrder)if(c->parent==id)children<<Map{{"serial",c->serial},{"name",c->protocol+" → "+c->to}};
        auto bytes=QByteArray(reinterpret_cast<const char*>(r.bytes.data()),r.bytes.size());
        QString hex;
        for(int i=0;i<bytes.size();i+=16)hex+=QString::number(i,16).rightJustified(4,'0')+"   "+bytes.mid(i,16).toHex(' ')+"\n";
        const auto key=trace::Selector::identify(r.bytes);
        return {{"serial",id},{"parent",r.parent},{"children",children},{"exchangeLabel",key?exchangeLabel(*key):QString()},
                {"wire",r.wire},{"timing",timing},{"layers",p.layers},{"from",r.from},{"to",r.to},{"decision",r.decision},{"hex",hex},{"proto",r.protocol},{"time",QString::number(double(r.time)/SEC,'f',9)}};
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
        if(kind==ETH_IPV6){
            auto h=v6::Header::parse(p,n);if(!h)return;
            add("IPv6 отправителя",qs(h->src.str()));add("IPv6 получателя",qs(h->dst.str()));
            add("Hop Limit",number(h->hops));add("Метка потока",number(h->label));add("Next Header",number(h->next));
            add("DSCP",number(h->traffic>>2));add("ECN",ecnName(h->traffic));
            auto chain=v6::Chain::walk(p,40+h->length);
            if(!chain.ok())return;
            if(chain.at>40){add("Расширения IPv6",number(chain.at-40)+" Б");add("После расширений",number(chain.next));}
            h->next=chain.next;p+=chain.at;n=40+h->length-chain.at;
            if(h->next==v6::Fragment&&n>=8){
                add("ID фрагмента",hexNum(rd32(p+4)));add("Смещение",number(rd16(p+2)&0xfff8u));
            }else if(h->next==v6::ICMP&&n>=4){
                add("Тип ICMPv6",number(p[0]));add("Код ICMPv6",number(p[1]));add("Сумма ICMPv6",hexNum(rd16(p+2)));
            }else if((h->next==6&&n>=20)||(h->next==17&&n>=8)){
                add("Порт отправителя",number(rd16(p)));add("Порт получателя",number(rd16(p+2)));
                if(h->next==6){add("SEQ",number(rd32(p+4)));add("ACK",number(rd32(p+8)));add("Флаги TCP",hexNum(p[13]));}
                add(h->next==6?"Сумма TCP":"Сумма UDP",hexNum(rd16(p+(h->next==6?16:6))));
            }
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
        add("DSCP",number(ip->tos>>2));add("ECN",ecnName(ip->tos));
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
    else if(left.value("ECN").startsWith("ECT(")&&right.value("ECN")=="CE")
        explanation="В очереди на выходе пакет получил отметку CE. Он идёт дальше. Получатель сможет сообщить отправителю о перегрузке.";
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
