import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Column {
    id:wifi
    required property var app
    readonly property bool exam:Theme.examMode||app.exam
    readonly property var backend:sim
    property int uid:app.selected
    property var setup:app.info.radio||({})
    // Live observations can change while the user is editing a radio profile.
    // Only re-read form values on selection, commit, undo or redo.
    property int settingsRevision:0
    readonly property var savedRadio:{
        const revision=settingsRevision
        return uid>0?(backend.info(uid).radio||{}):{}
    }
    readonly property bool guided:app.study.focusForm&&!ap
    property bool ap:app.info.type==="ap"
    property bool shown:false
    property bool tuning:false
    property bool spectrum:false
    readonly property int chosenBand:ap?[24,50,60][band.currentIndex]||24:[0,24,50,60][clientBand.currentIndex]||0
    readonly property bool six:chosenBand===60
    readonly property var securityKeys:six?["owe","wpa3"]:["open","wpa2","owe","wpa3"]
    readonly property string protection:securityKeys[security.currentIndex]||securityKeys[0]
    readonly property bool needsKey:protection==="wpa2"||protection==="wpa3"
    readonly property int bandwidth:Number(widthSelect.currentText)||20
    function fillExample(v){
        if(exam||ap||!v.ssid||(!v.key&&v.auth!=="owe"))return false
        on.checked=true;clientBand.currentIndex=0
        let hit=scan.find(t=>t.ssid===v.ssid)
        if(!hit){
            app.message("Нет сети "+v.ssid+". Переместите ноутбук ближе к точке и повторите.",true)
            return false
        }
        ssid.text=hit.ssid;security.currentIndex=Math.max(0,securityKeys.indexOf(hit.auth))
        key.text=v.key||""
        return true
    }
    function syncSecurity(){
        let index=securityKeys.indexOf(setup.auth)
        security.currentIndex=index>=0?index:setup.secure?1:0
    }
    function focusKey(){
        if(!key.visible)return
        key.forceActiveFocus()
        // The extra power and mode controls can make the key a full screen below the SSID.
        app.revealGoal(keyTitle.visible?keyTitle:key)
    }
    property var scan:{let r=app.revision;return ap?[]:backend.surveyBand(uid,[0,24,50,60][clientBand.currentIndex]||0)}
    property var stations:ap?app.board.points.filter(d=>d.ap===uid):[]
    readonly property var others:ap&&setup.measured&&stations.length?
        app.board.points.filter(d=>d.ap&&d.ap!==uid&&app.board.nodes[d.ap]?.measured&&app.board.nodes[d.ap]?.band===setup.band):[]
    function previewChannel(n){
        const index=rfChannels.indexOf(n)
        if(index<0||setup.band!==chosenBand||setup.width!==bandwidth)return
        channel.currentIndex=index
        forecast()
        app.revealGoal(channel)
        app.message("Выбран канал "+n+". Проверьте параметры и нажмите «Применить».")
    }
    property var fiveChannels:[36,40,44,48,52,56,60,64,100,104,108,112,116,120,124,128,132,136,140,144,149,153,157,161]
    property var rfChannels:six?Array.from({length:bandwidth===20?59:bandwidth===40?58:56},(v,i)=>1+4*i):chosenBand===50?(bandwidth===160?fiveChannels.slice(0,16):fiveChannels):Array.from({length:13},(v,i)=>i+1)
    property var channelInfo:{
        let r=app.revision
        if(!spectrum||!ap)return []
        const change={dbm:txLevel,storey:level.currentIndex+1,load:Number(duty.text),reflections:reflect.checked,
                      measured:actual.checked,wifi6:six||highEfficiency.checked}
        return backend.forecastChannels(uid,chosenBand,bandwidth,change)
    }
    readonly property var best:exam?null:channelInfo.slice().sort((a,b)=>
        (b.score-a.score)||((a.rise||0)-(b.rise||0))||(Math.abs(a.channel-Number(channel.currentText))-Math.abs(b.channel-Number(channel.currentText))))[0]
    readonly property var currentPlan:channelInfo.find(x=>x.channel===Number(channel.currentText))
    function airReport(row){
        if(!row)return ""
        const saved=row.center+" МГц  ·  "+(row.others?"Рядом "+row.names:"Соседей нет")
        if(!row.measured)return saved
        return saved+"\nФон с помехами "+row.level.toFixed(1)+" дБм. Свободно "+row.free+"% времени."
                +(row.defer?" Передают по очереди с нами "+row.defer+".":"")
    }
    property bool unsaved:ap&&((chosenBand)!==setup.band||widthSelect.currentText!==String(setup.width)||Number(channel.currentText)!==setup.channel)
    property var stationReport: {
        let v=app.revision
        if(ap||!setup.enabled)return null
        let p=app.board.pos(uid)
        return backend.measureFor(p.x,p.y,setup.ap||0,setup.powerDbm??15,uid).find(s=>s.ssid===setup.ssid&&(!setup.band||s.band===setup.band))||null
    }
    function bandName(value){return value===60?"6 ГГц":value===50?"5 ГГц":"2,4 ГГц"}
    property int previewOwner:0
    readonly property real txLevel:Number(power.text.replace(",","."))
    function forecast(){
        if(!visible||!ap||!on.checked||!setup.enabled||!uid||!app.board||app.board.meterTool)return
        let db=txLevel,ch=Number(channel.currentText),load=Number(duty.text)
        if(!Number.isFinite(db)||db< -5||db>32||!ch||!Number.isInteger(load)||load<0||load>95)return
        previewOwner=uid
        app.board.tune(uid,{dbm:db,storey:level.currentIndex+1,band:chosenBand,rfWidth:bandwidth,channel:ch,load:load,
                         reflections:reflect.checked,measured:actual.checked,wifi6:six||highEfficiency.checked})
    }
    function clearForecast(){
        if(previewOwner&&app&&app.board&&!app.board.meterTool&&app.board.preview[previewOwner])app.board.tune(previewOwner,null)
        previewOwner=0
    }
    Component.onDestruction:clearForecast()
    function setRadio(){
        let values={op:"radio",enabled:on.checked,ssid:ssid.text.trim(),secure:needsKey,key:key.text,auth:protection,
            wifi6:six||highEfficiency.checked,streams:streamCount.currentIndex+1,guardNs:[800,1600,3200][guardTime.currentIndex]||800,
            rtsThreshold:rtsEnabled.checked?rtsBytes.text.trim():2347,reflections:reflect.checked}
        if(ap){
            values.band=chosenBand
            values.channel=Number(channel.currentText)
            values.width=Number(widthSelect.currentText)
            values.load=Number(duty.text)
            values.measured=actual.checked
            values.trustDscp=priority.checked
            values.mixed24=chosenBand===24&&mixed.checked
            if(six)values.unsolicited=discovery.checked
        }else values.band=[0,24,50,60][clientBand.currentIndex]||0
        values.powerDbm=txLevel
        values.storey=level.currentIndex+1
        if(backend.configure(uid,values)){
            clearForecast()
            if(guided)app.study.saved=true
            app.message(!on.checked?"Радиомодуль выключен":ap?"Параметры передатчика применены":backend.running?"Проверяем подключение":"Для подключения запустите симуляцию")
            app.board.suppressCoverage=false
            if(ap&&app.board.fitted)Qt.callLater(app.board.fit)
        }
    }
    spacing:11
    component Caption:Txt {font.pixelSize:12;muted:true;strong:true}
    Connections {
        target:wifi.backend
        function onEdited(){wifi.settingsRevision++}
    }
    RowLayout{
        width:parent.width
        Check {id:on;objectName:text;help:wifi.ap?"Выключите радио, чтобы увидеть потерю связи и переход к другой точке.":"При включении используется беспроводной интерфейс wlan0.";checked:!!wifi.savedRadio.enabled;text:wifi.ap?"Радиомодуль":"Использовать Wi-Fi";Layout.fillWidth:true}
        Glyph {symbol:on.checked?"wifi-high":"wifi-slash";ink:on.checked?Theme.device("ap"):Theme.sub;size:20}
    }
    Para {
        visible:on.checked&&!!wifi.setup.enabled
        text:wifi.ap?wifi.bandName(wifi.setup.band)+"   ·   "+wifi.setup.frequency+" МГц   ·   "+(wifi.setup.powerDbm??15).toFixed(1)+" дБм":
            (wifi.setup.state||"")+(wifi.setup.ap?"   ·   "+wifi.setup.signal+" дБм   ·   "+wifi.setup.mbps+" Мбит/с":"")
        strong:!wifi.ap;color:wifi.ap?Theme.sub:wifi.setup.state==="Подключено"?Theme.green:Theme.amber
    }
    Para {
        visible:!wifi.ap&&on.checked&&!!wifi.stationReport&&(!wifi.stationReport.available||wifi.stationReport.loss>0)
        text:!wifi.stationReport?"":(wifi.stationReport.loss?"Преграды ослабляют сигнал на "+wifi.stationReport.loss.toFixed(1)+" дБ. ":"")+
            (!wifi.stationReport.available?(wifi.stationReport.downMargin>=0?
                (wifi.exam?"Точка не слышит ноутбук.":"Точка не слышит ноутбук. Проверьте мощность его ответа."):
                wifi.stationReport.totalLevel<wifi.stationReport.threshold?
                (wifi.exam?"Уровень ниже порога приёма.":"Поднесите ноутбук ближе к точке."):"Есть помехи на канале."):"")
    }
    Para {visible:!wifi.exam&&!wifi.guided&&!wifi.ap&&!on.checked;text:"Для Wi-Fi сначала отключите Ethernet-кабель и включите радиомодуль. IPv4 настраивается на соседней вкладке."}
    Column {
        visible:on.checked;width:parent.width;spacing:9
        Column {
            visible:!wifi.ap;width:parent.width;spacing:6
            Caption {visible:!wifi.guided;text:"Диапазон приёмника"}
            Choice {id:clientBand;visible:!wifi.guided;help:"Ноутбук будет искать точки с этим именем только в выбранном диапазоне.";model:["Все диапазоны","Только 2,4 ГГц","Только 5 ГГц","Только 6 ГГц"];width:parent.width;currentIndex:Math.max(0,[0,24,50,60].indexOf(wifi.savedRadio.band));onActivated:wifi.syncSecurity()}
            Txt {visible:!wifi.guided;text:"В зоне покрытия";strong:true}
            Para {visible:wifi.scan.length===0;text:wifi.exam?"Нет доступных точек.":"Нет доступных точек. Проверьте диапазон, расстояние и преграды на пути сигнала."}
            Repeater {
                model:wifi.scan.slice(0,12)
                delegate:Rectangle {
                    id:item
                    objectName:"network_"+modelData.ssid
                    required property var modelData
                    color:hit.containsMouse?Theme.hover:(wifi.guided?ssid.text===modelData.ssid:modelData.id===wifi.setup.ap)?Theme.success:Theme.desk
                    width:parent.width;height:52;radius:4
                    readonly property bool hovered:hit.containsMouse
                    readonly property bool pressed:hit.pressed
                    onHoveredChanged:Theme.explainHover(item,networkName.truncated||apName.truncated?networkName.text+"\n"+apName.text+"  ·  "+reception.text:"")
                    RowLayout{
                        anchors.fill:parent;anchors.leftMargin:9;anchors.rightMargin:10;spacing:8
                        Glyph {symbol:item.modelData.signal>=-60?"wifi-high":item.modelData.signal>=-73?"wifi-medium":"wifi-low";size:21;ink:Theme.device("ap")}
                        ColumnLayout {
                            Layout.fillWidth:true;spacing:1
                            Txt {id:networkName;text:item.modelData.ssid;strong:true;font.pixelSize:13;Layout.fillWidth:true;elide:Text.ElideMiddle}
                            RowLayout {
                                Layout.fillWidth:true;spacing:5
                                Txt {id:apName;text:item.modelData.name;small:true;muted:true;Layout.fillWidth:true;elide:Text.ElideMiddle}
                                Txt {id:reception;text:item.modelData.signal+" дБм  ·  "+wifi.bandName(item.modelData.band);small:true;muted:true}
                            }
                        }
                        Glyph {symbol:item.modelData.secure?"lock":"caret-right";size:16;ink:Theme.sub}
                    }
                    MouseArea {id:hit;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:{
                        if(ssid.text!==item.modelData.ssid)key.clear()
                        ssid.text=item.modelData.ssid;security.currentIndex=Math.max(0,wifi.securityKeys.indexOf(item.modelData.auth))
                        if(item.modelData.band===60)highEfficiency.checked=true
                        uiAudio.play("select")
                        if(item.modelData.secure)Qt.callLater(wifi.focusKey)
                    }}
                }
            }
        }
        Caption {visible:!wifi.guided;text:"Имя сети (SSID)"}
        Field {id:ssid;visible:!wifi.guided;help:"Имя сети должно точно совпадать на точке и ноутбуке.";objectName:"ssid";width:parent.width;text:wifi.savedRadio.ssid||"";placeholderText:"Например, Campus";maximumLength:32}
        RowLayout{
            visible:wifi.ap;width:parent.width;spacing:9
            ColumnLayout {
                Layout.fillWidth:true
                Caption {text:"Диапазон"}
                Choice {id:band;help:"Сравните покрытие 2,4, 5 и 6 ГГц. Обратите внимание на участки за стенами.";objectName:"apBand";model:["2,4 ГГц","5 ГГц","6 ГГц"];currentIndex:Math.max(0,[24,50,60].indexOf(wifi.savedRadio.band));Layout.fillWidth:true;Layout.preferredWidth:103
                    onActivated:{channel.currentIndex=wifi.six?1:0;widthSelect.currentIndex=0;wifi.syncSecurity();Qt.callLater(wifi.forecast)}
                }
            }
            ColumnLayout {
                Layout.fillWidth:true
                Caption {text:"Канал"}
                Choice {id:channel;help:"Рабочий канал точки. Ниже можно сравнить загруженность соседних каналов.";objectName:"apChannel";onActivated:Qt.callLater(wifi.forecast);model:wifi.rfChannels.map(x=>String(x));currentIndex:Math.max(0,wifi.rfChannels.indexOf(wifi.savedRadio.channel));Layout.fillWidth:true;Layout.preferredWidth:70}
            }
            ColumnLayout {
                Layout.fillWidth:true
                Caption {text:"МГц"}
                Choice {id:widthSelect;help:"Широкая полоса может передать больше данных, но захватывает соседние каналы.";objectName:"apWidth";model:band.currentIndex?(wifi.six||highEfficiency.checked?["20","40","80","160"]:["20","40","80"]):["20","40"];onActivated:{if(channel.currentIndex<0)channel.currentIndex=0;Qt.callLater(wifi.forecast)}
                    currentIndex:Math.max(0,model.indexOf(String(wifi.savedRadio.width||20)));Layout.fillWidth:true;Layout.preferredWidth:64}
            }
        }
        Para {
            visible:wifi.ap&&wifi.six
            text:"Wi-Fi 6E  ·  Полоса до 160 МГц. Для 6 ГГц нужен совместимый клиент. В симуляторе доступен полный учебный диапазон."
            small:true
        }
        RfPower {
            visible:!wifi.guided&&(wifi.ap&&actual.checked||wifi.tuning)
            width:parent.width;prefix:"device";dbm:Number.isFinite(wifi.txLevel)?Math.max(-5,Math.min(32,wifi.txLevel)):15
            label:wifi.ap?"Мощность с антенной":"Мощность ответа"
            onAdjusted:next=>{power.text=String(next);wifi.forecast()}
        }
        Btn {visible:!wifi.guided;text:wifi.ap?"Мощность и эфир":"Мощность ответа";symbol:wifi.tuning?"caret-down":"caret-right";objectName:"tuning";compact:true;onClicked:wifi.tuning=!wifi.tuning}
        RowLayout{
            visible:!wifi.guided&&wifi.tuning;width:parent.width
            ColumnLayout{
                Layout.fillWidth:true
                Caption {text:"Мощность  ·  дБм"}
                Field {id:power;onTextEdited:wifi.forecast();objectName:"rfPower";text:String(Math.round((wifi.savedRadio.powerDbm??15)*10)/10);Layout.fillWidth:true;Layout.preferredWidth:104;help:"От −5 до 32 дБм в учебной модели. Удвоение мощности добавляет около 3 дБ."}
            }
            ColumnLayout{
                Layout.fillWidth:true
                visible:wifi.ap
                Caption {text:"Загрузка  ·  %"}
                Field {id:duty;objectName:"airtime";onTextEdited:wifi.forecast();text:String(wifi.savedRadio.load??10);Layout.fillWidth:true;Layout.preferredWidth:97;help:"0–95%. Доля времени, занятого фоновыми передачами этой точки."}
            }
        }
        Check {
            id:actual;objectName:"measuredRadio";visible:wifi.ap&&wifi.tuning;checked:!!wifi.savedRadio.measured
            width:parent.width;text:"Расчёт по измерениям";onClicked:wifi.forecast()
            help:"Свободный путь по МСЭ, чувствительность по данным NXP. Отдельно проверяется ответ ноутбука. Снятый флажок сохраняет прежнюю калибровку упражнений."
        }
        Para {visible:!wifi.exam&&wifi.ap&&wifi.tuning;small:true;text:actual.checked?"На карте виден прогноз. Прибавка мощности помогает услышать точку, а для ответа важен передатчик клиента.":"Прежняя калибровка. Включите расчёт по измерениям, чтобы учитывать оба направления связи."}
        Para {visible:wifi.ap&&!!wifi.previewOwner&&!wifi.tuning;small:true;text:"Предпросмотр. Нажмите «Применить», чтобы изменить сеть.";color:Theme.amber}
        RowLayout{
            width:parent.width;visible:!wifi.guided
            Caption {text:"Этаж";Layout.fillWidth:true}
            Choice {
                id:level;objectName:"radioStorey";Layout.preferredWidth:135
                model:wifi.app.board.storeyNames;currentIndex:(wifi.savedRadio.storey||1)-1
                onActivated:wifi.forecast()
                help:"Между этажами 3 м. Перекрытие из бетона толщиной 203 мм ослабляет сигнал. Отдельно укажите этаж клиента и стен."
            }
        }
        Btn {text:wifi.six?"Параметры Wi-Fi 6E":"Режим Wi-Fi и потоки";id:modeButton;visible:!wifi.guided;objectName:"wifiMode";compact:true;checkable:true;symbol:checked?"caret-down":"caret-right"}
        Column {
            width:parent.width;visible:modeButton.checked&&!wifi.guided;spacing:7
            Check {
                id:mixed;objectName:"radioMixed24";width:parent.width
                visible:wifi.ap&&wifi.chosenBand===24;checked:!!wifi.savedRadio.mixed24
                text:"Совместимость 802.11b/g"
                help:"На 2,4 ГГц маяки и групповые кадры идут на 1 Мбит/с и дольше занимают эфир. Скорость данных Wi-Fi 4 и 6 сохраняется. Отдельных клиентов 802.11b в модели нет."
            }
            Check {
                id:discovery;objectName:"sixDiscovery";visible:wifi.ap&&wifi.six;width:parent.width
                checked:wifi.savedRadio.unsolicited!==false;text:"Ускорять поиск сети на 6 ГГц"
                help:"Точка дополнительно объявляет сеть каждые 20,48 мс. Без этих объявлений клиент ждёт маяк или посылает запрос с именем сети на канале PSC, например 5 или 21."
            }
            Check {id:highEfficiency;objectName:"radioHE";onClicked:Qt.callLater(wifi.forecast);width:parent.width;text:wifi.six?"Wi-Fi 6E · 802.11ax":"Wi-Fi 6 · 802.11ax";enabled:!wifi.six;checked:wifi.six||wifi.savedRadio.wifi6!==false}
            RowLayout{
                width:parent.width;visible:wifi.six||highEfficiency.checked
                ColumnLayout {
                    Layout.fillWidth:true
                    Caption {text:"Потоки"}
                    Choice {id:streamCount;Layout.fillWidth:true;Layout.preferredWidth:76;model:["1","2","3","4"];currentIndex:(wifi.savedRadio.streams||1)-1;help:"Сколько независимых потоков поддерживает антенная система. Учитываются возможности обеих сторон."}
                }
                ColumnLayout {
                    visible:wifi.ap;Layout.fillWidth:true
                    Caption {text:"Интервал, мкс"}
                    Choice {id:guardTime;Layout.fillWidth:true;Layout.preferredWidth:105;model:["0,8","1,6","3,2"];currentIndex:Math.max(0,[800,1600,3200].indexOf(wifi.savedRadio.guardNs));help:"Защитный интервал между символами. Больший запас по задержке снижает физическую скорость."}
                }
            }
            Check {
                id:priority;objectName:"radioPriority";visible:wifi.ap;width:parent.width
                text:"Учитывать приоритет трафика";checked:wifi.savedRadio.trustDscp!==false
                help:"В очередях WMM звонки и видео с меткой DSCP обычно ждут меньше. Снимите флажок для сравнения с общей очередью."
            }
            Check {
                id:rtsEnabled;objectName:"radioRts";width:parent.width
                text:"Резервировать эфир RTS/CTS";checked:(wifi.savedRadio.rtsThreshold??2347)<2347
                help:"Перед длинным кадром передатчик просит разрешение RTS. Получатель отвечает CTS. Соседи, услышавшие ответ, ждут. В свободном эфире этот обмен замедляет передачу."
            }
            RowLayout {
                visible:rtsEnabled.checked;width:parent.width
                Caption {text:"Кадр больше, Б";Layout.fillWidth:true}
                Field {
                    id:rtsBytes;objectName:"radioRtsBytes";Layout.preferredWidth:78;maximumLength:4
                    text:(wifi.savedRadio.rtsThreshold??2347)<2347?String(wifi.savedRadio.rtsThreshold):"512"
                    help:"Размер с заголовками Wi-Fi. 0 включает запрос перед каждым адресным кадром данных, 2347 отключает его для обычных кадров."
                }
            }
            Para {
                visible:rtsEnabled.checked;small:true
                text:wifi.ap?"Действует при отправке с точки. Для передачи от ноутбука включите RTS/CTS на самом ноутбуке.":"Применяется к исходящим кадрам этого устройства. На других устройствах порог задаётся отдельно."
            }
            Check {id:reflect;onClicked:wifi.forecast();objectName:"enableReflections";text:"Учитывать отражения";width:parent.width;visible:wifi.ap;checked:wifi.savedRadio.reflections!==false;help:"Сравните уровень у стены с отражёнными лучами и без них."}
        }
        Caption {id:keyTitle;visible:!wifi.guided;text:"Защита"}
        Choice {
            id:security;visible:!wifi.guided;objectName:"wifiSecurity";width:parent.width
            help:"Для парольной сети клиенту нужны тот же режим и учебный ключ, что и у точки."
            model:wifi.securityKeys.map(k=>({"open":"Открытая сеть","wpa2":"WPA2 Personal","wpa3":"WPA3 Personal · SAE","owe":"Enhanced Open · OWE"})[k])
            currentIndex:Math.max(0,wifi.securityKeys.indexOf(wifi.savedRadio.auth))
        }
        Para {visible:wifi.protection==="owe";small:true;text:"Подключение без пароля. Стороны согласуют ключ, но личность точки не подтверждается."}
        RowLayout {
            visible:wifi.needsKey;width:parent.width
            Field {id:key;objectName:"wirelessPassword";help:"Придумайте учебный ключ. Он сохраняется в файле схемы открытым текстом.";Layout.fillWidth:true;placeholderText:"Учебный ключ";echoMode:wifi.shown?TextInput.Normal:TextInput.Password;text:wifi.savedRadio.key||"";maximumLength:63}
            Btn {symbol:wifi.shown?"eye-slash":"eye";help:wifi.shown?"Скрыть ключ":"Показать ключ";onClicked:wifi.shown=!wifi.shown}
        }
        Para {visible:wifi.needsKey&&!wifi.guided;text:"Ключ сохраняется в файле схемы. Используйте учебное значение длиной 8–63 байта.";font.pixelSize:12}
    }
    Btn {
        text:wifi.ap?"Применить":on.checked?"Подключиться":"Использовать Ethernet";primary:true;width:parent.width;symbol:"check"
        objectName:"saveWireless";visible:!wifi.guided||on.checked;enabled:!wifi.guided||!!ssid.text.trim();onClicked:wifi.setRadio()
    }
    Column {
        visible:!wifi.guided&&!!wifi.setup.enabled&&!!wifi.setup.hiddenPeers?.length
        width:parent.width;spacing:7
        Btn {
            id:hiddenInfo;objectName:"hiddenStations";compact:true;checkable:true
            symbol:checked?"caret-down":"caret-right"
            text:"Скрытые станции";help:"Две станции достают до точки, но одна не слышит другую. Их передачи могут совпасть и помешать друг другу."
        }
        Column {
            width:parent.width;spacing:7;visible:hiddenInfo.checked
            Para {text:"Оба устройства слышат точку. Если одно не замечает передачу другого, они могут заговорить одновременно."}
            Repeater {
                model:hiddenInfo.checked?(wifi.setup.hiddenPeers||[]).slice(0,4):[]
                delegate:Para {
                    required property var modelData
                    small:true;muted:false
                    text:(app.board.nodes[modelData.listener]?.name||"Клиент")+" не слышит "+(app.board.nodes[modelData.sender]?.name||"соседа")+
                         "\n"+modelData.level.toFixed(1)+" дБм при пороге "+modelData.gate.toFixed(1)+" дБм"+
                         (modelData.wallLoss>0?" · преграды "+modelData.wallLoss.toFixed(1)+" дБ":"")
                }
            }
            Para {visible:(wifi.setup.hiddenPeers?.length||0)>4;small:true;text:"Других направлений "+Math.max(0,(wifi.setup.hiddenPeers?.length||0)-4)}
            Para {
                visible:!wifi.exam;small:true
                text:"Сблизьте станции или откройте «Режим Wi-Fi и потоки» на передающем устройстве. Попробуйте RTS/CTS для кадров больше 512 Б."
            }
            Para {
                visible:wifi.ap;small:true;objectName:"radioRtsTotals"
                text:{
                    let t=app.heartbeat
                    if(!visible)return ""
                    const r=wifi.backend.info(wifi.uid).radio||{}
                    return "На этой точке за всё время\nПередач с наложением от скрытых станций "+(r.overlaps||0)+
                        "\nЗапросов RTS "+(r.rtsSent||0)+"  ·  Ответов CTS "+(r.ctsSent||0)
                }
            }
        }
    }
    Loader {
        width:parent.width;active:wifi.ap&&!!wifi.others.length&&!wifi.unsaved;visible:active
        sourceComponent:Component {SharedAir {panel:wifi;signalsList:wifi.others}}
    }
    Column {
        id:trial
        visible:wifi.ap&&wifi.setup.measured===true&&wifi.stations.length>=2
        width:parent.width;spacing:7
        property var results:null
        readonly property var names:visible?wifi.stations.map(s=>s.name):[]
        FontMetrics {id:senderFont;font.family:Theme.family;font.pixelSize:13}
        readonly property int first:wifi.stations[staOne.currentIndex]?.id||0
        readonly property int second:wifi.stations[staTwo.currentIndex]?.id||0
        readonly property int bytes:[128,512,1500][amount.currentIndex]||1500
        onFirstChanged:results=null
        onSecondChanged:results=null
        onBytesChanged:results=null
        Connections {target:wifi.backend;function onChanged(){trial.results=null}}
        Btn {
            id:showTrials;objectName:"radioTrials";checkable:true;compact:true
            text:"Сравнить RTS/CTS";symbol:checked?"caret-down":"caret-right"
            help:"Сравните, сколько кадров два клиента доставят на точку за одну серию. Опыт на копии канала не меняет сеть."
        }
        Column {
            width:parent.width;spacing:7;visible:showTrials.checked
            Para {text:"В копии радиоканала два клиента одновременно отправят на точку по 64 кадра. Используются сохранённые настройки и преграды."}
            RowLayout {
                width:parent.width;spacing:6
                Choice {
                    id:staOne;objectName:"radioLeft";Layout.fillWidth:true;Layout.preferredWidth:108
                    model:trial.names;currentIndex:0
                    help:"Первый отправитель  ·  "+currentText
                    displayText:senderFont.elidedText(currentText,Qt.ElideMiddle,Math.max(0,availableWidth-2))
                }
                Choice {
                    id:staTwo;objectName:"radioRight";Layout.fillWidth:true;Layout.preferredWidth:108
                    model:trial.names;currentIndex:1
                    help:"Второй отправитель  ·  "+currentText
                    displayText:senderFont.elidedText(currentText,Qt.ElideMiddle,Math.max(0,availableWidth-2))
                }
            }
            RowLayout {
                width:parent.width
                Choice {id:amount;objectName:"radioBytes";Layout.fillWidth:true;Layout.preferredWidth:94;model:["128 Б","512 Б","1500 Б"];currentIndex:2;help:"Размер данных до добавления заголовков Wi-Fi."}
                Btn {
                    objectName:"runRadioTrials";Layout.fillWidth:true;compact:true;outline:true;symbol:"play";text:"Сравнить"
                    enabled:!!trial.first&&!!trial.second&&trial.first!==trial.second
                    onClicked:trial.results=wifi.backend.compareUplinks(wifi.uid,trial.first,trial.second,trial.bytes)
                }
            }
            Para {visible:!trial.first||!trial.second||trial.first===trial.second;small:true;text:"Выберите двух разных клиентов."}
            Para {visible:!!trial.results&&!trial.results?.current;small:true;color:Theme.amber;text:"Оба клиента должны подключиться к точке. Запустите симуляцию и повторите опыт."}
            Column {
                visible:!!trial.results?.current;width:parent.width;spacing:7;objectName:"radioTrialResults"
                Para {
                    small:true
                    text:trial.results?.leftHears&&trial.results?.rightHears?"Станции слышат друг друга.":
                         trial.results?.leftHears||trial.results?.rightHears?"Только одна станция слышит другую.":"Станции не слышат друг друга."
                }
                Repeater {
                    model:trial.results?.current?[["Как на схеме","current"],["Без RTS","off"],["С RTS","on"]]:[]
                    delegate:Column {
                        id:modeLine
                        required property var modelData
                        readonly property var reading:trial.results?.[modelData[1]]
                        readonly property bool hovered:trialHover.hovered
                        width:parent.width;spacing:4
                        RowLayout {
                            width:parent.width
                            Txt {text:modeLine.modelData[0];Layout.fillWidth:true;small:true;strong:true}
                            Txt {text:(modeLine.reading?.received||0)+" / 128";small:true;mono:true;strong:true}
                            Txt {text:(modeLine.reading?.ms||0).toFixed(1)+" мс";small:true;mono:true}
                        }
                        Rectangle {
                            width:parent.width;height:4;color:Theme.edge;radius:2
                            Rectangle {width:parent.width*(modeLine.reading?.received||0)/128;height:parent.height;radius:2;color:Theme.accent}
                        }
                        Para {
                            small:true
                            text:"Повторов "+(modeLine.reading?.retries||0)+"   ·   "+(modeLine.reading?.mbps||0).toFixed(2)+" Мбит/с"
                        }
                        HoverHandler {
                            id:trialHover
                            onHoveredChanged:Theme.explainHover(modeLine,staOne.currentText+"  "+(modeLine.reading?.left||0)+
                                " / 64\n"+staTwo.currentText+"  "+(modeLine.reading?.right||0)+" / 64\nЗапросов RTS "+(modeLine.reading?.rts||0)+
                                "  ·  Ответов CTS "+(modeLine.reading?.cts||0))
                        }
                    }
                }
                Para {small:true;text:"Полоса показывает доставленные кадры, справа указано время серии. Сравните полезную скорость с запросом перед каждым кадром и без него. Учтена фоновая загрузка, остальной живой трафик исключён."}
            }
        }
    }
    Column {
        visible:!wifi.guided&&!wifi.ap&&!!wifi.setup.enabled&&!!wifi.setup.management?.length
        width:parent.width;spacing:7
        Btn {
            id:authLog;objectName:"joinDetails";checkable:true;compact:true;symbol:checked?"caret-down":"caret-right"
            text:"Как прошло подключение"
            help:"От поиска точки до передачи данных. Время с начала подключения и повторы в эфире."
        }
        Column {
            width:parent.width;spacing:6;visible:authLog.checked
            Para {
                objectName:"joinAccessPoint";small:true;strong:true;muted:false
                text:(wifi.setup.previousBssid?"Переход с "+wifi.setup.previousBssid+"\n":"")+
                     "BSSID  "+(wifi.setup.bssid||"—")+(wifi.setup.aid?"   ·   AID "+wifi.setup.aid:"")
            }
            Para {
                small:true
                text:"↑  От клиента       ↓  От точки\nВремя от начала подключения"
            }
            Repeater {
                model:authLog.checked?wifi.setup.management||[]:[]
                delegate:RowLayout {
                    id:step
                    required property var modelData
                    required property int index
                    readonly property var frame:step.modelData
                    readonly property bool hovered:joinHover.hovered
                    width:parent.width;spacing:6
                    Txt {
                        Layout.alignment:Qt.AlignTop;small:true;muted:true
                        text:step.frame.dir===1?"↑":step.frame.dir===0?"↓":"·"
                        Layout.preferredWidth:12;horizontalAlignment:Text.AlignHCenter
                    }
                    ColumnLayout {
                        Layout.fillWidth:true;spacing:1
                        Txt {
                            objectName:"joinEntry"+step.index
                            Layout.fillWidth:true;small:true;wrapMode:Text.Wrap
                            color:step.frame.lost?Theme.amber:Theme.ink;text:step.frame.frame
                        }
                        Txt {
                            visible:!!step.frame.lost||step.frame.retry>0
                            Layout.fillWidth:true;small:true;color:Theme.amber;wrapMode:Text.Wrap
                            text:[step.frame.lost?"Не доставлен":"",step.frame.retry?"Повторов "+step.frame.retry:"",
                                  step.frame.collisions?"Коллизий "+step.frame.collisions:""].filter(Boolean).join(" · ")
                        }
                    }
                    Txt {Layout.alignment:Qt.AlignTop;small:true;muted:true;text:step.frame.at}
                    HoverHandler {
                        id:joinHover
                        readonly property string title:step.frame.frame||""
                        readonly property string detail:title.includes("Probe Request")?
                            (step.frame.probe?.ssidBytes===0?
                                "Клиент спрашивает, какие сети доступны на этом канале. Затем выбирает нужное имя.":
                                "Клиент ищет точку с выбранным именем."):
                            title.includes("Probe Response")||title==="Beacon"?"Точка сообщает имя сети, возможности и режим защиты.":
                            title.includes("Open System")?"Начало обмена. При WPA2 проверка ключа идёт отдельным шагом.":
                            title.includes("association")||title.includes("Association")?"Точка выделяет клиенту номер AID. IP-адрес назначается отдельно.":
                            title.includes("SAE")?"Стороны проверяют, что у них одинаковый пароль. Сам пароль в эфир не передаётся.":
                            title.includes("EAPOL")?"Клиент и точка проверяют ключ. Данные пока передавать нельзя.":
                            title.includes("оценка")?"Показано расчётное время в эфире для сообщения согласования ключа.":""
                        onHoveredChanged:Theme.explainHover(step,[detail,step.frame.bytes?step.frame.bytes+
                            " Б без FCS · ожидание "+step.frame.queue:""].filter(Boolean).join("\n"))
                    }
                }
            }
            Repeater {model:authLog.checked?wifi.setup.association||[]:[]
                delegate:Para {required property string modelData;text:modelData;small:true}
            }
        }
    }
    RowLayout{
        visible:!wifi.guided&&!!wifi.setup.enabled&&wifi.app.board.radios.length>0;width:parent.width;spacing:6
        Btn {outline:true;Layout.fillWidth:true;compact:true;symbol:"gauge";text:"Замер";onClicked:app.board.startMeter()}
        Btn {objectName:"channelChart";outline:true;Layout.fillWidth:true;compact:true;symbol:"broadcast";text:"Каналы";visible:wifi.ap;active:wifi.spectrum;onClicked:wifi.spectrum=!wifi.spectrum}
        Btn {visible:!wifi.ap;outline:true;Layout.fillWidth:true;compact:true;symbol:"sliders-horizontal";text:"Настроить IPv4";onClicked:app.section="config"}
    }
    Column {
        visible:!!wifi.setup.enabled&&wifi.ap&&wifi.spectrum;width:parent.width;spacing:8
        Rule {}
        RowLayout{
            width:parent.width
            Txt {text:"Оценка каналов";strong:true;Layout.fillWidth:true;elide:Text.ElideRight}
            Btn {
                objectName:"channelBest";compact:true;outline:true;symbol:"check"
                visible:!!wifi.best&&wifi.best.score>(wifi.currentPlan?.score??100)
                text:"Канал "+(wifi.best?.channel??"")
                onClicked:{channel.currentIndex=wifi.rfChannels.indexOf(wifi.best.channel);wifi.forecast()}
                help:"Подставить лучший канал по замеру на входе точки. Сохраните изменения кнопкой «Применить»."
            }
        }
        Para {
            visible:!!wifi.currentPlan?.measured
            text:"Выше столбец — больше расчётная скорость ответа при одинаковом сигнале. Ниже показан приём на точке. Для ноутбука проверьте «Эфир»."
        }
        Para {visible:!wifi.currentPlan?.measured;text:wifi.unsaved?"Показан прогноз для выбранных частоты и ширины. Нажмите на канал, затем примените параметры.":"Чем выше столбец, тем меньше расчётных помех. Нажмите на канал, чтобы выбрать его."}
        Flow {
            width:parent.width;spacing:3
            Repeater {
                model:wifi.channelInfo
                delegate:Rectangle {
                    id:bar
                    required property var modelData
                    width:Math.max(27,Math.floor((parent.width-21)/8));height:54
                    color:channelHit.containsMouse?Theme.hover:Theme.desk;radius:3
                    border.color:Number(channel.currentText)===modelData.channel?Theme.accent:"transparent"
                    Rectangle {x:5;y:32-height;width:parent.width-10;height:Math.max(3,bar.modelData.score*.26);color:bar.modelData.score>75?Theme.green:bar.modelData.score>40?Theme.amber:Theme.red}
                    Txt {y:34;text:bar.modelData.channel;font.pixelSize:12;mono:true;anchors.horizontalCenter:parent.horizontalCenter}
                    MouseArea{
                        id:channelHit;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                        ToolTip.visible:containsMouse;ToolTip.delay:200
                        ToolTip.text:wifi.airReport(bar.modelData)
                        onClicked:{channel.currentIndex=wifi.rfChannels.indexOf(bar.modelData.channel);wifi.forecast()}
                    }
                }
            }
        }
        Para {visible:!!wifi.currentPlan?.measured;small:true;text:wifi.airReport(wifi.currentPlan)}
        Btn {
            compact:true;outline:true;width:parent.width;objectName:"savePlan"
            text:"Применить канал "+channel.currentText;visible:wifi.unsaved
            help:"Сохранятся и другие изменения в этой форме."
            onClicked:wifi.setRadio()
        }
    }
    Column {
        width:parent.width;visible:wifi.ap;spacing:8
        Rule {}
        Txt {text:"Клиенты  ·  "+wifi.stations.length+" / 16";strong:true}
        Repeater {
            model:wifi.stations
            delegate:Btn {
                required property var modelData
                readonly property string suffix:"   ·   "+(modelData.state==="Подключено"?modelData.signal+" дБм":modelData.state)
                width:parent.width;alignLeft:true;compact:true;symbol:"laptop"
                objectName:modelData.name+suffix
                text:clientFont.elidedText(modelData.name,Qt.ElideMiddle,Math.max(0,width-38-clientFont.advanceWidth(suffix)))+suffix
                help:text!==objectName?objectName:""
                Accessible.name:objectName
                onClicked:app.select(modelData.id,"radio")
                FontMetrics {id:clientFont;font.family:Theme.family;font.pixelSize:12;font.weight:Font.Medium}
            }
        }
    }
}

