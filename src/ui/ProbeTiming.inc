// Arrival is observed after the destination stack handled the frame. Only
// a verified Echo Reply can close this measurement. Do not infer the path
// by looking for other packets sent at a similar time, or by reading today's
// forwarding table. Each predecessor below was recorded at actual ingress.
void Bridge::finishProbe(const Record& last){
    if(last.time<probeBegan||last.parent<=0||last.b!=probeHost)return;
    const bool six=probeIdent>=65536;
    const auto reply=trace::Selector::identify(last.bytes);
    if(!reply||!reply->echo()||reply->six!=six||
       reply->id!=(six?0x4e54u:uint32_t(probeIdent))||
       reply->seq!=(six?uint16_t(probeIdent-65536):1))return;
    const auto a=net_->get(probeHost);
    if(!a||!a->host())return;
    const auto end=net_->engine.now();
    const auto elapsed=end-probeBegan;
    if(six){
        if(!a->ipv6)return;
        const auto& job=a->ipv6->ping;
        if(!job.success||job.trace||job.since!=probeBegan||job.elapsed!=elapsed||job.seq!=reply->seq||
           job.destination!=reply->a.ip6||job.source!=reply->b.ip6)return;
    }else{
        const auto it=a->host()->pings.find(uint16_t(probeIdent));
        if(it==a->host()->pings.end())return;
        const auto& job=it->second;
        if(job.received!=1||job.rttSum!=elapsed||job.dst!=reply->a.ip||job.source!=reply->b.ip)return;
    }
    std::vector<const Record*> path;
    for(auto at=&last;at;){
        if(!at->received||at->lost||at->time<probeBegan||at->time>end||path.size()>=256)return;
        path.push_back(at);
        if(!at->parent)break;
        if(at->parent>=at->serial)return;
        auto prev=record(at->parent);
        if(!prev||prev->b!=at->a)return; // e.g. the history ring has rolled over
        at=prev;
    }
    if(path.size()<2||path.back()->a!=probeHost)return;
    const auto req=trace::Selector::identify(path.back()->bytes);
    if(!req||!req->same(*reply)||!(req->a==reply->b)||!(req->b==reply->a))return;
    std::reverse(path.begin(),path.end());
    // Distinguish application time (including the first neighbour lookup)
    // from first transmitted bit to last received bit. A radio ACK reserves
    // airtime after delivery. Counting it here would charge the wait twice.
    List hops;
    Ns arrival=probeBegan,lookup=0,arp=0,nd=0,signal=0,transit=0,access=0,bits=0,other=0,turn=0;
    int lookups=0,cut=0;
    bool wireless=false;
    for(const Record* item:path){
        const auto& r=*item;
        const auto& resolution=r.bytes.resolution;
        const Ns next=r.time+r.serialization+r.propagation;
        if(r.time<arrival||next>end||next<r.time)return;
        const Ns busy=r.queued+r.protection;
        const Ns gap=r.time-arrival;
        if(busy>gap||resolution.elapsed>gap-busy)return;
        const Ns extra=gap-busy-resolution.elapsed;
        lookup+=resolution.elapsed;
        if(resolution.elapsed){
            (resolution.ndp?nd:arp)+=resolution.elapsed;
            ++lookups;
        }
        signal+=r.propagation;
        transit+=r.transit();
        access+=busy;
        bits+=r.serialization;
        other+=extra;
        wireless|=!r.copper;
        Map entry{{"serial",r.serial},{"wire",r.wire},{"a",r.a},{"b",r.b},
                  {"from",r.from},{"to",r.to},{"radio",!r.copper},
                  {"elapsedNs",qulonglong(next-arrival)},{"startNs",qulonglong(arrival-probeBegan)},
                  {"propagationNs",qulonglong(r.propagation)},{"transitNs",qulonglong(r.transit())},
                  {"accessNs",qulonglong(busy)},{"bitsNs",qulonglong(r.serialization)},
                  {"lookupNs",qulonglong(resolution.elapsed)},{"otherNs",qulonglong(extra)}};
        if(resolution.elapsed){
            entry["resolution"]=resolution.ndp?"NDP":"ARP";
            if(auto p=record(resolution.learnedFrom);p&&p->b==r.a)entry["resolvedBy"]=p->serial;
        }
        hops<<entry;
        arrival=next;
        if(r.b==probePeer){
            if(cut)return;
            cut=int(hops.size());turn=arrival;
        }
    }
    if(!cut||arrival!=end||cut==int(hops.size())||lookup+signal+access+bits+other!=elapsed)return;
    probeTiming={{"hops",hops},{"outCount",cut},{"first",path.front()->serial},
                 {"lookupNs",qulonglong(lookup)},{"ndNs",qulonglong(nd)},{"arpNs",qulonglong(arp)},
                 {"lookups",lookups},{"signalNs",qulonglong(signal)},{"transitNs",qulonglong(transit)},
                 {"accessNs",qulonglong(access)},{"bitsNs",qulonglong(bits)},{"otherNs",qulonglong(other)},
                 {"outNs",qulonglong(turn-probeBegan)},{"backNs",qulonglong(end-turn)},
                 {"wireNs",qulonglong(end-path.front()->time)},{"radio",wireless}};
}
