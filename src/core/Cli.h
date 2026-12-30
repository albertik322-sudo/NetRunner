// Cli.h -- Cisco IOS-подобный командный интерфейс с русской справкой.
// Принципы как в настоящем IOS:
// - режимы: пользовательский (>), привилегированный (#), конфигурации (config)#,
//   интерфейса (config-if)#
// - сокращения команд: "sh ip ro" = "show ip route", если сокращение однозначно
// - "?" показывает возможные продолжения с пояснениями (пояснения у нас — на русском)
// - Tab дополняет команду
// - в подрежиме глобальные команды тоже работают (как в IOS)
// - "do show ..." из режима конфигурации
#pragma once
#include "Types.h"
#include "Node.h"
#include "Host.h"
#include "Switch.h"
#include "SwitchL2.h"
#include <charconv>
#include <cctype>
#include "Router.h"
#include <string>
#include <vector>
#include <functional>
#include <sstream>
#include <algorithm>

namespace net {

// разбить строку на слова
inline std::vector<std::string> splitWords(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream is(s);
    std::string w;
    while (is >> w) out.push_back(w);
    return out;
}

inline bool startsWith(const std::string& full, const std::string& prefix) {
    return full.size() >= prefix.size() && full.compare(0, prefix.size(), prefix) == 0;
}

// узел дерева команд
struct CliCmd {
    std::string word;              // ключевое слово ("show", "ip")
    std::string help;              // пояснение на русском
    std::vector<CliCmd> children;  // продолжения
    bool param = false;            // произвольный параметр (адрес, имя) — не ключевое слово
    bool noForm = false;           // допускает префикс "no"
    int modes = 0;                 // битовая маска режимов (1<<Mode); 0 = во всех
    // исполнение: (аргументы-исходные слова, сам cli для смены режима)
    std::function<std::string(const std::vector<std::string>&, class Cli&)> run;
};

class Cli {
public:
    enum class Mode { UserExec, PrivExec, Config, ConfigIf, Vlan, Dhcp, Acl, Rip, Ospf, Bgp, Eigrp, Vrf, BgpVpn, Ospf6, Acl6, Bgp6 };
    int vlan=1;
    std::string context;
    std::function<std::optional<std::string>(const std::vector<std::string>&,Cli&)> extra;
    std::function<std::string()> running;
    bool config() const { return mode>=Mode::Config; }

    Mode mode = Mode::UserExec;
    std::vector<int> range;
    int configIfIndex = -1;  // какой интерфейс настраиваем
    std::string hostname = "Router";
    CliCmd tree;

    Cli() { tree.word = ""; }

    // добавить команду по цепочке слов: add({"show","ip","route"}, help, fn)
    void add(std::vector<std::string> words, const std::string& help,
             std::function<std::string(const std::vector<std::string>&, Cli&)> fn,
             bool noForm = false, int modes = 0) {
        CliCmd* node = &tree;
        for (size_t i = 0; i < words.size(); i++) {
            bool isParam = !words[i].empty() && words[i][0] == '<';
            CliCmd* child = nullptr;
            for (auto& c : node->children)
                if (c.word == words[i] || (isParam && c.param)) { child = &c; break; }
            if (!child) {
                CliCmd nc;
                nc.word = words[i];
                nc.param = isParam;
                node->children.push_back(nc);
                child = &node->children.back();
            }
            node = child;
        }
        node->help = help;
        node->run = fn;
        node->noForm = noForm;
        if(!modes&&!words.empty()){
            if(words[0]=="configure")modes=1<<int(Mode::PrivExec);
            if(words[0]=="interface"||words[0]=="hostname"||words[0]=="ip")modes=~((1<<int(Mode::Config))-1);
            if(words.size()>1&&words[0]=="ip"&&words[1]=="address")modes=1<<int(Mode::ConfigIf);
        }
        node->modes = modes;
    }

    // команда доступна в текущем режиме? — как в IOS разные наборы по режимам
    bool visibleInMode(CliCmd* c) const {
        return c->modes == 0 || (c->modes & (1 << (int)mode));
    }

    bool available(CliCmd* cmd,bool negate=false) const {
        if(cmd->run&&visibleInMode(cmd)&&(!negate||cmd->noForm))return true;
        for(auto& child:cmd->children)if(available(&child,negate))return true;
        return false;
    }
    static std::string keyword(std::string word){
        for(auto& c:word)c=char(std::tolower(static_cast<unsigned char>(c)));
        return word;
    }
    // Complete explicit keywords only. A typed address, interface or hostname is preserved.
    std::string complete(const std::string& line) {
        auto parts=splitWords(line);
        if(parts.empty()||parts.size()>64)return line;
        std::string result;
        CliCmd* at=&tree;
        for(size_t i=0;i<parts.size();++i){
            auto word=keyword(parts[i]);
            if(!i && (word=="no"||word=="do")&&config()){
                result+=word+" ";continue;
            }
            if(!i&&parts.size()==1){
                if(mode==Mode::UserExec&&startsWith("enable",word))return "enable ";
                if(config()&&startsWith("end",word)&&word.size()>=2)return "end ";
                if(startsWith("exit",word)&&word.size()>=2)return "exit ";
            }
            CliCmd* next=nullptr;bool ambiguous=false;
            if(!resolveWord(at,word,&next,ambiguous,keyword(parts[0])=="no"))return line;
            result+=(next->param?parts[i]:next->word)+" ";at=next;
        }
        return result;
    }

    // подстановка ключевых слов вместо сокращений; unknown -> пустая строка в ok=false
    // возвращает false при неоднозначности/неизвестности
    bool resolveWord(CliCmd* node, const std::string& w, CliCmd** out, bool& ambiguous,bool negate=false) {
        ambiguous = false;
        CliCmd* exact = nullptr;
        std::vector<CliCmd*> matches;
        for (auto& c : node->children) {
            if (c.param) continue;
            if(!available(&c,negate))continue;
            if (c.word == w) { exact = &c; break; }
            if (startsWith(c.word, w)) matches.push_back(&c);
        }
        if (exact) { *out = exact; return true; }
        if (matches.size() == 1) { *out = matches[0]; return true; }
        if (matches.size() > 1) { ambiguous = true; return false; }
        // параметр
        for (auto& c : node->children)
            if (c.param&&available(&c,negate)) { *out=&c;return true; }
        return false;
    }

