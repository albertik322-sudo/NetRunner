import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Column {
    id:wifi
    required property var app
    property int uid:app.selected
    property var setup:app.info.radio||({})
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
        if(ap||!v.ssid||(!v.key&&v.auth!=="owe"))return false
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
    property var scan:{let r=app.revision;return ap?[]:sim.surveyBand(uid,[0,24,50,60][clientBand.currentIndex]||0)}
    property var stations:ap?app.board.points.filter(d=>d.ap===uid):[]
    property var fiveChannels:[36,40,44,48,52,56,60,64,100,104,108,112,116,120,124,128,132,136,140,144,149,153,157,161]
    property var rfChannels:six?Array.from({length:bandwidth===20?59:bandwidth===40?58:56},(v,i)=>1+4*i):chosenBand===50?(bandwidth===160?fiveChannels.slice(0,16):fiveChannels):Array.from({length:13},(v,i)=>i+1)
    property var channelInfo:{
        let r=app.revision
        if(!spectrum||!ap)return []
        const change={dbm:txLevel,load:Number(duty.text),reflections:reflect.checked,
                      measured:actual.checked,wifi6:six||highEfficiency.checked}
        return sim.forecastChannels(uid,chosenBand,bandwidth,change)
    }
    readonly property var best:channelInfo.slice().sort((a,b)=>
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
        return sim.measureFor(p.x,p.y,setup.ap||0,setup.powerDbm??15,uid).find(s=>s.ssid===setup.ssid&&(!setup.band||s.band===setup.band))||null
    }
    function bandName(value){return value===60?"6 ГГц":value===50?"5 ГГц":"2,4 ГГц"}
    property int previewOwner:0
    readonly property real txLevel:Number(power.text.replace(",","."))
    function forecast(){
        if(!visible||!ap||!on.checked||!setup.enabled||!uid||!app.board||app.board.meterTool)return
        let db=txLevel,ch=Number(channel.currentText),load=Number(duty.text)
        if(!Number.isFinite(db)||db< -5||db>32||!ch||!Number.isInteger(load)||load<0||load>95)return
        previewOwner=uid
        app.board.tune(uid,{dbm:db,band:chosenBand,rfWidth:bandwidth,channel:ch,load:load,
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
            reflections:reflect.checked}
        if(ap){
            values.band=chosenBand
            values.channel=Number(channel.currentText)
            values.width=Number(widthSelect.currentText)
            values.load=Number(duty.text)
            values.measured=actual.checked
        }else values.band=[0,24,50,60][clientBand.currentIndex]||0
        values.powerDbm=txLevel
        if(sim.configure(uid,values)){
            clearForecast()
            if(guided)app.study.saved=true
            app.message(!on.checked?"Радиомодуль выключен":ap?"Параметры передатчика применены":sim.running?"Проверяем подключение":"Для подключения запустите симуляцию")
            app.board.suppressCoverage=false
            if(ap&&app.board.fitted)Qt.callLater(app.board.fit)
        }
    }
    spacing:11
    component Caption:Txt {font.pixelSize:12;muted:true;strong:true}
    RowLayout{
        width:parent.width
        Check {id:on;objectName:text;help:wifi.ap?"Выключите радио, чтобы увидеть потерю связи и переход к другой точке.":"При включении используется беспроводной интерфейс wlan0.";checked:!!wifi.setup.enabled;text:wifi.ap?"Радиомодуль":"Использовать Wi-Fi";Layout.fillWidth:true}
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
            (!wifi.stationReport.available?(wifi.stationReport.downMargin>=0?"Точка не слышит ноутбук. Проверьте мощность его ответа.":wifi.stationReport.totalLevel<wifi.stationReport.threshold?"Поднесите ноутбук ближе к точке.":"Есть помехи на канале."):"")
    }
    Para {visible:!wifi.guided&&!wifi.ap&&!on.checked;text:"Для Wi-Fi сначала отключите Ethernet-кабель и включите радиомодуль. IPv4 настраивается на соседней вкладке."}
    Column {
        visible:on.checked;width:parent.width;spacing:9
        Column {
            visible:!wifi.ap;width:parent.width;spacing:6
            Caption {visible:!wifi.guided;text:"Диапазон приёмника"}
            Choice {id:clientBand;visible:!wifi.guided;help:"Ноутбук будет искать точки с этим именем только в выбранном диапазоне.";model:["Все диапазоны","Только 2,4 ГГц","Только 5 ГГц","Только 6 ГГц"];width:parent.width;currentIndex:Math.max(0,[0,24,50,60].indexOf(wifi.setup.band));onActivated:wifi.syncSecurity()}
            Txt {visible:!wifi.guided;text:"В зоне покрытия";strong:true}
            Para {visible:wifi.scan.length===0;text:"Нет доступных точек. Проверьте диапазон, расстояние и преграды на пути сигнала."}
            Repeater {
                model:wifi.scan.slice(0,12)
                delegate:Rectangle {
                    id:item
                    objectName:"network_"+modelData.ssid
                    required property var modelData
                    color:hit.containsMouse?Theme.hover:(wifi.guided?ssid.text===modelData.ssid:modelData.id===wifi.setup.ap)?Theme.success:Theme.desk
                    width:parent.width;height:52;radius:4
                    RowLayout{
                        anchors.fill:parent;anchors.leftMargin:9;anchors.rightMargin:10;spacing:8
                        Glyph {symbol:item.modelData.signal>=-60?"wifi-high":item.modelData.signal>=-73?"wifi-medium":"wifi-low";size:21;ink:Theme.device("ap")}
                        ColumnLayout {
                            Layout.fillWidth:true;spacing:1
                            Txt {text:item.modelData.ssid;strong:true;font.pixelSize:13;Layout.fillWidth:true;elide:Text.ElideRight}
                            Txt {text:item.modelData.name+"  ·  "+wifi.bandName(item.modelData.band)+"  ·  "+item.modelData.signal+" дБм";small:true;muted:true;Layout.fillWidth:true;elide:Text.ElideRight}
                        }
                        Glyph {symbol:item.modelData.secure?"lock":"caret-right";size:16;ink:Theme.sub}
                    }
                    MouseArea {id:hit;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor;onClicked:{
                        if(ssid.text!==item.modelData.ssid)key.clear()
                        ssid.text=item.modelData.ssid;security.currentIndex=Math.max(0,wifi.securityKeys.indexOf(item.modelData.auth))
                        if(item.modelData.band===60)highEfficiency.checked=true
                        uiAudio.play("select")
                        if(item.modelData.secure)key.forceActiveFocus()
                    }}
                }
            }
        }
        Caption {visible:!wifi.guided;text:"Имя сети (SSID)"}
        Field {id:ssid;visible:!wifi.guided;help:"Имя сети должно точно совпадать на точке и ноутбуке.";objectName:"ssid";width:parent.width;text:wifi.setup.ssid||"";placeholderText:"Например, Campus";maximumLength:32}
        RowLayout{
            visible:wifi.ap;width:parent.width;spacing:9
            ColumnLayout {
                Layout.fillWidth:true
                Caption {text:"Диапазон"}
                Choice {id:band;help:"Сравните покрытие 2,4, 5 и 6 ГГц. Обратите внимание на участки за стенами.";objectName:"apBand";model:["2,4 ГГц","5 ГГц","6 ГГц"];currentIndex:Math.max(0,[24,50,60].indexOf(wifi.setup.band));Layout.fillWidth:true;Layout.preferredWidth:103
                    onActivated:{channel.currentIndex=wifi.six?1:0;widthSelect.currentIndex=0;wifi.syncSecurity();Qt.callLater(wifi.forecast)}
                }
            }
            ColumnLayout {
                Layout.fillWidth:true
                Caption {text:"Канал"}
                Choice {id:channel;help:"Рабочий канал точки. Ниже можно сравнить загруженность соседних каналов.";objectName:"apChannel";onActivated:Qt.callLater(wifi.forecast);model:wifi.rfChannels.map(x=>String(x));currentIndex:Math.max(0,wifi.rfChannels.indexOf(wifi.setup.channel));Layout.fillWidth:true;Layout.preferredWidth:70}
            }
            ColumnLayout {
                Layout.fillWidth:true
                Caption {text:"МГц"}
                Choice {id:widthSelect;help:"Широкая полоса может передать больше данных, но захватывает соседние каналы.";objectName:"apWidth";model:band.currentIndex?(wifi.six||highEfficiency.checked?["20","40","80","160"]:["20","40","80"]):["20","40"];onActivated:{if(channel.currentIndex<0)channel.currentIndex=0;Qt.callLater(wifi.forecast)}
                    currentIndex:Math.max(0,model.indexOf(String(wifi.setup.width||20)));Layout.fillWidth:true;Layout.preferredWidth:64}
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
                Field {id:power;onTextEdited:wifi.forecast();objectName:"rfPower";text:String(Math.round((wifi.setup.powerDbm??15)*10)/10);Layout.fillWidth:true;Layout.preferredWidth:104;help:"От −5 до 32 дБм в учебной модели. Удвоение мощности добавляет около 3 дБ."}
            }
            ColumnLayout{
                Layout.fillWidth:true
                visible:wifi.ap
                Caption {text:"Загрузка  ·  %"}
                Field {id:duty;objectName:"airtime";onTextEdited:wifi.forecast();text:String(wifi.setup.load??10);Layout.fillWidth:true;Layout.preferredWidth:97;help:"0–95%. Доля времени, занятого фоновыми передачами этой точки."}
            }
        }
        Check {
            id:actual;objectName:"measuredRadio";visible:wifi.ap&&wifi.tuning;checked:!!wifi.setup.measured
            width:parent.width;text:"Расчёт по измерениям";onClicked:wifi.forecast()
            help:"Свободный путь по МСЭ, чувствительность по данным NXP. Отдельно проверяется ответ ноутбука. Снятый флажок сохраняет прежнюю калибровку упражнений."
        }
        Para {visible:wifi.ap&&wifi.tuning;small:true;text:actual.checked?"На карте виден прогноз. Прибавка мощности помогает услышать точку, а для ответа важен передатчик клиента.":"Прежняя калибровка. Включите расчёт по измерениям, чтобы учитывать оба направления связи."}
        Para {visible:wifi.ap&&!!wifi.previewOwner&&!wifi.tuning;small:true;text:"Предпросмотр. Нажмите «Применить», чтобы изменить сеть.";color:Theme.amber}
        Btn {text:wifi.six?"Параметры Wi-Fi 6E":"Режим Wi-Fi и потоки";id:modeButton;visible:!wifi.guided;objectName:"wifiMode";compact:true;checkable:true;symbol:checked?"caret-down":"caret-right"}
        Column {
            width:parent.width;visible:modeButton.checked&&!wifi.guided;spacing:7
            Check {id:highEfficiency;objectName:"radioHE";onClicked:Qt.callLater(wifi.forecast);width:parent.width;text:wifi.six?"Wi-Fi 6E · 802.11ax":"Wi-Fi 6 · 802.11ax";enabled:!wifi.six;checked:wifi.six||wifi.setup.wifi6!==false}
            RowLayout{
                width:parent.width;visible:wifi.six||highEfficiency.checked
                ColumnLayout {
                    Layout.fillWidth:true
                    Caption {text:"Потоки"}
                    Choice {id:streamCount;Layout.fillWidth:true;Layout.preferredWidth:76;model:["1","2","3","4"];currentIndex:(wifi.setup.streams||1)-1;help:"Сколько независимых потоков поддерживает антенная система. Учитываются возможности обеих сторон."}
                }
                ColumnLayout {
                    visible:wifi.ap;Layout.fillWidth:true
                    Caption {text:"Интервал, мкс"}
                    Choice {id:guardTime;Layout.fillWidth:true;Layout.preferredWidth:105;model:["0,8","1,6","3,2"];currentIndex:Math.max(0,[800,1600,3200].indexOf(wifi.setup.guardNs));help:"Защитный интервал между символами. Больший запас по задержке снижает физическую скорость."}
                }
            }
            Check {id:reflect;onClicked:wifi.forecast();objectName:"enableReflections";text:"Учитывать отражения";width:parent.width;visible:wifi.ap;checked:wifi.setup.reflections!==false;help:"Сравните уровень у стены с отражёнными лучами и без них."}
        }
        Caption {visible:!wifi.guided;text:"Защита"}
        Choice {
            id:security;visible:!wifi.guided;objectName:"wifiSecurity";width:parent.width
            help:"Для парольной сети клиенту нужны тот же режим и учебный ключ, что и у точки."
            model:wifi.securityKeys.map(k=>({"open":"Открытая сеть","wpa2":"WPA2 Personal","wpa3":"WPA3 Personal · SAE","owe":"Enhanced Open · OWE"})[k])
            currentIndex:Math.max(0,wifi.securityKeys.indexOf(wifi.setup.auth))
        }
        Para {visible:wifi.protection==="owe";small:true;text:"Подключение без пароля. Стороны согласуют ключ, но личность точки не подтверждается."}
        RowLayout {
            visible:wifi.needsKey;width:parent.width
            Field {id:key;objectName:"wirelessPassword";help:"Придумайте учебный ключ. Он сохраняется в файле схемы открытым текстом.";Layout.fillWidth:true;placeholderText:"Учебный ключ";echoMode:wifi.shown?TextInput.Normal:TextInput.Password;text:wifi.setup.key||"";maximumLength:63}
            Btn {symbol:wifi.shown?"eye-slash":"eye";help:wifi.shown?"Скрыть ключ":"Показать ключ";onClicked:wifi.shown=!wifi.shown}
        }
        Para {visible:wifi.needsKey&&!wifi.guided;text:"Ключ сохраняется в файле схемы. Используйте учебное значение длиной 8–63 байта.";font.pixelSize:12}
    }
    Btn {
        text:wifi.ap?"Применить":on.checked?"Подключиться":"Использовать Ethernet";primary:true;width:parent.width;symbol:"check"
        objectName:"saveWireless";visible:!wifi.guided||on.checked;enabled:!wifi.guided||!!ssid.text.trim();onClicked:wifi.setRadio()
    }
    Column {
        visible:!wifi.guided&&!wifi.ap&&!!wifi.setup.enabled&&!!wifi.setup.association?.length
        width:parent.width;spacing:6
        Btn {id:authLog;checkable:true;compact:true;symbol:checked?"caret-down":"caret-right";text:"Как прошло подключение"}
        Repeater {model:authLog.checked?wifi.setup.association||[]:[]
            delegate:Para {required property string modelData;text:modelData;small:true}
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
                width:parent.width;alignLeft:true;compact:true;symbol:"laptop"
                text:modelData.name+"   ·   "+(modelData.state==="Подключено"?modelData.signal+" дБм":modelData.state)
                onClicked:app.select(modelData.id,"radio")
            }
        }
    }
}

