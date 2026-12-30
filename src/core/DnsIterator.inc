// RFC 1034 §§4.3.2 and 5.3.3, RFC 2308, RFC 9156, RFC 9471 and
// RFC 9520. The iterative server knows no topology. It learns a delegation
// only after receiving an actual DNS message on one of its own sockets.
// A radix tree would be excessive for the lab's bounded 512-entry cache.
struct DnsIterator : std::enable_shared_from_this<DnsIterator> {
    using R=DnsMsg::Record;
    using Done=std::function<void(DnsMsg)>;
    using Socket=std::weak_ptr<DnsResolver*>;
    struct Delegation {
        std::string cut;
        std::vector<std::string> peers,external;
        Ns expires=0;
    };
    struct Cached {DnsMsg message;Ns saved=0,expires=0;};
    struct Search {
        std::weak_ptr<DnsIterator> server;
        Socket socket;
        Ns until=0;
        unsigned remaining=48,dependencies=32;
        std::map<std::string,unsigned> probes;
        std::vector<std::string> trace;
        void note(const std::string& line){
            if(trace.size()>=32)trace.erase(trace.begin());
            trace.push_back(line);
        }
    };
    Engine& timer;
    DnsServer& service;
    std::map<std::string,Cached> responses;
    std::map<std::string,Delegation> cuts;
    std::map<std::string,std::vector<Done>> waiting;

