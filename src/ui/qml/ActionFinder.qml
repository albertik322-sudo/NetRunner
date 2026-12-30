import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Popup {
    id:finder
    required property var app
    width:Math.min(app.viewWidth-60,584)
    height:Math.min(app.viewHeight-108,116+Math.min(7,Math.max(1,matches.length))*56)
    parent:Overlay.overlay
    x:Math.floor((app.viewWidth-width)/2)
    y:Math.min(92,(app.viewHeight-height)/2)
    modal:true;focus:true;padding:14
    closePolicy:Popup.CloseOnEscape|Popup.CloseOnPressOutside
    background:Rectangle {color:Theme.paper;border.color:Theme.edge;radius:8}
    Overlay.modal:Rectangle {color:"#490d1b25"}
    property string targetPage:""
    property string targetTitle:""
    property var candidates:[]
    property var matches:!visible?[]:filter(search.text)
    property var actions:[
        ["plugs-connected","Соединить устройства","Нажмите на два устройства или два конкретных порта","кабель провод порт","C","wire"],
        ["note-pencil","Добавить заметку","Поставьте подпись в любой точке схемы","подпись текст комментарий","","note"],
        ["rectangle","Выделить область","Потяните за угол, чтобы отметить комнату или отдел","рамка группа офис зона отдел прямоугольник","","group"],
        ["hand-palm","Перемещать холст","Потяните за свободное место или зажмите среднюю кнопку","панорама двигать прокрутка","","hand"],
        ["arrows-out-simple","Показать всю сеть","Уместить схему и заметки в окне","масштаб зум центр","Ctrl+0","fit"],
        ["calculator","Рассчитать подсеть","Узнать маску, диапазон адресов и число узлов","префикс адрес ip subnet","", "calc"],
        ["plug","Добавить порт Ethernet","Выберите устройство и откройте его корпус","разъём модуль сетевая карта интерфейс оборудование кабель","", "physical","pc server router switch"],
        ["terminal-window","Открыть терминал","Ввести команду на устройстве или посмотреть список команд","команда консоль cli ping tracert","", "cli","pc server laptop router switch"],
        ["sliders-horizontal","Задать IPv4 и шлюз","Выберите устройство, а затем порт или сетевую карту","адрес ip сеть маска dns порт","", "config","pc server laptop router switch"],
        ["envelope-simple","Проверить связь","Отправить ping между двумя узлами","пакет ICMP запрос тест","P","probe"],
        ["stethoscope","Найти проблему","Посмотреть причину и перейти к настройке","ошибка диагностика не работает связь","", "issues"],
        ["wrench","Настроить автоматически","Сравнить варианты подключения и адресации на копии сети","подобрать ip адрес достроить авто","Ctrl+Shift+A","planner"],
        ["steps","Разобрать пакеты","Остановить время и открыть журнал кадров","анализ симуляция трафик OSI сниффер pcap пауза","", "simulation"],
        ["list-bullets","Найти устройство на схеме","Искать по имени или адресу IPv4","поиск компьютер","Ctrl+F","search"],
        ["broadcast","Настроить Wi-Fi","Изменить сеть, частоту и канал или проверить покрытие","wifi сигнал помехи стена радио преграда антенна","", "radio","ap laptop"],
        ["pulse","Измерить скорость сети","Сравнить TCP и UDP между двумя устройствами схемы","iperf iperf3 скорость потери пропускная способность джиттер нагрузка канал", "", "tools/iperf","pc laptop server"],
        ["pulse","Мониторинг портов SNMP","Наблюдать за нагрузкой, принимать события и читать OID","счётчики скорость snmp опрос нагрузка байты получено уведомления trap oid", "", "snmp","pc laptop router firewall server switch ap camera phone printer iot"],
        ["lock","Настроить HTTPS","Имя сайта, сертификат и шифрование TLS","сайт https tls сертификат ключ", "", "services/https","server"],
        ["terminal-window","Подключиться по SSH или Telnet","Открыть удалённую консоль","ssh telnet вход пароль", "", "tools/remote","pc laptop router firewall server"],
        ["lock","Разрешить удалённый вход","Слушать SSH или Telnet, проверить отпечаток ключа","ssh telnet консоль управление", "", "remoteServer","server router firewall"],
        ["folder-open","Передать файлы по FTP","Открыть папку на сервере и скопировать файл","ftp скачать передать", "", "tools/ftp","pc laptop router firewall server"],
        ["folder-open","Настроить FTP-сервер","Разрешить чтение и запись на сервер","ftp служба хранение", "", "services/ftp","server"],
        ["gear","Запустить службу","Выбрать сервер и настроить его службы","dns dhcp http syslog ntp tftp сайт","", "services","server"],
        ["path","Прокси в браузере","Открыть учебные настройки VLESS и правила выбора пути","proxy vless xray uuid прокси сервер правило","", "proxy","pc server laptop"],
        ["globe","Открыть сайт","Перейти в виртуальный браузер на выбранном устройстве","браузер страница http","", "web","pc server laptop"],
        ["arrows-out-cardinal","Настроить маршрут","Указать сеть и следующий узел на маршрутизаторе","шлюз маршрут static route","", "routes","router firewall"],
        ["globe-stand","Трансляция адресов","Опубликовать порт или дать выход из локальной сети","nat dnat snat pat проброс портов","", "nat","router firewall"],
        ["stack","Раздать адреса по DHCP","Подобрать пул для порта, зарезервировать адреса и проверить аренды","dhcp автоматический пул аренда lease ip адрес выдача автоматом исключить шлюз роутер","", "dhcp","router firewall"],
        ["arrows-left-right","Настроить IPv6","Адрес, шлюз, маршруты, соседи и проверка связи","ipv6 ra ndp slaac dhcpv6 icmpv6 адреса и префиксы","", "ipv6","router firewall pc laptop server phone camera printer iot"],
        ["shield-check","Настроить межсетевой экран","Указать зоны, проверить новый запрос и увидеть разрешённые ответы","firewall экран фильтр разрешить отследить зону сессии wan dmz","", "firewall","router firewall"],
        ["shield-check","Фильтровать пакеты по ACL","Проверить правило на примере пакета и привязать список к порту","acl фильтр firewall список доступа запретить ping icmp заблокировать доступ межсетевой экран трафик","", "acl","router firewall"],
        ["arrows-left-right","Настроить коммутацию","VLAN, корень STP, группы LACP и VTP","802.1d stp rstp vlan vtp lacp pagp транк канал коммутатор","", "switching","switch"],
        ["arrows-left-right","Подынтерфейсы 802.1Q","Настроить шлюз для каждой VLAN на одном кабеле","транк тег vlan dot1q маршрутизатор подынтерфейс","", "subinterfaces","router firewall"],
        ["shield-warning","Проверить защиту порта","Проверить коммутатор в пяти учебных ситуациях","инцидент атака безопасность arp dhcp snooping dai ipsg проверка mac bpdu storm защита","", "protection","switch"],
        ["arrows-out-cardinal","Обменяться маршрутами по OSPF","Назначить область, увидеть соседей и стоимость пути","ospf оспф маршрутизация область роутер router id igp cost dr","", "ospf","router firewall"],
        ["arrows-out-cardinal","Настроить RIPv2","Сравнить маршруты по числу переходов","rip ripv2 рип динамическая маршрутизация метрика igp","", "rip","router firewall"],
        ["arrows-out-cardinal","Посмотреть резервный путь EIGRP","Соединить соседей, сравнить метрики и понять выбор DUAL","eigrp дуал эйгрп метрика резерв igp маршрутизация rd fd","", "eigrp","router firewall"],
        ["link","Связать площадки через VPN","Настроить GRE, WireGuard, IPsec или учебную модель AmneziaWG 2","vpn впн gre wireguard awg wg2 ipsec esp ike ikev2 amnezia между офисами тоннель туннель mtu mss","", "tunnel","router firewall"],
        ["stack","Метки MPLS и таблицы VRF","Разделить клиентов или включить обмен метками LDP","mpls vrf ldp lfib метка провайдер изоляция магистраль","", "mpls","router firewall"],
        ["path","Обмен маршрутами BGP","Настроить соседей, объявить свои сети или сравнить пути","bgp ibgp ebgp as автономная система маршрутизация провайдер","", "bgp","router firewall"],
        ["shield-check","Резервирование шлюза","Подготовить второй маршрутизатор для замены основного","hsrp резерв виртуальный ip","", "hsrp","router firewall"],
        ["graph","Готовые сети","Просмотреть схемы и попробовать свои настройки","дом квартира сеть шаблон готовые сети примеры demo офис мастерская магазин галерея","", "gallery"],
        ["graduation-cap","Продолжить обучение","Открыть задания, подсказки и свой прогресс","курс урок задача звёзды лабораторная","", "library"],
        ["envelope-simple","ARP на примере записки","Почему второй ping короче первого","адрес arp mac почта лена пинг ping для новичков","", "letter"],
        ["play-circle","Как работает ARP","Два опыта с кадрами и кэшем соседей","адрес arp mac зачем шлюз пинг ping","", "arp"],
        ["book-open","База знаний","Теория, примеры и практика по теме","справка словарь что такое глоссарий объяснить термин протоколы задание","F1","dictionary"],
        ["chalkboard-teacher","Создать задание","Добавить условия проверки к собственной схеме","учитель преподаватель редактор","", "teacher"],
        ["download-simple","Проверить обновления","Текущая версия NetRunner и список изменений","обновить загрузить установить версия", "", "updates"],
        ["gear","Настроить интерфейс","Тема, подсказки, полная панель инструментов и анимация","настройки вид режим полный цвет","", "settings"]
    ]
    function normalize(text){return text.toLowerCase().replace(/ё/g,"е").replace(/[-‑]/g,"")}
    function filter(text){
        let candidatesList=targetPage?candidates:actions
        let query=normalize(text).trim().split(/\s+/)
        let found=candidatesList.filter(r=>{
            if(app.exam&&["planner","issues","dictionary","teacher","help"].includes(r[5]))return false
            if(r[5]==="updates"&&!updater.enabled)return false
            let value=normalize(r.slice(1,5).join(" "))
            return query.every(word=>value.includes(word))
        })
        if(!text.trim())return found
        let rank=r=>query.reduce((v,word)=>v+Number(normalize(r[1]).includes(word)),0)
        return found.sort((a,b)=>rank(b)-rank(a))
    }
    function start(){
        targetPage="";candidates=[];search.text="";open();results.currentIndex=0;search.forceActiveFocus()
    }
    function choose(row){
        if(!row)return
        let op=row[5],scope=row[6]
        if(scope){
            let nodes=sim.devices.filter(n=>scope.split(" ").includes(n.type))
            let selected=nodes.find(n=>n.id===app.selected)
            if(!nodes.length){
                close()
                app.message("Сначала добавьте устройство. Подойдут "+scope.split(" ").map(t=>Theme.labels[t]).join(", ")+".")
                return
            }
            if(selected||nodes.length===1){jump(op,(selected||nodes[0]).id);return}
            candidates=nodes.map(n=>[Theme.icons[n.type],n.name,Theme.labels[n.type]+(n.ip?"   "+n.ip:""),n.type,"",n.id])
            targetPage=op;targetTitle=row[1];search.text="";results.currentIndex=0;search.forceActiveFocus();return
        }
        if(targetPage){jump(targetPage,op);return}
        close()
        if(op==="wire")app.changeTool("cable")
        else if(["note","group","hand"].includes(op))app.changeTool(op)
        else if(op==="fit")app.board.fit()
        else if(op==="probe")app.startProbeTool()
        else if(op==="issues")app.diagnose()
        else if(op==="planner")app.openPlanner()
        else if(op==="simulation")app.beginSimulation(true)
        else if(op==="search")app.findDevice()
        else if(op==="dictionary")app.openDictionary()
        else if(op==="updates")app.showUpdates()
        else app.openModal(op)
    }
    function jump(page,id){
        close();app.cancelTool()
        if(page==="remoteServer")page=(sim.info(id).type==="server"?"services/":"tools/")+"access"
        if(page.includes("/")){
            let pair=page.split("/")
            app.study.point({id:id,section:pair[0],part:pair[1]},"");return
        }
        let protocol=app.protocolNames.includes(page)
        if(protocol)app.protocolPage=page
        app.select(id,protocol?"protocols":page)
        let d=app.board.nodes[id];if(d)app.board.centerDevice(d)
    }
    onMatchesChanged:results.currentIndex=matches.length?0:-1
    contentItem:Column {
        spacing:10
        RowLayout{
            width:parent.width
            Btn {symbol:"caret-left";visible:!!finder.targetPage;help:"К списку действий";compact:true;onClicked:finder.start()}
            Field {
                id:search;objectName:"actionInput";Layout.fillWidth:true
                placeholderText:finder.targetPage?finder.targetTitle+"   ·   Выберите устройство":"Что хотите сделать? Например, добавить порт"
                Keys.onUpPressed:results.decrementCurrentIndex()
                Keys.onDownPressed:results.incrementCurrentIndex()
                onAccepted:finder.choose(finder.matches[results.currentIndex])
            }
            Btn {symbol:"x";compact:true;help:"Закрыть поиск  ·  Esc";onClicked:finder.close()}
        }
        ListView{
            id:results;objectName:"actionResults"
            width:parent.width;height:parent.height-80
            model:finder.matches;clip:true;keyNavigationWraps:true
            boundsBehavior:Flickable.StopAtBounds
            ScrollBar.vertical:ScrollBar {}
            delegate:Rectangle {
                id:entry
                required property var modelData
                required property int index
                width:results.width;height:56;radius:5
                color:results.currentIndex===index?Theme.tint:hover.hovered?Theme.hover:Theme.paper
                RowLayout {
                    anchors.fill:parent;anchors.leftMargin:12;anchors.rightMargin:12;spacing:12
                    Glyph {symbol:entry.modelData[0];size:21;ink:results.currentIndex===entry.index?Theme.accent:Theme.sub}
                    Column {
                        Layout.fillWidth:true;spacing:3
                        Txt {text:entry.modelData[1];strong:true;font.pixelSize:14}
                        Txt {text:entry.modelData[2];muted:true;small:true;elide:Text.ElideRight;width:parent.width}
                    }
                    Txt {text:entry.modelData[4];small:true;muted:true}
                }
                HoverHandler {id:hover;cursorShape:Qt.PointingHandCursor}
                TapHandler {onTapped:finder.choose(entry.modelData)}
            }
            Para {visible:!results.count;text:app.exam?"Попробуйте другое слово.":"Попробуйте другое слово. По F1 можно найти термин и задание к нему.";width:parent.width-12;anchors.verticalCenter:parent.verticalCenter}
        }
        Txt {text:"↑ ↓   Выбрать      Enter   Открыть      Esc   Закрыть";muted:true;small:true;leftPadding:7}
    }
}
