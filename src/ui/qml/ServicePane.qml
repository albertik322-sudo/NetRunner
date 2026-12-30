import QtQuick
import QtQuick.Layouts
Column {
    id:svc
    required property var panel
    readonly property var app:panel.app
    readonly property bool exam:Theme.examMode||app.exam
    readonly property var params:panel.dataMap.services||({})
    readonly property var kinds:["dhcp","dns","http","ntp","syslog","tftp","https","access","ftp"]
    readonly property var titles:["DHCP  ·  выдача адресов","DNS  ·  имена узлов","HTTP  ·  сайт","NTP  ·  точное время","Syslog  ·  журнал","TFTP  ·  файлы","HTTPS  ·  сертификат и сайт","SSH и Telnet  ·  вход","FTP  ·  файлы с кодом"]
    readonly property var descriptions:[
        "Новое устройство запрашивает адрес у сервера. Выберите свободный диапазон в сети клиентов.",
        "Сервер переводит понятное имя в адрес. Например, браузер спрашивает, где находится lab.local.",
        "Браузер другого компьютера запросит эту страницу по TCP через порт 80.",
        "Компьютеры смогут сверять свои часы с этим сервером.",
        "Другие устройства смогут присылать сообщения в общий журнал.",
        "Передавайте файлы между виртуальными дисками. В TFTP нет проверки пользователя."
    ]
    readonly property string focusPart:app.study.part
    readonly property bool guided:panel.guided&&kind===focusPart&&choice<3
    property int choice:0
    readonly property string kind:kinds[choice]||"dhcp"
    readonly property var enabledFlags:[dhcp.checked,dns.checked,http.checked,ntp.checked,collectLogs.checked,tftp.checked]
    readonly property string ip:panel.dataMap.ip||""
    readonly property var access:panel.dataMap.applications||({})
    readonly property var activeNames:["https","ssh","telnet","ftp"].filter(k=>!!access[k]).map(k=>k==="telnet"?"Telnet":k.toUpperCase()).concat(kinds.slice(0,6).filter(k=>!!params[k==="dns"?"dnsOn":k]).map(k=>k==="syslog"?"Syslog":k.toUpperCase()))
    spacing:11
    function open(){
        let preferred=kinds.indexOf(focusPart),first=kinds.findIndex(k=>!!params[k==="dns"?"dnsOn":k]||(k==="access"&&(access.ssh||access.telnet))||!!access[k])
        choice=preferred>=0?preferred:Math.max(0,first)
    }
    function fillExample(v){
        if(exam||kind!==focusPart)return false
        if(kind==="dhcp"&&v.dhcp){
            dhcp.checked=true;fromIp.value=v.from;toIp.value=v.to;subnet.value=String(v.prefix)
            return true
        }
        if(kind==="dns"&&v.name&&v.address){
            let rows=zone.text.trim()?zone.text.trim().split(/\n/):[]
            let index=rows.findIndex(x=>x.trim().toLowerCase().replace(/^a\s+/,"").split(/\s+/)[0]===v.name)
            let line="A "+v.name+" "+v.address
            if(index>=0)rows[index]=line
            else rows.push(line)
            dns.checked=true;zone.text=rows.join("\n");insert.checked=false
            return true
        }
        if(kind==="http"&&v.http){http.checked=true;return true}
        return false
    }
    function save(){
        let options=Object.assign({},params,{op:"services"})
        if(kind==="dhcp")Object.assign(options,{dhcp:dhcp.checked,dhcpPort:dhcpPort.currentText,trustCircuit:accept82.checked,lease:leaseMinutes.value,from:fromIp.value,to:toIp.value,prefix:subnet.value,gateway:gw.value,dns:ns.value,dhcpRoutes:leasePaths.value})
        if(kind==="dns"){
            Object.assign(options,{dnsOn:dns.checked,zone:zone.text})
            if(role.currentIndex||params.dnsMode){
                options.dnsMode=["flat","zone","recursive"][role.currentIndex]
                options.dnsOrigin=origin.value.trim();options.dnsRoots=roots.value.trim()
                options.dnsMinimise=minimise.checked
            }
        }
        if(kind==="http")Object.assign(options,{http:http.checked,page:html.text})
        if(kind==="ntp")options.ntp=ntp.checked
        if(kind==="syslog")options.syslog=collectLogs.checked
        if(kind==="tftp")Object.assign(options,{tftp:tftp.checked,write:writable.checked})
        panel.apply(options)
    }
    Component.onCompleted:open()
    onFocusPartChanged:if(focusPart&&kinds.includes(focusPart))choice=kinds.indexOf(focusPart)
    Choice {
        id:service;visible:!svc.guided;objectName:"serverRole";width:parent.width
        model:svc.titles;currentIndex:svc.choice
        onActivated:svc.choice=currentIndex
        help:"Выберите задачу. Изменения применяются к одной службе за раз."
    }
    Para {
        small:true;visible:!svc.guided
        text:svc.activeNames.length?"Включены    "+svc.activeNames.join("  ·  "):"Службы пока выключены"
        color:svc.activeNames.length?Theme.green:Theme.sub
    }
    Rule {visible:!svc.guided}
    Loader {active:svc.choice>=6;width:parent.width;sourceComponent:Component {ServiceAccess {panel:svc.panel;kind:svc.kind}}}
    Para {visible:!svc.exam&&!svc.guided&&svc.choice<6;text:svc.descriptions[svc.choice]||"";muted:false}
    Column {
        visible:svc.kind==="dhcp";spacing:8;width:parent.width
        Check {id:dhcp;objectName:"dhcpService";text:"Выдавать адреса по DHCP";checked:!!svc.params.dhcp}
        Column {
            visible:dhcp.checked;width:parent.width;spacing:8
                Para {strong:true;small:true;visible:dhcpPort.visible;text:"Сетевая карта для DHCP"}
                Choice {id:dhcpPort;width:parent.width;visible:model.length>1;model:(panel.dataMap.ports||[]).map(p=>p.name);currentIndex:Math.max(0,model.indexOf(svc.params.dhcpPort))}
                Para {
                    visible:!svc.guided&&!(panel.dataMap.ports||[])[dhcpPort.currentIndex]?.ip
                    small:true;color:Theme.amber
                    text:svc.exam?"На этой сетевой карте нет IPv4.":"Без собственного IPv4 сервер не ответит. На вкладке IPv4 задайте этой карте постоянный адрес вне диапазона выдачи."
                }
                ConfigField {id:fromIp;label:"Начало пула";value:svc.params.from||"";placeholder:"192.168.10.100"}
                ConfigField {id:toIp;label:"Конец пула";value:svc.params.to||"";placeholder:"192.168.10.200"}
                RowLayout{
                    width:parent.width
                    ConfigField {id:gw;visible:!svc.guided;label:"Шлюз";value:svc.params.gateway||"";Layout.fillWidth:true}
                    ConfigField {id:subnet;label:"Префикс";value:String(svc.params.prefix||24);Layout.preferredWidth:80}
                }
                ConfigField {id:ns;visible:!svc.guided;label:"DNS для клиентов";value:svc.params.dns||""}
                Check {id:accept82;objectName:"serverTrust82";visible:!svc.guided;width:parent.width
                    checked:!!svc.params.trustCircuit;text:"Доверять опции 82 в этой сети"
                    help:"Если коммутатор помечает запросы на общей линии с сервером, разрешите эти метки. Запросы через DHCP Relay с адресом giaddr обрабатываются отдельно."}
                ConfigField {id:leaseMinutes;visible:!svc.guided;label:"Аренда, мин";value:String(svc.params.lease||1440);hint:"Срок выдачи адреса. 60 минут составляют час, 1440 минут составляют сутки."}
                DhcpRoutes {id:leasePaths;visible:!svc.guided;gateway:gw.value;initial:svc.params.dhcpRoutes||""}
                Btn {id:leaseToggle;visible:!svc.guided&&!!svc.params.dhcp;text:checked?"Скрыть аренды":"Посмотреть аренды";symbol:checked?"caret-down":"caret-right";compact:true;checkable:true}
                DhcpLeases {app:panel.app;uid:panel.uid;details:true;visible:leaseToggle.visible&&leaseToggle.checked}
        }
    }
    Column {
        visible:svc.kind==="dns";spacing:9;width:parent.width
        Check {id:dns;objectName:"dnsService";text:"Отвечать на запросы DNS";checked:!!svc.params.dnsOn}
        Column {
            visible:dns.checked;spacing:8;width:parent.width
            Choice {
                id:role;objectName:"dnsRole";width:parent.width;visible:!svc.guided
                model:["Список записей","Авторитетная зона","Рекурсивный поиск"]
                currentIndex:svc.params.dnsMode==="recursive"?2:svc.params.dnsMode==="zone"?1:0
                help:"Для одной сети хватит списка. Несколько зон можно связать через записи NS. Рекурсивный сервер сам обходит зоны и хранит ответы."
            }
            Column {
                width:parent.width;spacing:6;visible:role.currentIndex===1
                ConfigField {id:origin;label:"Домен зоны";placeholder:"office.test";value:svc.params.dnsOrigin||"";hint:"В корневой зоне укажите одну точку. Используйте полные имена записей."}
                Para {
                    visible:!svc.exam;small:true
                    text:origin.value.trim()==="."?"Для передачи зоны test другому серверу укажите NS test ns.test и в следующей строке A ns.test с его адресом.":
                        "Сервер отвечает за этот домен. Чтобы передать часть имён другому серверу, добавьте NS и адрес этого сервера."
                }
            }
            Column {
                width:parent.width;spacing:7;visible:role.currentIndex===2
                ConfigField {
                    id:roots;label:"Корневые серверы";value:svc.params.dnsRoots||""
                    placeholder:"192.0.2.13   2001:db8::13"
                    hint:"До четырёх адресов через пробел. На каждом корневом сервере задайте зону из одной точки."
                }
                Check {
                    id:minimise;objectName:"dnsShortNames";width:parent.width
                    text:"Сокращать имя в запросах";checked:svc.params.dnsMinimise!==false
                    help:"Для поиска www.office.test корневой сервер увидит только test. Полное имя понадобится серверу зоны office.test."
                }
                Para {visible:!svc.exam;small:true;text:"Сервер начнёт с корня, затем спросит следующую зону. Укажите на ПК адрес этого сервера и выполните nslookup."}
            }
            Para {visible:role.currentIndex!==2;text:svc.guided?"Имя сайта и его адрес":"Записи DNS";small:true;strong:true}
            Memo {visible:role.currentIndex!==2;id:zone;objectName:"dnsZone";width:parent.width;height:svc.guided?80:108;mono:true;placeholderText:svc.guided||svc.exam?"Добавьте запись":"A lab.local 192.168.20.10";text:svc.params.zone||""}
            Btn {
                id:dnsHelp;visible:!svc.exam&&role.currentIndex!==2&&!svc.guided;compact:true;checkable:true;outline:true
                symbol:checked?"caret-down":"caret-right";text:"Примеры записей и TTL"
            }
            Para {
                visible:dnsHelp.visible&&dnsHelp.checked;small:true
                text:"По одной записи на строку. TTL в конце необязателен. Например, 300 секунд — пять минут в кэше.\n\nA portal.test 192.0.2.10 300\nAAAA portal.test 2001:db8::10\nCNAME www.test portal.test\nPTR 10.2.0.192.in-addr.arpa portal.test\nNS portal.test ns.portal.test\nMX portal.test 10 mail.portal.test\nSRV _sip._tcp.test 10 5 5060 portal.test 300\nTXT portal.test \"Учебный сайт\"\n\nПроверка с ПК — nslookup -type=MX portal.test. AAAA задаёт IPv6 сайта. SRV указывает, где работает служба. После имени идут приоритет, вес, порт, сервер и TTL. Сначала пробуют сервер с меньшим приоритетом. Вес помогает выбрать один из равных."
            }
            Btn {
                id:insert;visible:role.currentIndex!==2&&!svc.guided;compact:true;checkable:true;objectName:"dnsAssist"
                symbol:checked?"caret-down":"plus";text:"Добавить запись A"
                help:"Создайте строку из имени и IPv4. Существующие записи сохранятся."
            }
            Column {
                visible:insert.visible&&insert.checked;spacing:7;width:parent.width
                ConfigField {id:nameInput;label:"Имя сайта";placeholder:"lab.local";hint:"Укажите только доменное имя без адреса страницы."}
                EndpointField {id:record;label:"Адрес сайта";value:svc.exam?"":svc.ip}
                Para {visible:!!nameInput.value&&!!record.value;mono:true;small:true;text:"A "+nameInput.value+" "+record.value}
                Btn {
                    outline:true;width:parent.width;compact:true;text:"Добавить в список";enabled:!!nameInput.value.trim()&&!!record.value.trim()
                    objectName:"addRecord"
                    onClicked:{
                        let name=nameInput.value.trim().toLowerCase(),addr=record.value.trim()
                        if(!/^[a-z0-9][a-z0-9.-]*$/.test(name)||!sim.calculate(addr,32).mask){svc.app.message("Проверьте имя и IPv4 узла.",true);return}
                        let lines=zone.text.trim()?zone.text.trim().split(/\n/):[]
                        if(lines.some(l=>{
                            let p=l.trim().toLowerCase().replace(/^a\s+/,"").split(/\s+/)
                            return (p[0]===name&&p[1]===addr)||(p[0]==="cname"&&p[1]===name)
                        })){
                            svc.app.message("Такая запись уже есть или имя занято псевдонимом CNAME.",true);return
                        }
                        lines.push("A "+name+" "+addr)
                        zone.text=lines.join("\n");insert.checked=false;nameInput.value=""
                    }
                }
            }
        }
    }
    Column {
        visible:svc.kind==="http";spacing:8;width:parent.width
        Check {id:http;objectName:"httpService";text:"Сайт HTTP";checked:!!svc.params.http}
        Para {visible:http.checked;strong:true;small:true;text:"Главная страница · HTML"}
        Memo {id:html;width:parent.width;height:svc.guided?84:165;visible:http.checked;mono:true;text:svc.params.page??"<h2>Сервер работает!</h2>"}
    }
    Btn {visible:!svc.guided&&svc.kind==="http";compact:true;text:"Открыть HTTPS";symbol:"lock";help:"Защитить этот сайт с помощью TLS. Сначала примените изменения страницы.";onClicked:svc.choice=6}
    Check {visible:svc.kind==="ntp";id:ntp;text:"Источник времени NTP";objectName:"ntpService";checked:!!svc.params.ntp}
    Check {visible:svc.kind==="syslog";id:collectLogs;text:"Принимать Syslog";objectName:"syslogService";checked:!!svc.params.syslog}
    Check {visible:svc.kind==="tftp";id:tftp;text:"Файловый сервер TFTP";objectName:"tftpService";checked:!!svc.params.tftp}
    Check {visible:svc.kind==="tftp"&&tftp.checked;id:writable;text:"Разрешить запись на сервер";checked:!!svc.params.write}
    Btn {visible:svc.choice<6;primary:true;objectName:"saveService";symbol:"check";width:parent.width;text:"Применить  ·  "+(svc.kind==="syslog"?"Syslog":svc.kind.toUpperCase());onClicked:svc.save()}
    Column {
        visible:svc.kind==="dns"&&!svc.guided&&!!svc.params.dnsOn&&role.currentIndex===2&&svc.params.dnsMode==="recursive"
        spacing:7;width:parent.width
        readonly property var counters:{
            if(!visible)return {}
            let tick=svc.app.heartbeat
            return sim.info(panel.uid).dnsStats||({})
        }
        // Only recreate rows when a different name has actually been resolved.
        readonly property string textPath:(counters.trace||[]).join("\n")
        readonly property var path:textPath?textPath.split("\n"):[]
        id:dnsPath
        Rule {width:parent.width}
        Para {strong:true;small:true;text:"Всего с запуска службы"}
        Para {small:true;text:"Шагов "+(dnsPath.counters.steps||0)+"   ·   Из кэша "+(dnsPath.counters.hits||0)+"   ·   Ошибок "+(dnsPath.counters.failures||0)}
        Para {strong:true;small:true;text:"Последний поиск"}
        Para {
            visible:!dnsPath.path.length;small:true
            text:"Путь появится, когда клиент запросит имя. Записи в кэше ПК можно очистить командой ipconfig /flushdns."
        }
        Repeater {
            model:dnsPath.visible?dnsPath.path:[]
            Para {
                required property string modelData
                required property int index
                objectName:"dnsStep"+index
                mono:true;small:true;define:false
                text:modelData
                color:modelData==="SERVFAIL"||modelData==="NXDOMAIN"?Theme.red:
                      modelData.startsWith("NS  ")||modelData.startsWith("Кэш")?Theme.accent:Theme.ink
            }
        }
        Btn {
            objectName:"dnsClear";width:parent.width;outline:true;compact:true
            text:"Очистить кэш сервера";enabled:dnsPath.path.length>0
            help:"Удалить ответы и адреса следующих зон. Кэш компьютеров останется без изменений."
            onClicked:sim.execute(panel.uid,"dnsstat -flush")
        }
    }
    Para {
        visible:!svc.exam&&!svc.guided&&!!svc.enabledFlags[svc.choice]&&!(svc.kind==="dns"&&role.currentIndex===2);small:true
        text:!svc.ip?"Назначьте серверу постоянный IPv4.":({
            dhcp:"На клиенте выберите «Автоматически (DHCP)» и запросите адрес.",
            dns:"Укажите на ПК адрес DNS "+svc.ip+". Проверьте имя через nslookup.",
            http:"Откройте на соседнем ПК вкладку «Веб» и введите "+svc.ip+".",
            ntp:"На другом ПК выберите «Инструменты» и сверку времени с "+svc.ip+".",
            syslog:"На ПК отправьте сообщение на "+svc.ip+". Оно появится на этом сервере во вкладке «Файлы».",
            tftp:"Поместите файл на сервер и запросите его с адреса "+svc.ip+" на другом ПК."
        })[svc.kind]||""
    }
    Btn {
        visible:svc.kind==="tftp"||svc.kind==="syslog"
        width:parent.width;outline:true;compact:true;text:svc.kind==="syslog"?"Открыть журнал":"Открыть файлы";symbol:"folder-open"
        onClicked:svc.app.section="files"
    }
}
