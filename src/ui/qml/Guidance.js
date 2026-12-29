.pragma library
// The text of a teacher's hint is always inert. Commands here come from
// known verbs and validated address fields. They open as editable drafts.
function links(rule, code, info, items) {
    var id=Number(rule.id)||0, kind=rule.type, value=String(rule.value||""), data=value.split(" ")
    var node=info(id)||{}, port=rule.port||"", list=[]
    function add(label,section,target,options) {
        var opt=options||{}
        list.push({title:label,section:section,id:target===undefined?id:target,
                   port:opt.port===undefined?(kind==="vlanGateway"||target&&target!==id?"":port):opt.port,
                   protocol:opt.protocol||"",part:opt.part||"",extra:opt.extra||"",
                   command:opt.command||"",note:opt.note||"",action:opt.action||""})
    }
    function proto(label,key,target,portName,part){
        add(label,"protocols",target,{port:portName,protocol:key,part:part})
    }
    function command(label,cmd){
        if(!cmd||cmd.length>96||!/^[-a-zA-Z0-9._:/ ]+$/.test(cmd))return
        add(label,"cli",id,{command:cmd,note:"Команда уже в строке. Проверьте её и нажмите Enter."})
    }
    function name(other){return ((info(other)||{}).name||"Узел "+other)}
    function get(kind,ip){
        var matches=items.filter(d=>d.type===kind)
        if(ip){
            var exact=matches.find(d=>{
                var n=info(d.id)||{}
                return n.ip===ip||(n.ports||[]).some(p=>p.ip===ip)
            })
            if(exact)return exact.id
        }
        return matches.length===1?matches[0].id:0
    }
    if(kind==="lanBuild"){add("С чего начать","lab",0,{action:"begin"});return list}
    if(!node.type){add("Вернуть устройство","missing",id,{action:"missing"});return list}
    if(!node.power&&kind!=="adapter"&&kind!=="power")add("Включить питание","physical")
    var dst=Number(data[0])||0, dest=info(dst)||{}
    if(code===29&&rule.serverFix)
        add("IPv4 сервера","config",3,{action:"serverIp"})
    switch(kind){
    case "power":
        add("Питание · "+node.name,"physical");break
    case "link":
        add("Начать кабель","cable",id,{action:"cable",extra:dst,note:"Теперь нажмите на "+name(dst)+" и выберите свободный порт."})
        if(dest.type)add("Порты · "+name(dst),"physical",dst)
        break
    case "inspect":
        if(code===26)add("Открыть опыт","letter",0,{action:"letter"})
        add(code===28?"Путь к странице":"Открыть "+value,"packet",id,{action:"inspect",extra:value})
        if(code===26) {
            add("Отправить ping","probe",id,{action:"probe",extra:2})
            if(value==="ARP")add("Подробно по кадрам","arp",0,{action:"walk"})
            command("Таблица ARP","arp -a")
        }
        if(code===28)add("Запросить страницу","web",id,{action:"browse",extra:rule.site||"lab.local"})
        break
    case "ping":case "deny":
        if(!node.ip&&node.type!=="router")add("IPv4 · "+node.name,"config")
        if(dest.type&&!dest.power)add("Питание · "+dest.name,"physical",dst)
        if(dest.type&&!dest.ip&&dest.type!=="router")add("IPv4 · "+dest.name,"config",dst)
        if(dest.type)add("Послать ping","probe",id,{action:"probe",extra:dst})
        if(dest.ip)command("Вставить ping","ping "+dest.ip)
        add("Терминал","cli")
        break
    case "ip":case "inSubnet":case "gateway":case "dhcp":
        if(kind==="dhcp"&&code===29&&!info(3)?.services?.dhcp)add("Пул на сервере","services",3,{part:"dhcp"})
        add(kind==="dhcp"?"DHCP · "+node.name:"IPv4 · "+node.name,"config",id,{part:kind})
        if(kind==="gateway"||kind==="dhcp")command("Показать настройки","ipconfig")
        if((code===25||code===30)&&(kind==="inSubnet"||kind==="ip"))add("Показать на схеме","subnet",0,{action:"subnet"})
        if(kind==="inSubnet"||kind==="ip")add("Рассчитать сеть","calc",0,{action:"calc",extra:value})
        if(code===44)proto("Аренды R5","dhcp",5,"","leases")
        if(code===40)add("Привязки SW4","protection",4,{part:"bindings"})
        break
    case "adapter":
        if(node.power&&node.ports.length>1)add("IPv4 для архива","config",id,{port:rule.second||node.ports[1].name})
        add("Открыть корпус","physical");break
    case "relay":case "vlan":case "trunk":case "interface":case "dynamic":
        add(port?"Порт "+port:"Выбрать порт","config",id,{part:kind});break
    case "vlanGateway":
        add("Шлюз VLAN "+port,"subinterfaces",id,{part:"dot1q",port:rule.trunk||"Gi0/0",extra:port})
        add("Терминал","cli");break
    case "staticPath":case "route":add("Добавить маршрут","routes");break
    case "ospf":case "rip":case "eigrp":case "abr":
        var key=kind==="abr"?"ospf":kind
        proto(key.toUpperCase()+" · "+node.name,key,id,port,"ports")
        add("Таблица маршрутов","routes")
        break
    case "eigrpReserve":proto("Пути DUAL","eigrp",code===43?3:id,"","dual");break
    case "lacp":
        add("Группа LACP","switching",id,{part:"lacp"})
        add("Порт Gi0/1","config",id,{port:"Gi0/1",part:"lacp"})
        add("Порт Gi0/2","config",id,{port:"Gi0/2",part:"lacp"})
        break
    case "vtp":add("Состояние VTP","switching",id,{part:"vtp"});break
    case "root":case "blocked":case "rapid":case "loopGuard":
        add("Настроить STP","switching",id,{part:"stp"})
        add("Таблицы","table");break
    case "failover":case "gatewayFailover":
        if(code===34)proto("Резерв HSRP","hsrp",4)
        if(code===17)add("Группа LACP","switching",3,{part:"lacp"})
        add("Проверить отказ","lab",0,{action:"assess"});break
    case "accessGuard":
        if(value==="dhcp"&&code===40)add("Доверенный порт","protection",id,{port:rule.trusted||"Fa0/2",part:"dhcp"})
        add("Защита "+port,"protection",id,{part:value});break
    case "bgpPeer":case "bgpRoute":
        if(kind==="bgpRoute"&&code===37&&id===5)proto("Сети R3","bgp",3,"","networks")
        proto("BGP · "+node.name,"bgp",id,"",kind==="bgpPeer"?"peers":"paths");break
    case "hsrp":proto("HSRP · "+port,"hsrp",id,port);break
    case "nat":case "publish":proto(kind==="nat"?"Настроить PAT":"Проброс TCP","nat",id,port,code===23?"indirect":kind);break
    case "aclDrop":
        var router=code===23||code===20?3:get("router")
        if(router)proto("Правила ACL","acl",router,"Gi0/0")
        else add("Диагностика","issues",0,{action:"diagnose"})
        break
    case "tunnel":
        proto("VPN · "+node.name,"tunnel",id,"",code===39?"mss":"")
        if(dest.type)proto("VPN · "+name(dst),"tunnel",dst)
        break
    case "poolSafe":proto("Настроить пул","dhcp",id,"Gi0/0");break
    case "ntp":case "syslog":case "file":
        if(dest.type==="server")add("Службы · "+dest.name,"services",dst,{part:kind==="file"?"tftp":kind})
        if(dest.ip){
            add(kind==="ntp"?"Сверить часы":kind==="syslog"?"Отправить в журнал":"Запросить файл","tools",id,{part:kind==="ntp"?"ntp":kind==="file"?"tftp":"log",extra:dest.ip+(kind==="file"&&data[1]?" "+data[1]:""),note:"Адрес сервера уже подставлен. Проверьте поля и нажмите основную кнопку."})
            if(kind==="ntp")command("Вставить ntp","ntp "+dest.ip)
            if(kind==="syslog")command("Вставить syslog","syslog "+dest.ip+" Test")
            if(kind==="file"&&/^[a-zA-Z0-9_-]+[.][a-zA-Z0-9]+$/.test(data[1]))command("Вставить tftp","tftp "+dest.ip+" get "+data[1])
        }
        if(kind==="file")add("Открыть файлы","files")
        break
    case "dns":
        var dnsId=get("server",node.dns)||get("server",data[1])
        var dnsNode=dnsId?info(dnsId):null
        if(!node.dns||dnsNode&&node.dns!==dnsNode.ip)add("DNS на "+node.name,"config",id,{part:"dns"})
        if(dnsNode)add("DNS · "+dnsNode.name,"services",dnsId,{part:"dns"})
        command("Вставить nslookup","nslookup "+data[0])
        break
    case "http":
        var httpId=get("server",value.split(":")[0])
        if(code===39)proto("Проверить MSS","tunnel",3,"","mss")
        if(httpId&&!info(httpId)?.services?.http)add("Включить HTTP","services",httpId,{part:"http"})
        if(code&&/^[a-zA-Z0-9._-]+(:[0-9]{1,5})?$/.test(value))add("Открыть сайт","web",id,{action:"browse",extra:value})
        else add("Открыть браузер","web")
        add("IPv4 и DNS","config")
        break
    case "wave":
        if(["pulse","paths","low","high"].includes(value)){
            add("Открыть рельеф","meter",id,{action:"waveRoom"})
            add("Разбор эха","meter",id,{action:"waveEcho"})
            break
        }
        if(["passage","shadow","bounce"].includes(value))add("Показать "+node.name,"lab",id,{action:"waveMove"})
        if(["budget","sinr","fast","short"].includes(value))add("Wi-Fi · "+node.name,"radio",id,{part:"coverage"})
        add("Замер у ноутбука","meter",id===4?5:1,{action:"measure",extra:id})
        if(value==="budget"||value==="reply")add("Мощность ноутбука","radio",1)
        if(value==="bounce")add("Пути в рельефе","meter",id,{action:"waveRoom"})
        break
    case "signal":case "fixed":case "wifi":case "secureWifi":case "clear":case "band":
        add("Wi-Fi · "+node.name,"radio",id,{part:"coverage"})
        if(node.type==="laptop"&&get("ap"))add("К точке доступа","radio",get("ap"),{part:"coverage"})
        if(kind==="signal")add("Измерить сигнал","meter",id,{action:"measure"})
        if(kind==="clear")add("Измерить сигнал","meter",code===15?1:id,{action:"measure",extra:id})
        break
    case "obstacle":
        add("К преграде","wall",id,{action:"wall",extra:value})
        add("К точке доступа","radio",id,{part:"coverage"});break
    default:
        add("К устройству","config")
    }
    return list
}

