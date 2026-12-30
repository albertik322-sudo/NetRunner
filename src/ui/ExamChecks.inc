// Only called after validation of the built-in brief. All active tests, file
// transfers and failure injection take place on a private, converged network.
namespace {
struct ExamChecks : CourseChecks {
    QString& error;
    ExamChecks(Network& lab,int id,QString& err):CourseChecks(lab,id),error(err){}

    bool run(int seconds){
        if(!error.isEmpty())return false;
        if(net.engine.runUntil(net.engine.now()+seconds*SEC,300000))return true;
        error="Проверка превысила лимит событий. Проверьте петли в сети.";
        return false;
    }
    bool live(int id)const{
        auto h=host(id);
        return ready(h)&&h->carrier(h->nic());
    }
    bool remote(int client,int server)const{
        return live(client)&&live(server)&&!host(client)->subnet(ip(server))&&!host(server)->subnet(ip(client));
    }
    bool wireless(int client,int apId,int room,int threshold)const{
        auto d=net.get(client),ap=net.get(apId);
        if(!d||d->type!="laptop"||!d->node->powered||!ap||ap->type!="ap"||!ap->node->powered||
           !ap->radio.enabled||!ap->radio.secure||!d->radio.enabled||!d->radio.secure||
           d->radio.ap!=apId||d->radio.state!="Подключено"||d->radio.signal<threshold||
           !d->host()->nic().radio||!d->host()->carrier(d->host()->nic()))return false;
        auto area=net.lesson.value("starter").toMap().value("notes").toList().value(room).toMap();
        double x=d->node->x-num(area,"x"),y=d->node->y-num(area,"y");
        return x>=0&&y>=0&&x<=num(area,"w")&&y<=num(area,"h");
    }
    bool spaceForGuests(const DhcpServer& pool)const{
        // A static address inside the range is not spare capacity, even
        // before any client happens to discover the collision via ARP.
        std::set<uint32_t> occupied;
        for(auto& [_,d]:net.devices){
            if(auto h=d.host())for(int i=0;i<h->adapterCount();++i)
                if(h->adapter(i).ip.v)occupied.insert(h->adapter(i).ip.v);
            if(auto r=d.router())for(auto& f:r->ifaces)if(f.ip.v)occupied.insert(f.ip.v);
        }
        uint64_t free=0;
        for(auto [lo,hi]:pool.freeRanges(net.engine.now())){
            free+=uint64_t(hi.v)-lo.v+1;
            free-=std::distance(occupied.lower_bound(lo.v),occupied.upper_bound(hi.v));
            if(free>=8)return true;
        }
        return false;
    }
    bool addressing(bool guests){
        auto fits=[&](const DhcpServer& pool){
            if(guests)return leased(host(1),pool)&&leased(host(2),pool)&&spaceForGuests(pool);
            // A classless default route (DHCP option 121) can supply the
            // gateway even when the legacy Router option is absent.
            for(int id:{1,2})if(auto h=host(id);leased(h,pool)&&h->gateway.v&&pool.dns.v&&
                h->gateway==h->dhcpClient.pendingGateway&&h->resolverAddress()==pool.dns)return true;
            return false;
        };
        for(auto& [_,dev]:net.devices){
            if(!dev.node->powered)continue;
            if(auto h=dev.host();h&&h->dhcpServerOn&&fits(h->dhcpServer))return true;
            if(auto r=dev.router())for(auto& [name,pool]:r->pools){
                r->refreshPool(pool);
                if(fits(pool))return true;
            }
        }
        return false;
    }