    std::string prompt() const {
        switch (mode) {
        case Mode::UserExec: return hostname + ">";
        case Mode::PrivExec: return hostname + "#";
        case Mode::Config:   return hostname + "(config)#";
        case Mode::Vrf:return hostname+"(config-vrf)#";
        case Mode::Bgp6:case Mode::BgpVpn:return hostname+"(config-router-af)#";
        case Mode::Vlan:return hostname+"(config-vlan)#";
        case Mode::Dhcp:return hostname+"(dhcp-config)#";
        case Mode::Acl6:return hostname+"(config-ipv6-acl)#";
        case Mode::Acl:return hostname+"(config-acl)#";
        case Mode::Rip:case Mode::Ospf:case Mode::Ospf6:case Mode::Eigrp:case Mode::Bgp:return hostname+"(config-router)#";
        case Mode::ConfigIf: return hostname + (range.size()>1?"(config-if-range)#":"(config-if)#");
        }
        return hostname + ">";
    }

    // справка "?" — возможные продолжения набранного
    std::string helpFor(const std::string& line) {
        auto words=splitWords(line);
        for(auto& word:words)word=keyword(word);
        bool negate=!words.empty()&&words[0]=="no";
        if(!words.empty()&&config()&&(words[0]=="do"||words[0]=="no"))words.erase(words.begin());
        CliCmd* node = &tree;
        std::string prefix;
        bool lastComplete = !line.empty() && line.back() == ' ';
        size_t i = 0;
        for (; i < words.size(); i++) {
            bool isLast = i + 1 == words.size();
            if (isLast && !lastComplete) { prefix = words[i]; break; }
            CliCmd* next; bool amb;
            if (!resolveWord(node, words[i], &next, amb,negate)) return "% Ошибка ввода\n";
            node = next;
        }

        std::string out;
        for (auto& c : node->children) {
            if(!available(&c,negate))continue;
            if (!prefix.empty() && !startsWith(c.word, prefix)) continue;
            out += "  " + c.word;
            // выравнивание
            for (int k = (int)c.word.size(); k < 20; k++) out += " ";
            std::string help=c.help;
            if(help.empty()&&!c.children.empty()){
                for(auto& next:c.children)if(available(&next)){
                    if(!help.empty())help+=", ";
                    help+=next.word;
                }
            }
            out+=help+"\n";
        }
        if(node==&tree && prefix.empty()){
            if(mode==Mode::UserExec) out+="  enable              привилегированный режим\n";
            if(config()) out+="  exit                на уровень выше\n  end                 завершить настройку\n  do show             посмотреть состояние\n";
            if(mode==Mode::ConfigIf)out+="  no shutdown         включить порт\n";
        }
        if(out.empty())out=node->run?"  <Enter>  выполнить команду\n":"% Нет продолжений\n";
        return out;
    }

