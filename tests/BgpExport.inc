// An announcement from A can point at C on a multi-access network.
// Advertising it from B back to C with next-hop-self would create C -> B -> C.
static void nextHopLoop(Lab& l,Router& a,Router& b,Router& c,bgp::Prefix k){
    const auto src=a.ifaces[0].ip,dst=c.ifaces[0].ip;
    auto& inbound=b.bgpPeers.at(src);auto& outbound=b.bgpPeers.at(dst);
    auto& receiver=c.bgpPeers.at(b.ifaces[0].ip).session;
    auto path=inbound.session.received.at(k);
    auto update=[&](Ipv4 hop){
        path.next=hop;
        auto data=bgp::announce(k,path,false,inbound.session.as4);
        b.bgpMessage(src,inbound,bgp::Update,data.data()+19,data.size()-19);
        EXPECT(l.e.runUntil(l.e.now()+SEC,100000));
        EXPECT(b.bgpTable.count(k)&&b.bgpTable.at(k).next==hop);
    };
    for(bool self:{false,true}){
        outbound.nextHopSelf=self;
        update(dst);
        EXPECT(!outbound.session.sent.count(k)&&!receiver.received.count(k)&&!c.bgpTable.count(k));
        update(src);
        EXPECT(receiver.received.count(k)&&receiver.received.at(k).next==(self?b.ifaces[0].ip:src));
    }
}
