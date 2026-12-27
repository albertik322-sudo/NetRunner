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
    enum class Mode { UserExec, PrivExec, Config, ConfigIf, Vlan, Dhcp, Acl, Rip, Ospf, Bgp, Eigrp };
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
        case Mode::Vlan:return hostname+"(config-vlan)#";
        case Mode::Dhcp:return hostname+"(dhcp-config)#";
        case Mode::Acl:return hostname+"(config-acl)#";
        case Mode::Rip:case Mode::Ospf:case Mode::Eigrp:case Mode::Bgp:return hostname+"(config-router)#";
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
            if (mode > Mode::Config) mode = Mode::Config;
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
inline std::string hostCommand(Host& h, const std::string& line) {
    auto words = splitWords(line);
    if (words.empty()) return "";
    std::string cmd = words[0];
    std::transform(cmd.begin(), cmd.end(), cmd.begin(), [](unsigned char ch){return std::tolower(ch);});
    if(cmd=="?"||cmd=="help")return "ipconfig  адрес и шлюз\nipconfig /renew [порт]  запросить адрес DHCP\nipconfig /release [порт]  освободить адрес DHCP\nroute print  подключённые сети и шлюзы\nroute get <IPv4>  проверить выбор интерфейса\nping <IP или имя>  проверить связь\ntracert <IP>  путь до узла\narp -a  соседи\nnslookup <имя>  запрос DNS\nntp <IPv4>  сверить время, time  статус\nsyslog <IPv4> <текст>  отправить в журнал\ntftp <IPv4> get|put <файл>\ndir  файлы, type <имя>  прочитать\n";
    if(cmd=="dir"||cmd=="ls")return h.services.disk.listing();
    if(cmd=="type"||cmd=="cat"){
        if(words.size()!=2||!h.services.disk.files.count(words[1]))return "Файл не найден. Список файлов: dir\n";
        return h.services.disk.files.at(words[1])+"\n";
    }
    if(cmd=="time"&&h.eng)return h.services.clock.status(h.eng->now());
    if(cmd=="ntp"||cmd=="syslog"||cmd=="tftp"){
        auto server=words.size()>1?Ipv4::parse(words[1]):std::nullopt;
        if(!server||!server->v||server->octet(0)>=224)return "После команды укажите IPv4 сервера.\n";
        if(!h.ip.v||!h.eng)return "Сначала настройте IPv4.\n";
        h.wireStacks();
        if(cmd=="ntp"){h.services.configureTime(0,*server);return "NTP: запрос времени.\n";}
        if(cmd=="syslog"){
            if(words.size()<3)return "syslog <IPv4> <сообщение>\n";
            std::string text=words[2];for(size_t i=3;i<words.size();++i)text+=" "+words[i];
            h.services.syslog(*server,text);return "Сообщение отправлено без подтверждения.\n";
        }
        if(words.size()!=4||(words[2]!="get"&&words[2]!="put"))return "tftp <IPv4> get|put <файл>\n";
        return h.services.transfer(*server,words[3],words[2]=="put");
    }
    if (cmd == "ping" && words.size() >= 2) {
        auto dst = Ipv4::parse(words[1]);
        if (!dst) {
            // может это имя — пробуем через DNS, как в жизни
            if (!h.resolverAddress().isZero()) {
                h.wireStacks();
                h.dns.server = h.resolverAddress();
                h.dns.resolve(words[1], [&h](std::optional<Ipv4> a) {
                    if (a) h.ping(*a); else if (h.log) h.log("DNS не вернул адрес");
                });
                return "";
            }
            return "Неверный адрес: " + words[1] + "\n";
        }
        h.ping(*dst);
        return "";
    }
    if ((cmd == "tracert" || cmd == "traceroute") && words.size() >= 2) {
        auto dst = Ipv4::parse(words[1]);
        if (!dst) return "Неверный адрес: " + words[1] + "\n";
        h.traceroute(*dst);
        return "";
    }
    if (cmd == "nslookup" && words.size() >= 2) {
        if (h.resolverAddress().isZero()) return "DNS-сервер не задан\n";
        h.wireStacks();
        h.dns.server = h.resolverAddress();
        std::string name = words[1];
        h.dns.resolve(name, [&h, name](std::optional<Ipv4> a) {
            if (!h.log) return;
            if (a) h.log("Сервер:  " + h.resolverAddress().str() + "\nИмя:    " + name +
                         "\nAddress:  " + a->str());
            else h.log("*** " + name + ": не найден (NXDOMAIN)");
        });
        return "";
    }
    if (cmd == "ipconfig" && words.size() >= 2 && (words[1] == "/renew" || words[1] == "/release")) {
        auto i=words.size()>2?h.adapterIndex(words[2]):0;
        if(i<0||words.size()>3)return "Укажите имя карты, например eth1. Список покажет ipconfig.\n";
        if(words[1]=="/release"){
            if(!h.dhcpRelease(i))return "На этой карте нет действующей аренды DHCP.\n";
            return h.nic(i).name+" / адрес освобождён. Для нового запроса введите ipconfig /renew "+h.nic(i).name+".\n";
        }
        h.dhcpStart(i);
        return "";
    }
    if(cmd=="route"&&words.size()==3&&words[1]=="get"){
        auto dst=Ipv4::parse(words[2]);if(!dst)return "Укажите адрес IPv4.\n";
        int i=h.egress(*dst);if(i<0)return "Нет маршрута до "+dst->str()+"\n";
        auto& iface=h.adapter(i);
        return dst->str()+(iface.subnet(*dst)?" напрямую":" через "+iface.gateway.str())+
            " dev "+h.nic(i).name+" src "+iface.ip.str()+" metric "+std::to_string(iface.metric)+"\n";
    }
    if(cmd=="route"&&words.size()==2&&words[1]=="print"){
        std::string out="Сеть             Шлюз           Порт   Метрика\n";
        for(int i=0;i<h.adapterCount();++i){
            auto& a=h.adapter(i);if(!a.ip.v||!h.carrier(h.nic(i)))continue;
            auto col="   "+h.nic(i).name+"    "+std::to_string(a.metric)+"\n";
            out+=Ipv4(a.ip.v&a.mask.v).str()+"/"+std::to_string(a.prefixLen)+"   on-link"+col;
            if(a.gateway.v)out+="0.0.0.0/0   "+a.gateway.str()+col;
        }
        return out;
    }
    if (cmd == "ipconfig") {
        std::string out = "\nНастройка протокола IP\n";
        for(int i=0;i<h.adapterCount();++i){
            auto& a=h.adapter(i);auto& port=h.nic(i);
            out+="\n"+port.name+"   "+(h.carrier(port)?"подключён":"нет связи")+"   "+port.mac.str()+"\n";
            out+="   IPv4-адрес       "+a.ip.str()+(a.dhcpClientOn?"   DHCP":"")+"\n";
            out+="   Маска подсети    "+a.mask.str()+"\n";
            out+="   Основной шлюз    "+(a.gateway.v?a.gateway.str():"нет")+"\n";
            out+="   DNS-сервер       "+(a.dnsServerAddr.v?a.dnsServerAddr.str():"нет")+"\n";
        }
        return out;
    }
    if (cmd == "arp" && words.size() >= 2 && words[1] == "-a") {
        std::string out="\nIPv4            MAC                Интерфейс\n";
        for(int i=0;i<h.adapterCount();++i)for(auto& [ip,e]:h.adapter(i).arpCache)
            out+="  "+ip.str()+"   "+e.mac.str()+"   "+h.nic(i).name+"\n";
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
                out += "\n";
            }
            return out;
        });
    cli.add({"show","arp"}, "ARP-кэш",
        [&r](V&, Cli&) -> std::string {
            std::string out = "Protocol  Address           Hardware Addr    Interface\n";
            for (size_t i = 0; i < r.ifaces.size(); i++)
                for (auto& [ip, e] : r.ifaces[i].arp)
                    out += "Internet  " + ip.str() + "      " + e.mac.str() + "   " + r.ports[i]->name + "\n";
            return out;
        });
    cli.add({"show","running-config"}, "текущая конфигурация",
        [&r](V&, Cli&) -> std::string {
            std::string out = "Building configuration...\n!\nhostname " + r.hostname + "\n!\n";
            for (size_t i = 0; i < r.ports.size(); i++) {
                out += "interface " + r.ports[i]->name + "\n";
                if (!r.ifaces[i].ip.isZero())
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