    // исполнить строку; negate — команда с "no"
    std::string execute(const std::string& line) {
        auto words = splitWords(line);
        if (words.empty()) return "";

        if(line.size()>2048 || words.size()>64)return "% Слишком длинная команда\n";
        if(line.back()=='?')return helpFor(line.substr(0,line.size()-1));
        if(words.size()==1&&keyword(words[0])=="help")return helpFor("");
        for(auto& ch:words[0])ch=char(std::tolower((unsigned char)ch));
        if(words[0]=="en")words[0]="enable";
        if(words[0]=="ex")words[0]="exit";
        if(words[0]=="!")return "";


        // встроенные команды навигации
        if (words[0] == "enable" && (mode == Mode::UserExec || mode == Mode::PrivExec)) { mode = Mode::PrivExec; return ""; }
        if (words[0] == "disable") { mode = Mode::UserExec; return ""; }
        if (words[0] == "exit") {
            if(mode==Mode::BgpVpn||mode==Mode::Bgp6)mode=Mode::Bgp;
            else if (mode > Mode::Config) mode = Mode::Config;
            else if (mode == Mode::Config) mode = Mode::PrivExec;
            else if (mode == Mode::PrivExec) mode = Mode::UserExec;
            return "";
        }
        if (words[0] == "end" && config()) { mode = Mode::PrivExec; return ""; }

        bool negate = false;
        size_t start = 0;
        if (words[0] == "no" && words.size() > 1) { negate = true; start = 1; }

        // do — exec-команды из режима конфигурации
        if (config() && words[start] == "do" && words.size() > start + 1) {
            std::string rest;
            for (size_t i = start + 1; i < words.size(); i++) rest += words[i] + " ";
            Mode saved = mode;
            mode = Mode::PrivExec;
            std::string out = execute(rest);
            mode = saved;
            return out;
        }

        if(extra)if(auto result=extra(words,*this))return *result;
        // проход по дереву
        CliCmd* node = &tree;
        std::vector<std::string> resolved;
        for (size_t i = start; i < words.size(); i++) {
            CliCmd* next; bool amb;
            if (!resolveWord(node, keyword(words[i]), &next, amb,negate)) {
                if(amb){
                    std::string options;
                    for(auto& candidate:node->children)if(!candidate.param&&available(&candidate,negate)&&startsWith(candidate.word,keyword(words[i])))
                        options+=(options.empty()?"":std::string(", "))+candidate.word;
                    return "% Неоднозначная команда «"+words[i]+"». Возможные варианты: "+options+"\n";
                }
                return std::string("% Неизвестная команда или ошибка ввода\n");
            }
            resolved.push_back(next->param?words[i]:next->word);
            node = next;
        }
        if (!node->run) return "% Неполная команда\n";
        if(!visibleInMode(node))return "% Команда недоступна в этом режиме\n";
        if(negate&&!node->noForm)return "% Для этой команды нет формы no\n";
        if(!config() && (resolved[0]=="interface"||resolved[0]=="hostname"||resolved[0]=="ip"))return "% Сначала enable и configure terminal\n";
        auto args=resolved;
        if (negate) args.insert(args.begin(), "no");
        return node->run(args, *this);
    }
};

// ---------------- CLI хоста (ПК): ping/ipconfig, как в Windows ----------------
// iputils ping -Q accepts a whole DS octet, in decimal or hexadecimal.
inline std::optional<uint8_t> pingTraffic(const std::string& value){
    const bool hex=value.size()>=2&&value[0]=='0'&&(value[1]=='x'||value[1]=='X');
    const char* end=value.data()+value.size();
    unsigned field=0;
    auto parsed=std::from_chars(value.data()+(hex?2:0),end,field,hex?16:10);
    if(parsed.ec!=std::errc{}||parsed.ptr!=end||field>255)return {};
    return uint8_t(field);
}

// A closed list of settings in the simulated stack. Never call the host OS.
inline std::string serverSysctl(Host& h,const std::vector<std::string>& words){
    const std::string usage="sysctl net.ipv4.tcp_ecn\nsysctl -w net.ipv4.tcp_ecn=2\n"
        "Параметры TCP для новых соединений IPv4 и IPv6\n"
        "tcp_ecn  0 — выкл., 1 — предлагать и принимать, 2 — только принимать\n"
        "tcp_sack и tcp_window_scaling  0 — выкл., 1 — вкл.\n"
        "tcp_timestamps  0 — выкл., 1 — вкл., 2 — без смещения времени\n"
        "ip_default_ttl  начальный TTL IPv4 от 1 до 255\n";
    bool write=words.size()==3&&words[1]=="-w";
    if(!write&&words.size()!=2)return usage;
    const auto& option=words.back();
    auto separator=option.find('=');
    if(write!=(separator!=std::string::npos))return usage;
    auto name=option.substr(0,separator);
    bool ttl=name=="net.ipv4.ip_default_ttl";
    const std::string prefix="net.ipv4.tcp_";
    if(!ttl&&name.rfind(prefix,0)!=0)return usage;
    auto key=ttl?std::string():name.substr(prefix.size());
    if(!ttl&&h.tcpSetting(key)<0)return usage;
    if(write){
        int value=0;
        auto end=option.data()+option.size();
        auto parsed=std::from_chars(option.data()+separator+1,end,value);
        if(parsed.ec!=std::errc{}||parsed.ptr!=end||
           !(ttl?h.setDefaultTtl(value):h.setTcpSetting(key,value)))return usage;
    }
    return name+" = "+std::to_string(ttl?int(h.defaultTtl()):h.tcpSetting(key))+"\n";
}

inline std::string hostCommand(Host& h, const std::string& line) {
    auto words = splitWords(line);
    if (words.empty()) return "";
    std::string cmd = words[0];
    std::transform(cmd.begin(), cmd.end(), cmd.begin(), [](unsigned char ch){return std::tolower(ch);});
    if(cmd=="?"||cmd=="help")return std::string("ipconfig  адрес и шлюз\nipconfig /renew [порт]  запросить адрес DHCP\nipconfig /release [порт]  освободить адрес DHCP\ncurl -I http://lab.local  заголовки сайта, -r 0-100  часть файла\nnetstat -an  соединения и порты, ss -i  TCP подробно\nnetstat -s  статистика TCP и UDP\nroute print  подключённые сети и шлюзы\nnetsh interface ipv4 show global  начальный TTL узла\nnetsh interface ipv4 set global defaultcurhoplimit=64  задать TTL от 1 до 255\nroute get <IPv4>  проверить выбор интерфейса\nping <IP или имя>  проверить связь\nping -n 1 -l 1472 -f <IP>  проверить MTU, -i задаёт TTL\nping -Q 0xB8 <IP>  проверить маркировку DSCP 46 в ответе\ntracert <IP>  путь до узла\narp -a  соседи\nnslookup <имя>  запрос DNS, -type=AAAA для IPv6, -vc через TCP\nnslookup -norecurse <имя> <IP>  спросить одну зону\ndnsstat  путь запроса на сервере, -flush  очистить его кэш\nipconfig /displaydns  кэш DNS, /flushdns  очистить\nntp <IPv4>  сверить время, time  статус, time drift <ppm>  дрейф часов\nsyslog <IPv4> <текст>  отправить в журнал\ntftp <IPv4> get|put <файл> [mode octet|netascii] [blksize 1428 windowsize 4 timeout 1 tsize] [local-port 50000]\ndir  файлы, type <имя>  прочитать\n")+
        (h.kind==Node::Kind::Server?"ip neigh show  состояние соседей IPv4 по каждому интерфейсу\nsysctl  параметры TCP и начальный TTL\n":"");
    if(cmd=="sysctl"&&h.kind==Node::Kind::Server)return serverSysctl(h,words);
    if(cmd=="netsh"){
        for(auto& word:words)
            std::transform(word.begin(),word.end(),word.begin(),[](unsigned char ch){return std::tolower(ch);});
        if(words.size()>=5&&words[1]=="interface"&&words[2]=="ipv4"&&words[4]=="global"){
            if(words.size()==5&&words[3]=="show")
                return "Начальный TTL IPv4: "+std::to_string(h.defaultTtl())+"\n";
            if(words.size()==6&&words[3]=="set"){
                const std::string option="defaultcurhoplimit=";
                auto value=words[5];
                if(value.rfind(option,0)==0)value.erase(0,option.size());
                int hops=0;
                auto end=value.data()+value.size();
                auto parsed=std::from_chars(value.data(),end,hops);
                if(parsed.ec==std::errc{}&&parsed.ptr==end&&h.setDefaultTtl(hops))
                    return "Начальный TTL IPv4: "+std::to_string(h.defaultTtl())+"\n";
                return "Введите целое число от 1 до 255. Например, defaultcurhoplimit=64.\n";
            }
        }
        return "netsh interface ipv4 show global\nnetsh interface ipv4 set global defaultcurhoplimit=64\n";
    }
    if(cmd=="curl"){
        const std::string usage="curl [-I | -i] [-r 0-127] http://<имя или IPv4>[:порт]/путь\n";
        std::string url;http::Options opts;bool include=false;
        for(size_t i=1;i<words.size();++i){
            auto& w=words.at(i);
            if(w=="-I"||w=="--head")opts.head=include=true;
            else if(w=="-i"||w=="--include")include=true;
            else if((w=="-r"||w=="--range")&&i+1<words.size()){
                opts.range=words[++i];
                if(opts.range.empty()||opts.range.find_first_not_of("0123456789-")!=std::string::npos||
                    std::count(opts.range.begin(),opts.range.end(),'-')!=1)return usage;
            }else if(!w.empty()&&w[0]!='-'&&url.empty())url=w;
            else return usage;
        }
        if(url.rfind("http://",0)==0)url.erase(0,7);
        if(url.find("://")!=std::string::npos||url.empty()||url.size()>2048)return usage;
        url.resize(std::min(url.size(),url.find('#')));
        auto at=url.find_first_of("/?");auto name=url.substr(0,at);
        auto path=at==std::string::npos?"/":url.substr(at);
        if(path[0]=='?')path="/"+path;
        uint16_t port=80;
        if(auto colon=name.find(':');colon!=std::string::npos){
            auto end=name.data()+name.size();auto parsed=std::from_chars(name.data()+colon+1,end,port);
            if(parsed.ec!=std::errc{}||parsed.ptr!=end||!port)return usage;
            name.resize(colon);
        }
        if(!dnsValid(name))return usage;
        h.wireStacks();
        auto get=[&h,name,port,path,opts,include](Ipv4 ip){
            h.webGet(ip,name,path,[&h,include](bool ok,const std::string& data){
                if(!h.log)return;
                auto start=ok&&!include?data.find("\r\n\r\n")+4:0;
                h.log(data.substr(start,16384)+(data.size()>start+16384?"\n…":""));
            },port,opts);
        };
        if(auto ip=Ipv4::parse(name))get(*ip);
        else if((h.dns.server=h.resolverAddress()).v)h.dns.lookup(name,RT_A,[&h,get](const DnsResolver::Result& r){
            if(auto ip=r.address())get(*ip);else if(h.log)h.log(r.message());
        });
        else return "DNS-сервер не задан.\n";
        return "";
    }
    if(cmd=="netstat"||cmd=="ss"){
        auto arg=words.size()>1?words.at(1):"";
        if(words.size()>2||(arg!=""&&arg!="-an"&&arg!="-n"&&arg!="-a"&&arg!="-s"&&arg!="-i"))
            return "netstat [-an | -s], ss [-i | -s]\n";
        auto& tcp=h.tcp;auto& udp=h.udp;std::ostringstream s;
        if(arg=="-s"){
            s<<"TCP   отправлено "<<tcp.segsOut<<"   получено "<<tcp.segsIn<<"   повторов "<<tcp.retransmitted
             <<"\n      быстрых повторов "<<tcp.fastRetransmits<<"   тайм-аутов "<<tcp.timeouts
             <<"   сбросов "<<tcp.rstSent<<"   уменьшений MTU "<<tcp.mtuUpdates
             <<"\n      вне порядка "<<tcp.outOfOrder<<"   подтверждено SACK "<<tcp.sacked<<"   проб окна "<<tcp.zeroProbes
             <<"\n      перегрузка ECN   получено CE "<<tcp.ecnMarks<<"   уменьшений окна "<<tcp.ecnReductions<<"   повторов SYN без ECN "<<tcp.ecnFallbacks
             <<"\n      замеров RTT по метке "<<tcp.timestampSamples<<"   отброшено PAWS "<<tcp.pawsDrops<<"   без метки "<<tcp.missingTimestamp
             <<"\nUDP   отправлено "<<udp.out<<"   доставлено "<<udp.in<<"   порт закрыт "<<udp.noPort
             <<"\n      неверная длина "<<udp.lengthErrors<<"   ошибки суммы "<<udp.badChecksums<<"   нет места "<<udp.overflows<<"\n";
        }else{
            s<<"Протокол    Локальный адрес    Удалённый адрес    Состояние\n";
            for(auto& [id,t]:tcp.conns)if(t.state!=TcpState::Closed){
                s<<"TCP    "<<t.localIp.str()<<":"<<t.localPort<<"    "<<t.remoteIp.str()<<":"<<t.remotePort<<"    "<<tcpStateName(t.state)<<"\n";
                if(arg=="-i"){
                    s<<"  Эффективный MSS "<<t.sndMss<<"   CWND "<<t.cwnd<<" Б   неподтверждено "<<t.sndNxt-t.sndUna<<" Б   SACK "<<(t.sack?"да":"нет");
                    s<<"   ECN "<<(t.ecnOk?"да":"нет")<<"   CE "<<t.marked<<"   уменьшений окна "<<t.reductions;
                    if(t.srtt>=0)s<<"   RTT "<<t.srtt<<" мс";
                    s<<"   RTO "<<t.rto<<" мс\n";
                    s<<"  Окно партнёра "<<t.sndWnd<<" Б   наше окно "<<t.rcvWnd<<" Б   TS "<<(t.timestamps?"да":"нет");
                    if(t.scaled)s<<"   WS партнёра × "<<(1u<<t.sndShift)<<"   наш × "<<(1u<<t.rcvShift);
                    s<<"\n";
                }
            }
            if(arg=="-an"||arg=="-a"){
                for(auto& [port,on]:tcp.listeners)if(on)s<<"TCP    0.0.0.0:"<<port<<"    *:*    LISTEN\n";
                for(auto& [port,sock]:udp.socks)s<<"UDP    "<<sock.bindIp.str()<<":"<<port<<"    *:*\n";
            }
        }
        return s.str();
    }
    if(cmd=="dir"||cmd=="ls")return h.services.disk.listing();
    if(cmd=="type"||cmd=="cat"){
        if(words.size()!=2||!h.services.disk.files.count(words[1]))return "Файл не найден. Список файлов: dir\n";
        return h.services.disk.files.at(words[1])+"\n";
    }
    if(cmd=="time"&&h.eng){
        if(words.size()==1)return h.services.clock.status(h.eng->now());
        if(words.size()==2&&words[1]=="peers")return h.services.clock.association(h.eng->now());
        if(words.size()==3&&words[1]=="drift"){
            int ppm;auto end=words[2].data()+words[2].size();auto parsed=std::from_chars(words[2].data(),end,ppm);
            if(parsed.ec==std::errc{}&&parsed.ptr==end&&ppm>=-100&&ppm<=100){
                h.services.clock.changeDrift(h.eng->now(),ppm);return h.services.clock.status(h.eng->now());
            }
        }
        return "time, time peers, time drift <-100..100>. При 20 ppm часы уходят вперёд на 20 мкс за секунду.\n";
    }
    if(cmd=="ntp"||cmd=="syslog"||cmd=="tftp"){
        auto server=words.size()>1?Ipv4::parse(words[1]):std::nullopt;
        if(!server||!server->v||server->octet(0)>=224)return "После команды укажите IPv4 сервера.\n";
        if(cmd=="ntp"){
            if(words.size()!=2||!server->octet(0)||server->octet(0)==127)
                return "Укажите IPv4 источника времени, например ntp 192.168.10.5.\n";
            if(h.services.clock.master)return "Сервер уже раздаёт время. Сначала выключите NTP в его службах.\n";
        }
        if(!h.ip.v||!h.eng)return "Сначала настройте IPv4.\n";
        h.wireStacks();
        if(cmd=="ntp"){h.services.configureTime(0,*server);return "NTP: запрос времени.\n";}
        if(cmd=="syslog"){
            if(words.size()<3)return "syslog <IPv4> <сообщение>\n";
            std::string text=words[2];for(size_t i=3;i<words.size();++i)text+=" "+words[i];
            h.services.syslog(*server,text);return "Сообщение отправлено без подтверждения.\n";
        }
        const std::string usage="tftp <IPv4> get|put <файл> [mode octet|netascii] [blksize 8..65464] [windowsize 1..65535] [timeout 1..255] [tsize] [local-port 1024..65535]\n"
            "По умолчанию octet передаёт файл без изменений. Для текстовых файлов с переводом строк используйте mode netascii.\n";
        if(words.size()<4||(words[2]!="get"&&words[2]!="put"))return usage;
        unsigned block=0,window=0,timeout=0,local=0;bool size=false;
        bool modeSet=false,netascii=false;
        for(size_t i=4;i<words.size();++i){
            auto& key=words[i];
            if(key=="tsize"&&!size){size=true;continue;}
            if(++i>=words.size())return usage;
            if(key=="mode"&&!modeSet){
                auto mode=words[i];
                for(char& c:mode)c=char(std::tolower(static_cast<unsigned char>(c)));
                if(mode!="octet"&&mode!="netascii")return usage;
                modeSet=true;netascii=mode=="netascii";continue;
            }
            unsigned n;auto end=words[i].data()+words[i].size();auto p=std::from_chars(words[i].data(),end,n);
            if(p.ec!=std::errc{}||p.ptr!=end||!n)return usage;
            if(key=="blksize"&&!block&&n>=8&&n<=65464)block=n;
            else if(key=="windowsize"&&!window&&n<=65535)window=n;
            else if(key=="timeout"&&!timeout&&n<=255)timeout=n;
            else if(key=="local-port"&&!local&&n>=1024&&n<=65535)local=n;
            else return usage;
        }
        return h.services.transfer(*server,words[3],words[2]=="put",block,window,timeout,size,uint16_t(local),netascii);
    }
    if(cmd=="ping"){
        const std::string usage="ping [-n 1..1000] [-l 0..65500] [-f] [-i 1..255] [-Q 0..255] <IPv4 или имя>\n";
        int count=4,size=32,ttl=h.defaultTtl();bool df=false;
        uint8_t traffic=0;
        std::string target;
        for(size_t k=1;k<words.size();++k){
            auto s=words[k];
            if(s.size()>1&&(s[0]=='-'||s[0]=='/')){
                if(s.size()!=2)return usage;
                char opt=char(std::tolower(static_cast<unsigned char>(s[1])));
                if(opt=='f'){df=true;continue;}
                if(++k==words.size())return usage;
                if(opt=='q'){
                    auto field=pingTraffic(words[k]);
                    if(!field)return usage;
                    traffic=*field;
                    continue;
                }
                auto& arg=words[k];int value=0;
                auto end=arg.data()+arg.size();auto parsed=std::from_chars(arg.data(),end,value);
                if(parsed.ec!=std::errc{}||parsed.ptr!=end)return usage;
                if(opt=='n'&&value>=1&&value<=1000)count=value;
                else if(opt=='l'&&value>=0&&value<=65500)size=value;
                else if(opt=='i'&&value>=1&&value<=255)ttl=value;
                else return usage;
            }else if(target.empty())target=s;else return usage;
        }
        if(target.empty())return usage;
        if(auto dst=Ipv4::parse(target))h.ping(*dst,count,size,df,ttl,{},traffic);
        else if(!h.resolverAddress().isZero()){
            h.wireStacks();h.dns.server=h.resolverAddress();
            h.dns.lookup(target,RT_A,[&h,count,size,df,ttl,traffic](const DnsResolver::Result& r){
                if(auto a=r.address())h.ping(*a,count,size,df,ttl,{},traffic);else if(h.log)h.log(r.message());
            });
        }else return "Неверный адрес: "+target+"\n";
        return "";
    }
    if ((cmd == "tracert" || cmd == "traceroute") && words.size() >= 2) {
        auto dst = Ipv4::parse(words[1]);
        if (!dst) return "Неверный адрес: " + words[1] + "\n";
        h.traceroute(*dst);
        return "";
    }
    if(cmd=="dnsstat"){
        if(!h.dnsServerOn)return "Служба DNS выключена. Запустите её на сервере.\n";
        if(words.size()==1)return h.dnsServer.report();
        if(words.size()==2&&words[1]=="-flush"){
            h.dnsServer.clearRecords();return "Кэш DNS-сервера очищен.\n";
        }
        return "dnsstat [-flush]\n";
    }
    if(cmd=="nslookup"){
        const std::string usage="nslookup [-type=A|AAAA|CNAME|NS|MX|SRV|TXT|PTR|SOA] [-vc] [-norecurse] <имя или IPv4> [DNS-сервер]\n";
        if(words.size()<2)return usage;
        auto ns=h.resolverAddress();std::string name;uint16_t type=RT_A;bool direct=false,explicitType=false,manual=false,recurse=true;
        for(size_t i=1;i<words.size();++i){
            auto word=words[i];auto lower=dnsCanonical(word);
            if(lower=="-vc"||lower=="-tcp")direct=true;
            else if(lower=="-norecurse"||lower=="-norec")recurse=false;
            else if(lower.rfind("-type=",0)==0||lower.rfind("-q=",0)==0){
                type=dnsType(lower.substr(lower.find('=')+1));if(!type||type==RT_OPT)return usage;
                explicitType=true;
            }else if(word[0]=='-')return usage;
            else if(name.empty())name=word;
            else if(!manual){
                auto ip=Ipv4::parse(word);if(!ip||!ip->v||ip->octet(0)>=224)return usage;
                ns=*ip;manual=true;
            }else return usage;
        }
        if(name!="."&&!dnsValid(name))return usage;
        if(!ns.v)return "DNS-сервер не задан. Укажите его в настройках IPv4 или после имени.\n";
        if(auto ip=Ipv4::parse(name);ip&&(!explicitType||type==RT_PTR)){
            type=RT_PTR;
            name=std::to_string(ip->octet(3))+"."+std::to_string(ip->octet(2))+"."+
                std::to_string(ip->octet(1))+"."+std::to_string(ip->octet(0))+".in-addr.arpa";
        }
        h.wireStacks();h.dns.server=ns;
        h.dns.lookup(name,type,[&h,name,ns,type](const DnsResolver::Result& answer){
            if(!h.log)return;
            std::string line="Сервер:  "+ns.str()+(answer.tcp?"  TCP/53":"  UDP/53")+"\nИмя:    "+name+"   "+dnsType(type);
            for(auto& rr:answer.records)
                line+="\n"+std::string(rr.type==RT_A?"Address:  ":dnsType(rr.type)+"  ")+rr.text()+"   TTL "+std::to_string(rr.ttl)+" с";
            if(answer.status!="NOERROR")line+="\n"+answer.message();
            h.log(line);
        },direct,false,recurse);
        h.dns.server=h.resolverAddress();
        return "";
    }
    if(cmd=="ipconfig"&&words.size()==2&&words[1]=="/displaydns")return h.dns.display();
    if(cmd=="ipconfig"&&words.size()==2&&words[1]=="/flushdns"){h.dns.cache.clear();return "Кэш DNS очищен.\n";}
    if (cmd == "ipconfig" && words.size() >= 2 && (words[1] == "/renew" || words[1] == "/release")) {
        auto i=words.size()>2?h.adapterIndex(words[2]):0;
        if(i<0||words.size()>3)return "Укажите имя карты, например eth1. Список покажет ipconfig.\n";
        if(words[1]=="/release"){
            if(!h.dhcpRelease(i))return "На этой карте нет действующей аренды DHCP.\n";
            return h.nic(i).name+" / адрес освобождён. Для нового запроса введите ipconfig /renew "+h.nic(i).name+".\n";
        }
        auto& a=h.adapter(i);
        if(a.dhcpClientOn&&a.dhcpClient.usable()){a.dhcpClient.renew();return "";}
        if(a.dhcpClientOn&&a.dhcpClient.state==DhcpClient::State::Probing)
            return "Проверка адреса уже идёт. Статус покажет ipconfig.\n";
        if(a.dhcpClientOn&&a.dhcpClient.state==DhcpClient::State::Declined)
            return "Обнаружен конфликт адреса. Повторный запрос запустится автоматически.\n";
        h.dhcpStart(i);
        return "";
    }
    if(cmd=="route"&&words.size()==3&&words[1]=="get"){
        auto dst=Ipv4::parse(words[2]);if(!dst)return "Укажите адрес IPv4.\n";
        int i=h.egress(*dst);if(i<0)return "Нет маршрута до "+dst->str()+"\n";
        auto& iface=h.adapter(i);
        auto hop=iface.route(*dst).second;
        return dst->str()+(hop==*dst?" напрямую":" через "+hop.str())+
            " dev "+h.nic(i).name+" src "+iface.ip.str()+" metric "+std::to_string(iface.metric)+"\n";
    }
    if(cmd=="route"&&words.size()==2&&words[1]=="print"){
        std::string out="Сеть             Шлюз           Порт   Метрика\n";
        for(int i=0;i<h.adapterCount();++i){
            auto& a=h.adapter(i);if(!a.ip.v||!h.carrier(h.nic(i)))continue;
            auto col="   "+h.nic(i).name+"    "+std::to_string(a.metric)+"\n";
            out+=Ipv4(a.ip.v&a.mask.v).str()+"/"+std::to_string(a.prefixLen)+"   on-link"+col;
            if(a.dhcpClientOn&&a.dhcpClient.usable()&&!a.dhcpClient.routes.empty()){
                for(auto& row:a.dhcpClient.routes)
                    out+=row.network.str()+"/"+std::to_string(row.bits)+"   "+(row.gateway.v?row.gateway.str():"on-link")+"   DHCP"+col;
            }else if(a.gateway.v)out+="0.0.0.0/0   "+a.gateway.str()+col;
        }
        return out;
    }
    if (cmd == "ipconfig") {
        std::string out = "\nНастройка протокола IP\n";
        for(int i=0;i<h.adapterCount();++i){
            auto& a=h.adapter(i);auto& port=h.nic(i);
            out+="\n"+port.name+"   "+(h.carrier(port)?"подключён":"нет связи")+"   "+port.mac.str()+"\n";
            out+="   IPv4-адрес       "+a.ip.str()+(a.dhcpClientOn?"   DHCP":"")+"\n";
            if(a.dhcpClientOn){
                auto& d=a.dhcpClient;
                auto seconds=[&](Ns t){return std::to_string(t>d.time()?(t-d.time()+SEC-1)/SEC:0);};
                if(d.usable()){
                    out+="   Сервер DHCP       "+d.serverId.str()+"   осталось "+seconds(d.leaseExpiry)+" с\n";
                    if(d.state!=DhcpClient::State::Bound)
                        out+=d.state==DhcpClient::State::Renewing?"   Продление у сервера (T1)\n":"   Продление у всех серверов (T2)\n";
                }else if(d.state==DhcpClient::State::Probing)
                    out+="   Проверка "+d.offered.str()+"   отправлено проб ARP "+std::to_string(d.probes)+" из 3\n";
                else if(d.state!=DhcpClient::State::Idle){
                    out+=d.state==DhcpClient::State::Selecting?"   Поиск сервера DHCP":d.state==DhcpClient::State::Declined?
                        "   Адрес занят":"   Ожидание подтверждения DHCP";
                    out+="   повтор через "+seconds(d.retryAt)+" с\n";
                }
            }
            out+="   Маска подсети    "+a.mask.str()+"\n";
            out+="   Основной шлюз    "+(a.gateway.v?a.gateway.str():"нет")+"\n";
            out+="   DNS-сервер       "+(a.dnsServerAddr.v?a.dnsServerAddr.str():"нет")+"\n";
        }
        return out;
    }
    if(cmd=="ip"&&h.kind==Node::Kind::Server&&
       (words.size()==2||(words.size()==3&&words[2]=="show"))&&words[1]=="neigh"){
        std::string out;
        const char* labels[]={"REACHABLE","STALE","DELAY","PROBE"};
        for(int i=0;i<h.adapterCount();++i){
            auto& nic=h.adapter(i);
            for(const auto& [ip,row]:nic.arpCache){
                if(h.eng&&!row.alive(h.eng->now()))continue;
                out+=ip.str()+" dev "+h.nic(i).name+" lladdr "+row.mac.str()+" "+
                     labels[h.neighborState(i,row)]+"\n";
            }
            for(const auto& pending:nic.arpPending)
                out+=pending.first.str()+" dev "+h.nic(i).name+" INCOMPLETE\n";
        }
        return out.empty()?"Таблица соседей пуста.\n":out;
    }
    if (cmd == "arp" && words.size() >= 2 && words[1] == "-a") {
        std::string out="\nIPv4            MAC                Интерфейс\n";
        for(int i=0;i<h.adapterCount();++i)for(auto& [ip,e]:h.adapter(i).arpCache)
            if(!h.eng||e.alive(h.eng->now()))out+="  "+ip.str()+"   "+e.mac.str()+"   "+h.nic(i).name+"\n";
        return out;
    }
    return "\"" + cmd + "\" не является командой. Введите ping, ipconfig, arp -a\n";
}

} // namespace net

