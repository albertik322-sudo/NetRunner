#include "Glossary.h"
#include <QCoreApplication>
#include <QSet>
#include <iostream>

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    Glossary dictionary(TEST_TERMS);
    auto entries = dictionary.entries();
    int errors = 0, checks = 0;
    auto expect = [&](bool pass, QString name) {
        ++checks;
        if(!pass) { ++errors; qWarning().noquote()<<"glossary"<<name; }
    };
    expect(entries.size() >= 253,QString::number(entries.size()));
    auto parse = [&](const QString& text) {
        QStringList words;
        for(auto span : dictionary.spans(text)){
            auto fields = span.toMap();
            auto start=fields["start"].toInt(),end=fields["end"].toInt();
            QString key=entries.at(fields["index"].toInt()).toMap()["key"].toString();
            words << key + "/" + text.mid(start,end-start);
        }
        return words;
    };
    QSet<QString> keys;
    for(auto raw:entries) {
        auto term = raw.toMap();
        QString key=term["key"].toString(), name=term["name"].toString();
        expect(!keys.contains(key),key);
        keys.insert(key);
        for(QString field:{"name","english","meaning","example","aliases","life"})
            expect(!term[field].toString().isEmpty(),key+" "+field);
        auto note = term["life"].toString();
        expect(note.size() >= 20 && note.size() <= 180,key+" everyday example size");
        if(key=="arp")expect(note.contains("класс"),key+" beginner analogy");
        for(auto alias:term["aliases"].toString().split(',',Qt::SkipEmptyParts)){
            alias=alias.trimmed();
            if(alias.endsWith('*'))alias.chop(1);
            auto words=parse(alias);
            expect(words==QStringList{key+"/"+alias},key+" alias "+alias+" => "+words.join(", "));
        }
        auto parsed = parse(name);
        expect(parsed==QStringList{key+"/"+name},name+" => "+parsed.join(", "));
    }
    auto check=[&](QString text,QStringList wanted){
        auto parsed=parse(text);expect(parsed==wanted,text+" => "+parsed.join(", "));
    };
    check("портфель, пропорция, спорт, ARPA, IPsec2, arpTable, help_me, nslookups",{});
    check("🔬 На маршрутизаторе проверьте маску подсети и ШЛЮЗ.",
          {"router/маршрутизаторе","mask/маску подсети","gateway/ШЛЮЗ"});
    check("IPv4, IPv4-адрес. MAC‑адреса.", {"ipv4/IPv4","ipaddress/IPv4-адрес","mac/MAC‑адреса"});
    check("сеть СЕТИ\nсети сетью",{"network/сеть","network/СЕТИ","network/сети","network/сетью"});
    check("DNS? ping, TCP/IP, ICMP",{"dns/DNS","ping/ping","tcpip/TCP/IP","icmp/ICMP"});
    check("EIRP, QPSK, CCA и тепловой шум.",{"eirp/EIRP","qpsk/QPSK","cca/CCA","thermal/тепловой шум"});
    check("Дифракция у края зоны Френеля",{"diffraction/Дифракция","fresnel/зоны Френеля"});
    check("Срез поля, прямой луч, радиоэхо, эхо, эхо-запрос.",
          {"rfcut/Срез поля","directray/прямой луч","radioecho/радиоэхо","radioecho/эхо","echo/эхо-запрос"});
    check("OFDM, поднесущие, PHY и запас обратной линии.",
          {"ofdm/OFDM","subcarrier/поднесущие","phy_rate/PHY","uplinkmargin/запас обратной линии"});
    check("🛰️ Wi‑Fi, Wi‐Fi, WI–FI",{"wifi/Wi‑Fi","wifi/Wi‐Fi","wifi/WI–FI"});
    check("маска\t  подсети",{"mask/маска\t  подсети"});
    check("𐐷DNS DNS𐐷 🔌DNS",{"dns/DNS"});
    check("маска\u00a0подсети",{"mask/маска\u00a0подсети"});
    auto paragraph=QString("ARP ").repeated(2000);
    auto hits=parse(paragraph);
    expect(hits.size()==1500&&hits.first()=="arp/ARP"&&hits.last()=="arp/ARP","limit long passages");
    std::cout << entries.size() << " terms, " << checks << " checks, " << errors << " errors\n";
    return errors ? 1:0;
}
