// The same projects can be opened from the practice library or exported as
// student .ntt files. All marked results are calculated in a fresh simulation.
auto configure=[](Network& n,int i,QString command){
    auto error=Network::configure(*n.get(i),command);
    if(!error.isEmpty())qWarning()<<"Lesson preset"<<i<<error;
};
auto campusRadio=[](Network& n, int i,QString ssid,int channel=6,int busy=10){
    auto& d=n.devices.at(i);
    Map profile{{"enabled",true},{"secure",true},{"key","campus-lab"},{"ssid",ssid},
                {"channel",channel},{"band",d.type=="ap"?24:0},{"width",20},{"powerDbm",15},{"load",busy}};
    d.radio.set(profile,d.type=="ap");
    if(auto h=d.host()){h->nic().name="wlan0";h->nic().radio=true;}
};
for(int mode=0;mode<3;++mode){
    Network n;n.add("laptop",180,-40);n.add("server",-250,-40);n.add("ap",-20,-40);
    if(mode==2)n.add("ap",260,90);
    pc(n,1,"10.4.0.15");pc(n,2,"10.4.0.5");n.link(2,"",3,"Gi0/0");
    campusRadio(n,3,"Campus");
    if(mode==0){
        store(n,"Первая сеть Wi-Fi","Подключите ноутбук к Campus и проверьте доступ к серверу. Учебный ключ campus-lab.",
            "Точка доступа объединяет радио и Ethernet. При WPA2 станция и точка обмениваются четырьмя кадрами EAPOL до начала передачи данных.",
            {rule("secureWifi",1,"Campus","Подключитесь к защищённой сети Campus","Ноутбук1 → Wi-Fi → Использовать Wi-Fi. Выберите Campus, введите campus-lab и нажмите «Подключиться»."),ping(1,2)});
    }else if(mode==1){
        campusRadio(n,1,"Campus");
        n.setWall({{"x",80},{"y",-200},{"x2",80},{"y2",20},{"material","brick"}});
        n.setWall({{"x",80},{"y",100},{"x2",80},{"y2",200},{"material","glass"}});
        n.setWall({{"x",80},{"y",20},{"x2",260},{"y2",20},{"material","drywall"}});
        n.note("Зал чтения",114,-182,0,180,190);
        store(n,"Тень за стеной","Оставьте ноутбук за кирпичной стеной. Обеспечьте уровень −76 дБм или выше, изменив положение или настройки точки.",
            "Проверьте замером обе стороны стены. Измеритель перечисляет каждую преграду и показывает, сколько децибел теряется. Дальность зависит также от мощности и частоты.",
            {rule("fixed",1,"180 -40","Сохраните положение ноутбука","Для перемещения точки выберите инструмент «Выбор»."),
             rule("obstacle",3,"brick","Сохраните затухание кирпичной стены","Стена остаётся на месте и сохраняет свои исходные потери."),
             rule("signal",1,"-76","Добейтесь сигнала не ниже −76 дБм","Перенесите AP3 внутрь зала, например на пересечение сетки под надписью «Зал чтения». Включите «Замер» и нажмите возле ноутбука."),ping(1,2)});
    }else{
        campusRadio(n,1,"Campus");campusRadio(n,4,"Guest",8,65);
        store(n,"Помехи в эфире","Сохраните обе точки и устраните перекрытие каналов, изменив настройки Campus в диапазоне 2,4 ГГц.",
            "При перекрытии каналов часть энергии соседней передачи попадает в полосу приёма. Откройте «Каналы» на точке доступа. Чем выше столбец, тем меньше расчётных помех.",
            {rule("band",4,"24 8","Оставьте Guest на канале 8","AP4 создаёт фоновую нагрузку. Оставьте её включённой."),
             rule("clear",3,"24","Подберите для AP3 отдельный канал","Выберите AP3, диапазон 2,4 ГГц, канал 1, ширину 20 МГц. Примените параметры и повторите замер."),ping(1,2)});
    }
}
{
    Network n;n.add("pc",0,200);n.add("pc",760,200);n.add("switch",180,200);n.add("switch",580,200);n.add("switch",380,-40);
    pc(n,1,"10.10.1.1");pc(n,2,"10.10.1.2");n.link(1,"",3,"");n.link(2,"",4,"");
    n.link(3,"Fa0/2",4,"Fa0/2");n.link(3,"Gi0/1",5,"Gi0/1");n.link(4,"Gi0/1",5,"Gi0/2");
    store(n,"Резервная линия STP","Сделайте SW5 корневым мостом и включите быстрое схождение на трёх коммутаторах.",
        "Мост с наименьшим идентификатором становится корнем. В треугольнике один из портов блокирует пересылку, чтобы не было петли. Наведите мышь на оранжевый индикатор.",
        {rule("root",5,"","Выберите SW5 корнем дерева","В CLI SW5 введите\nenable\nconf t\nspanning-tree priority 4096\nend\nshow spanning-tree"),
         rule("rapid",3,"","Включите быстрое схождение SW3","На каждом коммутаторе в режиме конфигурации введите spanning-tree mode rapid-pvst."),
         rule("rapid",4,"","Переведите SW4 в быстрый режим","enable\nconf t\nspanning-tree mode rapid-pvst\nend"),
         rule("rapid",5,"","Переведите SW5 в быстрый режим","enable\nconf t\nspanning-tree mode rapid-pvst\nend"),
         rule("loopGuard",5,"","Оставьте резервную линию с заблокированным портом STP","Введите show spanning-tree на SW3 и SW4. Сохраните все стороны треугольника."),ping(1,2)});
}
for(bool vtp:{false,true}){
    Network n;n.add("pc",0,0);n.add("pc",720,0);n.add("switch",190,0);n.add("switch",530,0);
    pc(n,1,"10.20.1.10");pc(n,2,"10.20.1.20");n.link(1,"",3,"");n.link(2,"",4,"");
    n.link(3,"Gi0/1",4,"Gi0/1");
    for(int s:{3,4})configure(n,s,"spanning-tree mode rapid-pvst");
    if(!vtp){
        n.link(3,"Gi0/2",4,"Gi0/2");
        store(n,"Два кабеля, один канал","Объедините обе гигабитные линии в Po1 через LACP. Проверьте связь после отключения одного участника.",
            "В режиме active порт начинает согласование, passive отвечает. Для одного потока выбирается один физический канал. STP видит логическую линию. После проверки верните оба порта в работу.",
            {rule("lacp",3,"1","Согласуйте LACP на SW3","Введите на SW3\nenable\nconf t\ninterface range Gi0/1 - 2\nchannel-group 1 mode active\nend\nshow etherchannel summary"),
             rule("lacp",4,"1","Включите LACP на SW4","Введите на SW4\nenable\nconf t\ninterface range Gi0/1 - 2\nchannel-group 1 mode passive\nend\nshow lacp neighbor"),
             rule("failover",1,"2","Сохраните доступность при обрыве линии","Проверка сама поочерёдно отключит гигабитные линии в копии схемы. Оба порта должны входить в один канал."),ping(1,2)});
    }else{
        configure(n,3,"interface Fa0/1\nswitchport access vlan 42\nexit\nvtp domain CLASS\nvtp mode server\nvlan 42\nname lab42\ninterface Gi0/1\nswitchport mode dynamic desirable");
        configure(n,4,"vtp domain CLASS\nvtp mode client\ninterface Fa0/1\nswitchport access vlan 42");
        store(n,"Согласование транка и VTP","Включите DTP на SW4 и получите VLAN 42 от сервера SW3.",
            "DTP согласует работу транка, а VTP распространяет базу VLAN. Клиент применяет только полностью полученную новую версию из своего домена.",
            {rule("dynamic",4,"","Согласуйте транк на Gi0/1","В настройках порта Gi0/1 выберите DTP · auto. Соседний порт уже в режиме desirable.","Gi0/1"),
             rule("vtp",4,"42","Получите VLAN 42 от сервера VTP","Проверьте на SW4 команды show vtp status и show vlan brief. Домены должны совпадать, режим SW4 должен остаться client."),ping(1,2)});
    }
}
{
    Network n;n.add("pc",0,0);n.add("server",360,0);n.link(1,"",2,"");pc(n,1,"10.3.0.10");pc(n,2,"10.3.0.20");
    n.get(2)->host()->services.disk.write("plan.txt","Campus 10.3.0.0/24");
    store(n,"Службы учебной сети","Включите NTP, Syslog и TFTP на сервере. Получите файл plan.txt на ПК1.",
        "Все три сервиса используют UDP. Для NTP и Syslog проверка сама выполняет пробные запросы. Для TFTP сравнивается файл на обоих устройствах.",
        {rule("ntp",1,"2","Синхронизируйте часы ПК1 с сервером","На Сервере2 в разделе «Службы» включите источник времени. На ПК1 введите ntp 10.3.0.20 и time."),
         rule("syslog",1,"2","Доставьте сообщение в журнал","Включите приём Syslog. На ПК1 введите syslog 10.3.0.20 Привет. На сервере откройте «Файлы»."),
         rule("file",1,"2 plan.txt","Скачайте plan.txt на ПК1","Включите TFTP. На ПК1 введите tftp 10.3.0.20 get plan.txt и проверьте содержимое командой type plan.txt.")});
}
{
    Network n;n.add("pc",0,0);n.add("server",480,0);n.add("router",240,0);
    pc(n,1,"10.20.0.10","10.20.0.1");pc(n,2,"10.30.0.10","10.30.0.1");router(n,3,"10.20.0.1","10.30.0.1");
    n.link(1,"",3,"");n.link(3,"",2,"");n.get(2)->services({{"http",true},{"page","Веб-доступ разрешён."}});
    store(n,"Доступ по протоколам","Запретите эхо-запросы от ПК1 к серверу. Сохраните доступ к его веб-странице.",
        "ACL проверяет правила сверху вниз. После первого совпадения поиск прекращается. Проверка должна увидеть именно отказ ACL на маршрутизаторе и успешный HTTP 200.",
        {rule("aclDrop",1,"2","Отклоните ICMP с помощью ACL на R3","На R3 выполните\nenable\nconf t\naccess-list 101 deny icmp host 10.20.0.10 host 10.30.0.10\naccess-list 101 permit ip any any\nint Gi0/0\nip access-group 101 in\nend"),
         rule("http",1,"10.30.0.10","Сохраните HTTP на 10.30.0.10","После запрета ICMP разрешите остальной IP-трафик. На ПК1 откройте адрес в разделе «Веб».")});
}
{
    Network n;n.add("pc",0,-115);n.add("pc",0,115);n.add("switch",220,0);n.add("router",465,0);
    pc(n,1,"10.1.0.10","10.1.0.1");pc(n,2,"10.2.0.10","10.2.0.1");
    n.link(1,"",3,"Fa0/1");n.link(2,"",3,"Fa0/2");n.link(3,"Gi0/1",4,"Gi0/0");
    configure(n,3,"interface Fa0/1\nswitchport access vlan 10\ninterface Fa0/2\nswitchport access vlan 20");
    store(n,"Один порт для двух VLAN","Настройте транк и два подынтерфейса для маршрутизации между VLAN 10 и 20.",
        "На общей линии каждый тег 802.1Q выбирает подынтерфейс. Физический порт маршрутизатора должен быть включён.",
        {rule("trunk",3,"","Передайте теги через Gi0/1 на SW3","На порту Gi0/1 выберите Trunk. В разрешённых VLAN укажите 10,20.","Gi0/1"),
         rule("vlanGateway",4,"10.1.0.1/24","Создайте шлюз для VLAN 10","В CLI R4 выполните\nenable\nconf t\nint Gi0/0\nno shutdown\nint Gi0/0.10\nencapsulation dot1q 10\nip address 10.1.0.1 255.255.255.0\nend","10"),
         rule("vlanGateway",4,"10.2.0.1/24","Создайте шлюз для VLAN 20","В CLI R4 выполните\nenable\nconf t\nint Gi0/0.20\nencapsulation dot1q 20\nip address 10.2.0.1 255.255.255.0\nend","20"),ping(1,2)});
}

