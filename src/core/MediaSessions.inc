// RTCP shares the same route as RTP and uses its own (odd) UDP port.
void Peripherals::reportTimer(bool camera,uint32_t epoch){
    auto delay=(camera?video.stats:phone.stats).nextInterval();
    host.eng->scheduleFor(&io,delay,[this,camera,epoch]{
        if(camera?(video.generation!=epoch||!video.established):
                  (phone.epoch!=epoch||!phone.established))return;
        sendReport(camera);
        reportTimer(camera,epoch);
    });
}
void Peripherals::sendReport(bool camera,bool bye){
    auto& q=camera?video.stats:phone.stats;
    auto peer=camera?video.peer:phone.peer;
    if(!peer.v||!q.source)return;
    auto now=host.eng->now();
    uint16_t src=camera?(kind==Kind::Camera?5007:5005):4001;
    auto dest=uint16_t((camera?video.mediaPort:phone.mediaPort)+1);
    auto ntp=NetworkClock::stamp(host.services.clock.now(now));
    auto cname="lab@"+host.sourceFor(peer).str();
    send(peer,src,dest,q.report(now,ntp,cname,bye));
}
void Peripherals::audioReport(const Datagram& d){
    if(!phone.established||d.srcIp!=phone.peer||d.srcPort!=phone.mediaPort+1)return;
    auto now=host.eng->now();
    phone.stats.listen(d.data.data(),d.data.size(),now,NetworkClock::stamp(host.services.clock.now(now)));
}
void Peripherals::videoReport(const Datagram& d){
    if(!video.established||d.srcIp!=video.peer||d.srcPort!=video.mediaPort+1)return;
    auto now=host.eng->now();
    video.stats.listen(d.data.data(),d.data.size(),now,NetworkClock::stamp(host.services.clock.now(now)));
}