    DnsIterator(Engine& timer,DnsServer& service):timer(timer),service(service){}
    static DnsMsg error(uint8_t rc=2){DnsMsg r;r.rcode=rc;return r;}
    static void unique(std::vector<std::string>& values,const std::string& entry){
        if(!entry.empty()&&values.size()<32&&std::find(values.begin(),values.end(),entry)==values.end())
            values.push_back(entry);
    }
    template<class Map> static void trim(Map& entries,size_t limit){
        if(entries.size()<limit)return;
        auto stale=std::min_element(entries.begin(),entries.end(),
            [](auto& a,auto& b){return a.second.expires<b.second.expires;});
        entries.erase(stale);
    }
    static void age(DnsMsg& msg,Ns delta){
        for(auto* records:{&msg.answers,&msg.authorities})for(auto& r:*records)
            r.ttl-=uint32_t(std::min<Ns>(delta/SEC,r.ttl));
    }
    std::optional<DnsMsg> read(const std::string& name,uint16_t type){
        for(auto kind:{type,uint16_t(0)}){
            auto pos=responses.find(cacheKey(name,kind));if(pos==responses.end())continue;
            if(pos->second.expires<=timer.now()){responses.erase(pos);continue;}
            auto msg=pos->second.message;age(msg,timer.now()-pos->second.saved);
            ++service.stats.hits;return msg;
        }
        return {};
    }
    void save(const std::string& name,uint16_t type,DnsMsg msg){
        uint32_t ttl=0x7fffffffu;
        if(msg.rcode==2)ttl=2; // cache a failed resolution, not a single server timeout
        else{
            if(msg.rcode&&msg.rcode!=3)return;
            if(msg.answers.empty()&&msg.authorities.empty())return;
            for(auto& rr:msg.answers)ttl=std::min(ttl,rr.ttl);
            for(auto& rr:msg.authorities)if(auto n=rr.negativeTtl()){
                rr.ttl=*n;ttl=std::min(ttl,*n);
            }
        }
        if(!ttl)return;
        if(msg.rcode==3&&msg.answers.empty()){
            type=0;
            for(auto i=responses.lower_bound(name+"|");i!=responses.end()&&i->first.rfind(name+"|",0)==0;)
                i=responses.erase(i);
        }else responses.erase(cacheKey(name,0));
        auto key=cacheKey(name,type);if(!responses.count(key))trim(responses,512);
        responses[key]={std::move(msg),timer.now(),timer.now()+Ns(ttl)*SEC};
    }
    Delegation nearest(const std::string& name){
        auto at=name;
        while(!at.empty()){
            auto found=cuts.find(at);
            if(found!=cuts.end()){
                if(found->second.expires>timer.now())return found->second;
                cuts.erase(found);
            }
            auto dot=at.find('.');if(dot==std::string::npos)break;
            at.erase(0,dot+1);
        }
        return {"",service.roots,{},0};
    }
    void remember(const Delegation& d){
        if(d.cut.empty()||d.peers.empty()||d.expires<=timer.now())return;
        if(!cuts.count(d.cut))trim(cuts,256);
        cuts[d.cut]=d;
    }
    // A referral must move toward the requested name. Never treat a glue
    // address as an answer. Missing out-of-domain addresses need a separate
    // iterative lookup, not a lookup via the client's configured resolver.
    std::optional<Delegation> referral(const DnsMsg& msg,const std::string& question,const std::string& prior){
        if(msg.aa||msg.rcode||!msg.answers.empty())return {};
        Delegation d;std::set<std::string> servers;
        uint32_t ttl=0x7fffffff;
        for(auto& rr:msg.authorities)if(rr.rclass==RC_IN&&rr.type==RT_NS){
            auto next=dnsCanonical(rr.name),host=dnsCanonical(rr.text());
            if(!dnsValid(next)||!dnsValid(host)||next==prior||!domainOf(next,prior)||
               !domainOf(question,next)||(!d.cut.empty()&&d.cut!=next))return {};
            d.cut=next;servers.insert(host);ttl=std::min(ttl,rr.ttl);
        }
        if(d.cut.empty())return {};
        for(auto& host:servers){
            bool available=false;
            for(auto& rr:msg.additionals)if(rr.rclass==RC_IN&&(rr.type==RT_A||rr.type==RT_AAAA)&&
                 dnsCanonical(rr.name)==host&&domainOf(host,prior)){
                // An in-domain glue address may break a circular dependency.
                // Keep sibling glue scoped to this referral only.
                available=true;unique(d.peers,rr.text());++service.stats.glue;
                ttl=std::min(ttl,rr.ttl);
            }
            if(!available&&!domainOf(host,d.cut))unique(d.external,host);
        }
        if(d.peers.empty()&&d.external.empty())return {};
        d.expires=timer.now()+Ns(ttl)*SEC;
        ++service.stats.referrals;
        return d;
    }
    struct Walk : std::enable_shared_from_this<Walk> {
        std::shared_ptr<Search> work;
        std::set<std::string> chain;
        std::string name,asked,known;
        uint16_t type=RT_A,probe=RT_A;
        Done done;
        Delegation route;
        size_t peer=0,outside=0;
        unsigned shortQueries=0;
        std::vector<std::string> retry;
        bool second=false;
        void end(DnsMsg r){
            if(!done)return;
            auto fn=std::move(done);
            if(auto server=work->server.lock()){
                server->save(name,type,r);fn(std::move(r));
            }
        }
        void start(std::shared_ptr<Search> s,std::set<std::string> visited,
                   std::string target,uint16_t kind,Done result){
            work=std::move(s);done=std::move(result);name=std::move(target);type=kind;
            chain=std::move(visited);
            if(!work->dependencies){end(error());return;}
            --work->dependencies;
            if(chain.size()>=17||!chain.insert(cacheKey(name,type)).second){
                work->note("Цикл поиска "+name);end(error());return;
            }
            auto server=work->server.lock();if(!server)return;
            if(auto hit=server->read(name,type)){
                work->note("Кэш  "+name);
                auto fn=std::move(done);fn(std::move(*hit));return;
            }
            route=server->nearest(name);known=route.cut;
            prepare();
        }
        void prepare(){
            auto server=work->server.lock();if(!server)return;
            asked=name;probe=type;
            // Each intermediate query reveals only the next label and uses
            // an unrelated type. Stop minimising on very long names.
            if(server->service.minimise&&name!=known&&shortQueries<10){
                auto end=name.size()-(known.empty()?0:known.size()+1);
                auto dot=end?name.rfind('.',end-1):std::string::npos;
                if(dot!=std::string::npos){
                    asked=name.substr(dot+1);probe=RT_A;++shortQueries;
                }
            }
            peer=outside=0;retry.clear();second=false;next();
        }
        void next(){
            auto server=work->server.lock();if(!server)return;
            if(!work->remaining||server->timer.now()>=work->until){end(error());return;}
            auto transport=work->socket.lock();
            if(!transport){end(error());return;}
            auto& available=second?retry:route.peers;
            if(peer<available.size()){
                auto ip=available[peer++];
                if(++work->probes[cacheKey(asked,probe)+"|"+ip]>3){next();return;}
                --work->remaining;++server->service.stats.steps;
                work->note(ip+"   "+dnsType(probe)+"  "+(asked.empty()?".":asked));
                (*transport)->iterate(ip,asked,probe,[self=shared_from_this(),ip](const DnsMsg* answer){
                    if(!answer&&!self->second)unique(self->retry,ip);
                    if(answer)self->receive(*answer);
                    else self->next();
                });
                return;
            }
            if(!second&&outside<route.external.size()*2){
                auto target=route.external[outside/2];auto kind=(outside++%2)?RT_AAAA:RT_A;
                // Do not wait on our own in-flight query if an external NS
                // dependency turns out to be cyclic.
                std::make_shared<Walk>()->start(work,chain,target,kind,[self=shared_from_this(),kind](DnsMsg msg){
                    auto server=self->work->server.lock();if(!server)return;
                    if(!msg.rcode)for(auto& r:msg.answers)if(r.type==kind){
                        unique(self->route.peers,r.text());
                        self->route.expires=std::min(self->route.expires,server->timer.now()+Ns(r.ttl)*SEC);
                    }
                    server->remember(self->route);self->next();
                });
                return;
            }
            if(!second&&!retry.empty()){second=true;peer=0;next();return;}
            end(error());
        }
        void receive(const DnsMsg& msg){
            auto server=work->server.lock();if(!server)return;
            if(msg.rcode&&msg.rcode!=3){next();return;}
            if(auto delegation=server->referral(msg,asked,route.cut)){
                work->note("NS  "+delegation->cut);
                route=std::move(*delegation);known=route.cut;server->remember(route);prepare();return;
            }
            if(!msg.aa){next();return;}
            if(asked!=name){
                if(msg.rcode==3)known=name; // relaxed mode, check the full name
                else known=asked;          // no cut at this label
                prepare();return;
            }
            DnsMsg output;
            std::string current=name;
            std::set<std::string> seen;
            for(;;){
                if(seen.size()+chain.size()>17||!seen.insert(current).second){
                    end(error());return;
                }
                std::string alias;
                bool found=false;
                for(auto& rr:msg.answers){
                    if(rr.rclass!=RC_IN||dnsCanonical(rr.name)!=current)continue;
                    if(rr.type==RT_CNAME&&type!=RT_CNAME&&type!=RT_ANY){
                        auto to=dnsCanonical(rr.text());
                        if(!dnsValid(to)||!alias.empty()){next();return;}
                        alias=to;
                    }else if(rr.type==type||type==RT_ANY)found=true;
                    else continue;
                    output.answers.push_back(rr);
                }
                if(found){
                    if(!alias.empty()||msg.rcode){next();return;}
                    end(std::move(output));return;
                }
                if(alias.empty())break;
                ++server->service.stats.aliases;work->note("CNAME  "+alias);
                current=alias;
                // Never use unsolicited answer data outside the zone.
                if(!domainOf(current,route.cut))break;
                bool moved=false;
                for(auto& rr:msg.authorities)if(rr.type==RT_NS&&domainOf(current,dnsCanonical(rr.name)))moved=true;
                if(moved)break;
            }
            if(domainOf(current,route.cut))for(auto& rr:msg.authorities){
                auto origin=dnsCanonical(rr.name);
                if(!rr.negativeTtl()||!domainOf(current,origin)||!domainOf(origin,route.cut))continue;
                // In-zone CNAME chains may resolve and end negatively in
                // one reply. A separate walk already saves cross-zone targets.
                if(current!=name&&cacheableAliases(output.answers)){
                    DnsMsg negative;negative.rcode=msg.rcode;
                    negative.authorities.push_back(rr);
                    server->save(current,type,std::move(negative));
                }
                output.rcode=msg.rcode;output.authorities.push_back(rr);end(std::move(output));return;
            }
            if(!output.answers.empty()){
                auto ancestry=chain;
                for(auto& n:seen)if(n!=current)ancestry.insert(cacheKey(n,type));
                auto then=server->timer.now();
                std::make_shared<Walk>()->start(work,std::move(ancestry),current,type,
                    [self=shared_from_this(),then,prefix=std::move(output)](DnsMsg result)mutable{
                        auto server=self->work->server.lock();if(!server)return;
                        if(result.rcode!=2){
                            age(prefix,server->timer.now()-then);
                            result.answers.insert(result.answers.begin(),prefix.answers.begin(),prefix.answers.end());
                        }
                        self->end(std::move(result));
                    });
                return;
            }
            next(); // no answer, no advancing referral and no authoritative SOA
        }
    };
    void ask(Socket socket,const DnsMsg::Question& query,bool rd,Done done){
        const auto name=dnsCanonical(query.name);
        if((!name.empty()&&!dnsValid(name))||query.type==RT_OPT||!query.type){done(error(1));return;}
        const auto key=cacheKey(name,query.type);
        ++service.stats.lookups;
        if(auto hit=read(name,query.type)){
            service.stats.trace={"Кэш  "+dnsType(query.type)+"  "+name};
            done(std::move(*hit));return;
        }
        if(!rd){done(error(5));return;}
        auto entry=waiting.find(key);
        if(entry!=waiting.end()){
            if(entry->second.size()>=128){done(error());return;}
            ++service.stats.coalesced;entry->second.push_back(std::move(done));return;
        }
        if(waiting.size()>=128){done(error());return;}
        waiting[key].push_back(std::move(done));
        auto work=std::make_shared<Search>();
        work->server=shared_from_this();work->socket=socket;work->until=timer.now()+4*SEC;
        work->note("Запрос  "+dnsType(query.type)+"  "+name);
        std::make_shared<Walk>()->start(work,{},name,query.type,[work,key](DnsMsg reply){
            auto server=work->server.lock();if(!server)return;
            auto pos=server->waiting.find(key);if(pos==server->waiting.end())return;
            auto group=std::move(pos->second);server->waiting.erase(pos);
            auto& stats=server->service.stats;
            if(reply.rcode==2)++stats.failures;
            work->note(reply.rcode==2?"SERVFAIL":reply.rcode==3?"NXDOMAIN":
                       reply.authorities.empty()?"Получено записей  "+std::to_string(reply.answers.size()):"NODATA");
            stats.trace=std::move(work->trace);
            for(auto& callback:group)callback(reply);
        });
    }
};
void DnsServer::flush(){
    iteration.reset();stats.trace.clear();
}
void DnsServer::clearRecords(){
    if(iteration){iteration->responses.clear();iteration->cuts.clear();}
    stats.trace.clear();
}
std::string DnsServer::report()const{
    std::ostringstream s;
    s<<"DNS   запросов "<<queries<<"   TCP "<<tcpQueries<<"   TC "<<truncated<<"\n";
    if(mode==Authoritative)
        s<<"Зона  "<<(origin.empty()?".":origin)<<"   направлений к другим зонам "<<stats.referrals<<"\n";
    if(mode==Recursive){
        s<<"Обращений "<<stats.lookups<<"   шагов "<<stats.steps
         <<"   из кэша "<<stats.hits<<"   объединено "<<stats.coalesced<<"\n"
         <<"Делегирований "<<stats.referrals<<"   адресов NS "<<stats.glue
         <<"   CNAME "<<stats.aliases<<"   ошибок поиска "<<stats.failures<<"\n";
        for(auto& line:stats.trace)s<<line<<"\n";
    }
    return s.str();
}
void DnsResolver::serve(const DnsMsg& q,bool stream,BytesOut reply){
    auto r=authority->answer(q);
    if(!r.ra||r.rcode||r.questions.size()!=1||(!r.additionals.empty()&&r.additionals[0].ttl)){
        reply(authority->payload(q,std::move(r),stream));return;
    }
    if(!authority->iteration)authority->iteration=std::make_shared<DnsIterator>(*clock,*authority);
    auto resolver=authority->iteration;
    std::weak_ptr<DnsResolver*> socket=life;
    // Keep only the question and EDNS receive size for delayed delivery.
    DnsMsg request;request.additionals.push_back({{},RT_OPT,q.udpSize(),0,{}});
    resolver->ask(socket,q.questions[0],q.rd,
        [socket,request=std::move(request),r=std::move(r),stream,reply=std::move(reply)](DnsMsg result)mutable{
            auto transport=socket.lock();if(!transport||!(*transport)->listening)return;
            r.rcode=result.rcode;r.answers=std::move(result.answers);r.authorities=std::move(result.authorities);
            reply((*transport)->authority->payload(request,std::move(r),stream));
        });
}
