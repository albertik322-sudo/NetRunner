import QtQuick
import QtQuick.Layouts
Column {
    id:client
    required property var panel
    required property string kind
    readonly property int uid:panel.uid
    readonly property bool ftp:kind==="ftp"
    readonly property var cfg:{let t=panel.app.heartbeat;return sim.applicationInfo(uid)}
    readonly property var session:cfg.terminal||({})
    readonly property var transfer:cfg.transfer||({})
    readonly property bool live:!ftp&&!!session.active
    readonly property bool working:ftp&&!!transfer.busy
    readonly property var local:(panel.dataMap.files||[]).map(f=>f.name)
    readonly property var remote:target.value===transfer.address?(transfer.names||[]):[]
    readonly property bool replace:ftp&&!!filename.value&&((dir.currentIndex===1&&local.includes(filename.value))||(dir.currentIndex===2&&remote.includes(filename.value)))
    readonly property bool writing:ftp&&dir.currentIndex===2
    readonly property var incoming:panel.app.study.part===kind?String(panel.app.study.pointer.extra||"").split(" "):[]
    spacing:9
    function send(){
        let o={op:"apps",action:ftp?["list","get","put"][dir.currentIndex]:"login",address:target.value,
            username:user.value,pin:pin.value,secure:mode.currentIndex===0,file:filename.value}
        if(!sim.configure(uid,o))return
        allow.checked=false
        if(!ftp)panel.app.section="cli"
        if(!sim.running)panel.app.message("Нажмите «Пуск», чтобы начался обмен пакетами.")
    }
    function reset(){
        let address=incoming[0]||(ftp?transfer.address:session.address)||""
        target.value=address
        mode.currentIndex=incoming[1]==="telnet"?1:0
        dir.currentIndex=0;filename.value="";allow.checked=false;pin.value=""
    }
    Component.onCompleted:reset()
    onKindChanged:if(target)reset()
    Choice {id:mode;objectName:"remoteMode";visible:!client.ftp&&!client.live;width:parent.width;model:["SSH  ·  защищённый вход","Telnet  ·  открытый текст"]}
    Para {visible:!client.ftp&&!client.live;text:mode.currentIndex?"В журнале пакетов будут видны и команды, и код входа.":"При первом входе сверьте отпечаток в настройках SSH сервера. Пока схема открыта, этот компьютер узнает тот же ключ автоматически."}
    Column {
        visible:!client.live;enabled:!client.working;width:parent.width;spacing:9
        EndpointField {id:target;label:"Удалённый узел";onValueChanged:allow.checked=false}
        RowLayout{
            width:parent.width
            ConfigField {id:user;label:"Пользователь";value:"student";Layout.fillWidth:true;Layout.minimumWidth:90}
            ConfigField {id:pin;label:"Учебный код";placeholder:"4–8 цифр";echoMode:TextInput.Password;Layout.preferredWidth:108;hint:"Смотрите настройки SSH, Telnet или FTP на удалённом узле. Используйте только учебные данные."}
        }
        Para {small:true;text:"Код задаётся в службах сервера или инструментах маршрутизатора. Не вводите настоящий пароль."}
        Choice {
            id:dir;objectName:"ftpAction";visible:client.ftp;width:parent.width
            model:["Список файлов","Скачать с сервера","Передать на сервер"]
            onActivated:{filename.value="";allow.checked=false}
        }
        Column {
            visible:client.ftp&&dir.currentIndex!==0;spacing:8;width:parent.width
            ConfigField {id:filename;label:"Имя файла";placeholder:"report.txt";onValueChanged:allow.checked=false}
            Choice {
                visible:count>0;width:parent.width;model:client.writing?client.local:client.remote
                displayText:client.writing?"Выбрать локальный файл":"Выбрать на сервере";onActivated:filename.value=currentText
            }
            Check {id:allow;visible:client.replace;text:client.writing?"Заменить на сервере":"Заменить локальный файл"}
        }
        Btn {
            width:parent.width;primary:true;objectName:"remoteSubmit"
            symbol:client.ftp?"folder-open":"terminal-window"
            enabled:!!target.value.trim()&&!!user.value.trim()&&!!pin.value&&(!client.ftp||dir.currentIndex===0||!!filename.value)&&(!client.replace||allow.checked)
            text:client.working?"Передача…":client.ftp?["Запросить список","Скачать","Передать"][dir.currentIndex]:"Подключиться"
            onClicked:client.send()
        }
    }
    Para {
        visible:!!text
        text:client.ftp?(client.transfer.state||""):(client.session.state||"")
        color:client.ftp?client.working?Theme.sub:client.transfer.success?Theme.green:Theme.red:client.live?Theme.green:Theme.sub
    }
    Para {visible:client.ftp&&!!text;small:true;mono:true;define:false;text:client.transfer.reply||""}
    Column {
        visible:client.ftp&&!client.working&&dir.currentIndex===0
        width:parent.width;spacing:5
        Repeater {
            model:client.remote
            Btn {required property string modelData;objectName:"download-"+modelData;compact:true;alignLeft:true;outline:true;width:parent.width;symbol:"file-text";text:modelData
                help:"Подставить имя для скачивания";onClicked:{dir.currentIndex=1;filename.value=modelData}}
        }
        Para {visible:!!client.transfer.success&&!!client.transfer.address&&client.transfer.address===target.value&&!client.remote.length&&client.transfer.action==="list";text:"На сервере пока нет файлов."}
    }
    Btn {visible:client.ftp;compact:true;width:parent.width;outline:true;text:"Мои файлы";symbol:"folder-open";onClicked:client.panel.app.section="files"}
    Btn {visible:client.live;primary:true;width:parent.width;text:"В терминал";symbol:"terminal-window";onClicked:client.panel.app.section="cli"}
    Btn {visible:client.live;compact:true;text:"Завершить сеанс";onClicked:sim.configure(client.uid,{op:"apps",action:"disconnect"})}
}
