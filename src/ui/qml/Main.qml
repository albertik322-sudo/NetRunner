import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtCore
import "Experiments.js" as Samples
ApplicationWindow {
    id: win
    visible: false
    flags:Qt.Window|Qt.WindowTitleHint|Qt.WindowSystemMenuHint|Qt.WindowMinimizeButtonHint|Qt.WindowMaximizeButtonHint|Qt.WindowCloseButtonHint
    width: 1500; height: 900
    title: (sim.dirty?"* ":"")+sim.title+" · "+Application.displayName
    color: Theme.desk; font.family: Theme.family
    palette.text: Theme.ink;palette.windowText:Theme.ink;palette.buttonText:Theme.ink
    palette.base: Theme.paper;palette.window:Theme.paper;palette.button:Theme.desk
    palette.highlight:Theme.action;palette.highlightedText:"white"
    // Workspace units have enough room for both sidebars and packet tools.
    // The native minimum is installed in main.cpp for the current screen.
    property int requestedPercent:100
    readonly property real uiScale:Math.min(Math.max(0.1,width/1050),Math.max(0.1,height/660),Math.max(.8,Math.min(1.6,requestedPercent/100)))
    readonly property int viewWidth:Math.round(width/uiScale)
    readonly property int viewHeight:Math.round(height/uiScale)
    readonly property bool compact:viewWidth<1280
    readonly property bool fullscreen:visibility===Window.FullScreen
    property bool fromMaximized:false
    property bool startFullscreen:!persistentSettings?false:settings.startFullscreen
    function preferFullscreen(value){
        startFullscreen=value
        if(persistentSettings)settings.startFullscreen=value
    }
    function toggleFullscreen(){
        if(fullscreen){
            if(fromMaximized)showMaximized()
            else showNormal()
        }else{
            fromMaximized=visibility===Window.Maximized
            showFullScreen()
            message("Полный экран. Вернуться в окно можно клавишей F11.")
        }
    }
    function setPercent(percent){
        requestedPercent=percent
        if(persistentSettings)settings.uiPercent=percent
    }
    Overlay.overlay.transform:Scale {xScale:win.uiScale;yScale:win.uiScale}
    // QQuickOverlay adopts the native window size at the end of a resize.
    // Reconcile it with the transformed content after that geometry update.
    readonly property var popupLayer:Overlay.overlay
    function syncLayer(){
        let layer=popupLayer
        if(!layer)return
        if(layer.width!==viewWidth)layer.width=viewWidth
        if(layer.height!==viewHeight)layer.height=viewHeight
    }
    Connections {
        id:layerWatch;target:win.popupLayer
        function onWidthChanged(){if(target.width!==win.viewWidth)Qt.callLater(win.syncLayer)}
        function onHeightChanged(){if(target.height!==win.viewHeight)Qt.callLater(win.syncLayer)}
    }
    onViewWidthChanged:Qt.callLater(syncLayer)
    onViewHeightChanged:Qt.callLater(syncLayer)
    onUiScaleChanged:{if(Theme.tip)Theme.tip.leave(null);if(Theme.bubble)Theme.bubble.leave(null)}

    property bool fullPanel:false
    property string desiredAcl:""
    function revealInspector(){inspector.home()}
    function revealGoal(item){inspector.reveal(item)}
    property string protocolPage:""
    readonly property var protocolNames:["nat","hsrp","bgp","tunnel","ospf","rip","eigrp","acl","dhcp","firewall","mpls","ospf6","acl6"]
    readonly property bool exam:sim.lesson.exam===true
    Binding {target:Theme;property:"examMode";value:win.exam}
    function examNotice(){message("Экзамен проходит без подсказок. Справка и помощники вернутся после выхода.")}
    function openDictionary(term=""){if(exam){examNotice();return}knowledge.present(term)}
    function showKnowledge(){
        if(fileSave.visible||fileOpen.visible||report.visible)return
        if(exam){examNotice();return}
        if(contextActions.visible)contextActions.close()
        if(modal==="updates"&&["checking","downloading","installing"].includes(updater.state))return
        let key=termHelp.owner?lexicon.entries[termHelp.owner.termIndex]?.key:""
        knowledge.present("",key||"")
    }
    readonly property alias book:knowledge
    readonly property bool inKnowledge:knowledge.visible
    property int practiceStep:0
    property string practiceTopic:""
    KnowledgeBase {id:knowledge;app:win}
    ReportSheet {id:report;app:win}
    function reportProblem(){
        if(report.visible||fileSave.visible||fileOpen.visible||moving||dragKind||
           ["downloading","installing"].includes(updater.state))return
        if(modal==="updates"&&["error","current","available","ready"].includes(updater.state))report.presentUpdate(false)
        else report.present(dialog,inspector,finder.visible)
    }
    function reportUpdate(saved){
        if(!report.visible&&!fileSave.visible&&!fileOpen.visible&&
           !["downloading","installing"].includes(updater.state))report.presentUpdate(saved)
    }
    function tools(){finder.start()}
    ActionFinder {id:finder;app:win}
    readonly property alias quickActions:contextActions
    QuickActions {id:contextActions;app:win;network:networkEvents.target}
    property int paletteMode:-1
    readonly property bool rail:paletteMode<0?viewWidth<1210:paletteMode===1
    function showPalette(expand){paletteMode=expand?0:1}
    property int leftSize: rail?62:compact?186:220
    property bool demo:false
    property bool stream:false
    property bool hasProbe:false
    property var probeResult:{let t=heartbeat;return hasProbe?sim.probeStatus():({})}
    property var probeFrom:stage.nodes[sourceProbe]||({})
    property var probeTo:stage.nodes[targetProbe]||({})
    property string probeInlet:""
    property string probeOutlet:""
    property int probeFamily:0
    readonly property var probeFamilies:{
        const r=revision
        return sim.probeFamilies(sourceProbe,targetProbe,probeInlet,probeOutlet)
    }
    readonly property bool canProbe:probeFamilies.length>0
    property bool showComparison:false
    property int sourceProbe:1
    property int targetProbe:6
    property var planScope:[]
    property bool restrictPlan:false
    property int planIndex:0
    readonly property var plan:pane==="planner"?(sim.plans.options?.[planIndex]||({})):({})
    readonly property bool planHint:!exam&&sim.devices.length>1&&sim.devices.some(d=>d.power&&Theme.hosts.includes(d.type)&&!d.ip&&!d.dhcp)
    function requestPlan(limited){
        if(exam)return
        restrictPlan=limited;planIndex=0
        sim.suggest(limited?planScope:[])
    }
    function openPlanner(){
        if(exam){examNotice();return}
        let picked=selection.filter(id=>!!stage.nodes[id])
        cancelTool();planScope=picked
        pane="planner";collapsed=false;stream=false;stage.clearPackets()
        requestPlan(picked.length>=2||(picked.length===1&&stage.nodes[picked[0]].type==="ap")||(picked.length>0&&sim.devices.length>128))
    }
    property var reserve:({})
    property bool returnRoute:false
    property int probeIndex:0
    readonly property var reserveSample:reserve.readings?.[probeIndex]||({})
    readonly property var reservePath:reserve.paths?.[returnRoute?reserveSample.returnPath:reserveSample.path]||[]
    readonly property bool testing:pane==="reserve"&&!!reserve.readings
    onProbeIndexChanged:if(returnRoute&&!reserve.paths?.[reserveSample.returnPath]?.length)returnRoute=false
    onPaneChanged:{
        if(pane!=="planner"&&(sim.planning||sim.plans.options))sim.closePlans()
        if(pane!=="reserve"&&reserve!==undefined){sim.cancelExperiment();if(reserve.readings||reserve.error)reserve=({})}
    }
    property var reserveSettings:({})
    function startExperiment(settings={}){
        reserveSettings=settings
        reserve=({});returnRoute=false;probeIndex=0
        stream=false;stage.clearPackets()
        pane="reserve";collapsed=false
    }
    property var trace:[]
    property var currentHop:({})
    property int pinned:0
    property int delivered:0
    property bool showingFlow:false
    property int traceGeneration:0
    property bool isPlaying:sim.running
    function newTrace(){
        traceGeneration++;trace=[];currentHop={};pinned=0;delivered=0;stage.clearPackets()
    }
    function runProbe(){
        if(!stream||!sim.running||simulation||(modal&&modal!=="welcome"))return
        if(!sim.probe(sourceProbe,targetProbe,probeInlet,probeFamily,probeOutlet)){stream=false;return}
        hasProbe=true;probeFamily=sim.probeStatus().family||0
    }
    function toggleProbe(a,b){
        if(stream&&a===sourceProbe&&b===targetProbe){stream=false;return}
        stream=false;sourceProbe=a;targetProbe=b;beginSimulation(false);newTrace();stream=true;runProbe()
    }
    function sendProbe(a,b,stepByStep,portName="",family=0,outlet=""){
        incident.eventCode("probe",stepByStep?"step":"live",a)
        if(family===6&&hasProbe&&sourceProbe===a&&probeResult.family===6&&probeResult.running){
            message("Дождитесь ответа на предыдущий ping или продолжите симуляцию.");return
        }
        stream=false
        beginSimulation(stepByStep)
        filterWire=0;protocol="";packet=0;newTrace()
        if(!sim.probe(a,b,portName||"",family,outlet||""))return
        sourceProbe=a;targetProbe=b
        probeInlet=portName||"";probeOutlet=outlet||""
        probeFamily=sim.probeStatus().family||0
        hasProbe=true;showingFlow=true
        cancelTool();clearPick();pane="guide";collapsed=false
        if(stepByStep)singleStep()
    }
    function repeatProbe(stepByStep,family=probeFamily){
        sendProbe(sourceProbe,targetProbe,stepByStep,probeInlet,family,probeOutlet)
    }
    function openProbe6(){
        stream=false
        const uid=sourceProbe
        const nic=sim.ipv6Info(uid).ports?.find(p=>p.index===probeResult.egress)?.port||probeOutlet
        gotoIssue({id:uid,section:"ipv6",port:nic,pointer:{id:uid,section:"ipv6",part:"ping",extra:probeResult.ip||"",text:""}})
    }
    function startProbeTool(){
        if(tool==="probe"){cancelTool();return}
        let id=selected&&info.power&&(info.primary||stage.nodes[selected]?.ip6&&Theme.hosts.includes(info.type))?selected:0
        changeTool("probe");stream=false;sourceId=id
    }
    function focusPacket(id){
        let entry=sim.hop(id)
        if(!entry.serial)return
        pinned=id;currentHop=entry;stage.focusFrame(entry)
        sim.play(false,sim.speed)
    }
    function traceStep(id){
        let entry=sim.hop(id)
        if(!entry.serial||pinned)return
        currentHop=entry
        trace=[entry].concat(trace.slice(0,7))
        delivered++
    }
    Timer {id:probeTimer;running:win.stream&&sim.running&&!win.simulation;repeat:true;interval:6000;onTriggered:win.runProbe()}
    Timer {id:firstProbe;interval:320;onTriggered:win.runProbe()}
    function startDemo(){
        demo=true;sourceProbe=1;targetProbe=6;stream=true;firstProbe.restart()
    }
    property bool widePanel:false
    property int rightSize:widePanel&&pane==="device"?
        Math.min(800,Math.round(viewWidth*.48),viewWidth-leftSize-492):compact?304:Math.min(380,Math.round(viewWidth*.24))
    property string tool: "select"
    property string cableType: "auto"
    property int sourceId: 0
    property string sourcePort:""
    onSourceIdChanged:if(!sourceId)sourcePort=""
    property int selected: 0
    property var selection: []
    property string pane: sim.lesson.goal ? "lab" : "guide"
    property string section: "config"
    property string desiredPort: ""
    property bool simulation: false
    // The guide pane also hosts packet traces, experiments and the campus demo.
    // Only the generic first steps in a user's own document are opt-in.
    readonly property bool freeCanvas: !inspector.lab&&!sample&&!inspector.demo
    readonly property bool optionalGuide: freeCanvas&&pane==="guide"&&!inspector.flow
    property bool collapsed: false
    onOptionalGuideChanged:if(optionalGuide)collapsed=true
    property int revision: 0
    property int heartbeat: 0
    property var results: []
    Tutor {id:tutor;app:win}
    readonly property alias study:tutor
    StudyProgress {id:journey;app:win}
    readonly property alias learning:journey
    readonly property var levels:["Все","Новичок","Любитель","Продвинутый"]
    readonly property var progress:sim.progress
    readonly property var award:{let task=sim.lesson;return sim.rating(results)}
    readonly property int score:award.score||0
    readonly property var track:sim.library.map((item,i)=>({
        name:item.name,description:tutor.description(i,item.description),keywords:item.description,
        id:i,level:item.level||0,exam:!!item.exam,minutes:item.minutes||0
    })).sort((a,b)=>a.level-b.level||tutor.order(a.id)-tutor.order(b.id))
    readonly property int nextLesson:{
        if(!sim.practiceId)return 0
        let n=track.findIndex(v=>v.id===sim.practiceId)
        if(n<0)return 0
        let next=track.slice(n+1).concat(track.slice(0,n)).find(v=>v.id&&!progress[v.id]?.complete)
        return next?.id||0
    }
    function resume(i,best=false){
        closeModal()
        if(!best&&i===sim.practiceId){clearPick();collapsed=false;return}
        ask(()=>{
            if(sim.resumeLesson(i,best)){
                sim.discardRecovery()
                results=sim.savedEvaluation()
                if(best&&!results.length&&sim.bestResult.complete&&sim.bestResult.bestSaved)results=sim.grade()
                journey.restore()
            }
        })
    }
    property var problems: []
    property string modal: ""
    property string beforeUpdate:""
    property bool updateWaiting:false
    property string updateShown:""
    function showUpdates(){
        if(!updater.enabled)return
        updateWaiting=false
        if(modal!=="updates")beforeUpdate=modal
        if(updater.available)updateShown=updater.version
        openModal("updates")
        if(["idle","current","error"].includes(updater.state))updater.check()
    }
    function dismissUpdate(){
        if(updater.state==="checking")updater.cancel()
        if(updater.available)updateShown=updater.version
        updateWaiting=false
        let back=beforeUpdate
        beforeUpdate=""
        if(back==="welcome"||back==="settings")openModal(back)
        else if(modal==="updates")closeModal()
    }
    function finishUpdate(){
        if(updater.state!=="ready")return
        let launch=function(){
            if(updater.install()){quit();return}
            if(updater.state!=="installing")openModal("updates")
        }
        if(sim.safeToLeave()){launch();return}
        action=launch
        openModal("confirm")
    }
    // Wait until the activity that hid the offer has actually finished. A change
    // of focus, mouse grab, active tool or popup can happen without freeKeys changing.
    readonly property bool canOfferUpdate: !report.visible&&!knowledge.visible&&!finder.visible&&!contextActions.visible&&!fileOpen.visible&&!fileSave.visible&&
        !top.menuOpen&&!workPoint.active&&!moving&&!dragKind&&
        (modal==="welcome"||(!modal&&!editing&&tool==="select"))
    function offerUpdate(){
        if(!updater.available||!updater.automatic||updater.version===updateShown)return
        if(modal==="updates"){updateShown=updater.version;return}
        if(canOfferUpdate&&updater.state==="available")showUpdates()
        else updateWaiting=true
    }
    Connections {
        target:updater
        function onOffered(){win.offerUpdate()}
        function onChanged(){
            if(!updater.automatic)win.updateWaiting=false
            else if(win.updateWaiting&&win.canOfferUpdate&&updater.state==="available")Qt.callLater(win.offerUpdate)
        }
        function onDownloaded(){if(win.modal==="updates")Qt.callLater(win.finishUpdate)}
    }
    onCanOfferUpdateChanged:if(canOfferUpdate&&updateWaiting)Qt.callLater(offerUpdate)

    property var action: null
    property string fileAction: ""
    property bool allowClose: false
    property string dragKind: ""
    property bool moving: false
    property point dragPoint
    property int dragModifiers:0
    property int packet: 0
    property int filterWire: 0
    property string protocol: ""
    onFilterWireChanged:sim.captureFilter(protocol,filterWire)
    onProtocolChanged:sim.captureFilter(protocol,filterWire)
    property string toast: ""
    property bool isError: false
    property var pendingCable: ({})
    property var pendingNote: ({})
    property string leftTab: "devices"
    property bool editing: activeFocusItem && (activeFocusItem instanceof TextInput || activeFocusItem instanceof TextEdit)
    property bool freeKeys:!report.visible&&!knowledge.visible&&!finder.visible&&!contextActions.visible&&!modal&&!fileOpen.visible&&!fileSave.visible&&!top.menuOpen&&!timeline.optionsOpen
    property bool canEdit: !editing && freeKeys && !stage.relief
    property var info: {let rev=revision; return sim.info(selected)}
    property alias board: stage
    property alias journal: timeline
    Settings {id: settings;category: "Interface";property bool dark: false;property bool motion: true;property bool grid: true;property bool snap: true;property bool leftPan:true;property string resultsData:"{}";property bool welcome:true;property bool showCat:true;property bool dictionary:true;property bool advanced:false;property int uiPercent:100;property bool startFullscreen:false;property bool soundOn:true;property int soundLevel:32;property int traceCapacity:2000}
    TermBubble {id:termHelp}
    TipBubble {id:shortHelp;graph:stage}
    onModalChanged:termHelp.leave(null)
    property bool showWelcome:true
    readonly property var continueLesson:{
        let pending=track.filter(d=>d.id&&!progress[d.id]?.complete)
        let drafts=pending.filter(d=>progress[d.id]?.draft).sort((a,b)=>progress[b.id].updated-progress[a.id].updated)
        return drafts[0]||pending[0]||null
    }
    property bool sounds:true
    property int volume:32
    property bool showCat:true
    property bool classicCat:false
    readonly property var catPreferences:persistentSettings?settings:null
    function setCat(enabled){
        showCat=enabled
        if(catPreferences)catPreferences.showCat=enabled
    }
    function setClassicCat(useClassic){
        classicCat=useClassic
        if(catPreferences)catPreferences.setValue("catStyle",useClassic?"classic":"neon")
    }
    function setSound(on,level) {
        sounds=on
        volume=Math.max(0,Math.min(100,Math.round(level)))
        uiAudio.adjust(sounds,volume)
        if(persistentSettings){settings.soundOn=sounds;settings.soundLevel=volume}
    }
    function allowWelcome(value){
        showWelcome=value
        if(persistentSettings)settings.welcome=value
    }
    function ready() {
        syncLayer()
        if(persistentSettings)sim.upgradeScores(settings.resultsData)
        if(persistentSettings){showWelcome=settings.welcome;requestedPercent=Math.max(80,Math.min(160,settings.uiPercent))}
        fullPanel=!persistentSettings?false:settings.advanced
        if(persistentSettings)sim.setTraceLimit(settings.traceCapacity)
        Theme.definitions=!persistentSettings?true:settings.dictionary
        Theme.dark=!persistentSettings?false:settings.dark
        Theme.motion=!persistentSettings?true:settings.motion
        setSound(!persistentSettings?true:settings.soundOn,!persistentSettings?32:settings.soundLevel)
        stage.grid=!persistentSettings?true:settings.grid
        stage.snap=!persistentSettings?true:settings.snap
        stage.leftPan=!persistentSettings||settings.leftPan
        showCat=!catPreferences||catPreferences.showCat
        classicCat=!!catPreferences&&catPreferences.value("catStyle","neon")==="classic"
        collapsed=optionalGuide
        stage.fit()
        if(startupError) message(startupError,true)
        else if(sim.recovery&&!sim.path) openModal("recovery")
        else if(!sim.path&&persistentSettings){startDemo();if(showWelcome)openModal("welcome")}
    }
    function message(msg,error=false){toast=msg;isError=error;toastTimer.interval=error?8500:3600;toastTimer.restart()}
    function openModal(kind){
        if(exam&&["help","teacher"].includes(kind)){examNotice();return}
        if(!isError&&toast){toastTimer.stop();toast=""}
        if(kind==="help"){knowledge.present();knowledge.manual=true;return}
        if(kind==="library"){sim.checkpointLesson();sim.readProgress()}
        modal=kind;dialog.open()
    }
    function closeModal(){dialog.close();modal=""}
    function ask(fn){if(sim.safeToLeave()){fn();return}action=fn;openModal("confirm")}
    function proceed(){let fn=action;action=null;closeModal();if(fn)fn()}
    function writeProject(thenContinue){
        let kind=thenContinue?"before":"project"
        if(!sim.path){saveAs(kind);return}
        if(sim.save("")){top.saved();if(thenContinue)proceed();return}
        if(sim.fileConflict()){fileAction=kind;openModal("conflict");return}
        if(thenContinue)action=null
    }
    function saveFirst(){closeModal();writeProject(true)}
    readonly property string captureHelp:(sim.overwritten?"Запись частичная. Начало обмена могло выйти за пределы журнала. ":"")+(filterWire>0?
        "Записать в PCAP все протоколы на кабеле "+filterWire+". Чтобы сохранить всю сеть, снимите фильтр кабеля.":
        "Записать все протоколы на всех линиях. Один пакет может встретиться на нескольких кабелях. Для записи с одной линии выберите кабель и нажмите «Показать трафик».")
    function saveAs(kind,copy=false){
        fileAction=kind
        const capture=kind==="pcap"||kind==="shown"
        fileSave.nameFilters=capture?["Захват Wireshark (*.pcap)"]:(kind==="txt"||kind==="console")?["Текст (*.txt)"]:["Схема NetRunner (*.ntt)"]
        fileSave.defaultSuffix=capture?"pcap":(kind==="txt"||kind==="console")?"txt":"ntt"
        fileSave.currentFile=fileSave.currentFolder+"/"+(kind==="console"?(info.name+" - консоль"):kind==="txt"?info.name:kind==="task"?sim.title+" (задание)":sim.title).replace(/[\\/:*?"<>|]/g,"_")+(copy?" — копия":"")+(kind==="shown"?" — выборка":"")+(capture&&filterWire>0?" — кабель "+filterWire:"")+"."+fileSave.defaultSuffix
        fileSave.open()
    }
    function save(){writeProject(false)}
    function openFile(){ask(()=>fileOpen.open())}
    function loadExample(i){closeModal();ask(()=>{if(sim.example(i)){sim.discardRecovery();if(i===0)startDemo()}})}
    readonly property var sample:Samples.get(sim.presetKey)
    function loadPreset(key,step=0,topic=""){
        closeModal()
        ask(()=>{
            if(!sim.openPreset(key))return
            practiceStep=step;practiceTopic=topic
            sim.discardRecovery()
            collapsed=false
            stage.showCoverage=!!sample?.coverage
            stage.heatMap=false
            stage.fit()
            if(sample?.room&&!stage.planMode)stage.togglePlan()
        })
    }
    function toSample(){
        showingFlow=false;stream=false;cancelTool();clearPick()
    }
    // A user-triggered paired experiment. The offer follows the live
    // addresses. Wait for actual received media before starting iPerf3.
    property var waitingCall:null
    property var lastAudioTrial:null
    function phoneTrial(step){
        const id=step[3],other=step[4],client=step[5],server=step[6]
        const peer=sim.info(other),files=sim.info(server),call=sim.stationInfo(id).call||{}
        if(call.active){message("Разговор ещё идёт. Дождитесь его окончания или завершите вызов.");select(id,"equipment");return}
        if(!peer.power||!peer.ip||!files.power||!files.ip||!sim.info(client).power||!sim.speedInfo(server).enabled){
            message("Проверьте питание, IPv4 телефонов и компьютеров и службу iPerf3 на сервере.",true);return
        }
        if(sim.speedInfo(client).active||sim.speedInfo(server).active){
            message("Сейчас идёт передача. Дождитесь завершения замера.");return
        }
        if(!sim.configure(id,{op:"station",action:"call",target:peer.ip,seconds:6,buffer:60,adaptive:!!step[7]}))return
        if(simulation)beginSimulation(false)
        if(!sim.running)sim.play(true,1)
        const q=call.quality
        lastAudioTrial=call.received?{id:id,gaps:q.gaps,late:q.late,buffer:q.buffer,auto:q.adaptive}:null
        waitingCall={phone:id,peer:peer.ip,client:client,server:server,destination:files.ip}
        gotoIssue({id:id,section:"equipment",pointer:{id:id,section:"equipment",part:"phone",extra:peer.ip,trial:true,text:""}})
    }
    function runTransfer(){
        const job=waitingCall
        const phone=sim.stationInfo(job.phone).call
        if(!phone?.active||phone.target!==job.peer){waitingCall=null;return}
        if(!phone.talk||phone.received<30)return
        waitingCall=null
        const files=sim.info(job.server)
        if(!files.power||files.ip!==job.destination||!sim.speedInfo(job.server).enabled||
           sim.speedInfo(job.client).active||sim.speedInfo(job.server).active){
            message("Звонок идёт, но получатель загрузки изменился или занят. Проверьте сервер.",true);return
        }
        sim.configure(job.client,{op:"iperf",action:"start",target:files.ip,udp:true,seconds:3,rate:2000000,dscp:8})
    }
    function trySample(step){
        if(step.unavailable){message(step.unavailable);return}
        let kind=step[2],id=step[3],data=step[4]
        if(kind==="room"){
            toSample()
            stage.demonstrateRoom(id,data)
            return
        }
        if(stage.abortDeviceDrag())return
        if(stage.relief)stage.relief=false
        if(kind==="plan"){openPlanner();return}
        if(kind==="diagnose"){diagnose();return}
        if(kind==="traffic"){
            beginSimulation(true);filterWire=0;protocol=id
            if(!sim.events(id,0).length)message("В журнале пока нет "+id+". Выполните запрос из предыдущего пункта.")
            return
        }
        if(kind==="shadow"){stage.pinShadow(id,data);return}
        let d=sim.info(id)
        if(!d.id){message("Объект удалён из этой копии. Кнопка «Сначала» откроет исходную сеть.");return}
        // Keep the selected device visible on large editable examples.
        if(d.type&&kind!=="ping"&&kind!=="meter"&&stage.nodes[id]){
            let spot=Qt.point(stage.panX+d.x*stage.zoom,stage.panY+d.y*stage.zoom)
            if(stage.overview||!stage.contains(spot))stage.centerDevice(d)
        }
        if(kind==="cut"){
            const setup=Object.assign({from:data,to:step[5],seconds:45,family:0,interval:500},step[6]||{})
            select(id);startExperiment(setup)
            sim.experiment(id,setup.from,setup.to,setup.seconds,setup.family,setup.interval);return
        }
        if(kind==="ping"){sendProbe(id,data,false);return}
        if((kind==="services"||kind==="tools"||kind==="snmp")&&data){
            study.point({id:id,section:kind,part:data,extra:step[5]||""},"")
            return
        }
        if(kind==="ipv6"){
            gotoIssue({id:id,section:"ipv6",port:step[5]||"",pointer:{id:id,section:"ipv6",part:data||"address",text:""}})
            return
        }
        if(kind==="acl"&&data){
            gotoIssue({id:id,section:"protocols",protocol:"acl",port:step[5]||"",acl:step[6]||"",pointer:{id:id,section:"protocols",part:data,text:""}})
            return
        }
        if(kind==="acl6"){
            gotoIssue({id:id,section:"protocols",protocol:"acl6",port:step[5]||"",pointer:{id:id,section:"protocols",part:data||"rules",text:""}})
            return
        }
        if(kind==="ospf6"){
            gotoIssue({id:id,section:"protocols",protocol:"ospf6",port:step[5]||"",pointer:{id:id,section:"protocols",part:data||"neighbors",text:""}})
            return
        }
        if((kind==="ospf"||kind==="rip"||kind==="eigrp"||kind==="bgp"||kind==="tunnel")&&data){
            gotoIssue({id:id,section:"protocols",protocol:kind,pointer:{id:id,section:"protocols",part:data,text:"",extra:step[5]||""}})
            return
        }
        if(kind==="mpls"){
            gotoIssue({id:id,section:"protocols",protocol:"mpls",pointer:{id:id,section:"protocols",part:data||"vrf",text:""}})
            return
        }
        if(kind==="nat"&&data){
            gotoIssue({id:id,section:"protocols",protocol:"nat",pointer:{id:id,section:"protocols",part:data,text:""}})
            return
        }
        if(kind==="firewall"){
            gotoIssue({id:id,section:"protocols",protocol:"firewall",pointer:{id:id,section:"protocols",part:data||"zones",text:""}})
            return
        }
        if(kind==="callLoad"){phoneTrial(step);return}
        if(kind==="wire"&&(data==="qos"||data==="transit")){
            gotoIssue({id:id,section:"wire",pointer:{id:id,section:"wire",part:data,text:""}})
            return
        }
        if(kind==="equipment"){
            let destination=typeof data==="number"?sim.info(data):null
            gotoIssue({id:id,section:"equipment",pointer:{id:id,section:"equipment",part:destination?.type||"",extra:destination?.ip||"",text:""}})
            return
        }
        if(kind==="meter"){
            if(data==="air"&&!sim.info(step[5]).radio?.enabled){message("Точка недоступна. Включите её или откройте исходную сеть кнопкой «Сначала».");return}
            stage.startMeter()
            stage.pinReceiver(id)
            if(data==="air"){
                stage.meterId=step[5];stage.readSignal();stage.openAir();stage.controller=step[6]||step[5]
            }else stage.page(data==="paths"?1:0)
            return
        }
        let isProtocol=protocolNames.includes(kind)
        if(isProtocol)protocolPage=kind
        select(id,isProtocol?"protocols":kind,kind==="config"&&data?data:"")
        if(kind==="web"){
            if(simulation)beginSimulation(false)
            if(!sim.running)sim.play(true,1)
            sim.browse(id,data)
        }
        if(kind==="cli"&&data){
            let ios=d.type==="switch"||Theme.routing(d.type)
            sim.execute(id,(ios&&sim.prompt(id).trim().endsWith(">")?"enable\n":"")+data)
        }
        if(kind==="radio")stage.showCoverage=true
    }
    function showPeripherals(){showPalette(true);leftTab="devices";Qt.callLater(palettePanel.showMore)}
    function findDevice(){if(tool==="cable")cancelTool();palettePanel.searchDevice()}
    function clearPick(){study.pointer={};desiredAcl="";protocolPage="";widePanel=false;selection=[];selected=0;desiredPort="";pane=sim.lesson.goal?"lab":"guide"}
    function cancelTool(){if(pane==="meter")clearPick();tool="select";sourceId=0;dragKind="";moving=false}
    function changeTool(k){cancelTool();tool=k;stage.forceActiveFocus();if(k!=="select"&&k!=="hand")clearPick()}
    signal terminalRequested()
    function select(id,tab="config",port=""){
        if(!id){clearPick();return}
        if(tab!=="protocols")protocolPage=""
        selected=id;selection=[id];desiredPort=port;section=sim.info(id).type==="ap"&&(tab==="config"||tab==="cli")?"radio":tab
        pane=sim.info(id).type?"device":sim.info(id).pa?"wire":sim.info(id).material?"wall":"note"
        collapsed=false;revision++
        if(section==="cli")terminalRequested()
    }
    function selectMany(ids){
        if(ids.length===1){select(ids[0]);return}
        if(!ids.length){clearPick();return}
        selection=ids;selected=0;pane="many";collapsed=false
    }
    function clickNode(id,modifiers,anchorPort=""){
        if(tool==="probe"){
            let d=stage.nodes[id]
            if(!d)return
            if(!Theme.hosts.includes(d.type)){message("Для ping выберите конечное устройство с адресом.",true);return}
            if(!d.ip&&!d.ip6||(!sourceId&&!d.power)){
                if(d.ipv6&&d.power){cancelTool();select(id,"ipv6");message("Проверьте готовность адреса IPv6 на вкладке «Сводка».");return}
                cancelTool();select(id);message(!d.power?"Включите питание отправителя.":"Укажите IPv4 или выберите DHCP. Затем нажмите «Ping».",true)
                return
            }
            if(!sourceId){sourceId=id;sourcePort=anchorPort;return}
            if(sourceId===id){sourceId=0;return}
            const origin=stage.nodes[sourceId]
            if(!origin||(!(d.ip&&origin.ip)&&!(d.ip6&&origin.ip6))){
                message("На обоих устройствах должна быть включена одна версия IP.",true);return
            }
            sendProbe(sourceId,id,simulation,anchorPort,0,sourcePort);return
        }
        if(tool==="cable"){
            if(!sourceId){sourceId=id;sourcePort=anchorPort;return}
            if(sourceId===id){sourceId=0;return}
            if(cableType==="auto"){
                let wire=sim.connectPorts(sourceId,sourcePort,id,anchorPort,"auto")
                if(wire>0){uiAudio.play("plug");cancelTool();select(wire);stage.latch(wire);message("Кабель подключён")}
            } else {pendingCable={a:sourceId,b:id,pa:sourcePort,pb:anchorPort};openModal("connect")}
            return
        }
        if(modifiers&(Qt.ControlModifier|Qt.ShiftModifier))selectMany(selection.includes(id)?selection.filter(x=>x!==id):selection.concat(id))
        else select(id,"config",anchorPort)
    }
    function put(type,x,y,modifiers=0){
        let guiding=study.starting&&study.open&&study.step.action==="place"&&tool===type&&study.step.extra===type
        const spot=stage.placement(x,y,modifiers)
        let id=sim.add(type,spot.x,spot.y)
        if(id<=0)return
        uiAudio.play("place");cancelTool()
        if(guiding)clearPick()
        else select(id)
        stage.welcomeDevice(id,type)
    }
    function remove(){
        if(!selection.length)return
        if(info.kind==="wifi"){
            let id=info.b,config=sim.info(id).radio
            if(sim.configure(id,Object.assign({},config,{op:"radio",enabled:false})))uiAudio.play("select")
            clearPick();return
        }
        let ids=selection.slice();clearPick();sim.removeItems(ids);uiAudio.play("remove");cancelTool()
    }
    function copy(){if(selection.length){let ids=sim.duplicate(selection);if(ids.length)selectMany(ids)}}
    function paste(){
        let ids=sim.pasteSelection()
        if(ids.length){
            cancelTool();selectMany(ids)
            let first=stage.pos(ids[0])
            if(!stage.contains(Qt.point(stage.panX+first.x*stage.zoom,stage.panY+first.y*stage.zoom)))stage.fit()
        }
    }
    function adjustGroup(horizontal,spread){
        let members=selection.map(id=>stage.nodes[id]).filter(n=>!!n)
        if(members.length<2)return
        let key=horizontal?"x":"y"
        members.sort((a,b)=>a[key]-b[key])
        let first=members[0][key],last=members[members.length-1][key]
        let changes=members.map((n,i)=>{
            let v=spread?first+(last-first)*i/(members.length-1):(first+last)/2
            return {id:n.id,x:horizontal?v:n.x,y:horizontal?n.y:v}
        })
        sim.moveItems(changes)
    }
    function nudge(x,y){
        if(!selection.length)return
        let s=stage.snapUnits
        sim.moveItems(selection.map(id=>{
            let p=stage.nodes[id]||sim.notes.find(n=>n.id===id)||sim.walls.find(n=>n.id===id)
            return p?{id:id,x:p.x+s*x,y:p.y+s*y}:null
        }).filter(p=>p))
    }
    function beginSimulation(on){
        if(on)stream=false
        sim.setTraceMask({})
        simulation=on;sim.paced=on;sim.play(!on,1)
        pinned=0;stage.clearPackets()
        if(!on){packet=0;filterWire=0;protocol=""}
    }
    function singleStep(){
        if(!simulation)beginSimulation(true)
        pinned=0;sim.step()
    }
    function testPing(){
        beginSimulation(true);newTrace();packet=0;protocol="";filterWire=0
        sim.clearEvents();sendProbe(1,6,true)
        showingFlow=true
    }
    function showPacket(id){
        if(!sim.hop(id).serial){message("Кадр уже вышел из журнала. Выберите более новый.",true);return}
        if(!simulation)beginSimulation(true)
        focusPacket(id);sim.inspectPacket(id);packet=id;openModal("packet")
    }
    function followPacket(id,wire){timeline.follow(id,wire)}
    function switchPacket(id){if(id&&sim.hop(id).serial){focusPacket(id);sim.inspectPacket(id);packet=id}}
    function diagnose(){
        if(exam){examNotice();return}
        incident.eventCode("diagnose","network",0);study.pointer={};problems=sim.diagnose();pane="issues";collapsed=false;cancelTool()
    }
    function advanceLab(){
        if(nextLesson){resume(nextLesson);return}
        openModal("library")
        if(sim.practiceId&&dialog.practice)dialog.practice.archive=true
    }
    function checkLab(celebrate=true){
        incident.eventCode("assess","lesson",sim.practiceId)
        const already=!!award.complete||journey.reviewed
        results=sim.assess()
        pane="lab";collapsed=false
        journey.assessed()
        if(!already&&award.complete&&celebrate){
            uiAudio.play("solved")
            openModal("success")
        }else uiAudio.play("tap")
    }
    function gotoIssue(issue){
        if(issue.section==="cable"){changeTool("cable");sourceId=issue.id;return}
        if(issue.section==="library"){openModal("library");return}
        cancelTool()
        study.pointer=issue.pointer||(issue.fix?{id:issue.id,section:issue.section,port:issue.port||"",part:issue.part||"",extra:issue.extra||"",text:issue.fix,diagnosis:true}:{})
        desiredAcl=issue.acl||"";protocolPage=issue.protocol||"";select(issue.id,issue.section,issue.port||"")
        let d=stage.nodes[issue.id]
        if(d && (stage.sparse||!stage.contains(Qt.point(stage.panX+d.x*stage.zoom,stage.panY+d.y*stage.zoom))))stage.centerDevice(d)
    }
    function toggleTheme(){Theme.dark=!Theme.dark;if(persistentSettings)settings.dark=Theme.dark}
    function rememberTrace(){if(persistentSettings)settings.traceCapacity=sim.traceLimit}
    function remember(){if(persistentSettings){settings.advanced=fullPanel;settings.grid=stage.grid;settings.snap=stage.snap;settings.leftPan=stage.leftPan;settings.dictionary=Theme.definitions;settings.motion=Theme.motion}}
    function quit(){allowClose=true;sim.discardRecovery();win.close()}
    onClosing: function(event){if(!allowClose&&report.visible){event.accepted=false;report.requestClose();return}if(!allowClose&&persistentSettings&&!sim.safeToLeave()){event.accepted=false;action=()=>quit();openModal("confirm")}else if(persistentSettings)sim.discardRecovery()}
    Connections {
        id:networkEvents
        target: sim
        function onChanged(){
            win.revision++
            if(sim.dirty&&win.demo){win.stream=false;win.demo=false;win.showingFlow=false;win.hasProbe=false}
            if(win.hasProbe&&(!sim.info(win.sourceProbe).type||!sim.info(win.targetProbe).type)){win.stream=false;win.hasProbe=false;win.showingFlow=false}
        }
        function onExperimentReady(data){
            if(win.pane!=="reserve")return
            win.reserve=data;win.returnRoute=false
            let i=(data.readings||[]).findIndex(r=>r.phase===1&&r.ok)
            const before=data.stats?.[0]?.sent||0,setup=win.reserveSettings
            const focus=before+Math.round((setup.focusMs||0)/(data.sampleMs||500))
            if(setup.focusMs&&setup.from===data.from&&setup.to===data.to&&data.readings?.[focus]?.phase===1)i=focus
            win.probeIndex=i<0?before:i
        }
        function onEdited(){if(win.pane==="reserve")win.reserve=({});win.results=[];if(win.pane==="issues")win.problems=sim.diagnose()}
        function onTick(){win.heartbeat++;if(win.waitingCall)win.runTransfer()}
        function onFrame(wire,dir,proto,serial){stage.fly(wire,dir,proto,serial)}
        function onPlayback(){if(sim.running&&win.pinned){win.pinned=0;stage.clearPackets()}}
        function onTraffic(){if(!sim.count)win.newTrace()}
        function onReset(){
            toastTimer.stop();win.toast=""
            win.probeInlet="";win.probeOutlet="";win.probeFamily=0
            win.waitingCall=null;win.lastAudioTrial=null
            if(win.modal==="success")win.closeModal()
            win.practiceStep=0;win.practiceTopic=""
            tutor.reset();win.cancelTool();win.clearPick();win.results=[];win.problems=[];win.packet=0;win.filterWire=0;win.protocol=""
            win.stream=false;win.hasProbe=false;win.demo=false;win.showingFlow=false;win.simulation=!sim.running;sim.paced=win.simulation;win.newTrace();journey.reset();Qt.callLater(stage.fit)
            win.collapsed=win.optionalGuide
        }
        function onProblem(s){win.message(s,true)}
        function onNotice(s){win.message(s)}
    }
    FileDialog {
        id: fileOpen;title:"Открыть схему";nameFilters:["Схема NetRunner (*.ntt)"]
        options: FileDialog.DontUseNativeDialog
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        onAccepted: if(sim.open(selectedFile))sim.discardRecovery()
    }
    FileDialog {
        id: fileSave;fileMode: FileDialog.SaveFile;title:"Сохранить файл";options:FileDialog.DontUseNativeDialog
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        onRejected:win.action=null
        onAccepted: {
            if(win.fileAction==="console")sim.exportOutput(selectedFile,win.selected)
            else if(win.fileAction==="task")sim.exportTask(selectedFile)
            else if(win.fileAction==="shown")sim.exportShown(selectedFile)
            else if(win.fileAction==="pcap"||win.fileAction==="txt")sim.exportFile(selectedFile,win.fileAction==="txt"?win.selected:0,win.filterWire)
            else if(sim.save(selectedFile)){
                top.saved()
                if(win.fileAction==="before")win.proceed()
            }else if(sim.fileConflict())win.openModal("conflict")
            else if(win.fileAction==="before")win.action=null
        }
    }
    Shortcut {sequence:StandardKey.Save;enabled:win.freeKeys;onActivated:win.save()}
    Shortcut {sequence:StandardKey.Open;enabled:win.freeKeys;onActivated:win.openFile()}
    Shortcut {sequence:"Ctrl+Shift+A";enabled:win.canEdit;onActivated:win.openPlanner()}
    Shortcut {sequence:StandardKey.New;enabled:win.freeKeys;onActivated:win.loadExample(-1)}
    Shortcut {sequence:"Ctrl+Shift+S";enabled:win.freeKeys;onActivated:win.saveAs("project")}
    Shortcut {sequence:"Ctrl+Z";enabled:win.canEdit;onActivated:sim.undo(false)}
    Shortcut {sequence:"Ctrl+Y";enabled:win.canEdit;onActivated:sim.undo(true)}
    Shortcut {sequence:"Ctrl+C";enabled:win.canEdit&&win.selection.length>0;onActivated:sim.copySelection(win.selection)}
    Shortcut {sequence:"Ctrl+V";enabled:win.canEdit;onActivated:win.paste()}
    Shortcut {sequence:"Ctrl+X";enabled:win.canEdit&&win.selection.length>0;onActivated:if(sim.copySelection(win.selection))win.remove()}
    Shortcut {sequence:"Left";enabled:win.canEdit&&win.selection.length>0;onActivated:win.nudge(-1,0)}
    Shortcut {sequence:"Right";enabled:win.canEdit&&win.selection.length>0;onActivated:win.nudge(1,0)}
    Shortcut {sequence:"Up";enabled:win.canEdit&&win.selection.length>0;onActivated:win.nudge(0,-1)}
    Shortcut {sequence:"Down";enabled:win.canEdit&&win.selection.length>0;onActivated:win.nudge(0,1)}
    Shortcut {sequence:"Ctrl+D";enabled:win.canEdit;onActivated:win.copy()}
    Shortcut {sequence:"Delete";enabled:win.canEdit;onActivated:win.remove()}
    Shortcut {sequence:"Ctrl+A";enabled:win.canEdit;onActivated:win.selectMany(sim.devices.concat(sim.notes,sim.walls).map(x=>x.id))}
    Shortcut {sequence:"Ctrl+K";enabled:win.freeKeys;onActivated:win.tools()}
    Shortcut {sequence:"Ctrl+0";enabled:win.canEdit;onActivated:stage.fit()}
    Shortcut {sequence:"F11";enabled:!report.visible&&!fileOpen.visible&&!fileSave.visible&&!contextActions.visible;onActivated:win.toggleFullscreen()}
    Shortcut {sequence:"F8";enabled:win.freeKeys;onActivated:win.singleStep()}
    Shortcut {sequence:"Escape";enabled:win.freeKeys&&!(win.section==="cli"&&win.pane==="device");onActivated:{
        if(stage.relief)stage.relief=false
        else if(win.fullscreen&&win.tool==="select"&&!win.selected&&!win.selection.length&&(win.pane==="guide"||win.pane==="lab"))win.toggleFullscreen()
        else if(win.pane==="guide"&&win.sample&&win.showingFlow)win.toSample()
        else {win.cancelTool();win.clearPick()}
        stage.forceActiveFocus()
    }}
    Shortcut {sequence:"Ctrl+F";enabled:win.canEdit&&!(win.section==="cli"&&win.pane==="device");onActivated:win.findDevice()}
    Shortcut {sequence:"P";enabled:win.canEdit;onActivated:win.startProbeTool()}
    Shortcut {sequence:"C";enabled:win.canEdit;onActivated:win.changeTool("cable")}
    Shortcut {
        sequences:["Shift+F10","Menu"]
        enabled:win.canEdit&&stage.canInspect&&!stage.activeFocus;autoRepeat:false
        onActivated:stage.inspect(false)
    }
    Shortcut {
        sequence:"Space";autoRepeat:false
        enabled:win.canEdit&&stage.canInspect&&!stage.activeFocus&&!(win.activeFocusItem instanceof Control)
        onActivated:stage.inspect(true)
    }
    Item {
        id:workspace;objectName:"workspace"
        Item {
            anchors.fill:parent;z:2000
            // A passive grab above the mouse areas sees the entire gesture without
            // handling the press itself. A dialog must never split a drag in two.
            PointHandler {id:workPoint;acceptedButtons:Qt.AllButtons}
        }
        width:win.viewWidth;height:win.viewHeight
        transformOrigin:Item.TopLeft;scale:win.uiScale
        TopBar {id:top;app:win;width: parent.width}
        DevicePalette {id:palettePanel;visible:!win.rail;app:win;width:win.leftSize;anchors.top:top.bottom;anchors.left:parent.left;anchors.bottom:status.top}
        Rail {width:win.leftSize;app:win;visible:win.rail;anchors.top:top.bottom;anchors.bottom:status.top}
        Inspector {
            id:inspector;app:win;width:win.collapsed?0:win.rightSize;visible: !win.collapsed
            anchors.top:top.bottom;anchors.right:parent.right;anchors.bottom:status.top
        }
        Board {
            id:stage;app:win
            anchors {top:top.bottom;bottom:timeline.top;left:palettePanel.right;right:inspector.left}
        }
        Timeline {
            id:timeline;app:win;height:win.simulation ? Math.min(256,Math.round(win.viewHeight*.279)):0;visible:height>0
            anchors {bottom:status.top;left:palettePanel.right;right:inspector.left}
        }
        Rectangle {
            id:status;width:parent.width;height:34;anchors.bottom:parent.bottom;color:Theme.paper
            Rule {}
            RowLayout {
                anchors.fill:parent;anchors.leftMargin:16;anchors.rightMargin:12;spacing:16
                Txt {text:"Устройств: "+sim.devices.length;small:true;muted:true}
                Txt {text:"Линий: "+sim.links.length;small:true;muted:true}
                Rectangle {implicitWidth:1;implicitHeight:15;color:Theme.edge}
                Txt {
                    objectName:"documentState";small:true;muted:true
                    text:sim.dirty?"Есть изменения":sim.path||(win.freeCanvas?"Свободный режим":"Учебный проект")
                    elide:Text.ElideMiddle;Layout.fillWidth:true
                }
                RowLayout {
                    spacing:6
                    Glyph {symbol:"hand-palm";size:16;ink:Theme.sub}
                    Txt {text:"Сдвиг схемы";small:true;muted:true}
                    TabStrip {
                        objectName:"panButtons";spacing:1
                        Btn {
                            objectName:"panWheel";text:"Колёсико";compact:true;Layout.preferredWidth:81;Layout.preferredHeight:26
                            active:!stage.leftPan;sound:"select"
                            Accessible.name:"Сдвиг схемы зажатым колёсиком";Accessible.checked:active;Accessible.checkable:true
                            help:"В режиме «Выбор» зажмите колёсико и потяните за пустое место. Левой кнопкой можно выделить устройства рамкой."
                            onClicked:{stage.leftPan=false;win.remember()}
                        }
                        Btn {
                            objectName:"panLeft";text:"ЛКМ";compact:true;Layout.preferredWidth:46;Layout.preferredHeight:26
                            active:stage.leftPan;sound:"select"
                            Accessible.name:"Сдвиг схемы левой кнопкой мыши";Accessible.checked:active;Accessible.checkable:true
                            help:"В режиме «Выбор» потяните за пустое место левой кнопкой мыши. Для рамки зажмите колёсико или удерживайте Shift с левой кнопкой."
                            onClicked:{stage.leftPan=true;win.remember()}
                        }
                    }
                }
                Rectangle {implicitWidth:1;implicitHeight:15;color:Theme.edge}
                Txt {small:true;muted:true;text:"Кадров: "+sim.count}
                Glyph {symbol:"clock";size:16;ink:Theme.sub}
                Txt {Layout.leftMargin:-10;text:sim.seconds.toFixed(2)+" с";small:true;mono:true;Layout.minimumWidth:76}
                Rectangle {implicitWidth:8;implicitHeight:8;radius:4;color:clockState.color}
                Txt {
                    id:clockState
                    Layout.leftMargin:-10;small:true;strong:true
                    color:sim.running&&!sim.catchingUp?Theme.green:Theme.amber
                    text:!sim.running?"На паузе":win.simulation?"Воспроизведение":sim.catchingUp?"Пик нагрузки":"Реальное время"
                    readonly property bool hovered:clockHover.hovered
                    readonly property string help:sim.catchingUp
                        ?"Много пакетов одновременно. Время на схеме идёт медленнее. Порядок событий и задержки в сети сохраняются."
                        :"Часы показывают время на схеме. Можно изменить скорость, поставить на паузу или разобрать передачу по шагам."
                    onHoveredChanged:Theme.explainHover(clockState,help)
                    onHelpChanged:if(hovered)Theme.explainHover(clockState,help)
                    HoverHandler {id:clockHover;blocking:false}
                }
            }
        }
        Item {
            visible:win.moving&&!stage.previewing;z:11;x:win.dragPoint.x-32;y:win.dragPoint.y-30;width:64;height:60
            Rectangle {anchors.fill:parent;radius:7;color:Theme.paper;border.width:2;border.color:Theme.accent}
            DeviceMark {anchors.centerIn:parent;kind:win.dragKind;size:51}
        }
    }
    property alias surface:workspace
    Dialogs {id:dialog;app:win}
    Timer {id:toastTimer;onTriggered:win.toast=""}
    Rectangle {
        parent:Overlay.overlay;z:10001;objectName:"workspaceNotice"
        readonly property bool onBoard:!win.modal&&!knowledge.visible&&!report.visible&&stage.width>340&&stage.height>200
        // The overlay and the workspace already share the same logical coordinates.
        readonly property real room:onBoard?stage.width:parent.width
        visible:win.toast!==""&&!contextActions.visible;color:win.isError?"#902c22":Theme.navy;radius:6
        x:Math.round((onBoard?stage.x:0)+(room-width)/2)
        y:Math.round(Math.max(onBoard?stage.y+8:8,(onBoard?stage.y+stage.height-64:parent.height-44)-height))
        width:Math.max(90,Math.min(620,room-24,toastLabel.implicitWidth+78));height:Math.max(46,toastLabel.height+24)
        Glyph {symbol:win.isError?"warning":"info";ink:"white";anchors.left:parent.left;anchors.leftMargin:12;anchors.verticalCenter:parent.verticalCenter}
        Txt {id:toastLabel;color:"white";font.pixelSize:13;text:win.toast;wrapMode:Text.Wrap;anchors.left:parent.left;anchors.leftMargin:40;anchors.right:parent.right;anchors.rightMargin:36;anchors.verticalCenter:parent.verticalCenter}
        Btn {compact:true;inverse:true;symbol:"x";help:"Закрыть";anchors.right:parent.right;anchors.verticalCenter:parent.verticalCenter;onClicked:win.toast=""}
    }
}
