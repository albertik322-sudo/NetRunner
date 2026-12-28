#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace net {
// Telnet NVT profile. The two directions of an option are independent.
// This endpoint only initiates changes on connect, so there is no queued
// local reversal while a WILL or DO is waiting for its answer (RFC 1143).
class TelnetNvt {
    enum class Parse { Data, Command, Option, Suboption, Subcommand };
    enum class State : uint8_t { Off, Offered, On };
    static constexpr uint8_t Iac=255,Dont=254,Do=253,Wont=252,Will=251,Sb=250,
                             El=248,Ec=247,Ayt=246,Se=240,Echo=1,Sga=3;
    std::array<State,4> local{},remote{};
    Parse parse=Parse::Data;
    bool server=false,cr=false;
    uint8_t command=0;
    static std::string option(uint8_t verb,uint8_t code){
        return {char(Iac),char(verb),char(code)};
    }
    void negotiate(uint8_t code,std::string& answer){
        const bool us=command==Do||command==Dont;
        const bool enable=command==Do||command==Will;
        const uint8_t off=us?Wont:Dont;
        if(code!=Sga&&(code!=Echo||us!=server)){
            if(enable)answer+=option(off,code);
            return;
        }
        auto& current=(us?local:remote)[code];
        if(enable){
            if(current==State::Off)answer+=option(us?Will:Do,code);
            current=State::On;
        }else{
            if(current==State::On)answer+=option(off,code);
            current=State::Off;
        }
    }
    void data(uint8_t c,std::string& result){
        if(cr){
            cr=false;
            if(c=='\n'){result+='\n';return;}
            result+='\r';
            if(!c)return;
        }
        if(c=='\r')cr=true;
        else if(c)result+=char(c);
    }
public:
    bool echoHere()const{return local[Echo]==State::On;}
    bool echoThere()const{return remote[Echo]==State::On;}
    std::string start(bool host){
        *this=TelnetNvt{};server=host;
        (host?local:remote)[Echo]=State::Offered;
        local[Sga]=remote[Sga]=State::Offered;
        return option(host?Will:Do,Echo)+option(host?Will:Do,Sga)+option(host?Do:Will,Sga);
    }
    static std::string encode(const std::string& in){
        std::string out;
        for(size_t i=0;i<in.size();++i){
            auto c=uint8_t(in[i]);
            if(c==Iac)out+=char(Iac);
            if(c=='\n'&&(!i||in[i-1]!='\r'))out+='\r';
            out+=char(c);
            if(c=='\r'&&(i+1==in.size()||in[i+1]!='\n'))out+='\0';
        }
        return out;
    }
    std::string read(const std::string& input,std::string& result){
        std::string answer;
        for(uint8_t c:input){
            switch(parse){
            case Parse::Data:
                if(c==Iac)parse=Parse::Command;
                else data(c,result);
                break;
            case Parse::Command:
                parse=Parse::Data;
                if(c==Iac)data(c,result);
                else if(c>=Will&&c<=Dont){command=c;parse=Parse::Option;}
                else if(c==Sb)parse=Parse::Suboption;
                else if(c==Ec&& !result.empty()&&result.back()!='\n'){
                    while(!result.empty()&&(uint8_t(result.back())&0xc0)==0x80)result.pop_back();
                    if(!result.empty()&&result.back()!='\n')result.pop_back();
                }else if(c==El)result.erase(result.rfind('\n')+1);
                else if(c==Ayt&&server)answer+="\r\n[NetRunner]\r\n";
                break;
            case Parse::Option:negotiate(c,answer);parse=Parse::Data;break;
            case Parse::Suboption:if(c==Iac)parse=Parse::Subcommand;break;
            case Parse::Subcommand:parse=c==Se?Parse::Data:Parse::Suboption;break;
            }
        }
        return answer;
    }
};
}
