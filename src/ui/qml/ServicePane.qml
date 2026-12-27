import QtQuick
import QtQuick.Layouts
Column {
    id:svc
    required property var panel
    readonly property var app:panel.app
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
        if(kind!==focusPart)return false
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
        if(kind==="dhcp")Object.assign(options,{dhcp:dhcp.checked,dhcpPort:dhcpPort.currentText,lease:leaseMinutes.value,from:fromIp.value,to:toIp.value,prefix:subnet.value,gateway:gw.value,dns:ns.value})
        if(kind==="dns")Object.assign(options,{dnsOn:dns.checked,zone:zone.text})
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
    Para {visible:!svc.guided&&svc.choice<6;text:svc.descriptions[svc.choice]||"";muted:false}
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
                    text:"Без собственного IPv4 сервер не ответит. На вкладке IPv4 задайте этой карте постоянный адрес вне диапазона выдачи."
                }
                ConfigField {id:fromIp;label:"Начало пула";value:svc.params.from||"";placeholder:"192.168.10.100"}
                ConfigField {id:toIp;label:"Конец пула";value:svc.params.to||"";placeholder:"192.168.10.200"}
                RowLayout{
                    width:parent.width
                    ConfigField {id:gw;visible:!svc.guided;label:"Шлюз";value:svc.params.gateway||"";Layout.fillWidth:true}
                    ConfigField {id:subnet;label:"Префикс";value:String(svc.params.prefix||24);Layout.preferredWidth:80}
                }
                ConfigField {id:ns;visible:!svc.guided;label:"DNS для клиентов";value:svc.params.dns||""}
                ConfigField {id:leaseMinutes;visible:!svc.guided;label:"Аренда, мин";value:String(svc.params.lease||1440);hint:"Срок выдачи адреса. 60 минут составляют час, 1440 минут составляют сутки."}
                Btn {id:leaseToggle;visible:!svc.guided&&!!svc.params.dhcp;text:checked?"Скрыть аренды":"Посмотреть аренды";symbol:checked?"caret-down":"caret-right";compact:true;checkable:true}
                DhcpLeases {app:panel.app;uid:panel.uid;details:true;visible:leaseToggle.visible&&leaseToggle.checked}
        }
    }
    Column {
        visible:svc.kind==="dns";spacing:9;width:parent.width
        Check {id:dns;objectName:"dnsService";text:"Отвечать на запросы DNS";checked:!!svc.params.dnsOn}
        Column {
            visible:dns.checked;spacing:8;width:parent.width
            Para {text:svc.guided?"Имя сайта и его адрес":"Записи A, CNAME и PTR";small:true;strong:true}
            Memo {id:zone;objectName:"dnsZone";width:parent.width;height:svc.guided?80:108;mono:true;placeholderText:svc.guided?"Добавьте запись":"A lab.local 192.168.20.10";text:svc.params.zone||""}
            Btn {
                id:insert;visible:!svc.guided;compact:true;checkable:true;objectName:"dnsAssist"
                symbol:checked?"caret-down":"plus";text:"Добавить запись A"
                help:"Создайте строку из имени и IPv4. Существующие записи сохранятся."
            }
            Column {
                visible:insert.checked&&!svc.guided;spacing:7;width:parent.width
                ConfigField {id:nameInput;label:"Имя сайта";placeholder:"lab.local";hint:"Укажите только доменное имя без адреса страницы."}
                EndpointField {id:record;label:"Адрес сайта";value:svc.ip}
                Para {visible:!!nameInput.value&&!!record.value;mono:true;small:true;text:"A "+nameInput.value+" "+record.value}
                Btn {
                    outline:true;width:parent.width;compact:true;text:"Добавить в список";enabled:!!nameInput.value.trim()&&!!record.value.trim()
                    objectName:"addRecord"
                    onClicked:{
                        let name=nameInput.value.trim().toLowerCase(),addr=record.value.trim()
                        if(!/^[a-z0-9][a-z0-9.-]*$/.test(name)||!sim.calculate(addr,32).mask){svc.app.message("Проверьте имя и IPv4 узла.",true);return}
                        let lines=zone.text.trim()?zone.text.trim().split(/\n/):[]
                        if(lines.some(l=>l.trim().toLowerCase().replace(/^a\s+/,"").split(/\s+/)[0]===name)){
                            svc.app.message("Это имя уже есть. Исправьте существующую строку в списке.",true);return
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
    Para {
        visible:!svc.guided&&!!svc.enabledFlags[svc.choice];small:true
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
