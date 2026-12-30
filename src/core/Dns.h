// DNS, RFC 1034/1035, 2308, 6891, 7766. All sockets are simulated.
#pragma once
#include "Types.h"
#include <functional>
#include <memory>
#include <map>
#include <string>
#include <vector>

namespace net {

class Engine;
class UdpStack;
class TcpStack;
constexpr uint16_t DNS_PORT=53;
constexpr uint16_t RT_A=1,RT_NS=2,RT_CNAME=5,RT_SOA=6,RT_PTR=12,RT_MX=15,RT_TXT=16,
                   RT_AAAA=28,RT_SRV=33,RT_OPT=41,RT_ANY=255;
constexpr uint16_t RC_IN=1;
using DnsBytes=std::vector<uint8_t>;
std::string dnsCanonical(std::string text);
bool dnsValid(const std::string& name);
std::string dnsType(uint16_t type);
uint16_t dnsType(const std::string& name);
bool dnsWriteName(DnsBytes& out,const std::string& name);
std::optional<std::string> dnsReadName(const uint8_t* packet,size_t len,size_t& pos);

struct DnsMsg {
    uint16_t id=0;
    bool qr=false;
    uint8_t opcode=0;
    bool aa=false,tc=false,rd=false,ra=false;
    uint8_t rcode=0;
    struct Question {
        std::string name;
        uint16_t type=RT_A,qclass=RC_IN;
    };
    struct Record {
        std::string name;
        uint16_t type=RT_A,rclass=RC_IN;
        uint32_t ttl=3600;
        // Name-bearing fields are expanded on input, so copying a record to
        // another message never copies a pointer into the original packet.
        DnsBytes rdata;
        std::string text()const;
        std::optional<uint32_t> negativeTtl()const;
    };
    std::vector<Question> questions;
    std::vector<Record> answers,authorities,additionals;
    uint16_t udpSize()const;
    void write(DnsBytes& out)const;
    static std::optional<DnsMsg> parse(const uint8_t* p,size_t len);
};

// Flat is the original self-contained directory. Authoritative zones and
// recursive searches use only the simulated sockets of the current topology.
struct DnsIterator;
struct DnsServer {
    struct Rr {
        std::string name;
        uint16_t type;
        uint32_t ttl=3600;
        DnsBytes rdata;
    };
    enum Mode {Flat,Authoritative,Recursive} mode=Flat;
    std::string origin;
    std::vector<std::string> roots;
    bool minimise=true;
    std::vector<Rr> zone;
    std::shared_ptr<DnsIterator> iteration;
    struct Stats {
        uint64_t lookups=0,steps=0,hits=0,failures=0,coalesced=0,referrals=0,aliases=0,glue=0;
        std::vector<std::string> trace;
    } stats;
    void flush();
    void clearRecords();
    std::string report()const;
    bool inZone(const std::string& name)const;
    bool sendsReferral(const std::string& name,DnsMsg& r)const;
    uint32_t negativeSeconds=60;
    uint64_t queries=0,tcpQueries=0,truncated=0;
    void addA(const std::string& name,Ipv4 ip,uint32_t ttl=3600);
    void addCname(const std::string& name,const std::string& target,uint32_t ttl=3600);
    void addPtr(const std::string& name,const std::string& target,uint32_t ttl=3600);
    bool add(const std::string& name,uint16_t type,const std::string& value,uint32_t ttl=3600,uint16_t preference=10);
    DnsMsg answer(const DnsMsg& q)const;
    DnsBytes reply(const DnsMsg& q,bool tcp);
    DnsBytes payload(const DnsMsg& q,DnsMsg r,bool tcp);
};

struct DnsResolver {
    struct Result {
        std::string status;
        std::vector<DnsMsg::Record> records;
        bool tcp=false,cached=false;
        std::optional<Ipv4> address()const;
        std::string message()const;
    };
    using Callback=std::function<void(const Result&)>;
    using Raw=std::function<void(const DnsMsg*)>;
    using BytesOut=std::function<void(const DnsBytes&)>;
    struct CacheEntry {Result answer;Ipv4 server;Ns expiresAt;};
    struct Pending {
        uint16_t id=0,port=0;
        uint32_t stream=0;
        Ipv4 local,peer;
        std::string name;
        uint16_t type=RT_A;
        int tries=0;
        Ns due=0;
        bool direct=false,rd=true;
        Raw raw;
        std::vector<Callback> callbacks;
    };
    Ipv4 server;
    std::map<std::string,CacheEntry> cache;
    std::map<uint16_t,Pending> pending;
    uint16_t udpPayload=1232;
    uint64_t cacheHits=0,udpQueries=0,tcpQueries=0,tcpFallbacks=0,ignored=0,timeouts=0;
    void attach(Engine&,const void* host,UdpStack&,TcpStack&,DnsServer&,std::function<Ipv4(Ipv4)> route);
    void listen(bool on);
    void clearClient();
    void pairWithV4(DnsResolver& v4,std::function<Ipv4(const std::string&)> endpoint);
    void iterate(const std::string& target,const std::string& name,uint16_t type,Raw cb);
    void resolve(const std::string& name,std::function<void(std::optional<Ipv4>)> cb);
    void lookup(const std::string& name,uint16_t type,Callback cb,bool tcpOnly=false,bool useCache=true,bool recurse=true);
    void tick();
    void pump();
    std::string display()const;
private:
    struct Channel {
        bool incoming=false;
        Ipv4 peer,local;
        DnsBytes received,queued;
        Ns idle=0;
    };
    Engine* clock=nullptr;
    const void* owner=nullptr;
    UdpStack* udp=nullptr;
    TcpStack* tcp=nullptr;
    DnsServer* authority=nullptr;
    std::function<Ipv4(Ipv4)> source;
    bool listening=false,pumping=false;
    uint32_t cursor=1;
    Ns wake=0;
    std::map<uint32_t,Channel> channels;
    std::shared_ptr<DnsResolver*> life;
    std::weak_ptr<DnsResolver*> partner;
    std::function<Ipv4(const std::string&)> endpoint6;
    void serve(const DnsMsg& q,bool stream,BytesOut reply);
    void submit(Pending p);
    void closeOutgoing(uint16_t id,const DnsMsg* answer);
    void arm(Ns deadline);
    void sendUdp(uint16_t id);
    void sendTcp(uint16_t id);
    void receive(const DnsMsg& msg,uint16_t port,uint32_t connection,Ipv4 remote,Ipv4 local);
    void saveResult(const Pending& p,const std::string& qname,const Result& reply,uint32_t ttl);
    void complete(uint16_t id,Result reply,uint32_t ttl=0);
    DnsBytes query(const Pending& p)const;
};
} // namespace net
