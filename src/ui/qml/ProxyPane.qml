import QtQuick
import QtQuick.Layouts
Column {
    id:config
    required property var app
    property int uid:app.selected
    property var profile:app.info.proxy||({})
    readonly property bool server:app.info.type==="server"&&role.currentIndex===0
    readonly property var live:{let update=app.heartbeat;return sim.info(uid).proxy||({})}
    readonly property var servers:{let d=app.info;return sim.proxyServers(uid)}
    readonly property var actions:server?["direct","deny"]:["direct","deny","via"]
    spacing:11
    function save(){
        let items=[]
        for(let i=0;i<rules.count;++i){
            let row=rules.get(i)
            items.push({cidr:row.cidr,action:row.action})
        }
        let v={op:"proxy",mode:server?"server":"client",enabled:power.checked,port:port.value,uuid:user.value,relay:relay.value,rules:items}
        if(sim.configure(uid,v)){
            app.message(power.checked?"Профиль VLESS включён":"Профиль сохранён и выключен")
            if(!server)app.section="web"
        }
    }
    function fill(i){
        let s=servers[i]
        if(!s)return
        relay.value=s.relay;port.value=String(s.port);user.value=s.uuid
        app.message("Параметры взяты из схемы. Проверьте адрес и нажмите «Применить».")
    }
    Component.onCompleted:{
        for(let row of profile.rules||[])rules.append({cidr:row.cidr,action:row.action})
    }
    ListModel {id:rules}
    RowLayout {
        width:parent.width
        Btn {compact:true;text:"Браузер";symbol:"arrow-left";onClicked:app.section="web";help:"К странице и истории переходов"}
        Item {Layout.fillWidth:true}
        Check {id:power;objectName:"Включён";text:"Включён";checked:config.profile.enabled!==false;help:"Выключение сохранит адрес и правила"}
    }
    Para {text:"Xray   /   VLESS поверх TCP";strong:true;muted:false;font.pixelSize:15}
    Choice {
        id:role;width:parent.width;visible:app.info.type==="server"
        model:["Сервер прокси","Клиент в браузере"]
        currentIndex:config.profile.mode==="client"?1:0
        onActivated:{
            for(let i=0;i<rules.count;++i)if(config.server&&rules.get(i).action==="via")rules.setProperty(i,"action","direct")
            if(config.server&&!user.value)user.value=sim.newProxyUser()
        }
    }
    Para {
        text:config.server?"Сервер примет запрос VLESS и сам подключится к сайту. У него должен быть путь к обеим сетям.":
            serversChoice.visible?"Выберите сервер на схеме или укажите его параметры вручную. DNS работает напрямую.":
            "На сервере откройте «Веб» → «Прокси» и включите профиль. Затем здесь можно будет взять его настройки."
    }
    Choice {
        id:serversChoice;objectName:"proxyImport"
        visible:!config.server&&config.servers.length>0
        width:parent.width;model:["Взять настройки с сервера…"].concat(config.servers.map(s=>s.name+"   ·   "+s.relay))
        help:"Подставить IPv4, TCP-порт и учебный UUID. Ближайшие адреса показаны первыми."
        onActivated:if(currentIndex>0){config.fill(currentIndex-1);currentIndex=0}
    }
    RowLayout {
        width:parent.width
        ConfigField {id:relay;visible:!config.server;Layout.fillWidth:true;label:"IPv4 прокси";value:config.profile.relay||"";placeholder:"192.168.10.1";hint:"Адрес виртуального сервера со стороны клиента"}
        ConfigField {id:port;Layout.fillWidth:config.server;Layout.preferredWidth:89;label:"Порт TCP";value:String(config.profile.port||8443);hint:"Одинаковый на клиенте и на сервере"}
    }
    ConfigField {
        id:user;label:"Учебный UUID";value:config.profile.uuid||(config.server?sim.newProxyUser():"")
        placeholder:"Скопируйте с сервера";hint:"Нужен один учебный UUID на обоих устройствах"
        // JetBrains Mono advances 0.6 em per character. Reserve both paddings and the caret.
        valueFont.family:Theme.mono
        valueFont.pixelSize:Math.max(11,Math.min(14,Math.floor((width-20)/(36*0.6))))
    }
    Btn {compact:true;visible:config.server;symbol:"arrows-clockwise";text:"Создать новый UUID";help:"После замены обновите UUID у клиентов";onClicked:user.value=sim.newProxyUser()}
    Para {small:true;color:Theme.amber;text:"Без шифрования. UUID виден в кадрах и файле схемы. Используйте только учебные значения."}
    Rectangle {width:parent.width;height:1;color:Theme.edge}
    RowLayout {
        width:parent.width
        Txt {text:"Правила";strong:true;Layout.fillWidth:true}
        Btn {
            compact:true;symbol:"plus";text:"Добавить";enabled:rules.count<32;objectName:"proxyRule"
            help:"Задать исключение для адреса или подсети"
            onClicked:rules.append({cidr:"",action:config.server?"deny":"direct"})
        }
    }
    Para {small:true;text:(rules.count?"Срабатывает первое совпадение. ":"")+(config.server?"Остальные адреса доступны напрямую.":"Остальные сайты открываются через прокси.")}
    Repeater {
        model:rules
        delegate:Column {
            required property int index
            required property string cidr
            required property string action
            id:row
            width:parent.width;spacing:5
            RowLayout {
                width:parent.width;spacing:4
                Txt {text:row.index+1;Layout.preferredWidth:20;color:Theme.sub}
                Field {
                    text:row.cidr;placeholderText:"192.168.10.0/24";Layout.fillWidth:true
                    help:"Подсеть в формате CIDR, один узел с /32 или все адреса 0.0.0.0/0"
                    onTextEdited:rules.setProperty(row.index,"cidr",text)
                }
                Btn {symbol:"caret-up";enabled:row.index>0;compact:true;help:"Переместить выше";onClicked:rules.move(row.index,row.index-1,1)}
                Btn {symbol:"trash";danger:true;compact:true;help:"Убрать правило";onClicked:rules.remove(row.index)}
            }
            Choice {
                width:parent.width-24;x:24
                model:config.server?["Напрямую","Запретить"]:["Напрямую","Запретить","Через прокси"]
                currentIndex:Math.max(0,config.actions.indexOf(row.action))
                onActivated:rules.setProperty(row.index,"action",config.actions[currentIndex])
            }
        }
    }
    Btn {width:parent.width;primary:true;symbol:"check";text:"Применить";objectName:"proxySave";onClicked:config.save()}
    Column {
        spacing:7;width:parent.width;visible:config.server&&config.live.mode==="server"
        Para {strong:true;muted:false;text:"Сейчас "+(config.live.active||0)+"   ·   Завершено "+(config.live.completed||0)+"   ·   Отказов "+(config.live.rejected||0)}
        Para {text:config.live.status||"Жду запросы клиентов."}
        Para {small:true;text:"К сайтам "+(config.live.up||0)+" Б   ·   Обратно "+(config.live.down||0)+" Б"}
    }
    Btn {
        visible:!!config.profile.mode;text:"Удалить профиль";danger:true;compact:true;symbol:"trash";help:"Удалить адрес и правила. Изменение можно отменить."
        onClicked:if(sim.configure(config.uid,{op:"proxy",remove:true}))app.section="web"
    }
}

