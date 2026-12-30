// Independent clients, recursive DNS and three level-specific authorities.
// All messages travel through the switch; no direct access to other zones.
#include "Transport6.h"
#include "Switch.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)&&++failures<30)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";}while(false)
struct Tree {
    Engine e;Switch bridge;
    Host a,b,cache{Node::Kind::Server},root{Node::Kind::Server},tld{Node::Kind::Server},
        site{Node::Kind::Server},mail{Node::Kind::Server};
    std::vector<std::unique_ptr<Link>> cables;
    std::map<Host*,std::unique_ptr<v6::Stack>> stack;
    DnsServer &iter=cache.dnsServer,&dot=root.dnsServer,&test=tld.dnsServer,
              &org=site.dnsServer,&net=mail.dnsServer;
    std::vector<std::string> steps;
    std::vector<DnsMsg> replies;
    static std::string six(Host& h){return "2001:db8:3::"+std::to_string(h.ip.octet(3));}
    static void cut(DnsServer& server,const std::string& child,Host& host,bool use6=false){
        EXPECT(server.add(child,RT_NS,"ns."+child,180));
        EXPECT(server.add("ns."+child,use6?RT_AAAA:RT_A,use6?six(host):host.ip.str(),90));
    }
    void run(Ns d=100*MS){EXPECT(e.runUntil(e.now()+d,200000));}
    Tree(bool dual=false,bool root6=false,bool org6=false){
        bridge.eng=&e;uint8_t i=9;
        for(auto* h:{&a,&b,&cache,&root,&tld,&site,&mail}){
            ++i;h->eng=&e;h->ip=Ipv4::bytes(192,0,2,i);
            h->nic().mac=Mac{{2,1,1,2,3,i}};
            cables.push_back(connect(&h->nic(),bridge.addPort("Fa"+std::to_string(i))));
            h->wireStacks();
        }
        dot.mode=test.mode=org.mode=net.mode=DnsServer::Authoritative;
        test.origin="test";org.origin="office.test";net.origin="school.test";
        iter.mode=DnsServer::Recursive;iter.roots={root6?six(root):root.ip.str()};
        cut(dot,"test",tld);cut(test,"office.test",site,org6);cut(test,"school.test",mail);
        EXPECT(org.add("portal.office.test",RT_A,site.ip.str(),12));
        EXPECT(org.add("portal.office.test",RT_AAAA,six(site),12));
        EXPECT(org.add("www.office.test",RT_CNAME,"portal.office.test",5));
        EXPECT(org.add("mirror.office.test",RT_CNAME,"www.school.test",30));
        EXPECT(net.add("www.school.test",RT_A,mail.ip.str(),20));
        for(auto* h:{&cache,&root,&tld,&site,&mail}){
            h->dnsServerOn=true;h->dns.listen(true);
        }
        if(dual){
            for(auto* h:{&a,&b,&cache,&root,&tld,&site,&mail}){
                stack[h]=std::make_unique<v6::Stack>(*h,e);
                v6::Config cfg;cfg.mode=v6::Manual;cfg.ip=*v6::Address::parse(six(*h));
                if(h==&a||h==&b)cfg.dns=*v6::Address::parse(six(cache));
                stack[h]->configure(0,cfg);
            }
            run(4*SEC);
            for(auto& [host,s]:stack){
                EXPECT(s->owns(*v6::Address::parse(six(*host))));
                s->sockets().services();
            }
        }
        a.dnsServerAddr=b.dnsServerAddr=a.dns.server=b.dns.server=cache.ip;
        cables[2]->observe=[this](const FrameSight& s){
            auto& data=*s.frame;auto p=data.data()+14;auto n=data.size()-14;
            auto ether=rd16(data.data()+12);
            if(ether==ETH_IPV4){
                auto h=Ipv4Hdr::parse(p,n);if(!h||h->proto!=17||h->src!=cache.ip)return;
                n=h->totalLen-20;p+=20;
            }else if(ether==ETH_IPV6){
                auto h=v6::Header::parse(p,n);if(!h||h->next!=17||h->src.str()!=six(cache))return;
                n=h->length;p+=40;
            }else return;
            if(n<8||!(rd16(p)==53||rd16(p+2)==53))return;
            auto msg=DnsMsg::parse(p+8,n-8);EXPECT(msg);
            if(!msg||msg->questions.empty())return;
            if(!msg->qr){
                EXPECT(!msg->rd&&!msg->ra&&!msg->aa);
                auto q=msg->questions[0];
                steps.push_back((ether==ETH_IPV4?"4 ":"6 ")+dnsType(q.type)+" "+q.name);
            }else{EXPECT(msg->ra&&!msg->aa);replies.push_back(*msg);}
        };
    }
    DnsResolver::Result query(const std::string& name,uint16_t type=RT_A,bool stream=false,
                              bool rd=true,Ns wait=100*MS,bool via6=false){
        DnsResolver::Result result;int complete=0;
        auto& resolver=via6?stack.at(&a)->sockets().dns:a.dns;
        if(via6)resolver.server=stack.at(&a)->sockets().endpoint(*v6::Address::parse(six(cache)));
        auto cb=[&](auto& r){++complete;result=r;};
        resolver.lookup(name,type,cb,stream,false,rd);
        run(wait);EXPECT(complete==1);
        if(!complete)resolver.clearClient();
        return result;
    }
};
static void zones(){
    Tree t;
    DnsMsg q;q.rd=true;q.id=7;q.questions.push_back({"office.test",RT_NS,RC_IN});
    auto r=t.test.answer(q);
    EXPECT(!r.aa&&!r.ra&&r.rd&&r.answers.empty()&&r.authorities.size()==1&&r.additionals.size()==1);
    EXPECT(r.authorities.front().text()=="ns.office.test"&&r.additionals.front().text()==t.site.ip.str());
    EXPECT(!t.org.add("wrong.test",RT_A,"192.0.2.3")&&!t.org.add("office.test",RT_CNAME,"never.test"));
    EXPECT(t.org.add("office.test",RT_NS,"ns.office.test"));
    r=t.org.answer(q);EXPECT(r.aa&&r.answers.size()==1&&r.authorities.empty());
    EXPECT(t.test.add("hidden.office.test",RT_A,"192.0.2.100"));
    q.questions[0]={"hidden.office.test",RT_A,RC_IN};r=t.test.answer(q);
    EXPECT(!r.aa&&r.answers.empty()&&r.authorities.size()==1);
    q.questions[0].name="empty.school.test";
    r=t.org.answer(q);EXPECT(!r.aa&&r.rcode==5);
    q.questions[0].name="mirror.office.test";
    r=t.org.answer(q);EXPECT(r.aa&&!r.rcode&&r.answers.size()==1&&r.authorities.empty());
    q.questions[0].name="missing.office.test";
    r=t.org.answer(q);EXPECT(r.aa&&r.rcode==3&&r.authorities.front().name=="office.test");
    EXPECT(t.dot.add(".",RT_NS,"ns.top"));q.questions[0]={"",RT_NS,RC_IN};
    r=t.dot.answer(q);EXPECT(r.aa&&r.answers.size()==1&&r.answers[0].name.empty());
    t.a.dns.server=t.root.ip;
    auto direct=t.query("portal.office.test",RT_A,false,false);
    EXPECT(direct.status=="REFERRAL"&&direct.records.size()==2&&!direct.address());
    EXPECT(t.a.dns.cache.empty());
}
static void follow(){
    Tree t;
    EXPECT(t.query("portal.office.test",RT_A,false,false).status=="REFUSED");
    EXPECT(t.steps.empty());
    auto answer=t.query("PORTAL.office.test.");
    EXPECT(answer.address()==t.site.ip&&!answer.cached&&!answer.tcp);
    EXPECT(t.steps==std::vector<std::string>({"4 A test","4 A office.test","4 A portal.office.test"}));
    EXPECT(t.replies.size()==2&&t.replies.back().rd&&t.replies.back().answers.size()==1);
    EXPECT(t.dot.queries==1&&t.test.queries==1&&t.org.queries==1);
    t.run(2*SEC);
    answer=t.query("portal.office.test",RT_A,true,false);
    EXPECT(answer.address()==t.site.ip&&answer.tcp&&answer.records.size()==1);
    if(!answer.records.empty())EXPECT(answer.records.front().ttl==10);
    EXPECT(t.steps.size()==3&&t.iter.stats.hits==1);
    answer=t.query("www.office.test");
    EXPECT(answer.records.size()==2&&answer.address()==t.site.ip&&t.steps.size()==4);
    EXPECT(t.query("mirror.office.test").address()==t.mail.ip&&t.steps.size()==7);
    EXPECT(t.steps.back()=="4 A www.school.test");
    EXPECT(t.dot.queries==1&&t.test.queries==2&&t.org.queries==3&&t.net.queries==1);
    EXPECT(t.iter.stats.aliases==2&&t.iter.stats.glue==3);
    t.run(13*SEC);
    EXPECT(t.query("portal.office.test").address()==t.site.ip);
    EXPECT(t.steps.size()==8&&t.org.queries==4);
    t.run(90*SEC);
    EXPECT(t.query("portal.office.test").address()==t.site.ip);
    EXPECT(t.steps.size()==11&&t.dot.queries==2);
    t.iter.flush();t.iter.minimise=false;t.steps.clear();
    EXPECT(t.query("portal.office.test").address()==t.site.ip);
    EXPECT(t.steps==std::vector<std::string>(3,"4 A portal.office.test"));
    EXPECT(!t.cache.dns.pending.size()&&t.iter.report().find("portal.office.test")!=std::string::npos);
}
static void aliasesAndNegatives(){
    Tree t;
    auto first=t.query("missing.office.test");
    EXPECT(first.status=="NXDOMAIN"&&t.steps.size()==3);
    EXPECT(t.query("missing.office.test",RT_TXT).status=="NXDOMAIN"&&t.steps.size()==3);
    EXPECT(t.query("portal.office.test",RT_TXT).status=="NODATA"&&t.steps.size()==4);
    EXPECT(t.query("portal.office.test",RT_A).address()==t.site.ip&&t.steps.size()==5);
    EXPECT(t.org.add("missing.office.test",RT_A,t.site.ip.str()));
    t.run(61*SEC);
    EXPECT(t.query("missing.office.test").address()==t.site.ip&&t.steps.size()==6);
    EXPECT(t.org.add("a.office.test",RT_CNAME,"b.school.test"));
    EXPECT(t.net.add("b.school.test",RT_CNAME,"a.office.test"));
    EXPECT(t.query("a.office.test").status=="SERVFAIL");
    auto size=t.steps.size();
    EXPECT(t.query("a.office.test").status=="SERVFAIL"&&t.steps.size()==size);
    EXPECT(!t.iter.stats.trace.empty()&&!t.cache.dns.pending.size()&&t.steps.size()<12);
    t.run(3*SEC);
    EXPECT(t.query("a.office.test").status=="SERVFAIL"&&t.steps.size()>size);
    t.iter.flush();
    EXPECT(t.org.add("web.sub.office.test",RT_A,"192.0.2.75"));
    EXPECT(t.query("web.sub.office.test").address()==Ipv4::parse("192.0.2.75"));
    EXPECT(t.steps[t.steps.size()-2]=="4 A sub.office.test");
    EXPECT(t.query("deeper.nothing.office.test").status=="NXDOMAIN");
    EXPECT(t.steps.back()=="4 A deeper.nothing.office.test");
}
static void cachedAliasTargets(){
    Tree t;
    t.org.negativeSeconds=9;
    EXPECT(t.org.add("gone.office.test",RT_CNAME,"late.office.test",2));
    auto answer=t.query("gone.office.test");
    EXPECT(answer.status=="NXDOMAIN"&&answer.records.size()==1);
    const auto count=t.steps.size();
    t.run(3*SEC);
    // RD=0 can only use the recursive server's cache. The alias is gone,
    // but its target is still negative across types with the SOA aged by 3 s.
    auto missing=t.query("late.office.test",RT_TXT,false,false);
    EXPECT(missing.status=="NXDOMAIN"&&missing.records.empty()&&t.steps.size()==count);
    EXPECT(!t.replies.empty()&&t.replies.back().authorities.size()==1&&
           t.replies.back().authorities.front().negativeTtl()==6);
    EXPECT(t.org.add("late.office.test",RT_A,t.site.ip.str()));
    EXPECT(t.query("late.office.test").status=="NXDOMAIN"&&t.steps.size()==count);
    t.run(7*SEC);
    EXPECT(t.query("late.office.test").address()==t.site.ip);
    EXPECT(t.query("www.office.test",RT_TXT).status=="NODATA");
    auto empty=t.query("portal.office.test",RT_TXT,false,false);
    EXPECT(empty.status=="NODATA"&&empty.records.empty());
    EXPECT(t.query("portal.office.test").address()==t.site.ip);
}
static void lifetimes(){
    Tree t;
    int resolved=0;
    for(auto* h:{&t.a,&t.b}){
        h->dns.lookup("portal.office.test",RT_A,[&](auto& r){if(r.address()==t.site.ip)++resolved;},false,false);
    }
    t.run();EXPECT(resolved==2&&t.iter.stats.coalesced==1&&t.dot.queries==1);
    t.iter.flush();t.iter.roots.insert(t.iter.roots.begin(),"192.0.2.211");
    EXPECT(t.query("www.office.test",RT_A,false,true,1200*MS).address()==t.site.ip);
    EXPECT(t.iter.stats.steps==7&&t.cache.dns.timeouts==1);
    t.iter.flush();t.iter.roots={t.root.ip.str()};
    auto send=t.root.udp.output;int lost=0;
    t.root.udp.output=[&](auto from,auto to,auto& data){if(lost++)send(from,to,data);};
    EXPECT(t.query("portal.office.test",RT_A,false,true,1800*MS).address()==t.site.ip);
    EXPECT(lost==2&&t.cache.dns.pending.empty());
    t.iter.flush();
    t.root.udp.output={};
    t.a.dns.lookup("office.test",RT_A,[&](auto&){EXPECT(false);},false,false);
    t.run();EXPECT(t.cache.dns.pending.size()==1);
    t.cache.dns.listen(false);t.cache.dnsServerOn=false;
    t.a.dns.clearClient();t.run(10*SEC);
    EXPECT(t.cache.dns.pending.empty());
    EXPECT(!t.iter.iteration);
}
static void fallback(){
    Tree t;
    for(unsigned i=1;i<=200;++i){
        t.org.addA("big.office.test",Ipv4::bytes(10,0,3,i));
        t.dot.addA("ns.test",Ipv4::bytes(10,0,4,i));
    }
    auto r=t.query("big.office.test",RT_A,false,true,250*MS);
    EXPECT(r.status=="NOERROR"&&r.records.size()==200&&r.tcp);
    EXPECT(t.dot.truncated==1&&t.dot.tcpQueries==1&&t.org.truncated==1&&t.org.tcpQueries==1);
    EXPECT(t.iter.truncated==1&&t.iter.tcpQueries==1&&t.iter.stats.hits==1);
    EXPECT(t.cache.dns.tcpFallbacks==2&&t.a.dns.tcpFallbacks==1);
    EXPECT(t.query("big.office.test",RT_A,true).records.size()==200&&t.org.tcpQueries==1);
    t.run(80*SEC);EXPECT(t.cache.tcp.conns.empty()&&t.a.tcp.conns.empty());
}
static void external(){
    Tree t;
    t.test.zone.erase(t.test.zone.begin(),t.test.zone.begin()+2);
    EXPECT(t.test.add("office.test",RT_NS,"other.school.test"));
    EXPECT(t.net.add("other.school.test",RT_A,t.site.ip.str()));
    EXPECT(t.query("portal.office.test").address()==t.site.ip);
    EXPECT(t.steps==std::vector<std::string>({"4 A test","4 A office.test","4 A school.test",
                                            "4 A other.school.test","4 A portal.office.test"}));
    t.iter.flush();t.test.zone.clear();
    EXPECT(t.test.add("office.test",RT_NS,"missing.office.test"));
    EXPECT(t.query("www.office.test").status=="SERVFAIL");
    EXPECT(t.cache.dns.pending.empty());
    t.iter.flush();t.test.zone.clear();
    EXPECT(t.test.add("office.test",RT_NS,"other.school.test"));
    EXPECT(t.test.add("school.test",RT_NS,"other.office.test"));
    auto n=t.steps.size();
    EXPECT(t.query("portal.office.test").status=="SERVFAIL");
    EXPECT(t.steps.size()-n<=48&&!t.cache.dns.pending.size());
}
static void dual(){
    for(bool root6:{false,true})for(bool leaf6:{false,true})for(bool client6:{false,true}){
        Tree tree(true,root6,leaf6);
        auto answer=tree.query("portal.office.test",RT_AAAA,false,true,400*MS,client6);
        EXPECT(answer.status=="NOERROR"&&answer.records.size()==1);
        if(!answer.records.empty())EXPECT(answer.records.front().text()==tree.six(tree.site));
        EXPECT(tree.steps==std::vector<std::string>({root6?"6 A test":"4 A test","4 A office.test",
                                  leaf6?"6 AAAA portal.office.test":"4 AAAA portal.office.test"}));
        EXPECT(tree.query("portal.office.test",RT_AAAA,true,true,400*MS,!client6).tcp&&tree.iter.stats.hits==1);
        EXPECT(tree.query("portal.office.test",RT_A,false,true,400*MS,client6).address()==tree.site.ip);
        EXPECT(tree.steps.size()==4&&tree.iter.stats.steps==4&&!tree.iter.stats.failures);
    }
}
int main(){
    zones();follow();aliasesAndNegatives();cachedAliasTargets();lifetimes();fallback();external();dual();
    std::cout<<checks<<" DNS delegation checks, "<<failures<<" failures\n";return failures?1:0;
}