    struct Echo {
        Host* h=nullptr;
        Ipv4 destination;
        uint16_t ident=0;
        bool replied()const{
            if(!h||!h->pings.count(ident))return false;
            const auto& job=h->pings.at(ident);
            return job.sent==1&&job.received==1&&job.dst==destination;
        }
    };
    Echo echo(int source,Ipv4 target){
        if(!live(source)||!target.v||host(source)->owns(target)>=0)return {};
        auto h=host(source);
        auto ident=h->nextIdent;
        h->ping(target,1);
        return h->nextIdent==ident?Echo{}:Echo{h,target,ident};
    }
    // Collect only complete transport headers for this destination. Trace
    // real forwarding, independent of the client's routing configuration.
    template<class Visitor>
    void observeIpv4(Ipv4 target,Visitor visit){
        net.capture=[target,visit](int line,const FrameSight& s){
            if(!s.frame||s.lost||!s.link||!s.link->end[s.dir])return;
            const auto eth=EthHdr::parse(*s.frame);
            if(!eth)return;
            auto type=eth->ethertype;
            size_t off=EthHdr::LEN;
            if(type==ETH_VLAN&&s.frame->size()>=off+4){
                type=rd16(s.frame->data()+off+2);off+=4;
            }
            if(type!=ETH_IPV4)return;
            auto h=Ipv4Hdr::parse(s.frame->data()+off,s.frame->size()-off);
            if(!h||h->dst!=target||h->totalLen<Ipv4Hdr::LEN||
               h->totalLen>s.frame->size()-off||(h->flagsFrag&0x1fff))return;
            visit(line,s.link->end[s.dir]->owner,*h,s.frame->data()+off+Ipv4Hdr::LEN);
        };
    }
    template<class Visitor>
    void observeEcho(Ipv4 target,Visitor visit){
        observeIpv4(target,[visit](int line,Node* owner,const Ipv4Hdr& h,const uint8_t* body){
            if(h.proto==PROTO_ICMP&&h.totalLen>=Ipv4Hdr::LEN+8&&body[0]==ICMP_ECHO)
                visit(line,owner,h.src,rd16(body+4));
        });
    }
    bool bothPing(int target,bool acrossSwitches=false){
        if(!live(target))return false;
        std::set<std::pair<uint32_t,uint16_t>> seen;
        if(acrossSwitches)observeEcho(ip(target),[this,&seen](int id,Node*,Ipv4 from,uint16_t seq){
            const auto& line=net.cables.at(id);
            if((line.a==6&&line.b==7)||(line.a==7&&line.b==6))seen.emplace(from.v,seq);
        });
        auto a=echo(1,ip(target)),b=echo(2,ip(target));
        const bool ok=run(6)&&a.replied()&&b.replied();
        net.capture={};
        return ok&&(!acrossSwitches||(seen.count({ip(1).v,a.ident})&&seen.count({ip(2).v,b.ident})));
    }
    // A real answer from the designated site is required. HTTP success
    // alone at an unrelated address, or a stale A record, cannot count.
    bool site(int server,const std::string& name,bool newsroom=false){
        if(!remote(1,server)||!remote(2,server))return false;
        // Keep probes independent. One client's route cannot earn credit
        // for the other. A redirect to a different HTTP server cannot count.
        for(int id:{1,2}){
            std::set<Node*> via;
            if(newsroom)observeIpv4(ip(server),[&via](int,Node* owner,const Ipv4Hdr& h,const uint8_t* body){
                if(h.proto==PROTO_TCP&&h.totalLen>=Ipv4Hdr::LEN+20&&rd16(body+2)==80&&(body[13]&TCP_SYN))
                    via.insert(owner);
            });
            const auto before=host(server)->httpServer.requests;
            auto received=std::make_shared<bool>(false);
            auto h=host(id);
            h->wireStacks();
            auto request=[h,received,name,expected=ip(server)](std::optional<Ipv4> resolved){
                if(!resolved||*resolved!=expected)return;
                h->webGet(expected,name.empty()?expected.str():name,"/",[received](bool ok,const std::string& data){
                    *received=ok&&startsWith(data,"HTTP/1.1 200 ");
                });
            };
            if(name.empty())request(ip(server));
            else if(h->resolverAddress().v){h->dns.server=h->resolverAddress();h->dns.resolve(name,request);}
            const bool ok=run(10)&&*received&&host(server)->httpServer.requests>before;
            net.capture={};
            if(!ok||(newsroom&&(!via.count(routerAt(8))||!via.count(routerAt(9)))))return false;
        }
        return true;
    }
    bool schedule(){
        if(!live(1)||!live(2)||!live(5))return false;
        auto& server=host(5)->services;
        if(!server.tftpServer||!server.disk.files.count("press.txt"))return false;
        for(int id:{1,2}){
            auto h=host(id);h->wireStacks();
            h->services.configureTime(0,ip(5));
            h->services.disk.files.erase("press.txt");
            h->services.transfer(ip(5),"press.txt",false);
        }
        if(!run(10))return false;
        for(int id:{1,2}){
            const auto& s=host(id)->services;
            if(s.clock.stratum>=16||s.clock.peer!=ip(5)||!s.disk.files.count("press.txt")||
               s.disk.files.at("press.txt")!=server.disk.files.at("press.txt"))return false;
        }
        return true;
    }
    // Do not mistake a disconnected guest for a working ACL, or an old
    // translation for the entry generated by this particular ICMP probe.
    struct Policy {bool employee=false,blocked=false,translated=false;};
    Policy policy(Router* transit=nullptr){
        if(!remote(1,8))return {};
        const bool hasGuest=remote(2,8);
        // A pool without overload translates the address alone. Its table
        // has neither protocol nor identifier, so corroborate both kinds of
        // binding with the Echo Request actually forwarded by that router.
        using Hop=std::tuple<Node*,uint32_t,uint16_t>;
        std::set<Hop> hops;
        bool passed=false;
        observeEcho(ip(8),[&hops,&passed,transit](int,Node* node,Ipv4 from,uint16_t ident){
            hops.emplace(node,from.v,ident);
            if(node==transit)passed=true;
        });
        const auto start=net.engine.now();
        const auto staff=echo(1,ip(8));
        const bool observed=run(6);
        net.capture={};
        if(!observed)return {};
        bool translated=false;
        for(auto& [_,dev]:net.devices)if(auto r=dev.router())for(auto& t:r->nat.table){
            if(t.isStatic||t.insideLocal!=ip(1)||t.insideGlobal==ip(1)||t.lastUsed<start)continue;
            if(t.proto&&(t.proto!=PROTO_ICMP||t.ilPort!=staff.ident))continue;
            if(hops.count({r,t.insideGlobal.v,t.proto?t.igPort:staff.ident}))translated=true;
        }
        const bool ok=staff.replied()&&(!transit||passed);
        if(!hasGuest)return {ok,false,translated};
        // A rule can be enforced downstream of guest PAT. Match the ACL
        // against the identities carried by this request on the wire.
        using Probe=std::pair<uint32_t,uint16_t>;
        std::set<Probe> sent;
        auto drops=std::make_shared<std::set<Probe>>();
        for(auto& [_,dev]:net.devices)if(auto r=dev.router()){
            r->deniedEcho=[drops,dst=ip(8)](Ipv4 from,Ipv4 to,uint16_t id){
                if(to==dst)drops->emplace(from.v,id);
            };
        }
        observeEcho(ip(8),[&sent](int,Node*,Ipv4 from,uint16_t seq){sent.emplace(from.v,seq);});
        const auto guest=echo(2,ip(8));
        const bool complete=run(6);
        net.capture={};
        const bool denied=std::any_of(drops->begin(),drops->end(),[&](const auto& p){return sent.count(p);});
        return {ok,complete&&guest.h&&denied&&!guest.replied(),translated};
    }
    bool routed()const{
        auto learned=[&](int router,int target){
            auto r=routerAt(router);
            Route route;
            if(!r||!r->powered||!ip(target).v||!r->lookup(ip(target),route))return false;
            return route.origin=='O'||route.origin=='R'||route.origin=='B'||route.origin=='D';
        };
        return learned(4,8)&&learned(7,1)&&learned(7,2);
    }
    bool segments(){
        auto a=access(3,1),b=access(3,2);
        if(!a||!b||a==b||!separate()||gateway(1,4)<0||gateway(2,4)<0)return false;
        auto first=echo(1,host(1)->gateway),second=echo(2,host(2)->gateway);
        return run(6)&&first.replied()&&second.replied();
    }
    // Independent outages start from the same unmodified submission.
    // Forwarding is checked before and after each cut, including convergence.
    bool redundant(const Map& doc,int warmup){
        auto sw6=net.get(6),sw7=net.get(7);
        if(!sw6||!sw6->sw()||!sw7||!sw7->sw())return false;
        std::vector<int> lines;
        for(auto& [id,line]:net.cables){
            if(!((line.a==6&&line.b==7)||(line.a==7&&line.b==6)))continue;
            if(line.link->end[0]->owner->carrier(*line.link->end[0]))lines.push_back(id);
        }
        if(lines.size()<2||!bothPing(5,true))return false;
        for(auto id:lines){
            Network cut;
            ExamChecks part(cut,code,error);
            if(!cut.restore(doc)||!part.run(warmup)||!part.bothPing(5,true)||!cut.lineStatus(id,false)||
               !part.run(55)||!part.bothPing(5,true))return false;
        }
        return true;
    }
    bool reserve(const Map& doc,int warmup){
        for(int id:{5,6}){
            Network cut;
            ExamChecks part(cut,code,error);
            if(!cut.restore(doc)||!part.run(warmup))return false;
            auto off=cut.get(id),other=cut.get(11-id);
            if(!off||!off->router()||!off->node->powered||!other||!other->router()||!other->node->powered)return false;
            off->power(false);cut.linksChanged(id);
            if(!part.run(100)||!part.routed())return false;
            auto after=part.policy(other->router());
            if(!after.employee||!after.blocked||!part.site(8,{}))return false;
        }
        return true;
    }
    List evaluate(const Map& doc,int warmup){
        List result;
        if(code==51){
            auto sw=net.get(4);
            bool local=live(1)&&live(6)&&sw&&sw->sw()&&together(*host(1),*host(6));
            if(local){
                bool forwarded=false;
                observeEcho(ip(6),[&forwarded,sw,from=ip(1)](int,Node* node,Ipv4 src,uint16_t){
                    if(node==sw->node.get()&&from==src)forwarded=true;
                });
                const auto check=echo(1,ip(6));
                local=run(6)&&check.replied()&&forwarded;
                net.capture={};
            }
            result<<local<<wireless(2,3,0,-75)<<addressing(false);
            result<<(remote(1,7)&&remote(2,7)&&bothPing(7))<<site(7,"books.test");
        }else if(code==52){
            auto band=[&](int id){const auto& r=net.get(id)->radio;return rf::Band{r.band,r.channel,r.width};};
            bool cells=((wireless(1,3,0,-72)&&wireless(2,4,1,-72))||
                        (wireless(1,4,0,-72)&&wireless(2,3,1,-72)))&&band(3).overlap(band(4))==0.;
            result<<cells<<addressing(true);
            result<<site(5,"press.test",true);
            result<<schedule()<<redundant(doc,warmup);
        }else if(code==53){
            result<<segments();
            const auto test=policy();
            const bool routes=test.employee&&routed();
            result<<routes<<(test.employee&&test.blocked&&site(8,{}))<<(test.employee&&test.translated);
            result<<(routes&&test.blocked&&reserve(doc,warmup));
        }else error="Проверьте версию экзамена.";
        return error.isEmpty()?result:List{};
    }
};
}
