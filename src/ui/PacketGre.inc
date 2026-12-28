// Preserve the outer protocol for the capture filter. Inner protocols
// still get their complete inspector, including the OSPF database pages.
void gre(const uint8_t* p,size_t n){
    protocol="GRE";summary="Проверьте заголовок GRE";
    if(n<4)return;
    const auto type=rd16(p+2);uint32_t key=0;
    auto off=vpn::greStart(p,n,key,type);if(!off)return;
    auto extra=key?"    Ключ "+number(key):QString();
    if(!type&&off==n){
        summary="Keepalive · ответ GRE";
        layer("3 · GRE",summary+"\nТип 0x0000"+extra,
              "Сосед переслал подготовленный ответ. На этом конце счётчик пропущенных проверок обнулится.");
        return;
    }
    layer("3 · GRE","Тип "+hexNum(type)+"    Заголовок "+number(off)+" Б"+extra,
          "GRE помещает один пакет в другой. Ключ различает туннели. Провайдер видит вложенные данные.");
    if(type==ETH_IPV6){
        ip6(p+off,n-off);
        summary=protocol+" · "+summary+" · внутри GRE";protocol="GRE";return;
    }
    if(type!=ETH_IPV4){summary="GRE · тип "+hexNum(type);return;}
    auto h=Ipv4Hdr::parse(p+off,n-off);
    if(!h||h->totalLen!=n-off||h->totalLen<20)return;
    summary=ipText(h->src)+" → "+ipText(h->dst)+" · внутри GRE";
    layer("3 · IPv4 внутри GRE",summary+"\nTTL "+number(h->ttl)+"    Протокол "+number(h->proto)+"    Длина "+number(h->totalLen)+ecnFields(h->tos),
          "На внешнем участке провайдер меняет TTL только внешнего пакета. Вложенный заголовок снова используется на выходе из туннеля.");
    if(ip4::fragmented(*h)){summary="Фрагмент IPv4 · "+summary;return;}
    auto data=p+off+20;size_t len=n-off-20;
    if(h->proto==47&&len>=4&&rd16(data+2)==0){
        uint32_t back=0;
        if(vpn::greStart(data,len,back,0)!=len||back!=key)return;
        summary="Keepalive · проверка GRE";
        layer("3 · Ответ внутри проверки",ipText(h->src)+" → "+ipText(h->dst)+"\nGRE    Тип 0x0000"+extra,
              "Отправитель уже вложил обратный пакет. Второй конец снимет внешнюю оболочку и передаст этот пакет по таблице маршрутов.");
    }else if(h->proto==89){
        ospf(data,len);summary="OSPF · "+summary+" · внутри GRE";protocol="GRE";
    }else if(h->proto==eigrp::proto){
        if(auto info=eigrp::Packet::parse(data,len)){
            summary="EIGRP · "+qs(info->name())+" · внутри GRE";
            layer("3 · EIGRP",summary+"\nAS "+number(info->asn)+"    SEQ "+number(info->sequence)+"    ACK "+number(info->ack),
                  "EIGRP видит этот канал как отдельный порт. Изменение его метрики влияет на выбор маршрута.");
        }
    }else if(h->proto==PROTO_UDP&&len>=12&&rd16(data+2)==520){
        summary="RIP · "+QString(data[8]==1?"запрос":"ответ")+" · внутри GRE";
        layer("7 · RIP",summary+"\nВерсия "+number(data[9])+"    Записей "+number((len-12)/20),
              "RIP обменивается маршрутами внутри туннеля. Для провайдера это по-прежнему пакет GRE.");
    }else if(h->proto==PROTO_ICMP&&len>=8){
        summary="ICMP · "+summary;
        layer("3 · ICMP",summary+"\nТип "+number(data[0])+"    Код "+number(data[1]),
              data[0]==8?"Запрос ping. Найдите ответ с обратными адресами.":data[0]==0?"Узел отвечает на запрос ping.":"Сообщение сети внутри туннеля.");
    }else if(h->proto==PROTO_TCP&&len>=20){
        auto tcp=TcpHdr::parse(data,len);if(!tcp)return;
        bool bgp=tcp->sport==179||tcp->dport==179;
        summary=(bgp?"TCP 179 · ":"TCP · ")+summary;
        layer("4 · TCP внутри GRE",number(tcp->sport)+" → "+number(tcp->dport)+"\nSEQ "+number(tcp->seq)+
            (tcp->mssOption()?"    MSS "+number(*tcp->mssOption()):QString()),
            bgp?"Через TCP 179 соседи BGP могут установить сеанс поверх GRE.":"При входе в туннель маршрутизатор может уменьшить MSS в SYN, чтобы заголовки поместились в MTU.");
    }
}
