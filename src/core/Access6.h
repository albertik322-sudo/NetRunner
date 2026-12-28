// IPv6 packet filters. An ACL is stateless. The zone firewall maintains
// connection state separately and commits it only after both ACLs permit.
#pragma once
#include "Ip6Packet.h"
#include <map>
#include <optional>
#include <string>
#include <vector>
namespace net::v6 {
struct Flow6 {
    Address src,dst;
    int protocol=-1,sport=-1,dport=-1,flags=0,type=-1,code=-1,dscp=0,label=0;
    static Flow6 read(const Header& h,const uint8_t* body,size_t n);
};
struct Match6 {
    Address network;
    int prefix=0,op=0,port=0,last=0;
    bool matches(Address address,int number)const;
    std::string text()const;
};
struct Rule6 {
    int sequence=0;
    bool permit=false,established=false,log=false;
    int protocol=-1,type=-1,code=-1,dscp=-1,label=-1;
    Match6 src,dst;
    std::string remark;
    uint64_t hits=0;
    Ns logged=0;
    static std::optional<Rule6> parse(const std::string& line);
    static std::string protoName(int next);
    static std::string icmpName(int type);
    std::string text()const;
    bool matches(const Flow6& flow)const;
};
struct Decision6 {
    enum Reason { Rule, Empty, Discovery, Deny };
    bool permit;
    Reason reason;
    int sequence=0;
};
struct Filter6 {
    std::map<int,Rule6> entries;
    uint64_t implicitDeny=0,discovery=0;
    bool insert(Rule6 rule,bool replace=false);
    Decision6 check(const Flow6& flow)const;
    Decision6 count(const Flow6& flow);
    void clear();
};
struct Access6 {
    static constexpr size_t listLimit=128,ruleLimit=512;
    using Port=std::pair<int,bool>; // port, inbound
    std::map<std::string,Filter6> lists;
    std::map<Port,std::string> bindings;
    static bool valid(const std::string& name);
    bool create(const std::string& name);
    bool remove(const std::string& name);
    bool bind(int port,bool inbound,const std::string& name);
    std::string bound(int port,bool inbound)const;
};
}
