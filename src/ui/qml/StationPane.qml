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
    readonly property var coap:state.coap||({})
    readonly property var printing:state.print||({})
    readonly property bool currentJob:!!printing.id&&target.value.trim()===printing.peer
    readonly property var quality:(targetKind==="camera"?video.quality:call.quality)||({})
    readonly property bool trial:!!app.study.pointer?.trial&&app.study.pointer.id===panel.uid
    readonly property var previous:trial&&app.lastAudioTrial?.id===panel.uid?app.lastAudioTrial:null
    readonly property bool media:targetKind==="camera"||targetKind==="phone"
    readonly property bool receiving:targetKind==="camera"?!!video.active:!!call.active
    readonly property int seconds:[8,30,60][duration.currentIndex]||8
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
        if(action==="call"||action==="watch")Object.assign(o,{seconds:seconds,buffer:[60,20,120,0][playout.currentIndex]??60,adaptive:action==="call"&&playout.currentIndex===4})
        if(action==="settings"){
            let t=Number(reading.value.replace(",","."))
            if(type==="iot"&&(!reading.value.trim()||!Number.isFinite(t))){app.message("Укажите показание в градусах.",true);return}
            if(type==="printer"){
                let ppm=Number(speed.value)
                if(!Number.isInteger(ppm)||ppm<5||ppm>120){app.message("Укажите от 5 до 120 страниц в минуту.",true);return}
                o.ppm=ppm
            }
            Object.assign(o,{enabled:service.checked,temperature:Math.round(t*10),answer:answer.checked,lamp:!!state.lamp})
        }
        if(!sim.configure(panel.uid,o))return
        if(action==="settings"){app.message("Настройки сохранены");return}
        if(!sim.running)app.message("Сеть на паузе. Запустите симуляцию для доставки.")
    }
    Component.onCompleted:begin()
    Connections {target:root.panel;function onUidChanged(){Qt.callLater(root.begin)}}
    Column {
        visible:root.endpoint&&!(root.phone&&root.call.active);width:parent.width;spacing:9
        Txt {strong:true;font.pixelSize:16;text:root.labels[root.type]||""}
        Check {
            id:service;objectName:"peripheralOn";checked:root.settings.enabled!==false
            text:({printer:"Принимать задания IPP",camera:"Передавать видео",iot:"Отвечать по CoAP",phone:"Принимать вызовы"})[root.type]||""
        }
        Check {id:answer;visible:root.phone&&service.checked;checked:root.settings.answer!==false;text:"Отвечать автоматически"}
        ConfigField {id:speed;label:"Страниц в минуту";visible:root.type==="printer";value:String(root.settings.ppm||20);hint:"От 5 до 120. При скорости 20 стр/мин каждый лист занимает 3 секунды."}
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
        Para {
            visible:root.type==="iot"&&!!(root.state.observers||root.state.duplicates||root.state.retries);small:true
            text:"Подписчиков   "+(root.state.observers||0)+"    Повторов   "+(root.state.retries||0)+"    Дубликатов   "+(root.state.duplicates||0)
        }
        Para {visible:root.type==="camera";small:true;text:"Тестовая таблица 48 × 30  ·  5 кадров/с\nПакетов RTP отправлено    "+(root.video.sent||0)}
        Rule {}
    }
    Column {
        visible:root.type==="printer";width:parent.width;spacing:8
        RowLayout {
            width:parent.width
            Txt {text:"Напечатано  ·  "+(root.state.received||0);strong:true;Layout.fillWidth:true}
            Btn {visible:root.jobs.length>0;text:"Очистить";compact:true;help:"Убрать завершённые и отменённые задания. Документы в очереди продолжат печататься.";onClicked:root.run("clear")}
        }
        Para {text:"Очередь пуста. Документы для этого принтера остаются в пределах схемы.";visible:!root.jobs.length}
        Repeater {
            model:root.type==="printer"?root.jobs:[]
            delegate:Column {
                required property var modelData
                width:parent.width;spacing:5
                Para {text:modelData.title+"    ·    "+modelData.from;strong:true;muted:false}
                Para {
                    text:(({3:"В очереди",5:"Идёт печать",6:"Приостановлено",7:"Отменено",9:"Напечатано"})[modelData.state]||"Задание")+"   ·   "+modelData.printed+" / "+modelData.pages+" стр."
                    color:modelData.done?Theme.green:modelData.state===7?Theme.sub:Theme.amber;small:true
                }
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
            enabled:!root.printing.busy;text:"Печатать";symbol:"printer";onClicked:root.run("print",doc.text)
        }
        RowLayout {
            visible:root.targetKind==="printer";width:parent.width;spacing:5;enabled:!root.printing.busy
            Btn {objectName:"printerStatus";Layout.fillWidth:true;compact:true;outline:true;text:"Очередь";help:"Спросить у принтера, сколько документов ждут печати и с какой скоростью он печатает.";onClicked:root.run("printer")}
            Btn {objectName:"printStatus";visible:root.currentJob;Layout.fillWidth:true;compact:true;outline:true;text:"Статус №"+(root.printing.id||0);onClicked:root.run("job")}
            Btn {objectName:"printCancel";visible:root.currentJob&&root.printing.state<7;compact:true;outline:true;symbol:"x";help:"Отменить последнее задание этого ПК. Уже отпечатанные листы сохранятся.";onClicked:root.run("cancelJob")}
        }
        RowLayout {
            width:parent.width;spacing:6;visible:root.media&&!root.receiving
            Choice {id:duration;objectName:"mediaDuration";Layout.fillWidth:true;model:["8 секунд","30 секунд","60 секунд"];help:"Сколько времени передавать учебный поток."}
            Choice {id:playout;objectName:"voiceBuffer";Layout.fillWidth:true;visible:root.targetKind==="phone";model:["Буфер 60 мс","Буфер 20 мс","Буфер 120 мс","Без буфера","Авто"];help:"Чтобы сгладить задержки, телефон немного ждёт перед воспроизведением. В режиме «Авто» запас меняется от 20 до 240 мс. Больше запас — дольше ждать ответа."}
        }
        Column {
            visible:root.targetKind==="camera";width:parent.width;spacing:9
            Para {text:"RTSP управляет камерой. Для целого кадра нужно получить пять пакетов RTP.";small:true}
            Image {
                objectName:"remotePreview";visible:!!root.video.image
                width:parent.width;height:Math.round(width*30/48);smooth:false;cache:false
                source:visible?root.video.image||"":""
            }
            Para {visible:!!root.video.received;mono:true;small:true;text:"Целых кадров   "+(root.video.frames||0)+"    RTP   "+(root.video.received||0)}
            RowLayout {
                width:parent.width;spacing:6
                Btn {objectName:"pauseVideo";visible:!!root.video.active;enabled:!!root.video.ready;outline:true;Layout.fillWidth:true;text:root.video.paused?"Продолжить":"Пауза";onClicked:root.run(root.video.paused?"resume":"pause")}
                Btn {objectName:"startVideo";Layout.fillWidth:true;text:root.video.active?"Остановить":"Смотреть";primary:!root.video.active;outline:!!root.video.active;symbol:"video-camera";onClicked:root.run(root.video.active?"stop":"watch")}
            }
        }
        Column {
            visible:root.targetKind==="phone";width:parent.width;spacing:8
            Para {visible:!root.call.active;text:"SIP устанавливает вызов. RTP передаёт по 20 мс тестового тона в пакете, без доступа к микрофону.";small:true}
            Para {visible:!!root.call.active;strong:true;muted:false;text:(root.call.talk?"Разговор":root.call.incoming?"Входящий вызов":"Вызов")+"    "+(root.call.target||"")}
            Para {visible:!!root.call.sent||!!root.call.received;mono:true;text:"RTP    ↑ "+(root.call.sent||0)+"    ↓ "+(root.call.received||0)}
            RowLayout {
                width:parent.width
                Btn {objectName:"makeCall";Layout.fillWidth:true;visible:!root.call.active||!!root.call.incoming;symbol:"phone-call";primary:true;text:root.call.incoming?"Ответить":"Позвонить";onClicked:root.run(root.call.incoming?"accept":"call")}
                Btn {visible:!!root.call.active;danger:true;outline:true;Layout.fillWidth:true;text:root.call.incoming?"Отказать":"Завершить";onClicked:root.run("end")}
            }
        }
        Column {
            width:parent.width;spacing:6
            visible:root.media&&(root.targetKind==="camera"?!!root.video.received:!!root.call.received||!!root.call.sent)
            Column {
                id:ear
                onVisibleChanged:if(visible&&root.trial)follow.restart()
                Timer {id:follow;interval:120;onTriggered:if(ear.visible&&root.trial)root.app.revealGoal(ear)}
                objectName:"callPlayout"
                readonly property string history:root.quality.sound||""
                readonly property string hint:"Одна полоска — 20 мс речи. Высокая означает, что звук воспроизведён. Короткая отмечает паузу, когда телефонам не хватило данных. Если пакет пришёл после паузы, отметка становится жёлтой."
                visible:root.targetKind==="phone"&&!!root.call.received;width:parent.width;spacing:5
                RowLayout {
                    width:parent.width
                    Txt {text:"Последняя секунда";small:true;strong:true;Layout.fillWidth:true}
                    Txt {text:(root.quality.adaptive?"Авто ":"Буфер ")+(root.quality.buffer||0)+" мс";small:true;color:Theme.accent}
                }
                Item {
                    id:tape
                    readonly property bool hovered:listen.hovered
                    width:parent.width;height:20
                    Accessible.role:Accessible.Graphic
                    Accessible.name:"Последняя секунда разговора"
                    Accessible.description:ear.hint
                    HoverHandler {id:listen;onHoveredChanged:Theme.explainHover(tape,ear.hint)}
                    Repeater {
                        model:50
                        Rectangle {
                            required property int index
                            readonly property string result:ear.history.charAt(index)
                            x:Math.floor(index*tape.width/50)
                            y:(tape.height-height)/2
                            radius:1
                            width:Math.max(1,Math.floor((index+1)*tape.width/50)-1-x)
                            height:result==="1"?16:result==="2"?4:result==="3"?8:2
                            color:result==="1"?Theme.accent:result==="2"?Theme.red:result==="3"?Theme.amber:Theme.edge
                        }
                    }
                }
                Para {small:true;text:root.quality.gaps?"Без звука "+root.quality.gaps*20+" мс за звонок. Самая долгая пауза "+root.quality.longest*20+" мс.":"Звук без пропусков."}
                Para {
                    small:true;visible:!!root.previous
                    text:"В прошлый раз без звука "+(root.previous?.gaps||0)*20+" мс. Опоздало "+(root.previous?.late||0)+"."
                }
                Para {small:true;visible:!!root.quality.early;text:"Слишком рано пришло "+(root.quality.early||0)+". В буфере не хватило места."}
                Para {
                    small:true;visible:!!root.quality.remoteXr
                    text:"Буфер собеседника  "+(root.quality.remoteBuffer||0)+" мс"+(root.quality.remoteAuto?"  ·  авто":"")+"  ·  RTCP XR"
                }
            }
            Para {
                small:true;mono:true
                text:"Джиттер   "+Number(root.quality.jitter||0).toFixed(2).replace(".",",")+" мс\nПотеряно   "+(root.quality.lost||0)+"    Опоздало   "+(root.quality.late||0)
            }
            Para {
                small:true;visible:!!root.quality.reports
                text:"Отчётов RTCP   "+(root.quality.reports||0)+(root.quality.measuredRtt?"   ·   RTT "+Number(root.quality.rtt).toFixed(2).replace(".",",")+" мс":"")
            }
            Para {
                small:true;visible:!!(root.quality.lost||root.quality.late)
                text:root.quality.late?"Пакет пришёл позже срока воспроизведения. "+(root.targetKind==="phone"&&!root.quality.adaptive?"Попробуйте буфер «Авто» или включите приоритет на линии.":"Проверьте загрузку канала."):"Есть пропуски в номерах RTP. Проверьте потери на линии и очереди портов."
            }
        }
        Column {
            visible:root.targetKind==="iot";width:parent.width;spacing:8
            Btn {objectName:"readSensor";width:parent.width;text:"Узнать температуру";symbol:"cpu";primary:true;onClicked:root.run("measure")}
            Btn {
                objectName:"trackTemperature";width:parent.width;compact:true;outline:true
                text:root.coap.active?"Завершить подписку":"Следить за температурой"
                help:"CoAP Observe. Измените температуру на датчике, и он сам пришлёт новое показание."
                onClicked:root.run(root.coap.active?"unobserve":"observe")
            }
            Para {
                visible:!!root.coap.active;small:true;mono:true
                text:(root.coap.peer||"")+"    "+(root.coap.reading||"")+" °C    Показаний   "+(root.coap.changes||0)
            }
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

