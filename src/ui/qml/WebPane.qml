import QtQuick
import QtQuick.Layouts
Column {
    id:browse
    required property var app
    readonly property int uid:app.selected
    readonly property var cfg:app.info.proxy||({})
    readonly property var flow:{let t=app.heartbeat;return sim.webStatus(uid)}
    readonly property var cert:flow.certificate||({})
    function date(seconds){
        return seconds?Qt.formatDate(new Date(Number(seconds)*1000),"dd.MM.yyyy"):""
    }
    property string shownAddress:flow.url||""
    spacing:11
    function open(){sim.browse(uid,url.text)}
    function move(step){sim.navigate(uid,step);url.text=sim.webStatus(uid).url||""}
    onShownAddressChanged:if(shownAddress&&url&&!url.activeFocus)url.text=shownAddress
    RowLayout {
        width:parent.width;spacing:2;visible:!app.study.focusForm
        Btn {compact:true;symbol:"caret-left";help:"Назад по истории этого браузера";enabled:!!browse.flow.back;onClicked:browse.move(-1)}
        Btn {compact:true;symbol:"caret-right";help:"Вперёд по истории";enabled:!!browse.flow.forward;onClicked:browse.move(1)}
        Btn {compact:true;symbol:"arrow-clockwise";help:"Снова запросить текущую страницу";enabled:!!browse.shownAddress;onClicked:browse.move(0)}
        Item {Layout.fillWidth:true}
        Btn {
            objectName:"proxyTab";compact:true;symbol:"path";text:"Прокси"
            active:!!browse.cfg.enabled
            help:"Настроить профиль Xray с протоколом VLESS для виртуального браузера"
            onClicked:app.section="proxy"
        }
    }
    RowLayout {
        width:parent.width
        Field {
            id:url;objectName:"webUrl";Layout.fillWidth:true;Layout.minimumWidth:90
            help:"Например, https://portal.test или http://[2001:db8::53]/. Для имени проверяются доступные адреса IPv6 и IPv4."
            placeholderText:"Адрес в виртуальной сети"
            Component.onCompleted:{
                let t=app.study.pointer
                text=(t.id===browse.uid&&t.section==="web"&&t.url)||browse.shownAddress||"lab.local"
            }
            onAccepted:browse.open()
        }
        Btn {objectName:"openWebsite";symbol:"arrow-right";help:"Открыть сайт";primary:true;onClicked:browse.open()}
    }
    Para {visible:!sim.running;text:"На паузе запрос ждёт отправки. Нажмите «Пуск».";color:Theme.amber}
    RowLayout {
        width:parent.width;visible:!!browse.flow.target
        Para {
            Layout.fillWidth:true;small:true;define:false
            text:(browse.flow.route||"")+(browse.flow.rule?"  ·  правило "+browse.flow.rule:"")+(browse.flow.target?"\n"+browse.flow.target:"")
        }
        Column {
            spacing:2
            Txt {
                small:true;strong:true;anchors.right:parent.right
                text:browse.flow.status?(browse.flow.tls?"HTTPS ":"HTTP ")+browse.flow.status:browse.flow.state==="wait"?"Запрос":"Ошибка"
                color:browse.flow.state==="ok"?Theme.green:browse.flow.state==="wait"?Theme.sub:Theme.red
            }
            Txt {visible:!!text;small:true;color:Theme.sub;text:browse.flow.ms===undefined?"":Number(browse.flow.ms).toLocaleString(Qt.locale("ru"),"f",browse.flow.ms<10?2:0)+" мс"}
        }
    }
    Column {
        visible:!!browse.flow.headers&&!app.study.focusForm;width:parent.width;spacing:5
        Btn {
            id:showHeaders;objectName:"showHttpHeaders";compact:true;checkable:true;outline:true
            symbol:checked?"caret-down":"caret-right"
            text:browse.flow.cached?"Страница из кэша":"Заголовки ответа"
            help:"Посмотреть, сколько байтов передал сайт, и сравнить ETag при повторном запросе."
        }
        Column {
            visible:showHeaders.checked;width:parent.width;spacing:5
            Para {small:true;text:(browse.flow.reused?"Повторное соединение TCP. ":"")+(browse.flow.cached?"Сервер подтвердил, что страница не менялась. В ответе только заголовки.":"Переданы заголовки и содержимое страницы.")}
            Para {small:true;text:"Ответ HTTP  "+(browse.flow.networkBytes||0)+" Б   ·   Содержимое  "+(browse.flow.bodyBytes||0)+" Б"}
            Para {small:true;mono:true;define:false;text:browse.flow.headers||""}
        }
    }
    Column {
        visible:!!browse.flow.tls&&!!browse.cert.name;width:parent.width;spacing:7
        Btn {
            id:showCert;objectName:"showCertificate";symbol:checked?"caret-down":"lock";compact:true;checkable:true;outline:true
            text:browse.flow.verified?"Сертификат проверен":"Ошибка сертификата"
            help:"Показать имя сайта, организацию, срок действия и отпечаток сертификата."
        }
        Column {
            visible:showCert.checked;spacing:4;width:parent.width
            Para {text:"TLS 1.3    "+(browse.cert.name||"");strong:true;muted:false}
            Para {text:"Издатель    "+(browse.cert.issuer||"")+"\n"+browse.date(browse.cert.start)+" — "+browse.date(browse.cert.end);small:true;define:false}
            Para {text:"Отпечаток SHA-256";strong:true;small:true}
            Para {text:browse.cert.fingerprint||"";mono:true;small:true;define:false}
        }
    }
    Rectangle {
        width:parent.width;implicitHeight:Math.max(207,htmlPage.height+32);color:Theme.desk;radius:6;border.color:Theme.edge
        Txt {
            id:htmlPage;x:14;y:12;width:parent.width-28;wrapMode:Text.Wrap
            textFormat:browse.flow.status?Text.StyledText:Text.PlainText
            text:{
                let t=app.heartbeat
                let raw=sim.webPage(browse.uid)||"Введите имя сайта, IPv4 или IPv6 в квадратных скобках и нажмите Enter."
                return raw.replace(/<(?!\/?(?:h[1-6]|p|b|strong|i|u|br|ol|ul|li)\s*>)[^>]*>/gi,"")
            }
        }
    }
    Check {
        objectName:"proxyToggle";visible:browse.cfg.mode==="client";checked:!!browse.cfg.enabled;text:"Прокси VLESS"
        help:"Повторите запрос с прокси и без него, чтобы сравнить адреса на схеме"
        onClicked:{
            if(sim.configure(browse.uid,Object.assign({},browse.cfg,{op:"proxy",enabled:checked}))){
                if(browse.shownAddress)browse.move(0)
            }else checked=!!browse.cfg.enabled
        }
    }
    Para {visible:!app.study.focusForm;small:true;text:"Браузер открывает страницы только внутри схемы. Поддерживается простой HTML без скриптов и внешних ресурсов."}
}

