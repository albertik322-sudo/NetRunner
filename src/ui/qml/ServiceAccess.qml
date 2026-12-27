import QtQuick
import QtQuick.Layouts
Column {
    id:settings
    required property var panel
    required property string kind
    readonly property int uid:panel.uid
    readonly property var cfg:{let r=panel.app.revision;return sim.applicationInfo(uid)}
    readonly property var activity:{let t=panel.app.heartbeat;return sim.applicationInfo(uid)}
    readonly property bool web:kind==="https"
    readonly property bool remote:kind==="access"
    readonly property bool ftp:kind==="ftp"
    readonly property bool credentials:remote?(ssh.checked||telnet.checked):ftp&&files.checked
    readonly property string primaryAddress:panel.dataMap.ip||""
    readonly property string example:aliases.value.trim().split(/[,; ]+/)[0]||"portal.test"
    spacing:9
    function apply(){
        let o={op:"apps",action:"settings"}
        if(web){
            Object.assign(o,{https:secure.checked})
            if(secure.checked)Object.assign(o,{names:aliases.value,certificate:fault.currentIndex,days:days.value,page:page.text})
        }
        if(remote)Object.assign(o,{ssh:ssh.checked,telnet:telnet.checked})
        if(ftp)Object.assign(o,{ftp:files.checked,writable:files.checked&&upload.checked})
        if(credentials)Object.assign(o,{username:user.value,pin:code.value})
        panel.apply(o)
    }
    Column {
        visible:settings.web;spacing:9;width:parent.width
        Check {id:secure;objectName:"listenHttps";text:"Сайт HTTPS  ·  TCP 443";checked:!!settings.cfg.https}
        Para {visible:!secure.checked;text:"Браузер сверит адрес сайта с сертификатом. После проверки TLS защитит содержимое страницы."}
        Column {
            visible:secure.checked;spacing:9;width:parent.width
            ConfigField {id:aliases;label:"Имена в сертификате";value:settings.cfg.names||settings.primaryAddress;placeholder:"portal.test, 10.1.0.2";hint:"Список через запятую. Для входа по имени добавьте запись на DNS-сервере."}
            Choice {id:fault;objectName:"certificateType";width:parent.width;model:["Доверенный сертификат","Самоподписанный","Срок уже истёк","Ещё не действует"];currentIndex:settings.cfg.certificate||0;help:"Выберите проблему и повторите запрос, чтобы увидеть причину отказа в браузере."}
            ConfigField {id:days;label:"Срок действия, дней";value:String(settings.cfg.days||180)}
            Para {text:"Общая страница для HTTP и HTTPS";small:true;strong:true}
            Memo {id:page;width:parent.width;height:96;mono:true;text:settings.panel.dataMap.services?.page??"<h2>Защищённое соединение</h2>"}
        }
    }
    Column {
        visible:settings.remote;spacing:9;width:parent.width
        Check {id:ssh;objectName:"listenSsh";text:"SSH  ·  TCP 22";checked:!!settings.cfg.ssh}
        Check {id:telnet;objectName:"listenTelnet";text:"Telnet  ·  TCP 23";checked:!!settings.cfg.telnet}
        Para {text:telnet.checked?"Telnet передаёт команды и учебный код открыто. Сравните с SSH в журнале пакетов.":"По SSH можно смотреть адреса, маршруты и файлы этого устройства.";color:telnet.checked?Theme.amber:Theme.sub}
    }
    Column {
        visible:settings.ftp;spacing:9;width:parent.width
        Check {id:files;objectName:"listenFtp";text:"Сервер FTP  ·  TCP 21";checked:!!settings.cfg.ftp}
        Check {id:upload;visible:files.checked;text:"Разрешить запись и замену";checked:!!settings.cfg.writable}
        Para {text:"FTP передаёт файлы без шифрования. Команды идут через порт 21, для данных сервер откроет дополнительное соединение."}
    }
    Column {
        visible:settings.credentials;spacing:8;width:parent.width
        RowLayout {
            width:parent.width
            ConfigField {id:user;label:"Пользователь";value:settings.cfg.username||"student";Layout.fillWidth:true;Layout.minimumWidth:90}
            ConfigField {id:code;label:"Учебный код";value:settings.cfg.pin||"2406";Layout.preferredWidth:108;hint:"От 4 до 8 цифр. Код хранится в файле схемы открыто."}
        }
        Para {small:true;text:(settings.panel.router?"Код общий для SSH и Telnet.":"Код общий для SSH, Telnet и FTP.")+" Он виден в схеме. Не вводите настоящий пароль."}
    }
    Btn {primary:true;objectName:"saveAccess";symbol:"check";width:parent.width;text:"Применить";onClicked:settings.apply()}
    Column {
        visible:settings.remote&&!!settings.cfg.ssh;spacing:5;width:parent.width
        Para {strong:true;small:true;text:"Отпечаток ключа SSH"}
        Para {small:true;mono:true;define:false;muted:false;text:settings.cfg.fingerprint||""}
        Para {small:true;text:"Сверьте с этим значением при входе. После открытия файла ключ создаётся заново."}
    }
    Para {
        visible:settings.web&&!!settings.cfg.https
        text:"На другом ПК откройте «Веб» и запросите https://"+(settings.cfg.names||"").split(",")[0]+". Запросов к сайту — "+(settings.activity.requests||0)+"."
    }
    Btn {visible:settings.ftp;compact:true;outline:true;width:parent.width;symbol:"folder-open";text:"Файлы сервера";onClicked:settings.panel.app.section="files"}
    Para {visible:settings.ftp&&!!settings.cfg.ftp;text:"Скачано файлов    "+(settings.activity.sent||0)+"\nЗагружено на сервер    "+(settings.activity.received||0);small:true}
    Para {visible:settings.remote&&!!settings.activity.logins;text:"Успешных входов    "+(settings.activity.logins||0);small:true}
}
