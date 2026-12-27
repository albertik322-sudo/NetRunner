// Read only frames that crossed the learner's own link. A retry is an
// explicit action. Do not advance time, configure a device or mark stages as
// read just because a panel was opened.
Map Bridge::lessonExchange(bool retry) {
    auto error=[](QString text,bool repeat=false){return Map{{"error",text},{"repeat",repeat}};};
    const int id=practiceId();
    if(id!=6&&id!=8&&id!=28)return error("Разбор доступен в опытах DHCP и HTTP.");
    auto device=net_->get(1),server=net_->get(2);
    auto h=device?device->host():nullptr;
    auto peer=server?server->host():nullptr;
    if(!h||!peer||!h->powered||!peer->powered)
        return error("Нужны включённые ПК1 и Сервер2. Верните устройства на схему и проверьте питание.");
    bool dhcp=id==6,full=id==28;
    auto& local=h->adapter(0);
    if(dhcp&&!local.dhcpClientOn)
        return error("ПК1 пока не запрашивал адрес. На первом шаге выберите «Автоматически (DHCP)» и нажмите «Запросить адрес».");
    if(!h->carrier(h->nic(0)))
        return error("Проверьте кабель ПК1. Обе точки должны стать зелёными.");
    const auto site=CourseChecks(*net_,id).siteName(1,2,"lab.local");
    const auto since=retry?serial_:0;
    if(retry){
        if(dhcp)h->dhcpStart();
        else{
            if(full)h->dns.cache.erase(site.toStdString()+"|1");
            browse(1,site);
        }
        advance(600*MS);
    }
    const auto serverIp=peer->adapter(0).ip;
    List pending,complete;
    uint32_t xid=0,clientSeq=0,serverSeq=0;
    uint16_t query=0,udpPort=0,clientPort=0;
    Ipv4 offered;
    int wire=0;
    auto add=[&](const Record& r,QString kind){
        if(pending.empty())wire=r.wire;
        pending<<Map{{"kind",kind},{"serial",r.serial},{"forward",r.a==1},{"proto",r.protocol},{"summary",r.summary}};
    };
    for(const auto& r:records){
        if(r.serial<=since||!r.received||(r.a!=1&&r.b!=1))continue;
        if(!pending.empty()&&r.wire!=wire)pending.clear();
        bool out=r.a==1;
        auto eth=EthHdr::parse(r.bytes);if(!eth||eth->ethertype!=ETH_IPV4)continue;
        auto p=r.bytes.data()+EthHdr::LEN;
        auto size=r.bytes.size()-EthHdr::LEN;
        auto ip=Ipv4Hdr::parse(p,size);
        if(!ip||ip->totalLen>size||ip->totalLen<Ipv4Hdr::LEN||(ip->flagsFrag&0x3fff))continue;
        size=ip->totalLen-Ipv4Hdr::LEN;p+=Ipv4Hdr::LEN;
        if(ip->proto==PROTO_UDP){
            auto udp=UdpHdr::parse(p,size);
            if(!udp||udp->len>size||udp->len<UdpHdr::LEN)continue;
            p+=UdpHdr::LEN;size=udp->len-UdpHdr::LEN;
            if(dhcp&&r.protocol=="DHCP"){
                auto d=DhcpPkt::parse(p,size);
                if(!d||d->chaddr!=h->nic(0).mac||d->op!=(out?1:2))continue;
                auto mt=d->msgType();
                if(out&&mt==DHCP_DISCOVER){pending.clear();xid=d->xid;add(r,"discover");}
                if(xid!=d->xid||(!out&&ip->src!=serverIp))continue;
                if(!out&&mt==DHCP_OFFER&&pending.size()==1){offered=d->yiaddr;add(r,"offer");}
                if(out&&mt==DHCP_REQUEST&&pending.size()==2&&d->number(50)==offered.v)add(r,"request");
                if(!out&&mt==DHCP_ACK&&pending.size()==3&&d->yiaddr==offered&&offered==local.ip){
                    add(r,"grant");complete=pending;pending.clear();
                }
            }else if(full&&r.protocol=="DNS"){
                auto dns=DnsMsg::parse(p,size);
                if(!dns||dns->questions.empty()||dns->questions.front().name!=site.toStdString()||
                   dns->questions.front().type!=RT_A)continue;
                if(out&&!dns->qr&&udp->dport==53&&ip->dst==h->resolverAddress()){
                    pending.clear();query=dns->id;udpPort=udp->sport;add(r,"ask");
                }
                if(!out&&dns->qr&&!dns->rcode&&dns->id==query&&udp->sport==53&&ip->src==h->resolverAddress()&&
                   udp->dport==udpPort&&pending.size()==1){
                    for(auto& rr:dns->answers)
                        if(rr.type==RT_A&&rr.rdata.size()==4&&rd32(rr.rdata.data())==serverIp.v){add(r,"answer");break;}
                }
            }
            continue;
        }
        if(dhcp||ip->proto!=PROTO_TCP||(out?ip->dst:ip->src)!=serverIp||(out?ip->src:ip->dst)!=local.ip)continue;
        auto t=TcpHdr::parse(p,size);if(!t||(out?t->dport:t->sport)!=80)continue;
        const int offset=full?2:0;
        if(out&&t->flags==TCP_SYN){
            if(full&&pending.size()!=2)continue;
            if(!full)pending.clear();
            clientPort=t->sport;clientSeq=t->seq+1;add(r,"syn");continue;
        }
        if((out?t->sport:t->dport)!=clientPort)continue;
        const auto n=pending.size()-offset;
        if(!out&&n==1&&t->flags==(TCP_SYN|TCP_ACK)&&t->ack==clientSeq){serverSeq=t->seq+1;add(r,"synAck");}
        if(out&&n==2&&t->flags==TCP_ACK&&t->seq==clientSeq&&t->ack==serverSeq)add(r,"ack");
        if(r.protocol!="HTTP")continue;
        auto header=TcpHdr::LEN+t->options.size();
        if(header>=size)continue;
        QByteArray payload(reinterpret_cast<const char*>(p+header),qsizetype(size-header));
        if(out&&n==3&&payload.startsWith("GET / ")&&payload.toLower().contains("\r\nhost: "+site.toUtf8()+"\r\n")&&
           t->seq==clientSeq&&t->ack==serverSeq){
            clientSeq+=uint32_t(payload.size());add(r,"get");
        }
        if(!out&&n==4&&r.summary.contains(" 200 ")&&t->ack==clientSeq&&t->seq==serverSeq){
            add(r,"ok");complete=pending;pending.clear();
        }
    }
    if(complete.empty()){
        if(dhcp)return error("Пока нет подтверждённой выдачи адреса. Дождитесь адреса на ПК1 или запросите его повторно.",true);
        return error(full?"Для разбора нужен полный обмен от первого запроса имени до ответа сайта. Запросите страницу ещё раз. ПК1 заново запросит адрес сайта.":
                     "В журнале пока нет ответа сайта. Включите «Сайт HTTP» на Сервере2, затем откройте сайт по имени на ПК1.",true);
    }
    if(id==8)complete=complete.mid(3,2);
    return {{"frames",complete},{"client",device->name()},{"server",server->name()},
            {"site",dhcp?QString{}:site},{"ip",ipText(dhcp?local.ip:serverIp)},{"repeat",true}};
}