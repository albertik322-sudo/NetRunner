// Dns.h -- DNS по RFC 1035: настоящий формат сообщений, сжатие имён,
// резолвер с рекурсивными запросами и кэшем по TTL, авторитетный сервер
// с зоной (A, AAAA, CNAME, PTR, MX, NS, SOA записи).
#pragma once
#include "Types.h"
#include "Frame.h"
#include <map>
#include <vector>
#include <optional>
#include <string>

namespace net {

constexpr uint16_t DNS_PORT = 53;
constexpr uint16_t RT_A = 1, RT_NS = 2, RT_CNAME = 5, RT_SOA = 6, RT_PTR = 12,
                   RT_MX = 15, RT_AAAA = 28, RT_ANY = 255;
constexpr uint16_t RC_IN = 1;

// кодирование имени в wire-формат: метки с длинами, нулевой октет в конце
inline void dnsWriteName(std::vector<uint8_t>& out, const std::string& name) {
    size_t start = 0;
    std::string n = name;
    if (!n.empty() && n.back() == '.') n.pop_back();
    if (n.empty()) { out.push_back(0); return; }
    while (true) {
        size_t dot = n.find('.', start);
        std::string label = dot == std::string::npos ? n.substr(start) : n.substr(start, dot - start);
        out.push_back(uint8_t(label.size()));
        out.insert(out.end(), label.begin(), label.end());
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    out.push_back(0);
}

// чтение имени с поддержкой сжатия (указатели 0xc0)
inline std::optional<std::string> dnsReadName(const uint8_t* pkt, size_t len, size_t& pos) {
    std::string name;
    size_t p = pos;
    bool jumped = false;
    size_t endPos = pos;
    int hops = 0;
    while (true) {
        if (p >= len || ++hops > 32) return std::nullopt;
        uint8_t l = pkt[p];
        if (l == 0) {
            if (!jumped) endPos = p + 1;
            pos = endPos;
            if (!name.empty() && name.back() == '.') name.pop_back();
            return name;
        }
        if ((l & 0xc0) == 0xc0) {
            if (p + 1 >= len) return std::nullopt;
            if (!jumped) endPos = p + 2;
            p = ((l & 0x3f) << 8) | pkt[p + 1];
            jumped = true;
            continue;
        }
        if (p + 1 + l > len) return std::nullopt;
        name.append((const char*)pkt + p + 1, l);
        name.push_back('.');
        p += 1 + l;
        if (!jumped) endPos = p;
    }
}

struct DnsMsg {
    uint16_t id = 0;
    bool qr = false;         // 0 = query, 1 = response
    uint8_t opcode = 0;
    bool aa = false;         // авторитетный ответ
    bool tc = false, rd = false, ra = false;
    uint8_t rcode = 0;       // 0 = no error, 3 = NXDOMAIN
    struct Question {
        std::string name;
        uint16_t type = RT_A, qclass = RC_IN;
    };
    struct Record {
        std::string name;
        uint16_t type = RT_A, rclass = RC_IN;
        uint32_t ttl = 3600;
        std::vector<uint8_t> rdata;
    };
    std::vector<Question> questions;
    std::vector<Record> answers, authorities, additionals;

    void write(std::vector<uint8_t>& out) const {
        out.resize(12, 0);
        wr16(&out[0], id);
        uint16_t flags = (qr ? 0x8000 : 0) | uint16_t(opcode << 11) | (aa ? 0x0400 : 0) |
                         (tc ? 0x0200 : 0) | (rd ? 0x0100 : 0) | (ra ? 0x0080 : 0) | rcode;
        wr16(&out[2], flags);
        wr16(&out[4], uint16_t(questions.size()));
        wr16(&out[6], uint16_t(answers.size()));
        wr16(&out[8], uint16_t(authorities.size()));
        wr16(&out[10], uint16_t(additionals.size()));
        for (auto& q : questions) {
            dnsWriteName(out, q.name);
            out.push_back(uint8_t(q.type >> 8)); out.push_back(uint8_t(q.type));
            out.push_back(uint8_t(q.qclass >> 8)); out.push_back(uint8_t(q.qclass));
        }
        auto wrRec = [&](const Record& r) {
            dnsWriteName(out, r.name);
            out.push_back(uint8_t(r.type >> 8)); out.push_back(uint8_t(r.type));
            out.push_back(uint8_t(r.rclass >> 8)); out.push_back(uint8_t(r.rclass));
            size_t ttlPos = out.size();
            out.insert(out.end(), {uint8_t(r.ttl >> 24), uint8_t(r.ttl >> 16), uint8_t(r.ttl >> 8), uint8_t(r.ttl)});
            (void)ttlPos;
            out.push_back(uint8_t(r.rdata.size() >> 8)); out.push_back(uint8_t(r.rdata.size()));
            out.insert(out.end(), r.rdata.begin(), r.rdata.end());
        };
        for (auto& r : answers) wrRec(r);
        for (auto& r : authorities) wrRec(r);
        for (auto& r : additionals) wrRec(r);
    }

    static std::optional<DnsMsg> parse(const uint8_t* p, size_t len) {
        if (len < 12) return std::nullopt;
        DnsMsg m;
        m.id = rd16(p);
        uint16_t flags = rd16(p + 2);
        m.qr = flags & 0x8000;
        m.opcode = (flags >> 11) & 0xf;
        m.aa = flags & 0x0400;
        m.tc = flags & 0x0200;
        m.rd = flags & 0x0100;
        m.ra = flags & 0x0080;
        m.rcode = flags & 0xf;
        uint16_t qd = rd16(p + 4), an = rd16(p + 6), ns = rd16(p + 8), ar = rd16(p + 10);
        size_t pos = 12;
        for (int i = 0; i < qd; i++) {
            auto nm = dnsReadName(p, len, pos);
            if (!nm || pos + 4 > len) return std::nullopt;
            DnsMsg::Question q;
            q.name = *nm;
            q.type = rd16(p + pos); q.qclass = rd16(p + pos + 2);
            pos += 4;
            m.questions.push_back(q);
        }
        auto rdRec = [&](std::vector<DnsMsg::Record>& dst, int count) -> bool {
            for (int i = 0; i < count; i++) {
                auto nm = dnsReadName(p, len, pos);
                if (!nm || pos + 10 > len) return false;
                DnsMsg::Record r;
                r.name = *nm;
                r.type = rd16(p + pos); r.rclass = rd16(p + pos + 2);
                r.ttl = rd32(p + pos + 4);
                uint16_t rdlen = rd16(p + pos + 8);
                pos += 10;
                if (pos + rdlen > len) return false;
                r.rdata.assign(p + pos, p + pos + rdlen);
                pos += rdlen;
                dst.push_back(r);
            }
            return true;
        };
        if (!rdRec(m.answers, an)) return std::nullopt;
        if (!rdRec(m.authorities, ns)) return std::nullopt;
        if (!rdRec(m.additionals, ar)) return std::nullopt;
        return m;
    }
};

// ---------------- авторитетный DNS-сервер ----------------
struct DnsServer {
    struct Rr {
        std::string name;
        uint16_t type;
        uint32_t ttl = 3600;
        std::vector<uint8_t> rdata;
    };
    std::vector<Rr> zone;

    void addA(const std::string& name, Ipv4 ip, uint32_t ttl = 3600) {
        zone.push_back({name, RT_A, ttl, {ip.octet(0), ip.octet(1), ip.octet(2), ip.octet(3)}});
    }
    void addCname(const std::string& name, const std::string& target, uint32_t ttl = 3600) {
        std::vector<uint8_t> rd;
        dnsWriteName(rd, target);
        zone.push_back({name, RT_CNAME, ttl, rd});
    }
    void addPtr(const std::string& arpaName, const std::string& target, uint32_t ttl = 3600) {
        std::vector<uint8_t> rd;
        dnsWriteName(rd, target);
        zone.push_back({arpaName, RT_PTR, ttl, rd});
    }

    // ответить на запрос
    DnsMsg answer(const DnsMsg& q) {
        DnsMsg r;
        r.id = q.id;
        r.qr = true;
        r.rd = q.rd;
        r.ra = false; // мы авторитетный, рекурсии не даём
        r.questions = q.questions;
        bool found = false;
        for (auto& qq : q.questions) {
            for (auto& rr : zone) {
                if (rr.name == qq.name && (rr.type == qq.type || qq.type == RT_ANY)) {
                    DnsMsg::Record rec;
                    rec.name = rr.name; rec.type = rr.type; rec.ttl = rr.ttl; rec.rdata = rr.rdata;
                    r.answers.push_back(rec);
                    found = true;
                }
                // CNAME-цепочка: если нет точного типа, но есть CNAME — отдаём его
                else if (rr.name == qq.name && rr.type == RT_CNAME) {
                    DnsMsg::Record rec;
                    rec.name = rr.name; rec.type = rr.type; rec.ttl = rr.ttl; rec.rdata = rr.rdata;
                    r.answers.push_back(rec);
                    found = true;
                }
            }
        }
        for(size_t k=0;k<r.answers.size() && k<8;++k){
            const auto& alias=r.answers[k];
            if(alias.type!=RT_CNAME)continue;
            size_t pos=0;auto target=dnsReadName(alias.rdata.data(),alias.rdata.size(),pos);
            if(!target)continue;
            for(const auto& rr:zone)if(rr.name==*target && (rr.type==RT_A||rr.type==RT_CNAME)){
                DnsMsg::Record record;
                record.name=rr.name;record.type=rr.type;record.ttl=rr.ttl;record.rdata=rr.rdata;
                r.answers.push_back(record);
            }
        }
        if (!found) r.rcode = 3; // NXDOMAIN
        else r.aa = true;
        return r;
    }
};

// ---------------- резолвер хоста ----------------
// кэш с TTL, повторные запросы по таймауту, round-robin не нужен — один сервер
struct DnsResolver {
    Ipv4 server;
    struct CacheEntry {
        std::vector<uint8_t> rdata;
        uint16_t type;
        Ns expiresAt;
    };
    std::map<std::string, CacheEntry> cache; // "name|type" -> entry
    uint16_t nextId = 1;
    struct Pending {
        uint16_t id;
        std::string name;
        uint16_t type;
        int retries = 0;
        Ns due=0;
        std::function<void(std::optional<Ipv4>)> cb;
    };
    std::vector<Pending> pending;

    std::function<void(const std::vector<uint8_t>&, Ipv4 server)> sendQuery;
    std::function<Ns()> now;
    std::function<void(Ns)> reschedule;

    // разрешить имя асинхронно; cb получит адрес или nullopt
    void resolve(const std::string& name, std::function<void(std::optional<Ipv4>)> cb) {
        std::string key = name + "|1";
        if (now) {
            auto it = cache.find(key);
            if (it != cache.end() && it->second.expiresAt > now()) {
                if (it->second.rdata.size() == 4) {
                    cb(Ipv4(rd32(it->second.rdata.data())));
                    return;
                }
            }
        }
        Pending p;
        p.id = nextId++;
        p.name = name; p.type = RT_A; p.cb = cb;
        pending.push_back(p);
        sendFor(pending.back());
    }

    void sendFor(Pending& p) {
        DnsMsg q;
        q.id = p.id;
        q.rd = true;
        q.questions.push_back({p.name, p.type, RC_IN});
        std::vector<uint8_t> bytes;
        q.write(bytes);
        p.retries++;
        p.due=(now?now():0)+2*SEC;
        if (sendQuery) sendQuery(bytes, server);
        if (reschedule) reschedule(2 * SEC); // повтор через 2 с
    }

    // входящий ответ
    void handleResponse(const DnsMsg& msg) {
        for (auto it = pending.begin(); it != pending.end(); ++it) {
            if (it->id != msg.id) continue;
            std::optional<Ipv4> result;
            // ищем A-запись в ответе (в т.ч. по цепочке CNAME — упрощённо)
            for (auto& rec : msg.answers) {
                if (rec.type == RT_A && rec.rdata.size() == 4) {
                    result = Ipv4(rd32(rec.rdata.data()));
                    // кладём в кэш с TTL записи
                    if (now) {
                        cache[it->name + "|1"] = {rec.rdata, RT_A, now() + rec.ttl * SEC};
                    }
                    break;
                }
            }
            auto cb = it->cb;
            pending.erase(it);
            cb(result);
            return;
        }
    }

    // тик таймаутов
    void tick() {
        std::vector<Pending> expired;
        for(auto it=pending.begin();it!=pending.end();){
            if(now && it->due>now()){++it;continue;}
            if(it->retries<4){sendFor(*it);++it;}
            else {expired.push_back(std::move(*it));it=pending.erase(it);}
        }
        for(auto& p:expired)if(p.cb)p.cb(std::nullopt);
    }
};

} // namespace net
