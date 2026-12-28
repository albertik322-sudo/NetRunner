import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    objectName:"protectionPane"
    required property var inspector
    property int page:0
    property var fields:inspector.dataMap.protection||({})
    property var view:{let update=inspector.app.heartbeat;return sim.info(inspector.uid)}
    property var live:view?.protection||({})
    property var status:view?.ports?.[pick.currentIndex]||({})
    property bool globalOpen:false
    property var causes:["dhcp-rate-limit","arp-inspection","bpduguard","psecure-violation"]
    property var causeLabels:["Лимит DHCP","Лимит ARP","BPDU Guard","Port Security"]
    property var recover:[]
    function causeName(code){return causeLabels[causes.indexOf(code)]||code||""}
    function markRecovery(code,enable){
        let next=recover.filter(x=>x!==code)
        if(enable)next.push(code)
        recover=next
    }
    property var ports:inspector.dataMap.ports||[]
    property var port:ports[pick.currentIndex]||({})
    property int vlan:Number((fields.vlans||[])[vlans.currentIndex]||port.vlan||1)
    property bool details:false
    property bool binding:false
    property var trials:[]
    property bool stale:false
    property bool ran:false
    property int expanded:-1
    property bool trusted:ports.some(p=>p.name===port.name?dhcpTrust.checked:p.dhcpTrusted)
    spacing:10
    function vlanSettings(){
        snooping.checked=!!fields.dhcp?.includes(vlan)
        inspect.checked=!!fields.dai?.includes(vlan)
    }
    function display(){
        let p=port
        vlans.currentIndex=Math.max(0,fields.vlans?.indexOf(String(p.vlan||1))??0)
        vlanSettings()
        dhcpTrust.checked=!!p.dhcpTrusted
        arpTrust.checked=!!p.arpTrusted
        source.checked=!!p.source
        guard.checked=!!p.guard
        rate.value=String(p.storm||0)
        dhcpLimit.value=String(p.dhcpLimit||0)
        arpAuto.checked=(p.daiLimit??-1)<0
        arpLimit.value=String(arpAuto.checked?(p.arpLimit||0):p.daiLimit)
        circuit.checked=!!fields.circuit
        srcCheck.checked=!!((fields.validation??1)&1)
        dstCheck.checked=!!(fields.validation&2)
        addrCheck.checked=!!(fields.validation&4)
        recover=Array.from(fields.recovery||[])
        interval.value=String(fields.interval||300)
        details=guard.checked||!!p.storm||sim.lesson.code===42||!!p.dhcpLimit||!arpAuto.checked
        globalOpen=false
        trials=[];ran=false;expanded=-1;stale=false;binding=false
    }
    function activate(){
        let n=ports.findIndex(p=>p.name===inspector.app.desiredPort&&p.used)
        pick.currentIndex=n>=0?n:Math.max(0,ports.findIndex(p=>p.used))
        page=inspector.app.study.part==="bindings"?2:inspector.app.study.part==="trial"?1:0;display()
    }
    function change(values){
        values.op="protection"
        if(sim.configure(inspector.uid,values)){
            inspector.app.message(values.mode==="recover"?"Порт включён повторно":"Настройки защиты применены")
            stale=ran;return true
        }
        return false
    }
    function applyPolicy(){
        change({mode:"policy",port:port.name,vlan:vlan,snooping:snooping.checked,dai:inspect.checked,
            circuit:circuit.checked,validation:(srcCheck.checked?1:0)+(dstCheck.checked?2:0)+(addrCheck.checked?4:0),
            recovery:recover,interval:interval.value,dhcpLimit:dhcpLimit.value,daiLimit:arpAuto.checked?-1:arpLimit.value,
            dhcpTrusted:dhcpTrust.checked,arpTrusted:arpTrust.checked,source:source.checked,bpdu:guard.checked,rate:rate.value})
    }
    function test(){
        trials=sim.guardTest(inspector.uid,port.name);ran=true;expanded=-1;stale=false
    }
    Component.onCompleted:activate()
    Connections {
        target:inspector
        function onUidChanged(){Qt.callLater(pane.activate)}
    }
    SectionTabs {
        names:["Правила","Проверка","Адреса","Журнал"]
        activeIndex:pane.page
        hints:["Задать защиту для VLAN и выбранного порта","Проверить порт на изолированном стенде","Сверить аренды DHCP и постоянные привязки","Посмотреть блокировки на коммутаторе"]
        onPicked:i=>pane.page=i
    }
    Choice {
        id:pick;width:parent.width;objectName:"protectionPort"
        visible:pane.page<2||pane.binding&&pane.page===2
        model:pane.ports.map(p=>p.name+"    "+(p.peer||"без кабеля"))
        help:"Выберите порт. Подписано устройство на другом конце кабеля."
        onActivated:{let adding=pane.binding;pane.display();pane.binding=adding}
    }
    Column {
        visible:pane.page===0;width:parent.width;spacing:9
        Column {
            width:parent.width;spacing:6;visible:!!pane.status.fault
            Para {text:"Порт отключён защитой. "+pane.causeName(pane.status.fault)+" · VLAN "+(pane.status.faultVlan||pane.vlan);color:Theme.amber;strong:true}
            Para {small:true;text:(pane.status.retry?"До повторного включения "+pane.status.retry+" с. ":"")+"Сверьте журнал и правила. Если причина останется, порт снова отключится."}
            RowLayout {
                width:parent.width
                Btn {objectName:"recoverPort";text:"Включить порт";symbol:"power";Layout.fillWidth:true;onClicked:pane.change({mode:"recover",port:pane.port.name})}
                Btn {text:"Журнал";onClicked:pane.page=3}
            }
        }
        RowLayout {
            width:parent.width
            Txt {text:"Вся VLAN";strong:true;Layout.fillWidth:true}
            Choice {id:vlans;Layout.preferredWidth:108;model:pane.fields.vlans||["1"];help:"Изменения относятся ко всем портам этой VLAN.";onActivated:pane.vlanSettings()}
        }
        Check {id:snooping;text:"DHCP Snooping";width:parent.width;objectName:"protectDhcp";help:"Принимать ответы DHCP только с доверенных портов и запоминать выдачу адресов."}
        Check {id:inspect;text:"Проверять ARP по привязкам";width:parent.width;objectName:"protectArp";help:"DAI сопоставляет адреса, VLAN и порт с таблицей DHCP и постоянными записями."}
        Para {visible:snooping.checked&&!pane.trusted;text:"Пока нет доверенного порта DHCP. Клиенты не смогут получить адрес.";color:Theme.amber;small:true}
        Para {visible:inspect.checked||source.checked;text:"Для статических IP добавьте привязку в «Адресах». Для клиентов DHCP может понадобиться повторный запрос адреса.";small:true}
        Rectangle {width:parent.width;height:1;color:Theme.line}
        Txt {text:"Только "+(pane.port.name||"");strong:true}
        Check {id:dhcpTrust;text:"Доверять ответам DHCP";objectName:"trustDhcp";width:parent.width;help:"Для порта настоящего DHCP-сервера или линии к нему. Не включайте на клиентской розетке."}
        Check {id:arpTrust;text:"Доверять сообщениям ARP";objectName:"trustArp";width:parent.width;help:"Исключить этот порт из проверки DAI. Для одного статического устройства лучше указать привязку."}
        Check {id:source;text:"IP Source Guard";objectName:"sourceGuard";width:parent.width;help:"Проверять исходный IP, MAC, VLAN и порт по таблице привязок. Включайте только на клиентских портах."}
        Btn {objectName:"protectionLine";symbol:pane.details?"caret-down":"caret-right";text:"Защита линии";compact:true;onClicked:pane.details=!pane.details}
        Column {
            width:parent.width;spacing:7;visible:pane.details
            Check {id:guard;text:"BPDU Guard";objectName:"bpduProtection";width:parent.width;help:"Отключить порт при появлении BPDU. Выбирайте клиентские порты, где между коммутаторами нет связи."}
            ConfigField {id:rate;label:"Лимит Broadcast, кадров/с";hint:"Сколько широковещательных кадров принять за секунду. Ноль отключает ограничение."}
            ConfigField {id:dhcpLimit;objectName:"protectDhcpLimit";label:"Лимит DHCP, пакетов/с";hint:"Считаем входящие пакеты в VLAN с DHCP Snooping. Допустимо от 1 до 2048. Ноль снимает лимит."}
            Check {id:arpAuto;objectName:"protectDaiAuto";text:"Авто для ARP"+(checked?(arpTrust.checked?" · без лимита":" · 15 пакетов/с"):"");width:parent.width;help:"При DAI доверенные порты по умолчанию не ограничены. На остальных портах допускается 15 пакетов ARP за секунду."}
            ConfigField {id:arpLimit;visible:!arpAuto.checked;label:"Лимит ARP, пакетов/с";hint:"От 1 до 2048. Укажите 0, чтобы снять лимит на этом порту."}
            Para {visible:inspect.checked||snooping.checked;small:true;text:"Лимиты DHCP и ARP отключают порт при превышении. Лимит Broadcast отбрасывает лишние кадры и оставляет порт включённым."}
        }
        Btn {objectName:"protectGlobal";symbol:pane.globalOpen?"caret-down":"caret-right";text:"Весь коммутатор";compact:true;onClicked:pane.globalOpen=!pane.globalOpen;help:"Опция 82, дополнительные проверки ARP и восстановление портов."}
        Column {
            width:parent.width;spacing:7;visible:pane.globalOpen
            Check {id:circuit;objectName:"protectCircuit";text:"DHCP · добавлять опцию 82";width:parent.width;help:"В запросах с клиентских портов указывать VLAN, разъём и коммутатор. Действует в VLAN с DHCP Snooping."}
            Para {visible:circuit.checked;small:true;text:"На пути к серверу нужен доверенный порт DHCP. На ближайшем ретрансляторе или сервере разрешите опцию 82 от коммутатора."}
            Para {visible:!!pane.live.circuit;small:true;text:"Добавлено меток "+(pane.live.stamps||0)+"   ·   Возвращено "+(pane.live.returns||0)+(pane.live.skips?"   ·   Пропуски по MTU "+pane.live.skips:"")}
            Txt {text:"Дополнительные проверки DAI";strong:true;small:true}
            Check {id:srcCheck;objectName:"protectSrc";text:"MAC отправителя";width:parent.width;help:"Сверить адреса отправителя в Ethernet и ARP."}
            Check {id:dstCheck;objectName:"protectDst";text:"MAC получателя ответа";width:parent.width;help:"Сверить MAC получателя в Ethernet и ответе ARP. На запросы проверка не действует."}
            Check {id:addrCheck;objectName:"protectIp";text:"Проверять адреса IPv4";width:parent.width;help:"Отклонять нулевой, групповой и ограниченный широковещательный адрес отправителя. В ответах проверять и адрес получателя."}
            Para {visible:addrCheck.checked;color:Theme.amber;small:true;text:"Строгая проверка отклонит и пробные запросы с 0.0.0.0, которыми клиент проверяет, свободен ли адрес."}
            Txt {text:"Автоматически включать порт";strong:true;small:true}
            Para {small:true;text:"Отметьте причины, при которых коммутатор сам повторит попытку. Остальные блокировки снимаются вручную."}
            Repeater {
                model:pane.causes
                delegate:Check {
                    required property int index
                    required property string modelData
                    text:pane.causeLabels[index];objectName:"retryCause"+index;width:parent.width
                    checked:pane.recover.includes(modelData)
                    onToggled:pane.markRecovery(modelData,checked)
                }
            }
            ConfigField {id:interval;visible:pane.recover.length>0;label:"Пауза перед включением, с";hint:"От 30 до 86 400 секунд. Таймер следует времени симуляции."}
        }
        Btn {width:parent.width;text:"Применить";primary:true;objectName:"applyProtection";symbol:"check";onClicked:pane.applyPolicy()}
    }
    Column {
        width:parent.width;visible:pane.page===1;spacing:9
        Para {text:"На копии порта проверим пять ситуаций. В схеме устройства продолжат работать. Результат относится к сохранённым правилам клиентского порта."}
        Btn {text:pane.ran?"Проверить ещё раз":"Проверить порт";objectName:"runInspection";symbol:"shield-check";width:parent.width;primary:true;onClicked:pane.test()}
        Para {visible:pane.ran&&!pane.trials.length||pane.stale;color:Theme.amber;text:pane.stale?"Правила изменились. Повторите проверку.":"Для стенда нужен статический порт доступа без EtherChannel."}
        Para {visible:pane.ran&&pane.trials.length>0;small:true;text:"Нажмите на результат, чтобы узнать причину. Некоторые порты должны пропускать DHCP или BPDU."}
        Repeater {
            model:pane.trials
            delegate:Column {
                required property var modelData
                required property int index
                property bool open:pane.expanded===index
                property var t:modelData
                objectName:"inspection"+index
                width:parent.width;spacing:4
                Rectangle {width:parent.width;height:1;color:Theme.line}
                RowLayout {
                    width:parent.width
                    Column {
                        Layout.fillWidth:true;spacing:4
                        TapHandler {onTapped:pane.expanded=open?-1:index}
                        HoverHandler {cursorShape:Qt.PointingHandCursor}
                        Para {text:t.name;strong:true;muted:false;small:true}
                        Para {small:true;text:(t.stopped?"Заблокировано "+t.offered:t.limited?"Прошло "+t.passed+" из "+t.offered:"Пропущено "+t.passed+" из "+t.offered);color:t.stopped||t.limited?Theme.green:Theme.amber}
                    }
                    Btn {compact:true;symbol:open?"caret-up":"caret-down";help:"Что произошло и как изменить правило";onClicked:pane.expanded=open?-1:index}
                }
                Para {visible:open;small:true;text:t.reason+(t.mechanism?" Сработала защита "+t.mechanism+".":"")+" "+t.action}
                Btn {visible:open;compact:true;text:"К правилам";symbol:"gear";onClicked:{pane.details=index>=3;pane.page=0}}
            }
        }
    }
    Column {
        visible:pane.page===2;width:parent.width;spacing:9
        RowLayout {
            width:parent.width
            Txt {text:"Привязки   "+(pane.live.total||0);strong:true;Layout.fillWidth:true}
            Btn {symbol:pane.binding?"x":"plus";text:pane.binding?"Закрыть":"Добавить";compact:true;onClicked:pane.binding=!pane.binding}
        }
        Para {visible:!pane.binding&&!pane.live.total;text:"После подтверждения DHCP здесь появятся IP и MAC клиентов. Для статического адреса добавьте запись вручную."}
        Column {
            width:parent.width;spacing:8;visible:pane.binding
            Para {text:"Постоянная привязка для "+(pane.port.name||"")+" в VLAN "+pane.vlan+". Для другого порта выберите его вверху."}
            ConfigField {id:ip;label:"IPv4 узла";placeholder:"10.41.0.2";hint:"Собственный адрес клиентского устройства."}
            ConfigField {id:mac;label:"MAC узла";placeholder:"02:00:00:00:00:01";hint:"Адрес сетевой карты можно узнать командой ipconfig или навести указатель на разъём."}
            Btn {text:"Сохранить привязку";primary:true;symbol:"check";width:parent.width
                onClicked:if(pane.change({mode:"binding",port:pane.port.name,vlan:pane.vlan,ip:ip.value,mac:mac.value})){
                    pane.binding=false;ip.value="";mac.value=""
                }
            }
        }
        Repeater {
            model:pane.live.entries||[]
            delegate:Column {
                required property var modelData
                property var t:modelData
                width:parent.width;spacing:3
                Rectangle {width:parent.width;height:1;color:Theme.line}
                RowLayout {
                    width:parent.width
                    Txt {text:t.ip;strong:true;Layout.fillWidth:true}
                    Txt {text:t.port+"    VLAN "+t.vlan;muted:true;small:true}
                    Btn {visible:t.fixed;symbol:"trash";danger:true;compact:true;help:"Удалить постоянную привязку";onClicked:pane.change({mode:"binding",port:t.port,vlan:t.vlan,ip:t.ip,mac:t.mac,remove:true})}
                }
                Txt {text:t.mac;mono:true;small:true}
                Txt {text:t.fixed?"Статическая":"DHCP   ·   осталось "+t.seconds+" с";small:true;muted:true}
            }
        }
        Para {visible:pane.live.total>256;text:"Показаны первые 256 записей. Все привязки доступны по команде show ip source binding."}
    }
    Column {
        visible:pane.page===3;width:parent.width;spacing:10
        Para {text:pane.live.events?.length?"Последние блокировки на коммутаторе. Повторные сообщения за секунду объединены.":"Блокировок в этой сети ещё не было. Изолированные проверки порта не попадают в журнал."}
        Repeater {
            model:pane.live.events||[]
            delegate:Column {
                required property var modelData
                property var t:modelData
                width:parent.width;spacing:5
                Rectangle {width:parent.width;height:1;color:Theme.line}
                RowLayout {
                    width:parent.width
                    Txt {text:t.feature;strong:true;color:Theme.amber;Layout.fillWidth:true}
                    Txt {text:t.at+" с";muted:true;small:true}
                }
                Para {text:t.port+(t.vlan?"   /   VLAN "+t.vlan:"")+(t.count>1?"   ×"+t.count:"")+"\n"+t.detail;small:true}
                Btn {text:"Открыть порт";compact:true;symbol:"arrow-right";onClicked:{pick.currentIndex=pane.ports.findIndex(p=>p.name===t.port);pane.display();pane.page=0}}
            }
        }
    }
}

