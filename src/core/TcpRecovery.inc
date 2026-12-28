// RFC 6675 §§4-5. The scoreboard retains data until the cumulative ACK.
// All edges below use exclusive ends. Walking from the highest sequence
// once gives the SACKed byte count and distinct runs above every hole,
// even when sequence numbers wrap through zero.
struct Score {
    uint32_t pipe=0;
    TcpSeg *lost=nullptr,*gap=nullptr,*last=nullptr;
    bool headLost=false,reported=false;
};
Score scoreboard(Tcb& t)const{
    Score score;
    unsigned bytes=0,runs=0;
    bool adjacent=false;
    for(auto at=t.unacked.rbegin();at!=t.unacked.rend();++at){
        auto& seg=*at;
        if(seg.acked){
            bytes+=seg.len;if(!adjacent)++runs;
            adjacent=true;score.reported=true;continue;
        }
        adjacent=false;
        bool lost=bytes>2u*t.sndMss||runs>=3;
        score.headLost=lost;
        if(!lost)score.pipe+=seg.len;
        if(!t.inRecovery||seg.data.empty())continue;
        if(seqLt(seg.seq,t.highRxt)){
            score.pipe+=seg.len;continue;
        }
        if(!score.last)score.last=&seg;
        if(lost)score.lost=&seg;
        if(bytes)score.gap=&seg;
    }
    return score;
}
// After a retransmission timeout, previous SACK information might have
// been discarded by the receiver. Restart with one MSS and clock each
// subsequent repair from ACKs, skipping all newly reported SACK ranges.
// An old outstanding byte that has not yet been resent is not in flight.
Score timeoutFlight(Tcb& t)const{
    Score score;
    for(auto& seg:t.unacked)if(!seg.acked){
        if(seqLt(seg.seq,t.recover)&&seqGe(seg.seq,t.highRxt)){
            if(!score.lost)score.lost=&seg;
        }else score.pipe+=seg.len;
    }
    return score;
}
void retransmit(Tcb& t,TcpSeg& s){
    auto stamp=now?now():0;
    s.uniqueTime=tsAt(t,s.sentAt)!=tsAt(t,stamp);
    ++s.retries;s.sentAt=stamp;
    buildAndSend(t,s.flags,s.data.data(),s.data.size(),s.seq);
    ++retransmitted;
}
void enterLossRecovery(Tcb& t,bool useSack){
    if(t.inRecovery||t.timedOut||t.unacked.empty())return;
    ++fastRetransmits;t.inRecovery=true;t.sackRecovery=useSack;
    auto flight=t.sndNxt-t.sndUna;
    if(!t.reducedUntil){
        ++t.cuts;
        flight-=std::min(t.limited,flight);
        auto reduced=t.usesCubic?t.cubic.decrease(t.cwnd,flight,t.sndMss):flight/2;
        t.ssthresh=std::max<uint32_t>(reduced,2*t.sndMss);
    }
    if(t.ecnOk){t.reducedUntil=t.sndNxt;t.cwr=true;}
    t.recover=t.sndNxt;t.limited=0;
    t.cwnd=t.ssthresh+(useSack?0:3*t.sndMss);
    auto& head=t.unacked.front();
    head.acked=false;
    t.highRxt=t.rescue=head.seq+head.len;
    retransmit(t,head);
}
// SetPipe / NextSeg, RFC 6675. Retransmit proven holes first, then
// prefer unsent data. If nothing new fits, fill in a less certain gap.
// At most one rescue of a trailing segment per loss episode.
bool repair(Tcb& t,const Score& s,uint32_t room,bool fresh){
    auto seg=s.lost;
    bool rescue=false;
    if(!seg&&!t.timedOut&&!fresh){
        seg=s.gap;
        if(!seg&&seqGt(t.sndUna,t.rescue)&&s.last){
            seg=s.last;rescue=true;
        }
    }
    if(!seg||room<seg->len||seqGe(seg->seq,t.sndUna+t.sndWnd))return false;
    if(rescue)t.rescue=t.recover;
    else t.highRxt=seg->seq+seg->len;
    retransmit(t,*seg);
    return true;
}
