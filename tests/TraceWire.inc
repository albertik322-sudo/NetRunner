static void selectors(){
    using S=trace::Selector;
    S f;
    EXPECT(f.set("","","","")==S::Valid&&!f.active());
    for(const auto& ip:{"1.2.3.4/33","::/129","::/-1","::/","10.0.0.01","12:34:12:34:12:ffz","aa-bb","12:34:56:78:xy:zz"})
        EXPECT(f.set(ip,"","","")==S::Endpoint&&!f.active());
    EXPECT(f.set("","1.5","","")==S::Port);
    EXPECT(f.set("","65536","","")==S::Port);
    EXPECT(f.set("","","ef1","")==S::Class);
    EXPECT(f.set("","","","4095")==S::Tag);
    EXPECT(f.set("","","","",2)==S::Direction);
    Mac src{{2,0,0x33,4,0,0xaa}},dst{{2,0,0x33,4,0,0xbb}};
    auto a=Ipv4::bytes(10,45,0,1),b=Ipv4::bytes(192,0,2,88);
    ArpPkt ask{1,src,a,{},b};
    std::vector<uint8_t> body(28);ask.write(body.data());
    auto arp=makeFrame(dst,src,ETH_ARP,body);
    EXPECT(f.set("10.45.0.0/19","","","",1)==S::Valid&&f.matches(arp));
    EXPECT(f.set("10.45.0.0/19","","","",2)==S::Valid&&!f.matches(arp));
    EXPECT(f.set("0.0.0.0/0","","","",2)==S::Valid&&f.matches(arp));
    EXPECT(f.set("02-00-33-04-00-BB","","","",2)==S::Valid&&f.matches(arp));
    EXPECT(f.set("02:00:33:04:00:bb","","","",1)==S::Valid&&!f.matches(arp));
    Ipv4Hdr h;h.src=a;h.dst=b;h.proto=17;h.tos=46*4+3;h.totalLen=28;h.write(body.data());
    wr16(body.data()+20,4000);wr16(body.data()+22,4001);wr16(body.data()+24,8);wr16(body.data()+26,0);
    auto udp=makeFrame(dst,src,ETH_IPV4,body);
    EXPECT(f.set("10.45.0.0/30","4000","EF","",1,true)==S::Valid&&f.matches(udp)&&!f.matches(arp));
    auto fragment=udp;wr16(fragment.data()+20,1);EXPECT(!f.matches(fragment));
    auto notCe=udp;notCe.data()[15]&=0xfc;EXPECT(!f.matches(notCe));
    EXPECT(f.set("10.45.0.1","4001","","",1)==S::Valid&&!f.matches(udp));
    EXPECT(f.set("10.45.0.1","4001","","")==S::Valid&&f.matches(udp));
    EXPECT(f.set("192.0.2.0/24","4001","46","105",2)==S::Valid&&!f.matches(udp));
    body.insert(body.begin(),{0,7,0x81,0,0x60,105,0x08,0});
    auto trunk=makeFrame(dst,src,0x88a8,body);EXPECT(f.matches(trunk));
    for(size_t n=0;n<trunk.size();++n){auto shortFrame=trunk;shortFrame.bytes.resize(n);EXPECT(!f.matches(shortFrame));}
    EXPECT(f.set("192.0.2.0/24","4001","46","7",2)==S::Valid&&f.matches(trunk));
    v6::Header ip;ip.src=*v6::Address::parse("2001:db8:500::23");ip.dst=*v6::Address::parse("2001:db8:501::42");
    ip.traffic=34*4+1;ip.next=v6::HopOptions;
    v6::Bytes ext{44,0,1,4,0,0,0,0,17,0,0,1,0,0,0,4,0x0f,0xa0,0x0f,0xa1,0,8,0,0};
    auto frame=makeFrame(dst,src,0x86dd,ip.packet(ext,false));
    EXPECT(f.set("2001:db8:501::/57","4001","Af41","",2)==S::Valid&&f.matches(frame));
    EXPECT(f.set("2001:db8:501::/129","","","")==S::Endpoint&&f.matches(frame)); // bad update preserves filter
    for(size_t n=0;n<frame.size();++n){auto broken=frame;broken.bytes.resize(n);EXPECT(!f.matches(broken));}
    auto more=frame;more.data()[14+40+11]=9;EXPECT(!f.matches(more));
    auto plain=ip.packet(ext,false);
    plain.insert(plain.begin(),{0,5,0,1,0,9,1,3});
    EXPECT(f.matches(makeFrame(dst,src,0x8847,plain)));
    plain[6]=0;EXPECT(!f.matches(makeFrame(dst,src,0x8847,plain)));
    EXPECT(f.set("::/0","","","")==S::Valid&&f.matches(more)&&!f.matches(udp));
    EXPECT(f.set("2001:db8:500::23","4000","34","",S::From)==S::Valid&&f.matches(frame));
    auto all=[&](S::Layer kind){S m;m.layer=kind;return m;};
    EXPECT(all(S::Tagged).matches(trunk)&&!all(S::Tagged).matches(udp));
    EXPECT(all(S::Labels).matches(makeFrame(dst,src,0x8847,plain))&&!all(S::Labels).matches(frame));
    EXPECT(all(S::V6).matches(more)&&!all(S::V6).matches(udp));
    EXPECT(all(S::V4).matches(fragment)&&!all(S::V4).matches(arp));
    EXPECT(all(S::Udp).matches(frame)&&all(S::Udp).matches(trunk)&&!all(S::Udp).matches(more));
    EXPECT(!all(S::Udp).matches(fragment)&&!all(S::Tcp).matches(udp));
    EXPECT(S::identify(arp)&&!S::identify(fragment)&&!S::identify(more));
    S pair;pair.exchange=S::identify(udp);
    EXPECT(pair.active()&&pair.matches(udp)&&pair.matches(trunk)&&!pair.matches(arp)&&!pair.matches(frame));
    Ipv4Hdr back=h;back.src=b;back.dst=a;
    auto reply=udp;auto data=reply.data()+14;back.write(data);wr16(data+20,4001);wr16(data+22,4000);
    EXPECT(pair.matches(reply)&&S::identify(reply)->same(*pair.exchange));
    wr16(data+20,4000);wr16(data+22,4001);EXPECT(!pair.matches(reply)); // ports are bound to their own address
    wr16(data+20,4001);wr16(data+22,4567);EXPECT(!pair.matches(reply));
    wr16(data+22,4000);back.dst=Ipv4::bytes(192,0,2,89);back.write(data);EXPECT(!pair.matches(reply));
    pair.exchange=S::identify(frame);
    EXPECT(pair.exchange&&pair.matches(frame)&&!pair.matches(udp)&&!pair.matches(more));
    auto other=ip;std::swap(other.src,other.dst);other.next=17;
    v6::Bytes reverse{0x0f,0xa1,0x0f,0xa0,0,8,0,0};
    auto wrap=[&](const v6::Bytes& payload){return makeFrame(src,dst,0x86dd,other.packet(payload));};
    EXPECT(pair.matches(wrap(reverse)));
    plain[6]=1;EXPECT(pair.matches(makeFrame(dst,src,0x8847,plain)));
    pair.layer=S::V4;EXPECT(!pair.matches(wrap(reverse)));pair.layer=S::V6;
    EXPECT(pair.matches(wrap(reverse)));pair.side=S::From;pair.port=4000;
    EXPECT(pair.matches(frame)&&!pair.matches(wrap(reverse)));
    pair=S{};other.next=6;v6::Bytes syn(20,0);syn[12]=80;syn[13]=2;
    wr16(syn.data(),4001);wr16(syn.data()+2,4000);
    const auto tcp=wrap(syn);pair.exchange=S::identify(tcp);
    EXPECT(pair.exchange&&pair.matches(tcp)&&!pair.matches(frame)&&all(S::Tcp).matches(tcp));
    syn[12]=0;EXPECT(!S::identify(wrap(syn)));
    syn[12]=96;EXPECT(!S::identify(wrap(syn)));
    for(auto full:{frame,udp,trunk,tcp})for(size_t n=0;n<full.size();++n){
        auto shortFrame=full;shortFrame.bytes.resize(n);
        EXPECT(!S::identify(shortFrame)&&!pair.matches(shortFrame));
    }
    other.next=58;v6::Bytes echo{128,0,0,0,0,17,0,3};
    auto request6=wrap(echo);pair.exchange=S::identify(request6);
    EXPECT(pair.exchange&&pair.exchange->echo()&&pair.matches(request6)&&all(S::Icmp6).matches(request6));
    echo[0]=129;std::swap(other.src,other.dst);
    EXPECT(pair.matches(wrap(echo))&&!all(S::Icmp).matches(wrap(echo)));
    ++echo[7];EXPECT(!pair.matches(wrap(echo)));--echo[7];++echo[5];EXPECT(!pair.matches(wrap(echo)));
    echo[0]=1;EXPECT(!S::identify(wrap(echo))&&all(S::Icmp6).matches(wrap(echo)));
    h.proto=1;h.write(data);data[20]=8;data[21]=0;wr16(data+24,17);wr16(data+26,3);
    auto request4=reply;pair.exchange=S::identify(request4);
    EXPECT(pair.exchange&&pair.exchange->echo()&&pair.matches(request4)&&!pair.matches(request6));
    std::swap(h.src,h.dst);h.write(data);data[20]=0;
    EXPECT(pair.matches(reply)&&all(S::Icmp).matches(reply)&&!all(S::Icmp6).matches(reply));
    data[21]=1;EXPECT(!S::identify(reply));data[21]=0;
    ++data[27];EXPECT(!pair.matches(reply));--data[27];++data[25];EXPECT(!pair.matches(reply));
    // ARP and NDP do not reverse the outer multicast or broadcast addresses.
    pair=S{};pair.exchange=S::identify(arp);
    std::vector<uint8_t> link(28);
    auto answer4=[&](Mac sender,Mac peer,Ipv4 target){
        ArpPkt ack{2,sender,b,peer,target};ack.write(link.data());return makeFrame(peer,sender,ETH_ARP,link);
    };
    EXPECT(pair.matches(answer4(dst,src,a)));
    EXPECT(!pair.matches(answer4(dst,dst,a))&&!pair.matches(answer4(dst,src,b)));
    other.next=58;other.src=ip.src;other.dst=ip.dst.solicited();
    v6::Bytes ns(24);ns[0]=135;ip.dst.write(ns.data()+8);
    pair.exchange=S::identify(wrap(ns));EXPECT(pair.exchange&&pair.exchange->kind==trace::Exchange::Neighbor);
    ns[0]=136;other.src=ip.dst;other.dst=ip.src;EXPECT(pair.matches(wrap(ns)));
    other.dst=ip.dst;EXPECT(!pair.matches(wrap(ns)));other.dst=ip.src;
    ++ns.back();EXPECT(!pair.matches(wrap(ns)));--ns.back();
    other.src={};other.dst=ip.dst.solicited();ns[0]=135;
    pair.exchange=S::identify(wrap(ns));ns[0]=136;other.dst=v6::Address::group(1);other.src=ip.dst;
    EXPECT(pair.matches(wrap(ns)));
    // Two simultaneous DHCP clients have identical UDP endpoints initially.
    // Relay address changes and forwarding in both directions must not break correlation.
    auto udp4=[&](Ipv4 source,Ipv4 target,uint16_t sp,uint16_t dp,const std::vector<uint8_t>& payload){
        Ipv4Hdr head;head.src=source;head.dst=target;head.proto=17;head.totalLen=uint16_t(payload.size()+28);
        std::vector<uint8_t> bytes(head.totalLen);
        head.write(bytes.data());auto u=bytes.data()+20;
        wr16(u,sp);wr16(u+2,dp);wr16(u+4,head.totalLen-20);
        std::copy(payload.begin(),payload.end(),u+8);
        return makeFrame(dst,src,ETH_IPV4,bytes);
    };
    DhcpPkt request;request.chaddr=src;request.xid=0x9FFFFFFFu;request.addOpt(53,{1});
    auto boot=[&](DhcpPkt pkt,Ipv4 source,Ipv4 dest,int sp,int dp){
        std::vector<uint8_t> contents;pkt.write(contents);return udp4(source,dest,sp,dp,contents);
    };
    auto discover=boot(request,{},Ipv4(0xffffffff),68,67);pair.exchange=S::identify(discover);
    EXPECT(pair.exchange&&pair.exchange->kind==trace::Exchange::Lease&&pair.exchange->id==request.xid);
    request.giaddr=a;request.addOpt(82,{1,2,3,4});EXPECT(pair.matches(boot(request,a,b,67,67)));
    request.op=2;request.options[0].second={2};EXPECT(pair.matches(boot(request,b,a,67,67)));
    EXPECT(pair.matches(boot(request,b,Ipv4(0xffffffff),67,68)));
    request.chaddr=dst;EXPECT(!pair.matches(boot(request,{},Ipv4(0xffffffff),68,67)));
    request.chaddr=src;++request.xid;EXPECT(!pair.matches(boot(request,b,a,67,68)));
    v6::Bytes question(12);wr16(question.data(),0xABCD);
    pair.exchange=S::identify(udp4(a,b,43000,53,question));
    question[2]=0x80;EXPECT(pair.matches(udp4(b,a,53,43000,question)));
    ++question[1];EXPECT(!pair.matches(udp4(b,a,53,43000,question)));
    auto udp6=[&](int fromPort,int toPort,v6::Bytes message){
        v6::Header outer=ip;outer.next=17;
        message.insert(message.begin(),8,0);
        auto u=message.data();wr16(u,fromPort);wr16(u+2,toPort);wr16(u+4,uint16_t(message.size()));
        return makeFrame(dst,src,0x86dd,outer.packet(message));
    };
    v6::Dhcp sol;sol.xid=0xaabbcc;sol.type=1;sol.client={0,3,0,1,2,0,0x33,4,0,0xaa};
    pair.exchange=S::identify(udp6(546,547,sol.encode()));
    EXPECT(pair.exchange&&pair.exchange->kind==trace::Exchange::Lease&&pair.exchange->id==sol.xid);
    v6::Relay relay;relay.link=ip.src;relay.peer=ip.dst;relay.inner=sol.encode();
    relay.inner=relay.encode();EXPECT(pair.matches(udp6(547,547,relay.encode())));
    sol.type=2;sol.server={0,3,0,1,2,0,0x33,4,0,0xbb};
    relay.type=13;relay.inner=sol.encode(true);relay.inner=relay.encode();
    EXPECT(pair.matches(udp6(547,547,relay.encode()))&&pair.matches(udp6(547,546,sol.encode(true))));
    ++sol.client.back();EXPECT(!pair.matches(udp6(547,546,sol.encode(true))));
    --sol.client.back();++sol.xid;EXPECT(!pair.matches(udp6(547,546,sol.encode(true))));
    auto packet6=udp6(547,547,relay.encode());
    for(size_t i=0;i<packet6.size();++i){auto broken=packet6;broken.bytes.resize(i);EXPECT(!S::identify(broken));}
    auto again=udp4(a,b,1,2,{});wr16(again.data()+38,200);
    EXPECT(!S::identify(again)&&!all(S::Udp).matches(again));
}
