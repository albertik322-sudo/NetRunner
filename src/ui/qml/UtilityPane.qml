import QtQuick
import QtQuick.Layouts
Column {
    id:util
    required property var panel
    readonly property var app:panel.app
    readonly property var clock:panel.dataMap.utilities||({})
    readonly property var choices:panel.router?
        ["ping","ntp","log","tftp","files","access","remote","ftp","snmp"]:
        ["ping","trace","route","dns","arp","ipconfig","routes","ntp","log","tftp","files","equipment","remote","ftp","snmp"]
    readonly property var captions:({snmp:"SNMP  ·  мониторинг",remote:"SSH и Telnet  ·  войти",access:"SSH и Telnet  ·  разрешить вход",ftp:"FTP  ·  передача файлов",equipment:"Принтер, камера, телефон и IoT",ping:"Ping  ·  доступность",trace:"Tracert  ·  путь пакета",route:"Выбор интерфейса",dns:"DNS  ·  найти адрес",arp:"ARP  ·  соседи",routes:"Таблица маршрутов",ipconfig:"Адреса всех карт",ntp:"NTP  ·  время",log:"Syslog  ·  сообщения",tftp:"TFTP  ·  передача файлов",files:"Файлы и журналы"})
    readonly property string kind:choices[pick.currentIndex]||"ping"
    readonly property string part:app.study.part
    readonly property bool router:panel.router
    readonly property bool extra:["access","remote","ftp","snmp"].includes(kind)
    readonly property bool hasAddress:!extra&&!["files","equipment","arp","routes","ipconfig","dns"].includes(kind)&&!(kind==="ntp"&&timeMode.currentIndex!==0)&&!(kind==="log"&&logMode.currentIndex===2)
    readonly property bool writing:kind==="tftp"&&direction.currentIndex===1
    readonly property var defaults:part===kind?String(app.study.pointer.extra||"").split(" "):[]
    property int outputStart:0
    property bool launched:false
    spacing:10
    function open(){
        pick.currentIndex=Math.max(0,choices.indexOf(part))
        prepare()
    }
    function prepare(){
        launched=false
        address.value=defaults[0]&&kind!=="dns"?defaults[0]:kind==="ntp"?clock.peer||"":kind==="log"?clock.collector||"":""
        fileName.value=defaults[1]||""
        query.value=kind==="dns"?defaults[0]||"":""
        timeMode.currentIndex=clock.level&&router?1:0
        logMode.currentIndex=0
    }
    function submit(){
        if(kind==="files"||kind==="equipment"){app.section=kind;return}
        let action=kind,data=""
        if(kind==="ntp")action=timeMode.currentIndex===0?"ntp":router&&timeMode.currentIndex===1?"master":"ntp-off"
        if(kind==="log"){action=["log","collector","log-off"][logMode.currentIndex];data=messageText.value}
        if(kind==="tftp"){action=["get","put","backup"][direction.currentIndex];data=fileName.value}
        if(kind==="dns")data=query.value
        let text=sim.output(panel.uid)
        let options={op:"utility",task:action,target:address.value.trim(),level:stratum.value,overwrite:replace.checked,value:data.trim()}
        if(sim.configure(panel.uid,options)){
            outputStart=text.length;launched=true
            if(!sim.running)app.message("Время остановлено. Запустите симуляцию, чтобы увидеть доставку.")
        }
    }
    Component.onCompleted:open()
    onPartChanged:if(part&&choices.includes(part))Qt.callLater(open)
    Choice {
        id:pick;objectName:"utilityChooser";width:parent.width
        model:util.choices.map(k=>util.captions[k]);onActivated:{if(util.kind==="snmp")util.app.section="snmp";else util.prepare()}
    }
    Para {
        text:({ping:"Проверить, отвечает ли узел на запрос.",trace:"Показывает маршрутизаторы по очереди. Если одно звено не ответило, проверьте следующий переход.",
            route:"Посмотрите, с какого адреса и через какую карту уйдёт пакет.",
            arp:"Список адресов соседей, с которыми это устройство уже общалось.",dns:"Найти адрес по имени через DNS этой сетевой карты.",
            ntp:"Часы сверяются по сети. После запроса дайте серверу время ответить.",log:"Syslog передаёт записи по UDP. Проверьте доставку в журнале сервера.",
            tftp:"Укажите сервер и имя файла на виртуальном диске. Для отправки разрешите запись на сервере."})[util.kind]||""
        visible:text!==""
    }
    Choice {
        id:timeMode;visible:util.kind==="ntp";width:parent.width
        model:util.router?["Сверять часы по серверу","Быть источником времени","Отключить NTP"]:["Сверять часы по серверу","Отключить NTP"]
    }
    Choice {
        id:logMode;visible:util.kind==="log"&&util.router;width:parent.width
        model:["Отправить сообщение","Отправлять события портов","Отключить отправку событий"]
    }
    Choice {
        id:direction;visible:util.kind==="tftp";width:parent.width
        model:util.router?["Скачать с сервера","Передать на сервер","Скопировать конфигурацию"]:["Скачать с сервера","Передать на сервер"]
        onActivated:if(currentIndex===2&&!fileName.value)fileName.value=panel.dataMap.name+".cfg"
    }
    Loader {active:util.kind==="access";width:parent.width;sourceComponent:Component {ServiceAccess {panel:util.panel;kind:"access"}}}
    Loader {active:util.kind==="remote"||util.kind==="ftp";width:parent.width;sourceComponent:Component {RemoteClient {panel:util.panel;kind:util.kind}}}
    EndpointField {id:address;visible:util.hasAddress;label:"Адрес получателя"}
    ConfigField {id:stratum;visible:util.kind==="ntp"&&util.router&&timeMode.currentIndex===1;label:"Уровень источника";value:String(util.clock.level||8);hint:"От 1 до 15. У следующего узла уровень увеличится на один."}
    ConfigField {id:query;visible:util.kind==="dns";label:"Имя узла";placeholder:"lab.local"}
    ConfigField {id:messageText;visible:util.kind==="log"&&!logMode.currentIndex;label:"Сообщение";value:"Проверка соединения"}
    ConfigField {id:fileName;visible:util.kind==="tftp";label:"Имя файла";placeholder:"readme.txt"}
    Choice {visible:util.writing&&count>0;width:parent.width;model:(panel.dataMap.files||[]).map(f=>f.name);displayText:"Выбрать файл";onActivated:fileName.value=currentText}
    Check {id:replace;visible:util.kind==="tftp"&&!util.writing&&(panel.dataMap.files||[]).some(f=>f.name===fileName.value);text:"Заменить локальный файл"}
    Btn {
        objectName:"runUtility";visible:!util.extra;width:parent.width;primary:true;symbol:"play"
        text:util.kind==="equipment"?"Открыть устройства":util.kind==="files"?"Открыть папку":util.kind==="tftp"?["Скачать","Передать","Сохранить копию"][direction.currentIndex]:util.kind==="ntp"?"Применить":util.kind==="log"&&!logMode.currentIndex?"Отправить":"Выполнить"
        onClicked:util.submit()
    }
    Para {visible:util.kind==="ntp";mono:true;text:{let t=app.heartbeat;return visible?sim.clockText(panel.uid):""}}
    Column {
        visible:util.launched;spacing:7;width:parent.width
        Txt {text:"Результат";strong:true}
        Memo {
            objectName:"utilityResult";mono:true;readOnly:true;width:parent.width;height:147
            text:{let t=app.heartbeat;let out=visible?sim.output(panel.uid):"";return out.slice(util.outputStart<out.length?util.outputStart:Math.max(0,out.length-450)).trim()}
        }
        Btn {compact:true;text:"Открыть терминал";symbol:"terminal-window";onClicked:util.app.section="cli"}
    }
}

