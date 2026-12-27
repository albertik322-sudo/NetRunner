// Non-interactive workload. Run the release binary outside the UI.
#include "Host.h"
#include "SwitchL2.h"
#include <iostream>
#include <chrono>
#include <stdexcept>
#include <algorithm>
using namespace net;
using Clock=std::chrono::steady_clock;
static double seconds(Clock::time_point t){return std::chrono::duration<double>(Clock::now()-t).count();}
template<class F> void measure(std::string label,F run,int repetitions=5){
    std::vector<double> samples;
    uint64_t count=0;
    for(int r=0;r<repetitions;++r){
        auto t=Clock::now();
        count=run();samples.push_back(seconds(t));
    }
    std::sort(samples.begin(),samples.end());
    double median=samples[repetitions/2];
    std::cout<<label<<" operations="<<count<<" repetitions="<<repetitions<<" median_ms="<<median*1000
             <<" ops_per_sec="<<uint64_t(count/median)<<" min_ms="<<samples.front()*1000<<" max_ms="<<samples.back()*1000<<std::endl;
}
static uint64_t schedule(){
    Engine e;uint64_t n=0;
    for(int batch=0;batch<1000;batch++){
        for(int i=0;i<1000;++i)e.schedule((i*73+batch)%1000,[&n](){++n;});
        e.runIdle(1001);
    }
    if(n!=1000000||n!=e.steps())throw std::runtime_error("event loss");
    return n;
}
struct Workload{
    Engine engine;
    std::vector<std::unique_ptr<Host>> pcs;
    std::vector<std::unique_ptr<SwitchL2>> switches;
    std::vector<std::unique_ptr<Link>> cables;
    static constexpr int groups=150;
    static constexpr int width=7;
    uint64_t frames=0;
    explicit Workload(bool capture){
        for(int g=0;g<groups;++g){
            auto sw=std::make_unique<SwitchL2>();
            for(int j=0;j<width;++j){
                auto h=std::make_unique<Host>();h->eng=&engine;
                h->ip=Ipv4::bytes(10,0,g,10+j);
                h->nic().mac=Mac{{2,0,0,0,uint8_t(g),uint8_t(j)}};
                auto p=sw->addSwitchPort("Fa0/"+std::to_string(j+1));p->mac=Mac{{2,0,0,1,uint8_t(g),uint8_t(j)}};
                auto wire=connect(&h->nic(),p);
                if(capture)wire->observe=[this](const FrameSight& s){if(s.frame&&s.frame->size()>14)++frames;};
                cables.push_back(std::move(wire));
                pcs.push_back(std::move(h));
            }
            sw->boot(engine);switches.push_back(std::move(sw));
        }
    }
    uint64_t run(int pulses){
        for(int g=0;g<groups;++g)for(int j=0;j<width;++j)
            pcs[g*width+j]->ping(pcs[g*width+(j+1)%width]->ip,pulses);
        engine.runUntil((pulses+2)*SEC);
        for(auto& h:pcs)if(h->pings.at(1).received!=pulses)throw std::runtime_error("missing echo reply");
        return engine.steps();
    }
};
int main(){
    measure("queue",schedule);
    measure("1200_nodes_21000_echo",[](){return Workload(false).run(20);});
    measure("1200_nodes_wire_observer",[](){Workload w(true);auto n=w.run(20);if(w.frames<84000)throw std::runtime_error("missing frame");return n;});
}