{
    Network n;n.add("pc",0,0);n.add("server",500,0);n.add("router",250,0);
    pc(n,2,"10.0.1.10","10.0.1.1");router(n,3,"10.0.0.1","10.0.1.1");
    n.link(1,"",3,"Gi0/0");n.link(3,"Gi0/1",2,"");
    n.get(1)->configureHost({{"dhcp",true}},false);
    n.get(2)->services({{"dhcp",true},{"from","10.0.0.11"},{"to","10.0.0.110"},{"prefix",24},
        {"gateway","10.0.0.1"},{"dns","10.0.1.10"},{"dnsOn",true},{"zone","A pool.local 10.0.1.10"}});
    store(n,"DHCP через маршрутизатор","Получите адрес с сервера из соседней сети и проверьте DNS.",
        "Маршрутизатор не передаёт ограниченное широковещание. Ретранслятор принимает DHCP-запрос со стороны клиента и отправляет его серверу с адресом своего интерфейса в поле giaddr.",
        {rule("relay",3,"10.0.1.10","Укажите адрес DHCP-сервера на клиентском порту","Откройте Gi0/0 на R3. В поле DHCP Relay введите 10.0.1.10. На ПК1 запросите адрес командой ipconfig /renew.","Gi0/0"),
         rule("dhcp",1,"","Получите аренду на ПК1","Проверьте ipconfig. Выберите DHCP, если был указан статический адрес."),
         rule("dns",1,"pool.local 10.0.1.10","Разрешите pool.local через DNS","Адрес DNS входит в параметры аренды. На ПК1 введите nslookup pool.local."),ping(1,2)});
}
{
    Network n;n.add("pc",0,0);n.add("server",895,132);n.add("router",345,132);
    n.add("router",525,132);n.add("router",715,132);n.add("pc",0,264);n.add("switch",166,132);
    pc(n,1,"10.0.0.10","10.0.0.1");pc(n,6,"10.0.0.20","10.0.0.1");pc(n,2,"203.0.113.10");
    router(n,3,"10.0.0.1","10.0.1.1");router(n,4,"10.0.1.2","10.0.2.1");router(n,5,"10.0.2.2","203.0.113.1");
    n.link(1,"",7,"");n.link(6,"",7,"");n.link(7,"Gi0/1",3,"Gi0/0");n.link(3,"Gi0/1",4,"Gi0/0");
    n.link(4,"Gi0/1",5,"Gi0/0");n.link(5,"Gi0/1",2,"");
    n.note("Сотрудники и гости",-90,-114,0,347,480);
    n.note("Область 0",279,-38,0,260,315);
    n.note("Область 1",555,-38,0,427,315);
    n.note("10.0.1.0/24",370,34);n.note("10.0.2.0/24",570,34);
    store(n,"Кампус с двумя областями OSPF","Настройте OSPF через R4, PAT на R5 и фильтр для гостевого ПК6 на R3. У внешнего сервера нет обратного маршрута.",
        "R4 объединяет области 0 и 1. Проверьте таблицы маршрутизации до настройки трансляции. ACL на R3 блокирует гостевые эхо-запросы до замены адресов на R5.",
        {rule("ospf",3,"203.0.113.0/24","Получите маршрут к серверу на R3","Для R3 используйте\nenable\nconf t\nrouter ospf 1\nnetwork 10.0.0.0 0.0.1.255 area 0\nend"),
         rule("abr",4,"0 1","Свяжите области 0 и 1 на R4","Для R4 используйте\nenable\nconf t\nrouter ospf 1\nnetwork 10.0.1.0 0.0.0.255 area 0\nnetwork 10.0.2.0 0.0.0.255 area 1\nend"),
         rule("ospf",5,"10.0.0.0/24","Проверьте обратный маршрут на R5","Для R5 используйте\nenable\nconf t\nrouter ospf 1\nnetwork 10.0.2.0 0.0.0.255 area 1\nnetwork 203.0.113.0 0.0.0.255 area 1\nend"),
         rule("nat",5,"","Настройте трансляцию на R5","Для R5 используйте\nenable\nconf t\naccess-list 1 permit 10.0.0.0 0.0.0.255\nint Gi0/0\nip nat inside\nint Gi0/1\nip nat outside\nexit\nip nat inside source list 1 interface Gi0/1 overload\nend"),
         rule("aclDrop",6,"2","Заблокируйте эхо-запрос гостя на R3","Для R3 используйте\nenable\nconf t\naccess-list 101 deny icmp host 10.0.0.20 host 203.0.113.10\naccess-list 101 permit ip any any\nint Gi0/0\nip access-group 101 in\nend"),ping(1,2)});
}

