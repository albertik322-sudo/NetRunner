#pragma once
#include "SwitchL2.h"
#include "Host.h"
namespace net {
// A logical CPU connection, not a physical access port. Reuse Host's ARP,
// ICMP, IPv4 and transport state without learning its MAC on a front port.
// Frames still traverse the forwarding VLAN and trunk tagging at each hop.
class Management : public Node {
    SwitchL2& fabric;
    Engine& clock;
    std::unique_ptr<Link> cpu;
    Port* internal=nullptr;
public:
    Host host;
    uint16_t vlan=1;
    Management(SwitchL2& sw,Mac address):Node(Kind::Pc),fabric(sw),clock(*sw.eng){
        host.eng=&clock;
        host.nic().mac=address;host.nic().speed=10000000000ULL;
        internal=addPort("CPU",host.nic().speed);
        cpu=net::connect(internal,&host.nic());cpu->lengthM=0;
        cpu->observe=[](const FrameSight&){};
        sw.managementInput=[this](uint16_t vid,const EthHdr& eth,uint16_t proto,const Frame& frame,size_t offset){
            bool mine=eth.dst==host.nic().mac;
            if(vlan!=vid||!host.ip.v||!fabric.powered||(!mine&&!eth.dst.isBroadcast()&&!eth.dst.isMulticast()))return false;
            if(proto!=ETH_ARP&&proto!=ETH_IPV4)return mine;
            if(frame.size()<offset)return mine;
            Frame copy;copy.bytes.resize(EthHdr::LEN+frame.size()-offset);
            EthHdr{eth.dst,eth.src,proto}.write(copy.data());
            std::copy(frame.data()+offset,frame.data()+frame.size(),copy.data()+EthHdr::LEN);
            sendFrame(clock,*internal,std::move(copy));return mine;
        };
    }
    void reset(){
        cpu->flush();
        clock.cancel(&host);clock.cancel(&host.tcp);
        host.nic().up=host.powered=powered=fabric.powered;
        host.resetNeighbors();host.hostname=fabric.hostname;
        host.udp=UdpStack();host.tcp=TcpStack();host.stacksWired=false;host.wireStacks();
    }
    ~Management()override{
        fabric.managementInput={};
        clock.cancel(cpu.get());clock.cancel(&host);clock.cancel(&host.tcp);
    }
    void configure(uint16_t vid,Ipv4 ip,int prefix,Ipv4 gateway){
        if(vlan!=vid||host.ip!=ip||host.prefixLen!=prefix||host.gateway!=gateway){
            cpu->flush();host.resetNeighbors();
        }
        vlan=vid;host.ip=ip;host.prefixLen=prefix;host.mask=Ipv4(maskBits(prefix));host.gateway=gateway;
        host.nic().name="Vlan"+std::to_string(vlan);host.hostname=fabric.hostname;
        host.nic().up=host.powered=powered=fabric.powered;host.wireStacks();
    }
    void onFrame(Port& in,const Frame& data)override{
        if(!powered||!host.ip.v||!fabric.powered||!fabric.vlans.count(vlan))return;
        auto eth=EthHdr::parse(data);
        if(!eth||eth->src!=host.nic().mac)return;
        if(!eth->dst.isMulticast()){
            auto it=fabric.macTable.find(fabric.macKey(vlan,eth->dst));
            if(it!=fabric.macTable.end()&&clock.now()-it->second.learnedAt<fabric.fdbAgeLimit(vlan,clock.now())&&fabric.carrier(*it->second.port)){
                fabric.forwardOut(it->second.port,in,data,vlan,eth->ethertype,EthHdr::LEN);
                return;
            }
        }
        fabric.floodFrame(in,data,vlan,eth->ethertype,EthHdr::LEN);
    }
};
}
