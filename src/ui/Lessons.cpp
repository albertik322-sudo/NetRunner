#include "Bridge.h"
#include "GuardTrial.h"
#include "OspfWire.h"
#include "RadioProbe.h"
#include <QSet>
#include <QCryptographicHash>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <QFile>
#include <QJsonObject>
namespace {
Map rule(QString type,int id,QString value,QString label,QString hint,QString port=""){
    return {{"type",type},{"id",id},{"value",value},{"label",label},{"hint",hint},{"port",port}};
}
void pc(Network& n,int id,QString ip,QString gw="",QString dns=""){
    n.get(id)->configureHost({{"ip",ip},{"gateway",gw},{"dns",dns},{"prefix",24}});
}
void router(Network& n,int id,QString left,QString right){
    auto r=n.get(id)->router();
    r->setIp(0,address(left),24);r->setIp(1,address(right),24);
    r->ports[0]->up=r->ports[1]->up=true;
}
Map serverSettings(){
    return {{"dnsOn",true},{"zone","A lab.local 192.168.20.10\nCNAME www.lab.local lab.local"},{"http",true},
            {"page","<h2>Учебная сеть</h2><p>Запрос дошёл до сервера 192.168.20.10.</p><p>Откройте журнал и найдите запрос HTTP GET. Перед ним вы увидите установку соединения TCP.</p>"}};
}
Map demo(){
    Network n;n.title="Сеть учебного центра";
    n.add("pc",0,0);n.add("pc",0,250);n.add("switch",178,125);n.add("router",366,125);
    n.add("switch",554,125);n.add("server",732,0);n.add("laptop",732,250);
    pc(n,1,"192.168.10.11","192.168.10.1","192.168.20.10");
    pc(n,2,"192.168.10.12","192.168.10.1","192.168.20.10");
    pc(n,6,"192.168.20.10","192.168.20.1","192.168.20.10");
    pc(n,7,"192.168.20.11","192.168.20.1","192.168.20.10");
    router(n,4,"192.168.10.1","192.168.20.1");
    n.get(6)->services(serverSettings());
    n.link(1,"",3,"");n.link(2,"",3,"");n.link(3,"Gi0/1",4,"Gi0/0");
    n.link(4,"Gi0/1",5,"Gi0/1");n.link(5,"",6,"");n.link(5,"",7,"");
    n.note("Аудитория   /   192.168.10.0/24",-92,-116,0,355,465);
    n.note("Медиатека   /   192.168.20.0/24",469,-116,0,355,465);
    return n.snapshot();
}
#include "CourseGoals.inc"
#include "Exams.inc"
List builtins(){
    List list;
    list<<Map{{"name","Сеть учебного центра"},{"description","Две подсети, DNS и HTTP. Проверьте путь от ПК1 до Сервера6."},{"doc",demo()}};
    auto store=[&](Network& n,QString title,QString goal,QString theory,List rules,int waveLevel=0){
        n.title=title;
        int code=int(list.size());
        int level=code<=8||code==13||(code>=24&&code<=33)?1:code<=10||code==14||code==15||code==16||code==19||code==36||code==44?2:3;
        if(waveLevel)level=waveLevel;
        n.lesson={{"goal",goal},{"theory",theory},{"rules",rules},{"starter",n.snapshot()},
                  {"code",code},{"level",level},{"hintPrice",level==1?0:level==2?2:4}};
        if(waveLevel)n.lesson["wavePractice"]=true;
        const auto previous=QCryptographicHash::hash(QJsonDocument::fromVariant(n.lesson).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256);
        courseGoals(code,n.lesson);
        // Keep the exact pre-1.6 edition for migrating existing drafts.
        QByteArray prior;
        if(code==6||code==39||code==40){
            prior=QCryptographicHash::hash(QJsonDocument::fromVariant(n.lesson).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex();
            auto rows=n.lesson["rules"].toList();
            int idx=code==6?0:code==39?2:1;auto row=rows.at(idx).toMap();
            if(code==6){
                n.lesson["theory"]="Обмен DORA похож на выдачу ключа в гостинице. DISCOVER ищет стойку, OFFER предлагает свободный номер, REQUEST просит именно его, ACK подтверждает выдачу. ПК ещё проверит через ARP, не занял ли кто-то адрес вручную. До конца проверки у него нет рабочего IPv4.";
                row["hint"]="На ПК1 выберите автоматическую настройку DHCP и нажмите «Запросить адрес». Дождитесь трёх проб ARP и надписи «Аренда получена». В журнале сравните четыре сообщения DHCP.";
            }else if(code==39){
                // Model a real PMTUD black hole. The original GRE profile alone now recovers.
                n.get(5)->router()->ifaces.at(1).unreachables=false;
                auto task=n.lesson;n.lesson={};task["starter"]=n.snapshot();n.lesson=task;
                n.lesson["theory"]="Короткий ping помещается в туннель. Для больших сегментов каталога места не хватает, а R5 молчит. Сервер повторяет тот же размер. Сравните TCP SYN на входе и выходе R3, затем на R5 введите show ip traffic. Может ли R5 сообщить серверу об ограничении?";
                row["hint"]="На R3 откройте «Протоколы» → VPN → Tunnel1 → «Изменить» → «Параметры». Включите ограничение TCP MSS. Другой путь — на R5 в режиме настройки интерфейса Gi0/1 введите ip unreachables. Сервер получит сообщение ICMP и уменьшит пакеты сам.";
            }else{
                n.lesson["theory"]="ПК принимает первое предложение. DHCP Snooping блокирует ответы с недоверенных портов, но уже полученный адрес остаётся у клиента. Освободите его, запросите новый и проверьте журнал защиты.";
                row["hint"]="На ПК1 обновите IPv4 кнопкой «Запросить адрес». В терминале для смены сервера введите ipconfig /release, затем ipconfig /renew. Одна команда /renew продлевает текущую аренду.";
            }
            rows[idx]=row;n.lesson["rules"]=rows;
        }
        list<<Map{{"name",title},{"description",n.lesson["goal"]},{"level",level},{"previous",previous.toHex()},{"prior",prior},{"doc",n.snapshot()}};
    };
    auto ping=[](int a,int b){return rule("ping",a,QString::number(b),"Доставьте ping от узла "+QString::number(a)+" к узлу "+QString::number(b),"Проверьте оба направления. В терминале отправителя введите ping и IPv4 получателя.");};
    auto ip=[](int id,QString addr){return rule("inSubnet",id,"192.168.1.0/24","Выберите свободный адрес для ПК"+QString::number(id)+" из 192.168.1.0/24","Например, "+addr+" с префиксом 24. Адреса двух компьютеров должны различаться.");};
    {
        Network n;n.add("pc",0,0);n.add("pc",350,0);pc(n,1,"192.168.1.1");pc(n,2,"192.168.1.2");
        store(n,"Первый кабель","Соедините два компьютера и проверьте связь.","В одной подсети шлюз не требуется. ARP находит MAC соседа, затем ICMP проверяет путь туда и обратно.",
            {rule("link",1,"2","Соедините ПК1 и ПК2","Нажмите «Кабель», оставьте «Авто» и нажмите по очереди на оба ПК."),ping(1,2)});
    }
    {
        Network n;n.add("pc",0,0);n.add("pc",350,0);n.link(1,"",2,"");
        store(n,"Адреса в одной сети","Назначьте два адреса в сети 192.168.1.0/24.","Узлы с префиксом /24 сравнивают первые 24 бита адреса. Значения .0 и .255 здесь зарезервированы.",
            {ip(1,"192.168.1.10"),ip(2,"192.168.1.20"),ping(1,2)});
    }
    {
        Network n;n.add("pc",0,0);n.add("pc",440,0);n.add("switch",220,0);pc(n,1,"10.0.0.1");pc(n,2,"10.0.0.2");
        store(n,"Коммутация Ethernet","Подключите оба ПК к SW3. Посмотрите, как заполняется таблица MAC.","Коммутатор обучается на адресе отправителя. Неизвестный MAC он ищет рассылкой кадров в пределах VLAN.",
            {rule("link",1,"3","Подключите ПК1 к SW3","Выберите кабель и щёлкните ПК1, затем SW3."),rule("link",2,"3","Подключите ПК2 к SW3","Подключите второй ПК к свободному порту."),ping(1,2)});
    }
    {
        Network n;n.add("pc",0,0);n.add("pc",440,0);n.add("switch",220,0);pc(n,1,"10.0.0.1");pc(n,2,"10.0.0.2");
        n.link(1,"",3,"");n.link(2,"",3,"");
        store(n,"Отдельная VLAN","Переведите оба порта ПК в VLAN 20.","На порту Access кадры передаются без тега. Номер VLAN коммутатор определяет по входному порту.",
            {rule("vlan",3,"20","Назначьте Fa0/1 в VLAN 20","SW3 → Порты → Fa0/1 → Access → VLAN 20.","Fa0/1"),rule("vlan",3,"20","Назначьте Fa0/2 в VLAN 20","Во втором порту укажите тот же номер VLAN.","Fa0/2"),ping(1,2)});
    }
    {
        Network n;n.add("pc",0,0);n.add("pc",440,0);n.add("router",220,0);pc(n,1,"10.0.0.10","10.0.0.1");pc(n,2,"10.0.1.10","10.0.1.1");
        n.link(1,"",3,"");n.link(2,"",3,"");
        store(n,"Два шлюза","Соедините две подсети через R3.","Шлюз должен находиться в сети ПК. Для подключённых сетей статические маршруты не нужны.",
            {rule("interface",3,"10.0.0.1/24","Включите Gi0/0 с адресом 10.0.0.1/24","В портах R3 задайте IPv4 и включите Gi0/0.","Gi0/0"),rule("interface",3,"10.0.1.1/24","Включите Gi0/1 с адресом 10.0.1.1/24","Выберите второй порт, укажите адрес и примените.","Gi0/1"),ping(1,2)});
    }
    {
        Network n;n.add("pc",0,0);n.add("server",350,0);pc(n,2,"192.168.20.10");
        auto settings=serverSettings();settings.insert("dhcp",true);settings.insert("from","192.168.20.50");settings.insert("to","192.168.20.90");settings.insert("prefix",24);settings.insert("dns","192.168.20.10");
        n.get(2)->services(settings);n.link(1,"",2,"");
        store(n,"Адрес от DHCP","Получите адрес из готового пула сервера.","Последовательность DORA видна в журнале. DISCOVER ищет сервер, OFFER предлагает адрес, REQUEST запрашивает его, ACK подтверждает аренду.",
            {rule("dhcp",1,"","Получите аренду на ПК1","В настройках ПК1 выберите DHCP и примените. В журнале выберите DHCP."),ping(1,2)});
    }
    for(bool web:{false,true}){
        Network n;n.add("pc",0,0);n.add("server",350,0);pc(n,1,"192.168.20.2","","192.168.20.10");pc(n,2,"192.168.20.10");
        auto svc=serverSettings();if(web)svc["http"]=false;else svc["zone"]="";
        n.get(2)->services(svc);n.link(1,"",2,"");
        if(web)store(n,"Страница по HTTP","Включите HTTP и откройте lab.local на ПК1.","Сначала DNS находит адрес. Затем TCP согласует соединение и доставляет запрос GET на порт 80.",
            {rule("http",1,"lab.local","Получите HTTP 200 от lab.local","Сервер2 → Службы → HTTP. На ПК1 откройте вкладку «Веб» и введите lab.local.")});
        else store(n,"Имена и DNS","Свяжите имя lab.local с адресом сервера.","Запись A хранит IPv4. Команда nslookup позволяет проверить ответ независимо от веб-сервера.",
            {rule("dns",1,"lab.local 192.168.20.10","Разрешите lab.local в 192.168.20.10","Сервер2 → Службы → DNS. Добавьте строку A lab.local 192.168.20.10 и примените.")});
    }
    for(int mode=0;mode<3;mode++){
        Network n;n.add("pc",0,0);n.add("server",600,0);n.add("router",200,0);n.add("router",400,0);
        pc(n,1,"10.0.0.10","10.0.0.1");pc(n,2,"10.0.2.10","10.0.2.1");
        router(n,3,"10.0.0.1","10.0.1.1");router(n,4,"10.0.1.2","10.0.2.1");
        n.link(1,"",3,"Gi0/0");n.link(3,"Gi0/1",4,"Gi0/0");n.link(4,"Gi0/1",2,"");
        if(mode==0)store(n,"Статические маршруты","Настройте дорогу к серверу и обратный маршрут.","Пакет уходит через следующий узел в подключённой сети. Ответу тоже нужен путь.",
            {rule("staticPath",3,"10.0.2.10/32","Добавьте статический путь на R3 к 10.0.2.10","Маршруты → сеть 10.0.2.0, префикс 24, следующий узел 10.0.1.2."),rule("staticPath",4,"10.0.0.10/32","Настройте статический путь на R4 к 10.0.0.10","Добавьте 10.0.0.0/24 через 10.0.1.1."),ping(1,2)});
        else{
            bool ospf=mode==2;QString proto=ospf?"OSPF":"RIPv2";
            QString help="В CLI каждого роутера по очереди введите:\nenable\nconfigure terminal\n"+QString(ospf?"router ospf 1\nnetwork 10.0.0.0 0.0.255.255 area 0":"router rip\nversion 2\nno auto-summary\nnetwork 10.0.0.0")+"\nend\nshow ip route";
            store(n,"Маршрутизация "+proto,"Научите R3 и R4 обмениваться маршрутами по "+proto+".",
                ospf?"Область 0 объединяет соседей. Роутеры обмениваются описаниями связей (LSA) и выбирают кратчайшие пути. После настройки обоих роутеров дайте им несколько секунд и повторите show ip route. Ищите строки с буквой O.":"RIPv2 выбирает путь по числу переходов. Метрика 16 означает недоступную сеть.",
                {rule(ospf?"ospf":"rip",3,"10.0.2.0/24","Получите маршрут на R3",help),rule(ospf?"ospf":"rip",4,"10.0.0.0/24","Получите обратный маршрут на R4",help),ping(1,2)});
        }
    }
    {
        Network n;n.add("pc",0,0);n.add("server",440,0);n.add("router",220,0);
        pc(n,1,"192.168.1.10","192.168.1.1");pc(n,2,"203.0.113.10");
        router(n,3,"192.168.1.1","203.0.113.1");n.link(1,"",3,"");n.link(2,"",3,"");
        store(n,"Трансляция адресов PAT","Дайте ПК доступ к серверу без обратного маршрута к частной сети.","ACL выбирает источники для NAT. PAT заменяет частный адрес адресом внешнего интерфейса и запоминает идентификатор ICMP.",
            {rule("nat",3,"","Создайте запись трансляции на R3","В CLI R3:\nenable\nconf t\naccess-list 1 permit 192.168.1.0 0.0.0.255\nint Gi0/0\nip nat inside\nint Gi0/1\nip nat outside\nexit\nip nat inside source list 1 interface Gi0/1 overload\nend"),ping(1,2)});
    }
#include "CampusLessons.inc"
#include "Beginner.inc"
#include "SiteLessons.inc"
#include "DefenseLessons.inc"
#include "InteriorLessons.inc"
#include "AddressLessons.inc"
#include "WaveLessons.inc"
    appendExams(list);
    return list;
}
const List& syllabus(){static const List items=builtins();return items;}
}
List Bridge::library()const{return syllabus();}

#include "WavePractice.inc"

QString Network::validateLesson(const Map& lesson){
    if(lesson.contains("exam")){
        // A saved exam may change the topology, never its five criteria.
        const auto item=syllabus().value(num(lesson,"code")).toMap();
        const auto expected=item.value("doc").toMap().value("lesson");
        if(!flag(item,"exam")||QJsonDocument::fromVariant(lesson)!=QJsonDocument::fromVariant(expected))
            return "Условия экзамена изменены. Откройте исходную работу в практикуме.";
        return {};
    }
    auto rules=lesson.value("rules").toList();
    if(str(lesson,"goal").isEmpty()||str(lesson,"goal").size()>1000||str(lesson,"theory").size()>5000||rules.isEmpty()||rules.size()>32)
        return "Укажите цель и от 1 до 32 проверок.";
    if(lesson.contains("starter")){
        auto start=lesson.value("starter").toMap();
        if(!Network::accepted(start)||!start.value("lesson").toMap().isEmpty())return "Проверьте исходную схему задания.";
    }
    int cost=num(lesson,"hintPrice",0);
    if(cost<0||cost>10)return "Цена подсказки должна быть от 0 до 10 баллов.";
    QSet<int> revealed;
    for(auto raw:lesson.value("used").toList()){
        bool ok=false;int index=raw.toInt(&ok);
        if(!ok||index<0||index>=rules.size()||revealed.contains(index))return "Неверный список открытых подсказок.";
        revealed.insert(index);
    }
    static const QSet<QString> kinds={"wave","poolSafe","eigrp","eigrpReserve","accessGuard","tunnel","bgpPeer","bgpRoute","publish","adapter","hsrp","gatewayFailover","lanBuild","inspect","staticPath","inSubnet","vlanGateway","loopGuard","secureWifi","wifi","signal","fixed","obstacle","band","clear","root","rapid","blocked","lacp","failover","vtp","dynamic","ntp","syslog","file","aclDrop","relay","abr","link","ip","ping","vlan","interface","route","dhcp","dns","http","ospf","rip","nat","gateway","power","trunk","deny"};
    QSet<int> seen;
    for(auto observation:lesson.value("inspected").toList()){
        const int i=QJsonValue::fromVariant(observation).toInt(-1);
        auto item=rules.value(i).toMap();
        if(i<0||i>=rules.size()||seen.contains(i)||(str(item,"type")!="inspect"&&!waveObservation(item)))
            return "Проверьте список наблюдений в задании.";
        seen.insert(i);
    }
    for(auto raw:rules){
        auto m=raw.toMap();auto k=str(m,"type");QString v=str(m,"value");
        if(k=="wave"&&(!flag(lesson,"wavePractice")||!waveCondition(v)||
           num(lesson,"code")<45||num(lesson,"code")>50||!lesson.contains("starter")||
           (num(m,"id")!=3&&!(num(lesson,"code")==48&&num(m,"id")==4))))
            return "Проверьте условие опыта с волнами.";
        if(k=="inspect"&&(v.isEmpty()||v.size()>24))return "Укажите протокол для разбора.";
        if(!kinds.contains(k)||(num(m,"id")<1&&k!="lanBuild")||str(m,"label").isEmpty()||str(m,"label").size()>500||str(m,"hint").size()>2000||v.size()>280)return "Укажите устройство и описание каждой проверки.";
        if((k=="link"||k=="ping"||k=="deny"||k=="failover"||k=="eigrpReserve"||k=="gatewayFailover"||k=="aclDrop"||k=="ntp"||k=="syslog")&&(num(m,"value")<1||num(m,"id")==num(m,"value")))return "Для связи нужен номер другого устройства.";
        if(k=="signal"&&!(num(m,"value",1)>=-100&&num(m,"value",1)<=-10))return "Укажите сигнал от −100 до −10 дБм.";
        if((k=="wifi"||k=="secureWifi")&&(v.isEmpty()||v.toUtf8().size()>32))return "Проверьте SSID.";
        if(k=="accessGuard"&&(str(m,"port").isEmpty()||!QStringList{"dhcp","source","dai","burst","bpdu"}.contains(v)))return "Укажите проверку защиты и клиентский порт.";
        if(k=="tunnel"&&(v.section(' ',0,0).toInt()<=0||(v.section(' ',1)!="secure"&&v.section(' ',1)!="any")))return "Укажите номер второй площадки и режим туннеля.";
        if(k=="publish"){
            auto fields=v.split(' ');if(fields.size()!=4||!address(fields[0]).v||!address(fields[2]).v||
              integer(fields[1].toStdString(),1,65535)<0||integer(fields[3].toStdString(),1,65535)<0)return "Укажите внешнюю и внутреннюю пары IPv4 и порта.";
        }
        if((k=="bgpPeer"||k=="bgpRoute")&&!bgp::unicast(address(str(m,"value"))))return "Укажите адрес для проверки BGP.";
        if(k=="hsrp"&&!address(str(m,"value")).v)return "Укажите виртуальный IP группы.";
        if(k=="lacp"&&(num(m,"value")<1||num(m,"value")>64))return "Укажите группу от 1 до 64.";
        if(k=="file"&&(v.section(' ',0,0).toInt()<=0||!VirtualFiles::valid(v.section(' ',1,1).toStdString())))return "Укажите номер сервера и файл.";
        if(k=="poolSafe"){
            auto parts=v.split(' ');
            if(parts.size()!=3||!address(parts[0]).v||!address(parts[1]).v||integer(parts[2].toStdString(),1,2048)<1)
                return "Укажите два адреса для исключения и необходимое число мест.";
        }
        if(k=="relay"&&!address(v).v)return "Укажите IPv4 сервера DHCP.";
        if((k=="hsrp"||k=="vlan"||k=="interface"||k=="trunk"||k=="blocked"||k=="dynamic"||k=="relay")&&str(m,"port").isEmpty())return "Укажите имя порта.";
        if(k=="vlan"&&(num(m,"value")<1||num(m,"value")>4094))return "Укажите VLAN от 1 до 4094.";
        if(k=="adapter"||k=="ip"||k=="inSubnet"||k=="staticPath"||k=="vlanGateway"||k=="interface"||k=="route"||k=="eigrp"||k=="ospf"||k=="rip"){
            auto parts=v.split('/');
            if(parts.size()!=2||!Ipv4::parse(parts[0].toStdString())||integer(parts[1].toStdString(),0,32)<0)return "Укажите адрес с префиксом, например 10.1.1.1/24.";
        }
        if(k=="vlanGateway"&&!(num(m,"port")>=1&&num(m,"port")<=4094))return "Укажите VLAN шлюза от 1 до 4094.";
        if(k=="gateway"&&!address(v).v)return "Укажите IPv4 шлюза.";
        if(k=="dns"&&(!address(v.section(' ',1,1)).v||v.section(' ',0,0).isEmpty()))return "Укажите имя и адрес через пробел.";
        if(k=="http"&&v.isEmpty())return "Укажите имя или адрес сайта.";
    }
    return {};
}
bool Bridge::assign(Map task){
    if(flag(net_->lesson,"exam")||task.contains("exam"))return fail("Условия экзамена нельзя менять.");
    if(!task.empty()){
        auto err=Network::validateLesson(task);if(!err.isEmpty())return fail(err);
        for(auto raw:task.value("rules").toList()){
            auto m=raw.toMap();auto d=net_->get(num(m,"id"));auto k=str(m,"type");
            if(k=="lanBuild")continue;
            if(!d)return fail("Нет такого устройства.");
            if(k!="vlanGateway"&&!str(m,"port").isEmpty()&&!d->node->port(str(m,"port").toStdString())&&!(k=="interface"&&d->router()&&str(m,"port").contains('.')))return fail("Проверьте имя порта на "+d->name()+".");
            if((k=="ping"||k=="deny"||k=="failover"||k=="eigrpReserve"||k=="gatewayFailover"||k=="aclDrop"||k=="syslog"||k=="ntp"||k=="link")&&!net_->get(num(m,"value")))return fail("Нет второго устройства с таким номером.");
            if((k=="wifi"||k=="secureWifi"||k=="signal")&&!d->radioClient())return fail("Выберите устройство с Wi-Fi.");
            if(k=="wave")return fail("Эта проверка относится к встроенному опыту с волнами.");
            if((k=="clear"||k=="band")&&d->type!="ap")return fail("Выберите точку доступа.");
            if((k=="adapter"||k=="ping"||k=="deny"||k=="failover"||k=="eigrpReserve"||k=="gatewayFailover"||k=="aclDrop"||k=="file"||k=="syslog"||k=="ntp"||k=="dns"||k=="http"||k=="ip"||k=="inSubnet"||k=="dhcp"||k=="gateway")&&!d->host())return fail("Для этой проверки нужен ПК или сервер.");
            if((k=="accessGuard"||k=="loopGuard"||k=="vlan"||k=="trunk"||k=="rapid"||k=="blocked"||k=="lacp"||k=="dynamic"||k=="vtp"||k=="root")&&d->type!="switch")return fail("Выберите коммутатор.");
            if((k=="poolSafe"||k=="tunnel"||k=="bgpPeer"||k=="bgpRoute"||k=="publish"||k=="hsrp"||k=="staticPath"||k=="vlanGateway"||k=="route"||k=="interface"||k=="abr"||k=="relay"||k=="nat"||k=="eigrp"||k=="ospf"||k=="rip")&&!d->router())return fail("Выберите маршрутизатор.");
        }
    }
    auto before=snapshot();
    if(!task.empty()){
        task.remove("inspected");
        auto start=before;start["lesson"]=Map{};task["starter"]=start;
        task.remove("code");task.remove("used");
    }
    net_->lesson=task;initial=snapshot();commit(before);emit progressChanged();return true;
}
#include "CourseChecks.inc"
#include "ExamChecks.inc"
// The grader only touches an isolated snapshot. Previews never mutate the
// live simulation, log attempts, or commit a grade in the background.
static List checkSnapshot(const Map& doc,int code,QString& error){
    const auto task=doc.value("lesson").toMap();
    List results;auto rules=task.value("rules").toList();if(rules.isEmpty())return {};
    Network trial;
    if(!trial.restore(doc)){error=trial.error;return {};}
    bool tree=false;
    for(auto& [_,c]:trial.cables)if(trial.get(c.a)->sw()&&trial.get(c.b)->sw())tree=true;
    int warmup=tree?42:5;
    // Probe only after a real lease and ARP conflict checking. Behind
    // classic STP the 4+8+16 s retry may precede the forwarding state.
    // Leave room for the next retry, backoff jitter and one DECLINE.
    for(auto& [_,device]:trial.devices)if(auto h=device.host();h&&h->powered)
        for(int i=0;i<h->adapterCount();++i)if(h->adapter(i).dhcpClientOn)
            warmup=std::max(warmup,tree?85:24);
    for(auto& [_,device]:trial.devices)if(auto r=device.router()){
        if(r->powered&&r->ospfId){
            // A neighbor can reach Full before either Router-LSA is due.
            // Leave time for the DR election and a second LSA interval at
            // the area border. Only the isolated copy advances here.
            int election=0;
            for(int i=0;i<int(r->ifaces.size());++i){
                if(!r->online(i)||r->ospfSilent(i)||!r->areaFor(i,r->ospfNetworks)||r->pointToPoint(i))continue;
                auto link=r->ports[r->physical(i)]->link;
                if(link&&link->end[0]&&link->end[1]&&
                   !dynamic_cast<Host*>(link->end[0]->owner)&&!dynamic_cast<Host*>(link->end[1]->owner))
                    election=std::max(election,std::min(120,int(r->ifaces[i].deadInterval)));
            }
            warmup=std::max(warmup,(tree?42:0)+election+2*ospf_wire::minInterval+2);
        }
        for(auto& [key,g]:r->standby){
            int elections=int((4*g.lifetimeNs()+g.periodNs()+SEC-1)/SEC);
            warmup=std::max(warmup,(tree?42:2)+elections);
        }
    }
    if(flag(task,"exam")&&code==53)warmup=std::max(warmup,100);
    if(!trial.engine.runUntil(warmup*SEC,300000)){error="Проверка превысила лимит событий. Проверьте петли и настройки.";return {};}
    if(flag(task,"exam"))return ExamChecks(trial,code,error).evaluate(doc,warmup);
    std::set<std::tuple<uint32_t,uint32_t,int>> blocked;
    for(auto& [_,device]:trial.devices)if(auto r=device.router()){
        r->deniedEcho=[&blocked](Ipv4 from,Ipv4 to,uint16_t id){blocked.emplace(from.v,to.v,id);};
    }
    CourseChecks plan(trial,code);
    plan.bind(rules);
    std::map<int,int> probes;
    std::map<int,bool> responses;
    int index=0;
    for(auto item:rules){
        auto rule=item.toMap();auto d=trial.get(num(rule,"id"));auto k=str(rule,"type"),v=str(rule,"value");
        int current=index++;
        if(plan.decisions.count(current)||!d||!d->node->powered||!d->host())continue;
        auto h=d->host();
        if(k=="file"&&code==19){
            // Only a previously matching file is eligible. Fetch it again
            // inside this trial to verify that TFTP can actually deliver it.
            auto name=v.section(' ',1).toStdString();
            h->services.disk.files.erase(name);
            h->wireStacks();
            h->services.transfer(plan.ip(2),name,false);
        }else if(k=="ntp"||k=="syslog"){
            auto target=trial.get(num(rule,"value"));
            if(!target||!target->host()||!target->host()->ip.v||!h->ip.v)continue;
            h->wireStacks();
            if(k=="ntp")h->services.configureTime(0,target->host()->ip);
            else h->services.syslog(target->host()->ip,"NetTracerCheck"+std::to_string(current));
        }else if(k=="ping"||k=="deny"||k=="aclDrop"){
            auto target=trial.get(num(rule,"value"));
            if(code==30&&target&&target->router()){
                probes[current]=h->nextIdent;h->ping(h->gateway,1);continue;
            }
            if(!target||!target->host()||!h->ip.v||!h->carrier(h->nic()))continue;
            int nic=code==29&&target->id==3?target->host()->dhcpPort:0;
            auto dest=target->host()->adapter(nic).ip;
            if(!dest.v||!target->host()->carrier(target->host()->nic(nic)))continue;
            if(h==target->host()||h->ip==dest||!target->node->powered)continue;
            probes[current]=h->nextIdent;h->ping(dest,1);
        }else if(k=="dns"&&h->resolverAddress().v){
            h->wireStacks();h->dns.server=h->resolverAddress();
            auto expected=address(v.section(' ',1,1));
            h->dns.resolve(v.section(' ',0,0).toLower().toStdString(),[&responses,current,expected](std::optional<Ipv4> ip){responses[current]=ip&&*ip==expected;});
        }else if(k=="http"){
            auto url=QUrl(v.contains("://")?v:"http://"+v);
            if(!url.isValid()||url.host().isEmpty()||url.scheme()!="http"||url.port(80)<1||url.port(80)>65535)continue;
            h->wireStacks();h->dns.server=h->resolverAddress();
            auto get=[&responses,current,h,url,expected=plan.webTarget[current]](std::optional<Ipv4> ip){
                if(!ip||(expected.v&&*ip!=expected))return;
                h->webGet(*ip,url.host().toStdString(),url.path().isEmpty()?"/":url.path().toStdString(),
                    [&responses,current](bool ok,const std::string& data){responses[current]=ok&&startsWith(data,"HTTP/1.1 200 ");},uint16_t(url.port(80)));
            };
            if(auto ip=Ipv4::parse(url.host().toStdString()))get(ip);
            else if(h->resolverAddress().v)h->dns.resolve(url.host().toStdString(),get);
        }
    }
    if(!trial.engine.runUntil(trial.engine.now()+6*SEC,300000)){error="Слишком много событий при проверке.";return {};}
    // Wait for this PC's own Echo Reply or its actual timeout event.
    // A cold ARP exchange on a long-haul circuit may itself take longer
    // than a short failover probe. Do not warm caches or issue a retry.
    auto confirmedEcho=[&](Network& lab,Host* sender,Host* target){
        if(!sender||!target||!sender->powered||!target->powered||!sender->ip.v||
           !target->ip.v||sender->ip==target->ip||!error.isEmpty())return false;
        const auto ident=sender->nextIdent;
        sender->ping(target->ip,1);
        if(sender->nextIdent==ident)return false;
        for(int budget=30000;budget>0;--budget){
            if(!lab.engine.step())return false;
            auto it=sender->pings.find(ident);
            if(it==sender->pings.end())return false;
            const auto& job=it->second;
            if(job.received)return job.sent==1&&job.received==1&&job.dst==target->ip;
            if(!job.running)return false;
        }
        error="Слишком много событий при проверке связи. Проверьте петли в сети.";
        return false;
    };
    // Look for a working pair in the student's own topology. No ID, order,
    // address range or particular access port is assumed. Probe real ICMP.
    auto lanBuild=[&](){
        std::map<int,std::vector<Device*>> groups;
        for(auto& [id,line]:trial.cables){
            auto a=trial.get(line.a),b=trial.get(line.b);
            if(!a||!b)continue;
            if(a->type=="switch")std::swap(a,b);
            if(b->type!="switch"||(a->type!="pc"&&a->type!="laptop")||!a->host()->ip.v)continue;
            if(a->node->powered&&b->node->powered&&a->host()->carrier(a->host()->nic()))groups[b->id].push_back(a);
        }
        int tries=0;
        for(auto& [sw,clients]:groups)for(size_t i=0;i<clients.size();++i)for(size_t j=0;j<i;++j){
            auto a=clients[i]->host(),b=clients[j]->host();
            if(a==b||a->ip==b->ip||a->prefixLen!=b->prefixLen||((a->ip.v^b->ip.v)&a->mask.v))continue;
            if(confirmedEcho(trial,a,b))return true;
            if(!error.isEmpty())return false;
            if(++tries>=64)return false;
        }
        return false;
    };
#include "CheckEigrp.inc"
    auto gatewayFailover=[&](Device* source,Device* dest){
        if(!source||!source->host()||!dest||!dest->host()||!dest->host()->ip.v)return false;
        int primary=0,backup=0;
        auto gw=source->host()->gateway;if(!gw.v)return false;
        for(auto& [id,device]:trial.devices)if(auto r=device.router()){
            for(auto& [key,g]:r->standby)if(g.vip==gw){
                if(g.state==hsrp::Active){
                    if(primary)return false;
                    primary=id;
                }
                if(g.state==hsrp::Standby)backup=id;
            }
        }
        if(!primary||!backup||primary==backup)return false;
        // Don't pollute unrelated criteria, captured packets or the running lab.
        Network cut;
        if(!cut.restore(trial.snapshot())||!cut.engine.runUntil(warmup*SEC,300000))return false;
        auto pingWorks=[&](){
            return confirmedEcho(cut,cut.get(source->id)->host(),cut.get(dest->id)->host());
        };
        if(!pingWorks())return false;
        // The return LAN may have a different Hold interval. Wait through
        // both actual expiry times, including in-flight Hello and its jitter.
        auto targetGateway=cut.get(dest->id)->host()->gateway;
        Ns delay=0;
        for(auto& [_,device]:cut.devices)if(auto peer=device.router())
            for(auto& [key,g]:peer->standby)if(g.vip==gw||g.vip==targetGateway){
                auto lifetime=g.lifetimeNs();
                delay=std::max(delay,lifetime+lifetime/20);
                if(g.activeUntil>cut.engine.now())delay=std::max(delay,g.activeUntil-cut.engine.now());
            }
        cut.get(primary)->power(false);cut.linksChanged(primary);
        if(!cut.engine.runUntil(cut.engine.now()+delay+2*SEC,200000))return false;
        if(!cut.get(backup)->router()->isOwnAddress(gw))return false;
        return pingWorks();
    };
    auto failover=[&](Device* source,Device* dest){
        if(!source||!source->host()||!dest||!dest->host()||!dest->host()->ip.v)return false;
        int checked=0;
        for(auto& [_,line]:trial.cables){
            auto p=line.link->end[0],q=line.link->end[1];
            auto left=dynamic_cast<SwitchL2*>(p->owner),right=dynamic_cast<SwitchL2*>(q->owner);
            if(!left||!right||!left->portCfg[p].group||!left->selected(p)||!right->selected(q)||!p->up||!q->up)continue;
            if(++checked>8)return false;
            p->up=false;left->linksChanged();right->linksChanged();
            bool ok=confirmedEcho(trial,source->host(),dest->host());
            p->up=true;left->linksChanged();right->linksChanged();
            if(!ok||!trial.engine.runUntil(trial.engine.now()+3*SEC,30000))return false;
        }
        return checked>=2;
    };
    index=0;
    for(auto item:rules){
        auto m=item.toMap();auto k=str(m,"type"),v=str(m,"value");auto d=trial.get(num(m,"id"));int current=index++;
        if(auto it=plan.decisions.find(current);it!=plan.decisions.end()){results<<it->second;continue;}
        bool ok=k=="lanBuild"&&lanBuild();
        if(d){
            if(k=="inspect")ok=task.value("inspected").toList().contains(current);
            auto h=d->host();auto r=d->router();auto sw=d->sw();auto p=d->node->port(str(m,"port").toStdString());
            if(k=="power")ok=d->node->powered;
            if(k=="link")for(auto& [_,c]:trial.cables)if((c.a==d->id&&c.b==v.toInt())||(c.b==d->id&&c.a==v.toInt()))ok=true;
            if(k=="ip"&&h)ok=v==ipText(h->ip)+"/"+QString::number(h->prefixLen);
            if(k=="inSubnet"&&h){
                int prefix=v.section('/',1).toInt();
                auto mask=maskBits(prefix),net=address(v.section('/',0,0)).v&mask;
                ok=h->powered&&h->ip.v&&h->prefixLen==prefix&&((h->ip.v&mask)==net)&&
                   (prefix>=31||(h->ip.v!=net&&!isDirectedBroadcast(h->ip,Ipv4(net),prefix)));
                for(auto& [_,other]:trial.devices)if(other.host()&&other.host()!=h&&other.host()->ip==h->ip)ok=false;
            }
            if(k=="gateway"&&h)ok=v==ipText(h->gateway);
            if(k=="dhcp"&&h)ok=h->dhcpClientOn&&h->dhcpClient.usable();
            if(k=="dns"||k=="http")ok=responses[current];
            if((k=="ntp"||k=="syslog")&&h){
                auto target=trial.get(v.toInt());
                if(target&&target->host()){
                    if(k=="ntp")ok=h->services.clock.stratum<16 && h->services.clock.peer==target->host()->ip;
                    else for(auto& entry:target->host()->services.messages)
                        if(entry.from==h->ip&&entry.message.find("NetTracerCheck"+std::to_string(current))!=std::string::npos)ok=true;
                }
            }
            if(k=="file"&&h){
                auto server=trial.get(v.section(' ',0,0).toInt());auto name=v.section(' ',1,1).toStdString();
                if(server&&server->host()&&server!=d&&server->host()->services.tftpServer){
                    auto& client=h->services.disk.files;auto& files=server->host()->services.disk.files;
                    ok=client.count(name)&&files.count(name)&&client.at(name)==files.at(name);
                }
            }
            if(k=="wifi"||k=="secureWifi")ok=d->radioClient()&&d->radio.ssid==v&&d->radio.state=="Подключено"&&(k=="wifi"||d->radio.secure);
            if(k=="signal")ok=d->radioClient()&&d->radio.state=="Подключено"&&d->radio.signal>=v.toInt();
            if(k=="band")ok=d->type=="ap"&&d->radio.enabled&&d->node->powered&&d->radio.band==v.section(' ',0,0).toInt()&&d->radio.channel==v.section(' ',1,1).toInt();
            if(k=="clear"&&d->type=="ap"&&d->radio.band==v.toInt()&&d->radio.enabled&&d->node->powered)
                for(auto row:trial.channels(d->id))if(num(row.toMap(),"channel")==d->radio.channel)ok=!num(row.toMap(),"others");
            if(k=="fixed")ok=d->node->x==v.section(' ',0,0).toDouble()&&d->node->y==v.section(' ',1,1).toDouble();
            if(k=="obstacle"){
                auto originals=task.value("starter").toMap().value("walls").toList();
                for(auto w:originals)if(str(w.toMap(),"material")==v&&trial.walls.contains(w))ok=true;
            }
            if(k=="root"&&sw){
                ok=sw->powered&&sw->rootId==sw->bridgeId();int peers=0;
                for(auto& [_,device]:trial.devices)if(device.type=="switch"&&device.sw()!=sw){
                    ++peers;ok&=device.sw()->rootId==sw->bridgeId();
                }
                ok&=peers>0;
            }
            if(k=="loopGuard"&&sw){
                for(auto& [_,line]:trial.cables){
                    auto a=trial.get(line.a),b=trial.get(line.b);
                    if(a->type!="switch"||b->type!="switch"||!a->node->carrier(*line.link->end[0]))continue;
                    if(a->sw()->rootId!=sw->rootId||b->sw()->rootId!=sw->rootId)continue;
                    for(auto port:line.link->end){
                        auto s=static_cast<SwitchL2*>(port->owner);
                        if(s->stpEnabled&&s->stpState.at(port)==StpPortState::Blocking)ok=true;
                    }
                }
            }
            if(k=="blocked"&&sw&&p)ok=sw->carrier(*p)&&sw->stpState.at(p)==StpPortState::Blocking;
            if(k=="rapid"&&sw)ok=sw->rapid&&sw->powered;
            if(k=="lacp"&&sw){
                int active=0;
                for(auto& [port,cfg]:sw->portCfg)if(cfg.group==v.toInt()&&sw->ieee(cfg.channelMode)&&sw->selected(port)&&sw->carrier(*port))++active;
                ok=active>=2;
            }
            if(k=="vtp"&&sw)ok=sw->vtpMode=="client"&&sw->vtpRevision>0&&sw->vlans.count(v.toInt());
            if(k=="dynamic"&&sw&&p)ok=sw->carrier(*p)&&!sw->portCfg[p].dynamic.empty()&&sw->portCfg[p].mode==SwitchL2::PortMode::Trunk;
            if(k=="poolSafe"&&r&&r->powered){
                auto spec=v.split(' ');
                auto first=address(spec.value(0)),last=address(spec.value(1));
                for(auto& entry:r->pools){
                    auto& pool=entry.second;
                    r->refreshPool(pool);
                    auto protectedAddress=[&](Ipv4 addr){
                        if(addr<pool.poolStart||pool.poolEnd<addr||addr==pool.gateway)return false;
                        for(auto& [a,b]:r->exclusions)if(!(addr<a)&&!(b<addr))return true;
                        return false;
                    };
                    if(!protectedAddress(first)||!protectedAddress(last)||
                       pool.availableCount(trial.engine.now(),true)<spec.value(2).toUInt())continue;
                    int clients=0;
                    for(auto& [mac,l]:pool.leases)
                        if(!l.offered&&l.expiresAt>trial.engine.now()&&!pool.reserved(l.ip))++clients;
                    if(clients>=2)ok=true;
                }
            }
            if(k=="relay"&&r&&p)ok=r->online(r->ifIndexOf(*p))&&r->ifaces.at(r->ifIndexOf(*p)).helper==address(v);
            if(k=="abr"&&r){
                std::set<uint32_t> areas;
                for(int i=0;i<int(r->ifaces.size());++i)if(auto a=r->areaFor(i,r->ospfNetworks))areas.insert(*a);
                ok=areas.size()>1&&areas.count(v.section(' ',0,0).toUInt())&&areas.count(v.section(' ',1,1).toUInt())&&r->neighbors.size()>=2;
            }
            if(k=="accessGuard"&&sw&&p&&p->up&&sw->powered){
                if(v=="dhcp")ok=sw->blocked[p].dhcp>0&&sw->carrier(*p);
                else if(sw->carrier(*p)){
                    AccessTest type=v=="source"?AccessTest::UnboundIp:v=="dai"?AccessTest::UnboundArp:v=="bpdu"?AccessTest::ExtraSwitch:AccessTest::Burst;
                    auto status=checkAccess(*sw,p,type);
                    if(v=="burst")ok=status.limited&&status.passed>=8&&status.passed<=20;
                    else ok=status.stopped&&status.mechanism==(v=="source"?"IP Source Guard":v=="dai"?"DAI":"BPDU Guard");
                }
            }
            if(k=="tunnel"&&r){
                auto other=trial.get(v.section(' ',0,0).toInt());
                if(other&&other->router())for(auto& [id,t]:r->tunnels){
                    if(!t.state.ready||!t.state.ipReceived||(t.cfg.kind==vpn::Kind::Gre&&v.section(' ',1)=="secure"))continue;
                    for(auto& [id2,u]:other->router()->tunnels)
                        if(t.cfg.matches(u.cfg)&&u.state.ready&&u.state.ipReceived)ok=true;
                }
            }
            if(k=="bgpPeer"&&r){
                auto peer=r->bgpPeers.find(address(v));
                ok=peer!=r->bgpPeers.end()&&peer->second.session.state==bgp::Established;
            }
            if(k=="bgpRoute"&&r){
                Route route;ok=r->lookup(address(v),route)&&route.origin=='B'&&route.prefixLen()>0;
            }
            if(k=="hsrp"&&r&&p){
                auto index=r->ifIndexOf(*p);
                for(auto& [key,g]:r->standby)if(key.first==index&&g.vip==address(v)&&g.state==hsrp::Standby&&g.active.v&&!g.disagreement.v&&!g.mismatch.v){
                    for(auto& [_,other]:trial.devices)if(auto peer=other.router();peer&&peer!=r){
                        for(auto& [remote,group]:peer->standby)
                            if(group.vip==g.vip&&remote.second==key.second&&group.state==hsrp::Active&&
                               peer->ifaces[remote.first].standbyVersion==r->ifaces[index].standbyVersion&&
                               peer->ifaces[remote.first].ip==g.active)ok=true;
                    }
                }
            }
            if(k=="eigrpReserve")ok=eigrpReserve(d,trial.get(v.toInt()));
            if(k=="gatewayFailover")ok=gatewayFailover(d,trial.get(v.toInt()));
            if(k=="failover")ok=failover(d,trial.get(v.toInt()));
            if((k=="ping"||k=="deny"||k=="aclDrop")&&h&&probes.count(current)&&h->pings.count(probes[current])){
                auto& job=h->pings.at(probes[current]);ok=job.sent>0&&((job.received>0)==(k=="ping"));
                if(k=="aclDrop")ok&=blocked.count({h->ip.v,trial.get(v.toInt())->host()->ip.v,probes[current]})>0;
            }
            if(k=="staticPath"&&r){
                Route route;
                ok=r->lookup(address(v.section('/',0,0)),route)&&!route.connected&&route.origin=='S';
            }
            if(k=="vlanGateway"&&r){
                for(int i=0;i<int(r->ifaces.size());++i){
                    auto& in=r->ifaces[i];
                    if(in.parent>=0&&r->online(i)&&in.vlan==num(m,"port")&&
                        v==ipText(in.ip)+"/"+QString::number(in.prefixLen))ok=true;
                }
            }
            if(k=="interface"&&r&&p){
                auto& in=r->ifaces.at(r->ifIndexOf(*p));ok=p->up&&v==ipText(in.ip)+"/"+QString::number(in.prefixLen);
            }
            if(k=="publish"&&r){
                auto fields=v.split(' ');
                if(fields.size()==4)for(auto& f:r->nat.forwards)
                    if(f.proto==PROTO_TCP&&f.insideGlobal==address(fields[0])&&f.igPort==fields[1].toInt()&&
                       f.insideLocal==address(fields[2])&&f.ilPort==fields[3].toInt()&&f.lastUsed>0)ok=true;
            }
            if(k=="adapter"&&h){
                for(int i=1;i<h->adapterCount();++i){
                    auto& a=h->adapter(i);
                    if(ipText(a.ip)+"/"+QString::number(a.prefixLen)==v&&h->nic(i).up)ok=true;
                }
            }
            if(k=="nat"&&r){
                if(!code)ok=!r->nat.table.empty();
                else for(const auto& t:r->nat.table)
                    if(t.insideLocal==plan.ip(1)&&t.proto==PROTO_ICMP&&!t.isStatic&&t.lastUsed>0)ok=true;
            }
            if((k=="vlan"||k=="trunk")&&sw&&p){
                auto& cfg=sw->portCfg[p];ok=k=="trunk"?cfg.mode==SwitchL2::PortMode::Trunk:
                    cfg.mode==SwitchL2::PortMode::Access&&cfg.accessVlan==v.toInt()&&sw->vlans.count(cfg.accessVlan);
            }
            if((k=="route"||k=="eigrp"||k=="ospf"||k=="rip")&&r){
                Route route;
                ok=r->lookup(address(v.section('/',0,0)),route)&&
                    qs(route.net.str())+"/"+QString::number(route.prefixLen())==v&&route.origin==(k=="eigrp"?'D':k=="rip"?'R':k=="ospf"?'O':'S')&&!route.connected;
            }
        }
        if(!error.isEmpty())return {};
        results<<ok;
    }
    return results;
}

List Bridge::grade(){
    auto doc=snapshot();
    doc["lesson"]=lesson(); // Apply the original ARP lesson migration, if needed.
    QString error;
    auto checks=checkSnapshot(doc,knownLesson(doc["lesson"].toMap()),error);
    if(!error.isEmpty())fail(error);
    return checks;
}

void Bridge::previewGrade(){
    if(lesson().isEmpty()||flag(net_->lesson,"exam"))return;
    // At most one running job and one request for the most recent revision.
    // Large, custom files remain available for explicit grading on demand.
    if(net_->devices.size()>96||net_->cables.size()>192)return;
    if(previewBusy){previewPending=true;return;}
    previewBusy=true;
    const auto revision=previewRevision;
    auto watcher=new QFutureWatcher<List>(this);
    connect(watcher,&QFutureWatcher<List>::finished,this,[this,watcher,revision](){
        previewBusy=false;
        watcher->deleteLater();
        if(previewPending){previewPending=false;previewGrade();return;}
        if(revision==previewRevision&&!watcher->result().isEmpty())emit previewReady(watcher->result());
    });
    auto doc=snapshot();doc["lesson"]=lesson();
    const auto code=knownLesson(doc["lesson"].toMap());
    watcher->setFuture(QtConcurrent::run([doc=std::move(doc),code](){
        QString error;
        return checkSnapshot(doc,code,error);
    }));
}

#include "ArpWalk.inc"
#include "TrainingTrace.inc"
