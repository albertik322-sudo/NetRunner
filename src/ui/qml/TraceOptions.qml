import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id:sheet
    required property var app
    width:Math.min(app.viewWidth-40,494)
    height:Math.min(app.viewHeight-28,body.implicitHeight+2*padding)
    padding:18
    parent:Overlay.overlay
    x:Math.floor((app.viewWidth-width)/2)
    y:Math.floor((app.viewHeight-height)/2)
    modal:true;focus:true
    closePolicy:Popup.CloseOnEscape|Popup.CloseOnPressOutside
    background:Rectangle {color:Theme.paper;border.color:Theme.edge;radius:8}
    Overlay.modal:Rectangle {color:"#490d1b25"}
    property string error:""
    property int exchange:0
    readonly property var limits:[2000,10000,50000]
    readonly property int cap:limits[limit.currentIndex]||2000
    function fill(v){
        address.value=v.address||""
        port.value=v.port||""
        mark.value=v.dscp||""
        tag.value=v.vlan||""
        direction.currentIndex=v.direction||0
        exchange=v.exchange||0
        header.currentIndex=v.layer||0
        ce.checked=!!v.ce
        error=""
    }
    function commit(saveFile){
        error=sim.setTraceMask({address:address.value.trim(),port:port.value.trim(),direction:direction.currentIndex,
                               vlan:tag.value.trim(),dscp:mark.value.trim(),ce:ce.checked,layer:header.currentIndex,exchange:exchange})
        if(error)return
        if(!sim.setTraceLimit(cap))return
        app.rememberTrace()
        close()
        if(saveFile)app.saveAs("shown")
    }
    onAboutToShow:{
        fill(sim.traceMask);limit.currentIndex=limits.indexOf(sim.traceLimit);scroll.contentY=0
    }
    contentItem:Flickable {
        id:scroll
        contentHeight:body.implicitHeight;clip:true;boundsBehavior:Flickable.StopAtBounds
        ScrollBar.vertical:ScrollBar {}
        Column {
            id:body
            width:parent.width-5
            spacing:11
            RowLayout {
                width:parent.width
                Txt {text:"Журнал пакетов";font.pixelSize:18;strong:true;Layout.fillWidth:true}
                Btn {text:"Очистить поля";objectName:"traceClear";compact:true;onClicked:sheet.fill({})}
                Btn {symbol:"x";help:"Закрыть без изменений";compact:true;onClicked:sheet.close()}
            }
            Para {
                text:"Протокол   "+(app.protocol||"Все")+"     ·     "+(app.filterWire?"Кабель "+app.filterWire:"Все линии")+
                     (sheet.exchange?"\n"+(sim.traceMask.exchangeLabel||""):"")+
                     "\nФильтры действуют вместе. В журнал попадают все кадры."
                small:true
            }
            RowLayout {
                width:parent.width;spacing:9
                ConfigField {
                    id:address;label:"Адрес или сеть";placeholder:"10.47.0.13 или 10.47.0.0/24"
                    Layout.fillWidth:true;hint:"IPv4, IPv6 с необязательной длиной префикса или MAC. Для ARP учитываются оба адреса IPv4."
                }
                Column {
                    Layout.preferredWidth:156;spacing:5
                    Para {text:"Направление";small:true;strong:true}
                    Choice {
                        id:direction;objectName:"traceSide";width:parent.width
                        model:["Любое","Отправитель","Получатель"]
                        help:"Условие относится к адресу и номеру порта. При выборе «Любое» адрес и порт проверяются независимо."
                    }
                }
            }
            RowLayout {
                width:parent.width;spacing:9
                ConfigField {id:port;label:"Порт TCP или UDP";placeholder:"4000";Layout.fillWidth:true;hint:"Вторые и последующие фрагменты не содержат номера порта."}
                ConfigField {id:mark;label:"DSCP";placeholder:"EF или 46";Layout.fillWidth:true;hint:"Можно задать AF41 для видео или CS1 для фоновой передачи."}
                ConfigField {id:tag;label:"Тег VLAN";placeholder:"37";Layout.fillWidth:true;hint:"Проверяется тег на линии. Кадр без тега не попадёт в выборку."}
            }
            RowLayout {
                width:parent.width;spacing:9
                Txt {text:"Заголовок";strong:true}
                Choice {
                    id:header;objectName:"traceLayer";Layout.preferredWidth:124
                    model:["Любой","IPv4","IPv6","TCP","UDP","ICMP","ICMPv6","802.1Q","MPLS"]
                    help:"Ищет заголовок в байтах кадра. Например, TCP включает HTTPS и BGP. Чтобы увидеть все такие пакеты, в журнале выберите «Все»."
                }
                Check {id:ce;objectName:"traceCe";text:"Только с отметкой CE";Layout.fillWidth:true;help:"Маршрутизатор или коммутатор может отметить перегрузку в поле ECN вместо сброса пакета."}
            }
            Rule {}
            RowLayout {
                width:parent.width
                Txt {text:"Хранить в памяти";strong:true;Layout.fillWidth:true}
                Choice {
                    id:limit;objectName:"traceLimit";Layout.preferredWidth:176
                    model:["2 000 кадров","10 000 кадров","50 000 кадров"]
                    help:"Чем длиннее журнал, тем больше памяти он занимает. Изменение действует и для следующих схем."
                }
            }
            Para {
                small:true;color:sheet.cap<sim.count?Theme.amber:Theme.sub
                text:sheet.cap<sim.count?"После применения из журнала уйдут старые кадры ("+(sim.count-sheet.cap)+"). Чтобы сохранить их, сначала выгрузите PCAP.":
                        "Сейчас в журнале "+sim.count+" из "+sim.traceLimit+". "+(sim.overwritten?"Вытеснено "+sim.overwritten+" кадров. В начале PCAP могут отсутствовать первые пакеты соединений.":"При заполнении новые кадры заменяют самые старые.")
            }
            Para {visible:!!sheet.error;objectName:"traceError";text:sheet.error;color:Theme.red;small:true}
            RowLayout {
                width:parent.width;spacing:9
                Btn {objectName:"traceFile";text:"Выборка в PCAP";symbol:"export";outline:true;help:"Применить фильтры и записать в файл все подходящие кадры из журнала, включая другие страницы.";onClicked:sheet.commit(true)}
                Btn {objectName:"traceApply";text:"Применить";primary:true;Layout.fillWidth:true;onClicked:sheet.commit(false)}
            }
        }
    }
}
