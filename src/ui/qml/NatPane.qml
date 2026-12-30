import QtQuick
import QtQuick.Layouts
Column {
    id:pane
    required property var panel
    readonly property bool exam:Theme.examMode||panel.app.exam
    readonly property int portOffset:exam?1:0
    property var ports:(panel.dataMap.ports||[]).filter(p=>!p.loopback)
    property var labels:(exam?["Выберите порт"]:[]).concat(ports.map(p=>p.name+"    "+(p.ip||(p.dhcp?"DHCP":"без адреса"))))
    property var state:panel.dataMap.nat||({})
    property var live:panel.live.nat||({})
    property var modes:["pat","tcp","udp","static","pool"]
    property string mode:modes[choice.currentIndex]||"pat"
    property bool tuning:panel.app.study.part==="tune"
    property bool timing:false
    property string expanded:""
    property bool publication:mode==="tcp"||mode==="udp"
    property var internal:ports[lan.currentIndex-portOffset]||({})
    property var external:ports[wan.currentIndex-portOffset]||({})
    property bool adding:!state.dynamic&&!state.rules?.length
    property bool table:panel.app.sample?.key==="12-home"||panel.app.study.part==="table"
    spacing:10
    RowLayout{
        width:parent.width
        Txt {text:"Правила NAT";strong:true;Layout.fillWidth:true}
        Btn {compact:true;text:adding?"Скрыть":"Добавить";symbol:adding?"caret-up":"plus";onClicked:pane.adding=!pane.adding}
    }
    RowLayout {
        width:parent.width;visible:!!pane.state.dynamic
        Para {text:pane.state.dynamic||"";Layout.fillWidth:true;muted:false}
        Btn {symbol:"trash";danger:true;compact:true;help:"Выключить исходящую трансляцию. Пул и ACL сохранятся.";onClicked:{
            if(panel.apply("nat",{mode:"dynamic",remove:true}))pane.adding=true
        }}
    }
    Column {
        width:parent.width;spacing:5
        readonly property var advice:pane.exam?({}):pane.live.advice||({})
        readonly property var tip:pane.panel.app.study.pointer
        readonly property bool explained:!!tip.diagnosis&&tip.id===pane.panel.uid&&tip.section==="protocols"&&
            !!advice.message&&(tip.text||"").startsWith(advice.message)
        visible:!!advice.guard
        Para {small:true;visible:!parent.explained;text:parent.advice.message||"";color:Theme.amber}
        Btn {
            width:parent.width;objectName:"usePatNetwork";compact:true;outline:true;symbol:"arrows-left-right"
            text:"Использовать "+(parent.advice.network||"")
            help:"PAT будет выбирать отправителей из внутренней сети. Прежний список останется без изменений. Отмена через Ctrl+Z."
            onClicked:{
                if(pane.exam)return
                const pinned=parent.explained
                const rule=parent.advice
                if(pane.panel.apply("nat",{mode:"reassign",inside:rule.inside,outside:rule.outside,guard:rule.guard})&&pinned)
                    pane.panel.app.study.pointer={}
            }
        }
    }
    Check {visible:!!pane.state.hairpin||!!pane.state.rules?.length||!!pane.state.dynamic;width:parent.width
        objectName:"natHairpin";text:"Внешний адрес внутри сети";checked:!!pane.state.hairpin
        help:"Hairpin NAT позволяет открыть сервер из локальной сети по его внешнему адресу. Для клиента настройте PAT или статическую трансляцию."
        onToggled:if(checked!==!!pane.state.hairpin)pane.panel.apply("nat",{mode:"hairpin",enabled:checked})
    }
    Para {visible:!!pane.state.hairpin;small:true;text:"Hairpin NAT   ·   Пакетов "+(pane.live.reflected||0)}
    Repeater {
        model:pane.state.rules||[]
        delegate:RowLayout {
            required property var modelData
            width:parent.width
            Column {
                Layout.fillWidth:true;spacing:4
                Txt {text:modelData.mode==="static"?"Один к одному":modelData.mode.toUpperCase()+"  ·  DNAT";small:true;strong:true}
                Para {text:modelData.global+(modelData.external?":"+modelData.external:"")+" → "+modelData.local+(modelData.internal?":"+modelData.internal:"");mono:true;muted:false}
            }
            Btn {symbol:"trash";danger:true;compact:true;help:"Снять правило трансляции";onClicked:panel.apply("nat",Object.assign({remove:true},modelData))}
        }
    }
    Column {
        visible:pane.adding;spacing:9;width:parent.width
        Choice {id:choice;objectName:"natAction";model:["Общий адрес  ·  PAT","Проброс TCP  ·  DNAT","Проброс UDP  ·  DNAT","Один к одному  ·  NAT","Пул адресов  ·  SNAT"];width:parent.width
            currentIndex:panel.app.study.part==="publish"||pane.state.dynamic?1:0
            onActivated:advertised.value=pane.publication?pane.external.ip||"":""
        }
        Para {text:pane.publication?"Откройте один порт внутреннего сервера для обращений из внешней сети. Другие порты этого сервера не изменятся.":
            pane.mode==="pat"?"Все устройства внутренней подсети смогут выходить под адресом внешнего порта.":
            pane.mode==="pool"?"Укажите диапазон внешних адресов. У каждого узла будет свой адрес до истечения записи.":
            "Внешний и внутренний адреса будут заменять друг друга в обоих направлениях для всех служб."}
        Para {text:"Внутренняя сеть";strong:true;small:true}
        Choice {id:lan;objectName:"natInside";width:parent.width;model:pane.labels;currentIndex:Math.max(0,pane.ports.findIndex(p=>p.nat===1)+pane.portOffset)}
        Para {text:"Внешняя сеть";strong:true;small:true}
        Choice {id:wan;objectName:"natOutside";width:parent.width;model:pane.labels
            currentIndex:{let i=pane.ports.findIndex(p=>p.nat===2);return i>=0?i+pane.portOffset:pane.exam?0:lan.currentIndex===0?1:0}
            onActivated:if(pane.publication)advertised.value=pane.external.ip||""
        }
        Para {
            visible:!!pane.external.dhcp;small:true
            text:pane.mode==="pat"?"PAT возьмёт адрес из аренды DHCP. При смене адреса активные соединения придётся открыть заново.":
                "Внешний порт получает адрес по DHCP. Если он сменится, проверьте правило."
        }
        RowLayout{
            visible:pane.publication||pane.mode==="static";width:parent.width;spacing:8
            ConfigField {id:advertised;label:"Внешний IPv4";value:pane.publication?pane.external.ip||"":"";placeholder:"Свободный адрес";Layout.fillWidth:true;hint:"Сюда обращаются внешние клиенты"}
            ConfigField {id:exposed;label:"Порт";visible:pane.publication;value:pane.mode==="udp"?"53":"8080";Layout.preferredWidth:76;hint:"Номер порта, который укажут клиенты"}
        }
        RowLayout{
            visible:pane.publication||pane.mode==="static";width:parent.width;spacing:8
            ConfigField {id:local;label:"Внутренний IPv4";placeholder:"Адрес сервера";Layout.fillWidth:true;hint:"Укажите адрес получателя в локальной сети"}
            ConfigField {id:service;label:"Порт";visible:pane.publication;value:pane.mode==="udp"?"53":"80";Layout.preferredWidth:76;hint:"Порт службы на внутреннем сервере"}
        }
        RowLayout{
            visible:pane.mode==="pool";width:parent.width;spacing:8
            ConfigField {id:first;label:"Начало пула";Layout.fillWidth:true;placeholder:"198.51.100.10"}
            ConfigField {id:last;label:"Конец пула";Layout.fillWidth:true;placeholder:"198.51.100.20"}
        }
        Check {id:overload;text:"Разделять адреса по портам";visible:pane.mode==="pool"}
        Check {
            id:routed;objectName:"routedNat";visible:pane.mode==="pat"||pane.mode==="pool"
            text:"Другая сеть отправителей";width:parent.width
            checked:pane.panel.app.study.part==="indirect"
            help:"Если компьютеры за другим роутером, укажите их сеть. Порт входа останется прежним."
        }
        RowLayout {
            visible:routed.visible&&routed.checked;width:parent.width;spacing:9
            ConfigField {id:source;label:"Сеть отправителей";placeholder:"10.0.0.0";Layout.fillWidth:true}
            ConfigField {id:sourcePrefix;label:"Префикс";value:"24";Layout.preferredWidth:76}
        }
        Para {visible:routed.visible&&!pane.exam;text:"Программа создаст или подберёт ACL для "+(routed.checked?(sim.calculate(source.value,sourcePrefix.value).network||"указанной сети"):(sim.calculate(pane.internal.ip||"",pane.internal.prefix||24).network||"внутренней подсети"))+". Обе роли NAT назначатся сразу."}
        Para {visible:pane.publication&&local.value.length>0&&advertised.value.length>0;text:advertised.value+":"+exposed.value+" → "+local.value+":"+service.value;mono:true;muted:false}
        Btn {width:parent.width;text:"Добавить правило";symbol:"check";primary:true;objectName:"newNatRule"
            enabled:!pane.exam||!!pane.internal.name&&!!pane.external.name
            onClicked:{
                if(panel.apply("nat",{mode:pane.mode,inside:pane.internal.name,outside:pane.external.name,first:first.value,last:last.value,
                                      routed:routed.visible&&routed.checked,sourceNetwork:source.value,sourcePrefix:sourcePrefix.value,
                                      overload:overload.checked,local:local.value,global:advertised.value,internal:service.value,external:exposed.value}))
                    pane.adding=false
            }
        }
    }
    Btn {
        objectName:"natPolicy";visible:!!pane.state.dynamic||pane.tuning
        text:"Порты и время жизни";compact:true;symbol:pane.tuning?"caret-down":"caret-right"
        help:"Как выбрать внешний порт, от кого принять ответ и когда освободить запись"
        onClicked:pane.tuning=!pane.tuning
    }
    Column {
        visible:pane.tuning;width:parent.width;spacing:9
        Para {small:true;strong:true;text:"Кому можно ответить через PAT"}
        Choice {
            id:filter;objectName:"natFilter";width:parent.width
            model:["Любому адресу","Только знакомому IP","Только знакомым IP и порту"]
            currentIndex:pane.state.filter||0
        }
        Para {small:true;text:[
            "Пока есть трансляция, входящие пакеты TCP и UDP могут приходить с любого адреса. Правила межсетевого экрана проверяются отдельно.",
            "Если клиент обращался к серверу, тот может ответить с другого порта. Это удобно для TFTP.",
            "Сервер должен отвечать с того же порта. Если клиент отправил запрос TFTP на UDP 69, ответ с нового порта сюда не пройдёт."
        ][filter.currentIndex]||""}
        Check {id:preserve;objectName:"natPreserve";width:parent.width;text:"Сохранять порт при возможности";checked:!!pane.state.preserve;help:"Для новых трансляций. Если номер от 1024 свободен, снаружи будет тот же номер. При совпадении выбирается другой."}
        Check {id:parity;width:parent.width;text:"Сохранять чётность портов UDP";checked:!!pane.state.parity;help:"При замене чётного номера, например порта RTP, выбирать другой чётный. Нечётные тоже сохраняют чётность."}
        Check {id:paired;visible:(pane.state.dynamic||"").includes(" – ");width:parent.width;text:"Один внешний IP на клиента";checked:pane.state.paired??true;help:"Пока у узла есть активная запись PAT, использовать тот же IP из пула при открытии других соединений."}
        Btn {compact:true;text:"Таймеры и лимит";objectName:"natTimes";symbol:pane.timing?"caret-down":"caret-right";onClicked:pane.timing=!pane.timing}
        Column {
            width:parent.width;spacing:7;visible:pane.timing
            ConfigField {id:maximum;label:"Лимит динамических записей";value:String(pane.state.maximum||8192);hint:"От 1 до 8192. Когда все записи заняты, пакеты без трансляции будут отброшены."}
            Para {text:"Время без пакетов, с";strong:true;small:true}
            GridLayout {
                columns:2;width:parent.width;columnSpacing:8;rowSpacing:8
                ConfigField {id:tcp;Layout.fillWidth:true;label:"TCP";value:String(pane.state.timers?.["tcp-timeout"]||86400);hint:"Установившееся соединение. Обычный таймер не короче 2 ч 4 мин."}
                ConfigField {id:udp;Layout.fillWidth:true;label:"UDP";value:String(pane.state.timers?.["udp-timeout"]||300);hint:"Срок продлевают исходящие пакеты. Для обычного UDP оставьте не меньше 120 с."}
                ConfigField {id:syn;Layout.fillWidth:true;label:"Начало TCP";value:String(pane.state.timers?.["syn-timeout"]||240);hint:"Ожидание завершения рукопожатия."}
                ConfigField {id:fin;Layout.fillWidth:true;label:"Конец TCP";value:String(pane.state.timers?.["finrst-timeout"]||240);hint:"После сброса или завершения передачи с обеих сторон."}
                ConfigField {id:echo;Layout.fillWidth:true;label:"ICMP";value:String(pane.state.timers?.["icmp-timeout"]||60);hint:"Срок для идентификатора ping."}
                ConfigField {id:addressOnly;Layout.fillWidth:true;label:"Без портов";value:String(pane.state.timers?.timeout||86400);hint:"Для динамической трансляции адресов без PAT."}
            }
            Para {small:true;color:Theme.amber;visible:Number(tcp.value)<7440||Number(udp.value)<120||Number(echo.value)<60||Number(syn.value)<240||Number(fin.value)<240
                text:"Укороченные интервалы удобны для опыта. При паузах в реальной передаче запись может исчезнуть слишком рано."}
        }
        Btn {objectName:"applyNatPolicy";width:parent.width;primary:true;text:"Применить";symbol:"check"
            onClicked:panel.apply("nat",{mode:"policy",filter:filter.currentIndex,preserve:preserve.checked,parity:parity.checked,paired:paired.checked,
                maximum:maximum.value,timers:{timeout:addressOnly.value,"tcp-timeout":tcp.value,"udp-timeout":udp.value,
                    "icmp-timeout":echo.value,"syn-timeout":syn.value,"finrst-timeout":fin.value}})
        }
        Column {
            visible:pane.timing;width:parent.width;spacing:7
            Para {text:"Таймер для отдельной службы";strong:true;small:true}
            Para {text:"Отсчёт для указанного порта на удалённом сервере. Например, для DNS можно сократить время ожидания до 60 секунд.";small:true}
            RowLayout {
                width:parent.width
                Choice {id:proto;model:["UDP","TCP"];Layout.preferredWidth:80;Layout.alignment:Qt.AlignBottom}
                ConfigField {id:remotePort;label:"Порт";value:"53";Layout.fillWidth:true;Layout.preferredWidth:72}
                ConfigField {id:expires;label:"Секунды";value:"60";Layout.fillWidth:true;Layout.preferredWidth:72}
            }
            Btn {objectName:"applyNatService";text:"Сохранить для порта";width:parent.width;outline:true;onClicked:panel.apply("nat",{mode:"service",proto:proto.currentIndex?6:17,port:remotePort.value,seconds:expires.value})}
            Repeater {
                model:pane.state.services||[]
                delegate:RowLayout {
                    required property var modelData
                    width:parent.width
                    Para {Layout.fillWidth:true;text:(modelData.proto===17?"UDP":"TCP")+"  "+modelData.port+"   ·   "+modelData.seconds+" с"}
                    Btn {compact:true;symbol:"trash";danger:true;help:"Вернуть общий таймер для этого порта";onClicked:panel.apply("nat",{mode:"service",proto:modelData.proto,port:modelData.port,remove:true})}
                }
            }
        }
    }
    Rule {}
    RowLayout {
        width:parent.width
        Btn {objectName:"natTable";text:"Таблица  ·  "+(pane.live.count||0);compact:true;symbol:pane.table?"caret-down":"caret-right";onClicked:pane.table=!pane.table;help:"Динамические записи и счётчики трансляций"}
        Txt {
            Layout.fillWidth:true;horizontalAlignment:Text.AlignRight;wrapMode:Text.WordWrap
            small:true;mono:true;text:"↑\u00a0"+(pane.live.out||0)+"    ↓\u00a0"+(pane.live.in||0)
        }
    }
    Column {
        width:parent.width;spacing:8;visible:pane.table
        Para {text:"Всего пакетов с заменой источника "+(pane.live.out||0)+", назначения "+(pane.live.in||0)+"."}
        Para {visible:!!pane.live.dropped;text:"Нет свободных адресов или портов. Потеряно пакетов "+(pane.live.dropped||0)+".";color:Theme.amber}
        Para {visible:!pane.live.count;text:"Отправьте ping или откройте сайт из внутренней сети, чтобы увидеть записи PAT."}
        Para {small:true;text:"Сеансы "+(pane.live.flows||0)+"    ·    Истекло записей "+(pane.live.expired||0)}
        Para {small:true;visible:!!pane.live.orphaned;text:"Пакетов FIN или RST без сеанса "+(pane.live.orphaned||0)+". Компьютер ещё закрывает старое соединение. PAT оставляет порт свободным."}
        Para {small:true;visible:!!pane.live.filtered;color:Theme.amber;text:"Отклонено фильтром PAT "+(pane.live.filtered||0)+". Сверьте адрес и порт ответа с запросом."}
        Repeater {
            model:pane.table?(pane.live.table?.length||0):0
            delegate:Column {
                id:translation
                required property int index
                property var row:pane.live.table?.[index]||({})
                property string line:(row.protocol||"")+" "+(row.source||"")+" → "+(row.global||"")
                width:parent.width;spacing:4
                Timer {id:showPeers;interval:60;onTriggered:if(pane.expanded===line)pane.panel.app.revealGoal(translation)}
                Rule {}
                Para {mono:true;small:true;muted:false;text:line}
                RowLayout {
                    width:parent.width
                    Para {small:true;text:"До удаления "+(row.seconds||0)+" с";Layout.fillWidth:true}
                    Btn {objectName:"natPeers"+index;visible:!!row.count;compact:true;symbol:pane.expanded===line?"caret-up":"caret-down";text:"Сеансы "+(row.count||0)
                        onClicked:{
                            pane.expanded=pane.expanded===line?"":line
                            if(pane.expanded)showPeers.restart()
                        }
                    }
                }
                Repeater {
                    model:pane.expanded===line?row.peers||[]:[]
                    delegate:Column {
                        required property var modelData
                        width:parent.width;spacing:2
                        Para {text:modelData.server+"   ·   "+modelData.seconds+" с";small:true;strong:true;muted:false}
                        Para {text:modelData.state+"   ·   ↑ "+modelData.tx+"    ↓ "+modelData.rx;small:true}
                    }
                }
                Para {small:true;visible:pane.expanded===line&&row.count>8;text:"Все сеансы видны в show ip nat translations verbose."}
            }
        }
        Para {visible:pane.live.count>48;text:"Все записи доступны по команде show ip nat translations."}
    }
}
