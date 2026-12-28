// Classroom experiment. The board and the lab journal stay untouched.
// Each row in the walk is a frame captured on the first PC's cable.
Map Bridge::arpWalk(bool remote) const {
    List rows;
    Network n;
    n.add("pc",0,0);
    n.add(remote?"server":"pc",500,0);
    QString dest=remote?"10.1.0.20":"10.0.0.20";
    QString firstHop=remote?"10.0.0.1":dest;
    pc(n,1,"10.0.0.10",remote?firstHop:"");
    pc(n,2,dest,remote?"10.1.0.1":"");
    if(remote){ n.add("router",250,0);router(n,3,firstHop,"10.1.0.1"); }
    int cable=n.link(1,"",remote?3:2,remote?"Gi0/0":"");
    if(remote)n.link(3,"Gi0/1",2,"");
    auto host=n.get(1)->host();
    int attempt=1;
    n.capture=[&](int wire,const FrameSight& s){
        if(wire!=cable||!s.frame)return;
        auto eth=EthHdr::parse(*s.frame);
        if(!eth)return;
        Map row{{"sourceMac",qs(eth->src.str())},{"destMac",qs(eth->dst.str())},
                {"forward",s.dir==0},{"attempt",attempt},{"bytes",int(s.frame->size())}};
        auto p=s.frame->data()+EthHdr::LEN;
        auto len=s.frame->size()-EthHdr::LEN;
        if(eth->ethertype==ETH_ARP){
            auto a=ArpPkt::parse(p,len);
            if(!a)return;
            row["source"]=ipText(a->spa);row["target"]=ipText(a->tpa);
            row["kind"]=a->op==ArpPkt::REQUEST?"ask":"reply";
        }else if(eth->ethertype==ETH_IPV4){
            auto ip=Ipv4Hdr::parse(p,len);
            if(!ip||ip->proto!=PROTO_ICMP||len<Ipv4Hdr::LEN+8)return;
            row["source"]=ipText(ip->src);row["target"]=ipText(ip->dst);
            row["kind"]=p[Ipv4Hdr::LEN]==8?"ping":"pong";
        }else return;
        rows<<row;
    };
    n.engine.runUntil(MS);
    for(;attempt<=2;++attempt){
        host->ping(address(dest),1);
        n.engine.runUntil(n.engine.now()+SEC);
    }
    const auto neighbor=host->arpCache.find(address(firstHop));
    QString known=neighbor==host->arpCache.end()||(host->eng&&!neighbor->second.alive(host->eng->now()))?QString():qs(neighbor->second.mac.str());
    return {{"frames",rows},{"mac",known},{"destination",dest},{"neighbor",firstHop}};
}

// Practice 26 replays data taken from the learner's own cable. The journal
// remains authoritative. Opening the story is not itself an inspection.
Map Bridge::arpPractice(bool again){
    auto error=[](QString text){return Map{{"error",text}};};
    if(practiceId()!=26)return error("Откройте в практикуме «Что происходит при ping».");
    auto left=net_->get(1),right=net_->get(2);
    auto a=left?left->host():nullptr,b=right?right->host():nullptr;
    if(!a||!b)return error("Для опыта нужны оба компьютера. Верните их через «Отменить» или откройте исходную схему.");
    if(!a->powered||!b->powered)return error("Включите оба компьютера. Кнопка питания находится рядом с именем устройства.");
    auto dest=a->peerAddress(*b);
    int port=a->egress(dest),other=b->owns(dest);
    if(!dest.v||a->owns(dest)>=0||port<0||other<0||!a->adapter(port).subnet(dest)||
       !b->adapter(other).subnet(a->adapter(port).ip))
        return error("Проверьте кабель и адреса. В исходной схеме у ПК1 адрес 10.0.0.10, у ПК2 — 10.0.0.20. Оба префикса равны 24.");
    auto& local=a->adapter(port);auto& nic=a->nic(port);
    if(!a->carrier(nic)||!nic.link||b->nic(other).link!=nic.link)
        return error("Для наглядного опыта соедините ПК1 и ПК2 одним кабелем. С другой схемой можно открыть нужные записи вручную в журнале.");
    // Let an immediately preceding single ping finish before marking a new
    // exchange. Never discard the packet history or other neighbour records.
    advance(20*MS);
    if(!again)local.arpCache.erase(dest);
    int start=serial_;
    if(!probe(1,2))return error("Проверьте питание, кабель и адреса двух компьютеров.");
    int ident=probeIdent;
    advance(160*MS);
    List rows;
    for(auto item:captureOrder){
        const auto& record=*item;
        if(record.serial<=start||!record.received)continue;
        bool forward=record.a==1&&record.b==2;
        if(!forward&&!(record.a==2&&record.b==1))continue;
        auto frame=EthHdr::parse(record.bytes);if(!frame)continue;
        auto p=record.bytes.data()+EthHdr::LEN;auto size=record.bytes.size()-EthHdr::LEN;
        QString kind;Ipv4 source,target;
        if(frame->ethertype==ETH_ARP){
            auto arp=ArpPkt::parse(p,size);if(!arp)continue;
            if(arp->op!=(forward?ArpPkt::REQUEST:ArpPkt::REPLY))continue;
            kind=forward?"ask":"reply";source=arp->spa;target=arp->tpa;
        }else if(frame->ethertype==ETH_IPV4){
            auto ip=Ipv4Hdr::parse(p,size);
            if(!ip||ip->proto!=PROTO_ICMP||size<Ipv4Hdr::LEN+8||p[Ipv4Hdr::LEN]!=(forward?8:0)||
               rd16(p+Ipv4Hdr::LEN+4)!=ident)continue;
            kind=forward?"ping":"pong";source=ip->src;target=ip->dst;
        }else continue;
        if(source!=(forward?local.ip:dest)||target!=(forward?dest:local.ip))continue;
        rows<<Map{{"kind",kind},{"serial",record.serial},{"forward",forward},
                  {"source",ipText(source)},{"target",ipText(target)},{"sourceMac",qs(frame->src.str())},
                  {"destMac",qs(frame->dst.str())},{"proto",record.protocol}};
    }
    auto neighbor=local.arpCache.find(dest);
    if(rows.size()<2||str(rows.last().toMap(),"kind")!="pong"||neighbor==local.arpCache.end())
        return error("ПК2 не ответил. Проверьте два зелёных индикатора кабеля и вернитесь к опыту.");
    return {{"frames",rows},{"mac",qs(neighbor->second.mac.str())},{"ip",ipText(dest)},
            {"source",ipText(local.ip)},{"sender",qs(a->hostname)},{"peer",qs(b->hostname)}};
}
