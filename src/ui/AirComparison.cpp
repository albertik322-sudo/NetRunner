// Compare two real associated uplinks with an identical, repeatable offered
// load. Copy their PHY profiles and geometry, never any credentials, pending
// callbacks, observer, traffic, lease, or clock from the live network.
#include "Bridge.h"
#include "RadioLink.h"

namespace {
constexpr unsigned series=64;
struct Station final:Node {
    Station():Node(Kind::Pc){}
    void onFrame(Port&,const Frame&)override{}
};

Map measureUplinks(const Link* const(&original)[2],int bytes,int threshold){
    Station sink,clients[2];
    std::unique_ptr<Link> links[2];
    auto medium=std::make_shared<Link::Medium>();
    medium->atAP=original[0]->air->atAP;
    medium->hidden=original[0]->air->hidden;
    Engine clock;
    for(int k=0;k<2;k++){
        auto& src=*original[k];
        auto receiver=sink.addPort("rx",src.end[0]->speed);
        auto sender=clients[k].addPort("tx",src.end[1]->speed);
        receiver->mac=src.end[0]->mac;sender->mac=src.end[1]->mac;
        receiver->radio=sender->radio=true;
        links[k]=net::connect(receiver,sender);
        auto& link=*links[k];link.air=medium;
        link.lengthM=src.lengthM;link.stationId=src.stationId;
        link.profile=src.profile;link.wifi=src.wifi;
        link.wifiBasicMargin=src.wifiBasicMargin;link.wifiBasicUpMargin=src.wifiBasicUpMargin;
        if(threshold>=0)link.wifi.rtsThreshold[1]=unsigned(threshold);
        link.observe=[](const FrameSight&){};
        // IEEE 802 local experimental EtherType. Only two simulated radios
        // and their AP, without any higher layer protocol consuming capacity.
        const auto frame=makeFrame(receiver->mac,sender->mac,0x88b5,std::vector<uint8_t>(bytes));
        for(unsigned j=0;j<series;++j)clients[k].sendFrame(clock,*sender,frame);
    }
    clock.runIdle(100'000);
    if(clock.pending()||medium->pending())return {};
    const auto one=int(sink.ports[0]->rxFrames),two=int(sink.ports[1]->rxFrames);
    auto duration=std::max(clock.now(),medium->busy);
    return {{"received",one+two},{"left",one},{"right",two},{"sent",int(2*series)},
            {"ms",double(duration)/MS},{"mbps",duration?double(one+two)*bytes*8000/duration:0.},
            {"retries",int(medium->retries)},{"hidden",int(medium->hiddenHits)},
            {"captures",int(medium->captures)},{"rts",int(medium->rtsSent)},{"cts",int(medium->ctsSent)}};
}
}

Map Bridge::compareUplinks(int ap,int left,int right,int bytes)const{
    const auto node=net_->get(ap);
    if(!node||node->type!="ap"||!node->radio.measured||!node->radio.medium||left==right||bytes<46||bytes>1500)return {};
    const Link* selected[2]={};
    for(auto line:node->radio.members){
        auto it=net_->cables.find(line);
        if(it==net_->cables.end())continue;
        const auto& c=it->second;
        if(c.a!=ap||!c.link||c.link->air!=node->radio.medium||!c.link->authorized||
           !c.link->end[1]||!c.link->end[1]->owner->carrier(*c.link->end[1]))continue;
        if(c.b==left)selected[0]=c.link.get();
        if(c.b==right)selected[1]=c.link.get();
    }
    if(!selected[0]||!selected[1])return {};
    auto current=measureUplinks(selected,bytes,-1);
    auto off=measureUplinks(selected,bytes,2347);
    auto on=measureUplinks(selected,bytes,0);
    if(current.empty()||off.empty()||on.empty())return {};
    const auto& air=*node->radio.medium;
    auto a=selected[0]->stationId,b=selected[1]->stationId;
    return {{"current",current},{"off",off},{"on",on},
            {"leftHears",air.senses(a,b)},{"rightHears",air.senses(b,a)}};
}

// Two independent pairs and the same offered traffic on both passes. Only
// this AP's channel changes. All configured background emitters are retained.
// No credentials, captures, assignments, pending events, or user clocks move.
Map Bridge::compareCells(int ap,int local,int neighbor,int channel,bool down)const{
    const auto from=net_->get(local),other=net_->get(neighbor);
    if(!from||!other||!from->radioClient()||!other->radioClient()||!ap||
       from->radio.ap!=ap||!other->radio.ap||other->radio.ap==ap)return {};
    Device* clients[2]={from,other};
    auto sites=net_->radios();
    auto barriers=net_->barriers();
    size_t index[2]{};
    for(int k=0;k<2;k++){
        auto it=std::find_if(sites.begin(),sites.end(),[&](const auto& s){return s.id==clients[k]->radio.ap;});
        const auto& port=clients[k]->host()->nic();
        if(it==sites.end()||!it->measured||!port.link||!port.link->air||!port.owner->carrier(port))return {};
        index[k]=size_t(it-sites.begin());
    }
    auto& here=sites[index[0]];
    const auto& there=sites[index[1]];
    auto choice=here.band;choice.channel=channel;
    if(!choice.valid()||here.band.ghz!=there.band.ghz)return {};
    auto test=[&]()->Map{
        rf::Coordination plan(sites,barriers);
        Station access[2],client[2];
        std::unique_ptr<Link> links[2];
        auto spectrum=std::make_shared<phy::AirSpectrum>(barriers);
        Engine clock;
        for(int k=0;k<2;++k){
            auto& device=*clients[k];auto& radio=device.radio;
            const auto& site=sites[index[k]];
            auto paths=rf::pathsAt({device.node->x,device.node->y,rf::elevation(radio.storey)},sites,barriers,site.id);
            auto value=rf::sample(index[k],sites,paths,barriers,&plan,false,radio.power,radio.clientMode());
            if(!value.reachable)return {{"offline",device.id}};
            auto live=device.host()->nic().link;
            auto p=access[k].addPort("ap"),s=client[k].addPort("sta");
            p->mac=live->end[0]->mac;s->mac=live->end[1]->mac;
            p->radio=s->radio=true;
            links[k]=net::connect(p,s);
            auto& line=*links[k];line.stationId=1;
            line.air=std::make_shared<Link::Medium>();line.profile=live->profile;
            line.observe=[](const FrameSight&){};
            spectrum->attach(line.air,site);
            tuneWirelessLink(line,site,net_->devices.at(site.id).radio,device,value,*spectrum);
        }
        spectrum->connect();
        const int sender=down?0:1;
        auto& first=*links[0];auto& second=*links[1];
        const bool one=spectrum->path(here.id,sender,there.id,sender).detectable;
        const bool two=spectrum->path(there.id,sender,here.id,sender).detectable;
        constexpr int bytes=1500;
        for(auto& line:links){
            auto& src=*line->end[sender];
            const auto body=makeFrame(line->end[1-sender]->mac,src.mac,0x88b5,std::vector<uint8_t>(bytes));
            for(unsigned n=0;n<series;n++)src.owner->sendFrame(clock,src,body);
        }
        clock.runIdle(100'000);
        if(clock.pending()||first.air->pending()||second.air->pending())return {};
        auto& a=*first.air;auto& b=*second.air;
        int left=int(first.end[1-sender]->rxFrames),right=int(second.end[1-sender]->rxFrames);
        auto ns=std::max({clock.now(),a.busy,b.busy});
        return {{"channel",here.band.channel},{"left",left},{"right",right},{"total",left+right},
            {"ms",double(ns)/MS},{"mbps",ns?double(left+right)*bytes*8000/ns:0.},
            {"overlaps",int(a.foreignOverlaps+b.foreignOverlaps)},{"losses",int(a.foreignLosses+b.foreignLosses)},
            {"deferred",int(a.deferred+b.deferred)},{"acks",int(a.ackLoss+b.ackLoss)},
            {"tries",int(a.retries+b.retries)},{"hear",int(one)+int(two)}};
    };
    auto live=test();
    here.band=choice;
    auto trial=test();
    if(live.isEmpty()||trial.isEmpty())return {};
    return {{"current",live},{"trial",trial},{"other",there.band.channel},{"frames",int(2*series)}};
}
