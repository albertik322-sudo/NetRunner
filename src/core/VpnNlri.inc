// RFC 8277 §2.2, §2.4. One VPN service label per NLRI. The transport
// label is resolved locally, never advertised as part of this stack.
inline bool vpnNlri(Bytes& b,const VpnKey& k,uint32_t label,bool withdraw){
    auto bits=length(k.prefix.second);
    if(!k.rd.valid()||maskBits(bits)!=k.prefix.second||(k.prefix.first&~k.prefix.second))return false;
    if(!withdraw&&(label<16||label>1048575))return false;
    uint32_t field=withdraw?0x800000u:(label<<4)|1;
    b.insert(b.end(),{uint8_t(88+bits),uint8_t(field>>16),uint8_t(field>>8),uint8_t(field)});
    size_t i=b.size();b.resize(i+8);k.rd.write(b.data()+i);
    for(int bit=0;bit<bits;bit+=8)b.push_back(uint8_t(k.prefix.first>>(24-bit)));
    return true;
}
inline Bytes vpnUpdate(const VpnKey& k,const VpnPath* v=nullptr,bool as4=true){
    Bytes b{0,0,0,0,0x80,uint8_t(v?14:15),0,0,1,128};
    if(v){
        if(!unicast(v->path.next))return {};
        // RFC 4364 §4.3.4: a VPN-IPv4 next hop has a zero RD.
        b.push_back(12);b.resize(b.size()+8);u32(b,v->path.next.v);b.push_back(0);
    }
    if(!vpnNlri(b,k,v?v->service:0,!v))return {};
    b[6]=uint8_t(b.size()-7);
    if(v&&!pathAttributes(b,v->path,true,as4,true))return {};
    wr16(b.data()+2,uint16_t(b.size()-4));
    return record(Update,b);
}
inline bool vpnAttribute(int code,int flags,const uint8_t* a,size_t n,Delta& d){
    bool reach=code==14;
    if(n<(reach?5u:3u))return false;
    if(rd16(a)!=1||a[2]!=128)return true; // ignore unimplemented AFI/SAFI
    if((flags&0xe0)!=0x80)d.vpnInvalid=true;
    size_t i=3;
    if(reach){
        if(size_t(5+a[3])>n)return false;
        if(a[3]!=12||rd32(a+4)||rd32(a+8))d.vpnInvalid=true;
        else{
            d.vpnNext=Ipv4(rd32(a+12));
            if(!unicast(d.vpnNext))d.vpnInvalid=true;
        }
        i=5+a[3];
    }
    while(i<n){
        int bits=int(a[i++])-88;
        if(bits<0||bits>32||i+11+(bits+7)/8>n)return false;
        uint32_t field=(uint32_t(a[i])<<16)|rd16(a+i+1);i+=3;
        VpnKey k;k.rd=RouteTag::read(a+i);i+=8;
        uint32_t network=0;
        for(int bit=0;bit<bits;bit+=8)network|=uint32_t(a[i++])<<(24-bit);
        k.prefix={network&maskBits(bits),maskBits(bits)};
        if(!k.rd.valid())d.vpnInvalid=true;
        if(reach){
            if(!(field&1)||(field>>4)<16)d.vpnInvalid=true;
            d.vpnAnnounce.emplace_back(k,field>>4);
        }else d.vpnWithdraw.push_back(k); // ignore the 24 compatibility bits
    }
    return true;
}
