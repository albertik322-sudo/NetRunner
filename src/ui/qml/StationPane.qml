import QtQuick
import QtQuick.Layouts
Column {
    id:root
    required property var panel
    readonly property var app:panel.app
    readonly property string type:panel.dataMap.type||""
    readonly property var state:{let t=app.heartbeat;return visible?sim.stationInfo(panel.uid):({})}
    readonly property var call:state.call||({})
    readonly property var video:state.video||({})
    readonly property var jobs:state.jobs||[]
    readonly property var settings:panel.dataMap.equipment||({})
    readonly property bool endpoint:Theme.peripherals.includes(type)
    readonly property bool phone:type==="phone"
    readonly property bool client:!endpoint||phone
    readonly property var choices:["printer","camera","phone","iot"]
    readonly property string targetKind:phone?"phone":choices[operation.currentIndex]||"printer"
    readonly property var matches:sim.devices.filter(d=>d.type===targetKind&&d.id!==panel.uid&&!!d.ip)
    readonly property var peers:matches.filter(d=>d.power)
    readonly property var labels:({printer:"Очередь печати",phone:"IP-телефон",camera:"IP-камера",iot:"Датчик и лампа"})
    spacing:11
    function begin(){
        operation.currentIndex=Math.max(0,choices.indexOf(app.study.part))
        target.value=app.study.part&&app.study.pointer.extra?app.study.pointer.extra:peers.length===1?peers[0].ip:""
    }
    function run(action,data=""){
        let o={op:"station",action:action,target:target.value.trim(),value:data}
        if(action==="settings"){
            let t=Number(reading.value.replace(",","."))
            if(type==="iot"&&(!reading.value.trim()||!Number.isFinite(t))){app.message("Укажите показание в градусах.",true);return}
            Object.assign(o,{enabled:service.checked,temperature:Math.round(t*10),answer:answer.checked,lamp:!!state.lamp})
        }
        if(!sim.configure(panel.uid,o))return
        if(action==="settings"){app.message("Настройки сохранены");return}
        if(!sim.running)app.message("Сеть на паузе. Запустите симуляцию для доставки.")
    }
    Component.onCompleted:begin()
    Connections {target:root.panel;function onUidChanged(){Qt.callLater(root.begin)}}
    Column {
        visible:root.endpoint;width:parent.width;spacing:9
        Txt {strong:true;font.pixelSize:16;text:root.labels[root.type]||""}
        Check {
            id:service;objectName:"peripheralOn";checked:root.settings.enabled!==false
            text:({printer:"Принимать задания IPP",camera:"Передавать видео",iot:"Отвечать по CoAP",phone:"Принимать вызовы"})[root.type]||""
        }
        Check {id:answer;visible:root.phone&&service.checked;checked:root.settings.answer!==false;text:"Отвечать автоматически"}
        ConfigField {id:reading;label:"Температура, °C";value:((root.settings.temperature??220)/10).toFixed(1);hint:"От −50 до 125 градусов с точностью 0,1." ;visible:root.type==="iot"}
        Btn {
            width:parent.width;objectName:"saveEndpoint";compact:true;outline:true;text:"Сохранить параметры";symbol:"check"
            onClicked:root.run("settings")
        }
        Para {
            visible:!root.phone
            text:!root.panel.dataMap.ip?"Подключите устройство и задайте адрес во вкладке IPv4.":
                "На ПК откройте «Устройства» на вкладке IPv4 и выберите "+(root.type==="iot"?"датчик":root.type==="camera"?"камеру":"принтер")+" "+root.panel.dataMap.ip+"."
        }
        RowLayout {
            visible:root.type==="iot";width:parent.width
            Rectangle {width:11;height:11;radius:6;color:root.state.lamp?Theme.green:Theme.edge}
            Txt {text:root.state.lamp?"Лампа включена":"Лампа выключена";strong:true;Layout.fillWidth:true}
            Txt {text:((root.state.temperature??0)/10).toFixed(1)+" °C";mono:true}
        }
        Para {visible:root.type==="camera";small:true;text:"Тестовая таблица 48 × 30  ·  5 кадров/с\nПакетов RTP отправлено    "+(root.video.sent||0)}
        Rule {}
    }
    Column {
        visible:root.type==="printer";width:parent.width;spacing:8
        RowLayout {
            width:parent.width
            Txt {text:"Напечатано  ·  "+(root.state.received||0);strong:true;Layout.fillWidth:true}
            Btn {visible:root.jobs.length>0;text:"Очистить";compact:true;help:"Удалить историю заданий из памяти виртуального принтера.";onClicked:root.run("clear")}
        }
        Para {text:"Очередь пуста. Документы для этого принтера остаются в пределах схемы.";visible:!root.jobs.length}
        Repeater {
            model:root.type==="printer"?root.jobs:[]
            delegate:Column {
                required property var modelData
                width:parent.width;spacing:5
                Para {text:modelData.title+"    ·    "+modelData.from;strong:true;muted:false}
                Para {text:modelData.done?"Напечатано":"Идёт печать";color:modelData.done?Theme.green:Theme.amber;small:true}
                Memo {width:parent.width;height:86;readOnly:true;text:modelData.body}
            }
        }
    }
    Column {
        width:parent.width;visible:root.client;spacing:10
        Choice {
            id:operation;objectName:"stationAction";visible:!root.phone;width:parent.width
            model:["Принтер  ·  отправить текст","Камера  ·  смотреть видео","Телефон  ·  позвонить","Датчик  ·  прочитать и изменить"]
            onActivated:target.value=root.peers.length===1?root.peers[0].ip:""
        }
        EndpointField {
            id:target;label:"Адрес устройства";devices:root.matches
            visible:!(root.targetKind==="phone"&&root.call.active||root.targetKind==="camera"&&root.video.active)
        }
        Para {small:true;visible:target.visible&&!root.matches.length;text:"На схеме пока нет подходящего устройства с IPv4. Добавьте его из палитры и настройте адрес."}
        Memo {id:doc;objectName:"printBody";visible:root.targetKind==="printer";width:parent.width;text:"Проверка печати с "+(root.panel.dataMap.name||"ПК");height:90}
        Btn {
            width:parent.width;primary:true;objectName:"printJob";visible:root.targetKind==="printer"
            text:"Печатать";symbol:"printer";onClicked:root.run("print",doc.text)
        }
        Column {
            visible:root.targetKind==="camera";width:parent.width;spacing:9
            Para {text:"Сеанс RTSP управляет камерой. Изображение собирается из пакетов RTP в течение 8 секунд.";small:true}
            Image {
                objectName:"remotePreview";visible:!!root.video.image
                width:parent.width;height:Math.round(width*30/48);smooth:false;cache:false
                source:visible?root.video.image||"":""
            }
            Para {visible:!!root.video.received;mono:true;small:true;text:"Целых кадров   "+(root.video.frames||0)+"    RTP   "+(root.video.received||0)}
            Btn {objectName:"startVideo";width:parent.width;text:root.video.active?"Остановить":"Смотреть";primary:!root.video.active;outline:!!root.video.active;symbol:"video-camera";onClicked:root.run(root.video.active?"stop":"watch")}
        }
        Column {
            visible:root.targetKind==="phone";width:parent.width;spacing:8
            Para {text:"Вызов по SIP и 8 секунд обмена RTP. Используется тестовый сигнал без доступа к микрофону.";small:true}
            Para {visible:!!root.call.active;strong:true;muted:false;text:(root.call.talk?"Разговор":root.call.incoming?"Входящий вызов":"Вызов")+"    "+(root.call.target||"")}
            Para {visible:!!root.call.sent||!!root.call.received;mono:true;text:"RTP    ↑ "+(root.call.sent||0)+"    ↓ "+(root.call.received||0)}
            RowLayout {
                width:parent.width
                Btn {objectName:"makeCall";Layout.fillWidth:true;visible:!root.call.active||!!root.call.incoming;symbol:"phone-call";primary:true;text:root.call.incoming?"Ответить":"Позвонить";onClicked:root.run(root.call.incoming?"accept":"call")}
                Btn {visible:!!root.call.active;danger:true;outline:true;Layout.fillWidth:true;text:root.call.incoming?"Отказать":"Завершить";onClicked:root.run("end")}
            }
        }
        Column {
            visible:root.targetKind==="iot";width:parent.width;spacing:8
            Btn {objectName:"readSensor";width:parent.width;text:"Узнать температуру";symbol:"cpu";primary:true;onClicked:root.run("measure")}
            Txt {text:"Лампа";strong:true}
            RowLayout {
                width:parent.width
                Btn {objectName:"lightOn";Layout.fillWidth:true;outline:true;compact:true;text:"Включить";onClicked:root.run("lamp","1")}
                Btn {Layout.fillWidth:true;outline:true;compact:true;text:"Выключить";onClicked:root.run("lamp","0")}
            }
            Btn {width:parent.width;compact:true;text:"Проверить состояние";onClicked:root.run("lamp")}
        }
    }
    Para {objectName:"stationResult";visible:!!root.state.result;text:root.state.result||"";muted:false}
}

