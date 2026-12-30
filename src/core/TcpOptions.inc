// RFC 7323. TSval advances once per virtual millisecond, with a different
// offset on each connection. A trace contains no wall-clock or host state.
uint32_t tsAt(const Tcb& t,Ns instant)const{
    return t.tsOffset+uint32_t(instant/MS);
}
void offerExtensions(Tcb& t){
    // Snapshot once. sysctl changes apply only to future handshakes.
    const auto& policy=options();
    t.sack=policy.sack;
    t.timestamps=policy.timestamps;
    t.scaled=policy.scaling;
    t.tsOffset=policy.zeroTimestampOffset?0:uint32_t(331u+t.id*374761393u+t.localPort*1021u+t.remotePort);
    // Linux initially budgets half of receive memory for the payload.
    // Select WS for the largest future window, not the initial SYN offer.
    t.tuneReceive=!cfg.rxWindow;
    t.rcvCapacity=std::min(cfg.rxWindow.value_or(TcpCfg::rmemDefault/2),65535u<<14);
    auto ceiling=cfg.rxWindow.value_or(TcpCfg::rmemMax);
    while(t.scaled&&t.rcvShift<14&&ceiling>(65535u<<t.rcvShift))++t.rcvShift;
    t.rcvWnd=t.rcvCapacity;
    // Bounded quick ACKs help a new sender learn RTT before it is
    // sending pairs of segments. Bulk traffic then uses delayed ACKs.
    auto count=t.rcvCapacity/(2u*std::max<unsigned>(1,t.rcvMss));
    t.quickAcks=std::min<unsigned>(cfg.quickAcks,count?count:2);
}
void negotiateExtensions(Tcb& t,const TcpHdr& h){
    t.sack=t.sack&&h.sackPermitted();
    auto ws=h.windowScale();
    t.scaled=t.scaled&&bool(ws);
    if(t.scaled)t.sndShift=std::min<unsigned>(14,*ws);
    else{
        t.sndShift=t.rcvShift=0;
        t.rcvCapacity=std::min<uint32_t>(65535,t.rcvCapacity);
        t.rcvWnd=std::min(t.rcvWnd,t.rcvCapacity);
    }
    auto pair=h.timestamp();
    t.timestamps=t.timestamps&&bool(pair);
    if(t.timestamps){
        t.recent=pair->first;t.recentAt=now?now():0;
    }
}
// Linux tcp_select_initial_window quantizes the SYN offer by the local MSS.
// In SYN-ACK the peer has already negotiated the timestamp option.
void initialWindow(Tcb& t)const{
    if(!t.tuneReceive)return;
    uint32_t mss=t.rcvMss;
    if(!t.activeOpen&&t.timestamps)mss=mss>12?mss-12:1;
    // Quantize the memory budget before enforcing the 16-bit limit on
    // unscaled sessions. If MSS divides 65536, reversing these loses an MSS.
    uint32_t space=TcpCfg::rmemDefault/2;
    if(mss&&space>mss)space-=space%mss;
    t.rcvWnd=std::min(space,t.rcvCapacity);
}
void startReceive(Tcb& t)const{
    if(!t.tuneReceive||!t.scaled)return;
    uint32_t mask=(1u<<t.rcvShift)-1;
    t.rcvWnd=std::min(t.rcvCapacity,(t.rcvWnd+mask)&~mask);
    t.readPeak=std::min(t.rcvWnd,10u*t.rcvMss);
    t.readSince=now?now():0;
}
// The receiver can observe a whole window of progress even when Karn's
// rule disallows a sender RTT sample. A sender stall or application pause
// lengthens this estimate, so only retain shorter window-based samples.
void measureReceive(Tcb& t,const TcpHdr& h,size_t bytes)const{
    if(!t.readPeak||!now||t.rcvCapacity>=TcpCfg::rmemMax/2)return;
    auto instant=now();
    uint32_t mask=(1u<<t.rcvShift)-1;
    // ACKs on the wire can round down by at most one scale unit.
    if(t.receiveSince&&seqGe(t.rcvNxt+mask,t.receiveTarget)){
        auto interval=std::max<Ns>(US,instant-*t.receiveSince);
        if(!t.receiveRtt||interval<t.receiveRtt)t.receiveRtt=interval;
        t.receiveSince.reset();
    }
    if(!t.receiveSince&&t.rcvWnd>mask){
        t.receiveSince=instant;
        t.receiveTarget=t.rcvNxt+t.rcvWnd;
    }
    // As in Linux tcp_rcv_rtt_measure_ts, ignore duplicate echoes and
    // tiny writes. Treat TSval as a wrapping millisecond counter.
    if(!t.timestamps)return;
    auto stamp=h.timestamp();
    if(!stamp||stamp->second==t.receiveEcho)return;
    t.receiveEcho=stamp->second;
    if(bytes+12<t.rcvMss)return;
    auto delta=tsAt(t,instant)-t.receiveEcho;
    if(delta>=INT32_MAX/1000u)return;
    Ns sample=std::max(1u,delta)*MS;
    t.receiveRtt=t.receiveRtt?(7*t.receiveRtt+sample)/8:sample;
}
// Approximate Linux tcp_rcv_space_adjust with a fixed payload-to-memory
// ratio. Only actual application reads can enlarge the window, and no
// buffer is allocated by increasing this limit.
void receiveSample(Tcb& t,uint32_t n)const{
    constexpr uint32_t maximum=TcpCfg::rmemMax/2;
    if(!t.readPeak||!now||t.rcvCapacity>=maximum)return;
    t.readBytes=std::min(maximum,t.readBytes+n);
    auto instant=now();
    if(!t.receiveRtt||instant-t.readSince<t.receiveRtt)return;
    if(t.readBytes>t.readPeak){
        uint64_t base=2ull*t.readBytes+16u*t.rcvMss;
        uint64_t growth=base*(t.readBytes-t.readPeak)/t.readPeak;
        auto capacity=uint32_t(std::min<uint64_t>(maximum,base+2*growth));
        t.rcvCapacity=std::max(t.rcvCapacity,capacity);
        t.readPeak=t.readBytes;
    }
    t.readBytes=0;
    t.readSince=instant;
}
// Unscaled 16-bit window on SYN and SYN-ACK. Once established, a
// connection has two independent scale factors; round down on the wire.
void writeExtensions(Tcb& t,TcpHdr& h){
    bool syn=h.flags&TCP_SYN;
    h.window=uint16_t(std::min<uint32_t>(65535,t.rcvWnd>>(syn?0:t.rcvShift)));
    if(h.flags&TCP_ACK){
        t.delayedAckDeadline=0;t.lastAckSent=h.ack;
        t.advertisedEnd=h.ack+(uint32_t(h.window)<<(syn?0:t.rcvShift));
    }
    if(syn){
        h.options=TcpHdr::mssOpt(t.rcvMss);
        if(t.sack&&!t.timestamps)h.options.insert(h.options.end(),{1,1});
        if(t.sack)h.options.insert(h.options.end(),{4,2});
    }
    if(t.timestamps){
        if(!syn||!t.sack)h.options.insert(h.options.end(),{1,1});
        auto pos=h.options.size();
        h.options.resize(pos+10);
        auto p=h.options.data()+pos;p[0]=8;p[1]=10;
        wr32(p+2,tsAt(t,now?now():0));
        wr32(p+6,(h.flags&TCP_ACK)?t.recent:0);
    }
    if(syn){
        if(t.scaled)h.options.insert(h.options.end(),{1,3,3,t.rcvShift});
    }
}
// PAWS compares timestamp values in the same modulo-2^32 space as TCP
// sequence numbers. A valid RST is never subject to timestamp checks.
bool acceptTimestamp(Tcb& t,const TcpHdr& h){
    if(!t.timestamps||t.state==TcpState::SynSent||h.flags&TCP_RST)return true;
    auto pair=h.timestamp();
    if(!pair){++missingTimestamp;return false;}
    Ns stamp=now?now():0;
    bool stale=seqLt(pair->first,t.recent);
    bool expired=stamp>=t.recentAt&&stamp-t.recentAt>Ns(24)*86400*SEC;
    if(stale&&!expired){
        ++pawsDrops;
        if(t.state!=TcpState::SynReceived)sendAck(t);
        return false;
    }
    // With delayed ACKs echo the oldest not-yet-acknowledged segment.
    // In particular a future segment beyond a hole must not advance Recent.
    if(seqLe(h.seq,t.lastAckSent)&&(!(h.flags&TCP_ACK)||seqLe(h.ack,t.sndNxt))){
        t.recent=pair->first;t.recentAt=stamp;
    }
    return true;
}
// RFC 9293 §3.8.6.2: an application reading byte by byte must not induce
// a train of one-byte window updates. Keep the unrounded right edge for
// accepting data even if the last scaled ACK rounded the window down.
void replenish(Tcb& t){
    uint32_t available=t.rcvCapacity-uint32_t(std::min<size_t>(t.rcvCapacity,t.recvBuf.size()));
    auto threshold=std::min<uint32_t>((t.rcvCapacity+1)/2,t.sndMss);
    if(available<=t.rcvWnd||available-t.rcvWnd<threshold)return;
    t.rcvWnd=available;
    uint32_t remaining=seqGt(t.advertisedEnd,t.rcvNxt)?t.advertisedEnd-t.rcvNxt:0;
    uint32_t offered=(available>>t.rcvShift)<<t.rcvShift;
    if(offered<=remaining)return;
    // The usual case piggybacks the change on the next data ACK.
    if(remaining<t.sndMss||(!t.delayedAckDeadline&&offered-remaining>=(t.rcvCapacity+1)/2))sendAck(t);
}
bool smallWindow(Tcb& t,uint32_t usable){
    if(usable>=t.sndMss||usable>=t.sendBuf.size()||usable>=(t.maxWnd+1)/2||!now)return false;
    if(!t.swsDeadline){
        t.swsDeadline=now()+200*MS;
        if(wakeAt)wakeAt(t.swsDeadline);
    }
    return now()<t.swsDeadline;
}