// Preserve teacher-authored rules and stored task identities. A native
// exercise can explain its goal with names from the current drawing.
function titleFor(rule,code,info){
    if(!code)return rule.label
    const a=info(rule.id)?.name,b=rule.type==="ping"?info(Number(rule.value))?.name:""
    if(rule.type==="ping"&&a&&b)return "Проверка связи   "+a+" → "+b
    if(rule.type==="inspect"&&code===28)return ({DNS:"Узнайте, как ПК находит адрес",TCP:"Посмотрите, как начинается соединение",HTTP:"Найдите просьбу прислать страницу и ответ"})[rule.value]||rule.label
    if(rule.type==="gateway"&&code===27)return "ПК1 знает, через какой порт R3 идти к серверу"
    return rule.label
}
function hintFor(rule,code,info){
    if(!code)return rule.hint
    if(code===29&&rule.serverFix)return "Серверу нужен постоянный адрес в той же сети, что и ПК. Откройте «IPv4 сервера» и выберите «Вручную». Лампочка подскажет подходящий адрес."
    if(rule.type==="ping"){
        const a=info(rule.id),b=info(Number(rule.value))
        if(!a?.type||!b?.type)return "Верните удалённое устройство с помощью Ctrl+Z и повторите проверку."
        if(!a.power||!b.power)return "Сначала включите "+(!a.power?a.name:b.name)+". Откройте корпус и нажмите кнопку питания."
        if(!a.ip||!b.ip)return "Сначала задайте адрес на "+(!a.ip?a.name:b.name)+(code===29||code===6?" через DHCP.":" в разделе IPv4.")+" Затем вернитесь к проверке."
        return "Нажмите «Послать ping». "+a.name+" попросит ответ у "+b.name+" по адресу "+b.ip+". Для ручной проверки подставьте команду и нажмите Enter."
    }
    if(rule.type==="link")return "Нажмите «Начать кабель». Первый конец уже выбран. Щёлкните по корпусу "+(info(Number(rule.value))?.name||"второго устройства")+"."
    if(code===28&&rule.type==="inspect")return "Откройте «Путь к странице». Листайте сообщения кнопкой «Дальше» до ответа сайта. Если журнал пуст, нажмите «Запросить страницу»."
    if(code===6&&rule.type==="dhcp")return "На ПК1 выберите «Автоматически (DHCP)» и нажмите «Запросить адрес». Сравните выданный IPv4 с пулом Сервера2."
    if(code===29&&rule.type==="dhcp"&&!info(3)?.services?.dhcp)return "На Сервере3 включите DHCP. Задайте начало и конец диапазона в подсети сервера и тот же префикс, затем нажмите «Применить»."
    if(code===5&&rule.type==="interface")return "Включите "+rule.port+". Попробуйте адрес "+rule.value.split("/")[0]+" с префиксом "+rule.value.split("/")[1]+". Он должен совпадать со шлюзом ПК на этом кабеле."
    if(code===4&&rule.type==="vlan")return "Попробуйте на "+rule.port+" режим Access и VLAN "+rule.value+". Для связи обоим портам нужен один номер."
    if(code===2||code===25)return rule.pairHint||"Выберите два свободных адреса в одной подсети. Префикс на обоих ПК должен совпадать."
    if(code===30)return "Для 24 ПК и шлюза нужны 25 мест. Попробуйте префикс 27 и укажите в поле шлюза адрес порта R2."
    if(rule.type==="dns"){
        const name=rule.value.split(" ")[0],target=info(code===33?6:2)
        return "В поле DNS компьютера укажите адрес сервера имён. Пример записи для сайта\nA "+name+" "+(target?.ip||"IPv4")+"\nПроверьте ответ командой nslookup "+name+"."
    }
    if(rule.type==="http")return "Проверьте службу HTTP. Попробуйте открыть «"+rule.value+"» в браузере на "+(info(rule.id)?.name||"клиенте")+". Код 200 означает, что страница получена. При повторе 304 подтверждает сохранённую копию."
    if(rule.type==="secureWifi")return "На ноутбуке выберите защищённую сеть своей точки доступа. В исходной схеме ключ campus-lab. Если меняли его на точке, используйте новый."
    if(code===27&&rule.type==="gateway")return "Найдите вход R3 со стороны ПК1. Выберите его адрес в поле «Основной шлюз» на ПК1 и примените настройки."
    if(code===33&&rule.type==="inSubnet")return "Найдите на R5 адрес порта со стороны студии и укажите его как шлюз. DNS работает на Сервере6. Выберите компьютеру свободный адрес в сети шлюза."
    if(code===36&&rule.type==="adapter")return "Выберите карту сервера, к которой подключён архив. Задайте свободный адрес из подсети ПК2 и его префикс."
    if(code===40&&rule.type==="accessGuard")return "На SW4 включите DHCP Snooping для VLAN клиентов. Доверяйте ответам только с порта основного сервера. Проверьте подключения по кабелям."
    return rule.hint
}