namespace net {

// ---------------- командный набор маршрутизатора ----------------
inline void setupBaseRouterCli(Cli& cli, Router& r) {
    using V = const std::vector<std::string>;

    cli.add({"configure","terminal"}, "перейти в режим конфигурации",
        [](V&, Cli& c) -> std::string {
            if (c.mode != Cli::Mode::PrivExec) return std::string("% Команда доступна только из привилегированного режима\n");
            c.mode = Cli::Mode::Config;
            return "Введите команды конфигурации, по одной в строке. Конец — Ctrl+Z или end\n";
        });
    cli.add({"interface","<имя>"}, "настроить интерфейс (Gi0/0, ...)",
        [&r](V& args, Cli& c) -> std::string {
            if (args.size() < 2) return std::string("% Неполная команда\n");
            Port* p = nullptr;
            for (auto& pp : r.ports)
                if (startsWith(pp->name, args[1]) || pp->name == args[1]) { p = pp.get(); break; }
            if (!p) return "% Нет такого интерфейса: " + args[1] + "\n";
            c.configIfIndex = r.ifIndexOf(*p);
            c.mode = Cli::Mode::ConfigIf;
            return "";
        });
    cli.add({"ip","address","<адрес>","<маска>"}, "задать IPv4-адрес интерфейса",
        [&r](V& args, Cli& c) -> std::string {
            if (c.mode != Cli::Mode::ConfigIf || c.configIfIndex < 0)
                return std::string("% Эта команда доступна в режиме интерфейса\n");
            bool no = !args.empty() && args[0] == "no";
            if(r.ifaces[c.configIfIndex].gre)return "% Измените адрес в параметрах GRE или командой tunnel <номер> routed-gre.\n";
            if (no) {
                r.setIp(c.configIfIndex, Ipv4(), 0);
                return "";
            }
            if (args.size() < 4) return std::string("% Неполная команда\n");
            auto ip = Ipv4::parse(args[2]);
            auto mask = Ipv4::parse(args[3]);
            if (!ip || !mask) return "% Неверный адрес или маска\n";
            int prefix = 0;
            uint32_t m = mask->v;
            while (m & 0x80000000u) { prefix++; m <<= 1; }
            if (m != 0) return "% Некорректная маска (биты идут не подряд)\n";
            // как в жизни: нельзя адрес сети или broadcast
            uint32_t netPart = ip->v & mask->v;
            if (ip->v == netPart && prefix<31) return "% Адрес сети нельзя назначить интерфейсу\n";
            if ((ip->v & ~mask->v) == (~mask->v & 0xffffffffu) && prefix < 31)
                return std::string("% Широковещательный адрес нельзя назначить интерфейсу\n");
            if(r.ifaces[c.configIfIndex].loopback&&prefix!=32)return "% Для Loopback задайте маску 255.255.255.255 (/32).\n";
            if(!prefix||ip->isZero()||ip->octet(0)>=224)return "% Неверный адрес интерфейса\n";
            if(!ip->octet(0)||ip->octet(0)==127)return "% Неверный адрес интерфейса\n";
            for(size_t i=0;i<r.ifaces.size();++i){
                auto& iface=r.ifaces[i];
                if(int(i)==c.configIfIndex||!iface.ip.v||iface.vrf!=r.ifaces[c.configIfIndex].vrf)continue;
                if(!((iface.ip.v^ip->v)&maskBits(std::min(prefix,iface.prefixLen))))
                    return "% Сеть пересекается с сетью интерфейса "+r.ports[i]->name+"\n";
            }
            r.setIp(c.configIfIndex,*ip,prefix);r.restartRouting();
            return "";
        });
    cli.add({"shutdown"}, "выключить интерфейс",
        [&r](V& args, Cli& c) -> std::string {
            if (c.mode != Cli::Mode::ConfigIf || c.configIfIndex < 0) return std::string("% Режим интерфейса\n");
            bool no = !args.empty() && args[0] == "no";
            r.ports[c.configIfIndex]->up = no; r.restartRouting();
            return "";
        }, true, (1 << (int)Cli::Mode::ConfigIf));
    cli.add({"ip","route","<сеть>","<маска>","<next-hop>"}, "статический маршрут",
        [&r](V& args, Cli&) -> std::string {
            if (args.size() < 5) return std::string("% Неполная команда\n");
            bool no = args[0] == "no";
            int off = no ? 1 : 0;
            auto netw = Ipv4::parse(args[2 + off]);
            auto mask = Ipv4::parse(args[3 + off]);
            auto nh   = Ipv4::parse(args[4 + off]);
            if (!netw || !mask || !nh) return "% Неверный адрес\n";
            int prefix = 0; uint32_t m = mask->v;
            while (m & 0x80000000u) { prefix++; m <<= 1; }
            if(m || (netw->v&~mask->v) || nh->isZero())return "% Проверьте адрес сети, маску и следующий узел\n";
            if (no) {
                auto& v = r.staticRoutes;
                v.erase(std::remove_if(v.begin(), v.end(), [&](const Route& rt) {
                    return rt.net == *netw && rt.mask == *mask && rt.nextHop == *nh;
                }), v.end());
                return std::string();
            }
            r.addStaticRoute(*netw, prefix, *nh);
            return std::string();
        }, true);
    cli.add({"hostname","<имя>"}, "изменить имя устройства",
        [&r](V& args, Cli& c) -> std::string {
            if (args.size() < 2) return std::string("% Неполная команда\n");
            if(args[1].size()>96)return "% Слишком длинное имя\n";
            r.hostname = args[1];
            c.hostname = args[1];
            return std::string();
        });
    cli.add({"ping","<адрес>"}, "проверить доступность узла (5 эхо-запросов)",
        [&r](V& args, Cli&) -> std::string {
            if (args.size() < 2) return std::string("% Неполная команда\n");
            auto dst = Ipv4::parse(args[1]);
            if (!dst) return "% Неверный адрес: " + args[1] + "\n";
            r.ping(*dst);
            return std::string();
        });
    cli.add({"show","ip","route"}, "таблица маршрутизации",
        [&r](V&, Cli&) -> std::string { return r.routeTableStr(); });
    cli.add({"show","ip","interface","brief"}, "краткое состояние интерфейсов",
        [&r](V&, Cli&) -> std::string {
            std::string out = "Interface      IP-Address      Status\n";
            for (size_t i = 0; i < r.ports.size(); i++) {
                out += r.ports[i]->name;
                for (size_t k = r.ports[i]->name.size(); k < 15; k++) out += " ";
                std::string ips = r.ifaces[i].ip.isZero() ? "unassigned" : r.ifaces[i].ip.str();
                out += ips;
                for (size_t k = ips.size(); k < 16; k++) out += " ";
                out+=!r.ports[i]->up?"administratively down":r.online(int(i))?"up":"down";
                if(r.wan.count(int(i)))out+="  DHCP";
                out += "\n";
            }
            return out;
        });
    cli.add({"show","arp"}, "ARP-кэш",
        [&r](V&, Cli&) -> std::string {
            std::string out = "Protocol  Address           Hardware Addr    Interface\n";
            for (size_t i = 0; i < r.ifaces.size(); i++)
                for (auto& [ip, e] : r.ifaces[i].arp)
                    if(!r.eng||e.alive(r.eng->now(),ArpEntry::routerLifetime))out += "Internet  " + ip.str() + "      " + e.mac.str() + "   " + r.ports[i]->name + "\n";
            return out;
        });
    cli.add({"show","running-config"}, "текущая конфигурация",
        [&r](V&, Cli&) -> std::string {
            std::string out = "Building configuration...\n!\nhostname " + r.hostname + "\n!\n";
            for (size_t i = 0; i < r.ports.size(); i++) {
                out += "interface " + r.ports[i]->name + "\n";
                if(r.wan.count(int(i)))out+=" ip address dhcp\n";
                else if (!r.ifaces[i].ip.isZero())
                    out += " ip address " + r.ifaces[i].ip.str() + " " + r.ifaces[i].mask.str() + "\n";
                if (!r.ports[i]->up) out += " shutdown\n";
                out += "!\n";
            }
            for (auto& rt : r.staticRoutes)
                out += "ip route " + rt.net.str() + " " + rt.mask.str() + " " + rt.nextHop.str() + "\n";
            return out + "end\n";
        });
}

// ---------------- командный набор коммутатора ----------------
template<class S> inline void setupSwitchCli(Cli& cli, S& sw) {
    using V = const std::vector<std::string>;
    cli.add({"configure","terminal"}, "перейти в режим конфигурации",
        [](V&, Cli& c) -> std::string {
            if (c.mode != Cli::Mode::PrivExec) return std::string("% Только из привилегированного режима\n");
            c.mode = Cli::Mode::Config;
            return std::string();
        });
    cli.add({"hostname","<имя>"}, "изменить имя устройства",
        [&sw](V& args, Cli& c) -> std::string {
            if (args.size() < 2) return std::string("% Неполная команда\n");
            if(!c.config()||args[1].size()>96)return "% Проверьте режим и имя\n";
            sw.hostname = args[1];
            c.hostname = args[1];
            return std::string();
        });
    cli.add({"show","mac","address-table"}, "таблица MAC-адресов",
        [&sw](V&, Cli&) -> std::string { return sw.macTableStr(); });
    cli.add({"show","interfaces","status"}, "состояние портов",
        [&sw](V&, Cli&) -> std::string {
            std::string out = "Port      Status\n";
            for (auto& p : sw.ports)
                out += p->name + "    " + (p->up ? (p->link ? "connected" : "notconnect") : "disabled") + "\n";
            return out;
        });
    cli.add({"clear","mac","address-table"}, "очистить таблицу MAC-адресов",
        [&sw](V&, Cli&) -> std::string { sw.macTable.clear(); return std::string(); });
}

} // namespace net

#include "NetworkCli.h"
