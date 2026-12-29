import QtQuick
import "Academy.js" as Academy
import "Guidance.js" as Guidance
import "StudySteps.js" as Steps

QtObject {
    id:tutor
    required property var app
    readonly property var guide:Academy.guide(sim.practiceId)
    readonly property int count:guide?.steps.length||0
    readonly property bool active:!!guide
    readonly property bool starting:active&&sim.lesson.level===1
    readonly property var step:resolveStep(guide?.steps[index]||({}))
    function resolveStep(raw){return Steps.resolve(raw,sim.devices,sim.links,sim,sim.practiceId)}
    function criterion(raw,i){return Steps.ruleFor(raw,i,sim.practiceId,sim)}
    property bool saved:false
    property bool expanded:false
    readonly property bool guidedForm:starting&&pointer.guided===true&&pointer.id===app.selected
                                      &&app.pane==="device"&&pointer.section===app.section
                                      &&["config","radio","services","cli","web","physical","table"].includes(app.section)
    readonly property bool focusForm:guidedForm&&!expanded
    property bool reason:false
    property int tried:-1
    property int pingId:-1
    property string conversation:""
    property bool echoOpen:false
    readonly property var survey:{
        const tick=app.revision
        return app.pane==="lab"&&sim.lesson.wavePractice===true?sim.waveSurvey(1.5,false):null
    }
    readonly property var feedback:{
        if(!active||!open||app.award.complete||!step.options||(!starting&&!["ping","web"].includes(step.action)&&!["reserve","wave"].includes(step.options.check))||app.pane!=="lab"&&app.pane!=="device"&&app.pane!=="wire")return null
        let tick=app.revision
        if(step.action==="ping"||step.options.check==="web"||step.options.check==="badDns"||step.options.check==="lease"||step.options.check==="wifi"||step.options.check==="reserve")tick+=app.heartbeat
        return Steps.status(step,sim.practiceId,sim,tried===index,pingId,survey)
    }
    function probe(from,to){
        back()
        app.beginSimulation(false)
        app.stream=false;pingId=-1
        if(sim.probe(from,to)){
            pingId=sim.probeStatus().ident;app.learning.probe(pingId)
            app.message("Запрос отправлен. Следите за путём на схеме.")
        }
    }
    function showStory(kind){
        // Previous form notices can cover the packet viewer controls at minimum size.
        app.toast=""
        conversation=kind
        app.openModal("exchange")
    }
    property bool open:true
    property int index:0
    property bool arpManual:false
    property int answer:-1
    property bool quiz:false
    property string calculator:""
    readonly property int focusId:{
        if(!active||!open||app.pane!=="lab"||app.award.complete)return 0
        if(step.action==="cable"&&app.sourceId===step.id)return Number(step.extra)
        if(app.tool!=="select"&&app.tool!=="cable")return 0
        return step.id||0
    }
    property int tip:-1
    property int rememberGoal:-1
    property var pointer:({})
    readonly property string part:pointer.id===app.selected&&pointer.section===app.section?pointer.part||"":""
    function point(route,ins){
        if(!route)return
        saved=false;expanded=false
        let text=route.note||ins||""
        app.gotoIssue({id:route.id,section:route.section,protocol:route.protocol||"",port:route.port||"",
            pointer:{id:route.id,section:route.section,part:route.part||"",extra:route.extra||"",command:route.command||"",text:text,
                port:route.port||"",form:route.form||null,url:route.url||"",guided:!!route.guided,
                example:route.example||"",detail:route.detail||""}})
    }
    function recovery(rule){
        if(!rule||!active||(!starting&&rule.type!=="wave"))return null
        return Steps.recovery(sim.practiceId,guide.steps,sim,rule)
    }
    function fixDhcp(){
        if(sim.practiceId!==29)return
        let issue=Steps.lessonServer(sim.info(3))
        if(!issue)return
        if(!issue.serverPort){visit(0);act();return}
        let form=Steps.serverExample(sim.info(3))
        point({id:3,section:"config",port:issue.serverPort,part:"serverIp",form:form,
               example:"Попробуйте указать адрес "+form.ip+" и префикс "+form.prefix+". Примените изменения и вернитесь к заданию."},
              "Выберите «Вручную» и задайте серверу свободный адрес в сети пула.")
    }
    function repair(plan){
        if(!plan)return
        visit(plan.index)
        if(plan.action==="serverIp"){fixDhcp();return}
        if(plan.action==="letter"){app.openModal("letter");return}
        if(plan.action==="reflections"){point({section:"radio",id:3},plan.text);return}
        if(plan.preview){reason=true;return}
        act()
    }
    function follow(route,rule,i,paid){
        if(!route)return
        rememberGoal=i
        let kind=route.action, src=route.id
        if(kind==="serverIp"){fixDhcp();return}
        if(kind==="begin"){visit(0);return}
        if(kind==="missing"||src&&!sim.info(src).type){
            app.message("Устройство удалено. Верните его с помощью Ctrl+Z или начните работу заново.",true);return
        }
        if(kind==="letter"){app.openModal("letter");return}
        if(kind==="walk"){app.openModal("arp");return}
        if(kind==="subnet"){visit(0);app.openModal("subnet");return}
        if(kind==="calc"){calculator=route.extra;app.openModal("calc");return}
        if(kind==="diagnose"){app.diagnose();return}
        if(kind==="assess"){back();app.checkLab();return}
        if(kind==="inspect"){
            if(sim.practiceId===28){showStory("page");return}
            inspect(src,route.extra);return
        }
        if(kind==="wall"){
            let wall=sim.walls.find(w=>w.material===route.extra)
            if(wall)app.select(wall.id)
            else app.message("Нужная преграда удалена. Верните её с помощью Ctrl+Z.",true)
            return
        }
        if(kind==="cable"){
            if(!sim.info(Number(route.extra)).type){app.message("Второе устройство удалено.",true);return}
            app.cableType="auto";app.changeTool("cable");app.sourceId=src;app.sourcePort=route.port||""
            app.message(route.note);return
        }
        if(kind==="probe"){
            let target=sim.info(Number(route.extra))
            if(!target.type){app.message("Выберите получателя на схеме.",true);return}
            back();app.beginSimulation(false);app.stream=false
            if(sim.probe(src,Number(route.extra)))app.message("Отправлен ping. Посмотрите журнал или проверьте решение.")
            return
        }
        if(kind==="waveMove"||kind==="waveRoom"||kind==="waveEcho"){
            back()
            const board=app.board
            board.showCoverage=true
            board.suppressCoverage=false
            board.heatMap=false
            if(kind==="waveMove"){
                app.changeTool("select")
                board.relief=false
                board.fit()
                app.message(sim.practiceId===45?"Перетащите AP3 к проёму. Цель в строке «Потери» — 0 дБ.":"Перемещайте AP3 вдоль экрана. Сравните показания эха.")
                return
            }
            if(sim.practiceId===46&&(kind==="waveEcho"||!board.canProject)){
                board.relief=false
                echoOpen=true
            }else if(!board.relief)board.demonstrateRoom(src,"")
            return
        }
        if(kind==="measure"){
            const board=app.board,d=sim.info(src)
            board.startMeter()
            const tx=Number(route.extra)||(sim.lesson.wavePractice?(src===5?4:3):d.radio?.ap||0)
            if(tx)board.meterId=tx
            board.pinReceiver(src)
            return
        }
        if((route.section==="cli"||route.section==="web")&&!sim.running)app.beginSimulation(false)
        if(route.part==="coverage")app.board.showCoverage=true
        let text=paid?Guidance.hintFor(rule,sim.practiceId,n=>sim.info(n)):Guidance.titleFor(rule,sim.practiceId,n=>sim.info(n))
        if(starting){
            let candidates=guide.steps.map(s=>resolveStep(s))
            let index=candidates.findIndex(s=>s.id===src&&s.action===route.section&&
                (!route.port||s.extra===route.port)&&(!route.command||route.command===s.options?.command)&&
                (route.section!=="services"||s.options?.part===route.part)&&
                (route.section!=="web"||s.options?.url===route.extra))
            if(index>=0){
                let found=candidates[index],o=found.options||{}
                tutor.index=index;tried=index;open=true
                route=Object.assign({},route,{guided:true,url:o.url||"",form:o.form||null,part:o.part||route.part,note:route.note||found.body,example:found.example,detail:found.tip})
            }
        }
        point(route,text||"")
        if(kind==="browse"){app.beginSimulation(false);sim.browse(src,route.extra)}
    }
    function reset(){
        pointer={};tip=-1;rememberGoal=-1
        saved=false;expanded=false;reason=false;tried=-1;pingId=-1;conversation=""
        index=0;arpManual=false;open=true;quiz=false;answer=-1;calculator="";echoOpen=false
    }
    function order(id){return Academy.position(id)}
    function description(id,fallback){
        if(id===26)return "Как узнать номер ящика по имени? Передадим записку и посмотрим, как ARP помогает отправить первый ping."
        return Academy.guide(id)?.intro||fallback
    }
    function visit(i){
        tip=-1;rememberGoal=-1;pointer={}
        saved=false;expanded=false;reason=false;tried=-1;pingId=-1
        index=Math.max(0,Math.min(i,count-1))
        app.learning.store()
        open=true
        app.cancelTool()
        app.clearPick()
        app.collapsed=false
    }
    function back(){
        pointer={}
        app.cancelTool()
        app.clearPick()
        app.collapsed=false
    }
    function inspect(id,proto){
        let candidates=sim.events(proto,0)
        let event=candidates.reverse().find(e=>{
            let hop=sim.hop(e.serial)
            return hop.a===id||hop.b===id
        })
        if(!event){
            if(sim.practiceId===26&&(proto==="ARP"||proto==="ICMP")){
                app.openModal("letter");return
            }
            app.message("Пока нет "+proto+" у выбранного узла. Повторите предыдущий опыт в реальном времени.",true)
            return
        }
        app.beginSimulation(true)
        app.protocol=proto;app.filterWire=0
        app.showPacket(event.serial)
    }
    function act(){
        if(!active)return
        rememberGoal=-1;tip=-1;pointer={}
        let s=step,opt=s.options||{},device=sim.info(s.id)
        tried=index
        if(s.missing){app.message(s.missing,true);reason=true;return}
        if((s.action==="ping"||s.action==="cable")&&!sim.info(Number(s.extra)).type){
            app.message("Второе устройство отсутствует. Верните его с помощью Ctrl+Z.",true);return
        }
        if(s.id&&!device.type){app.message("Устройство удалено. Верните его с помощью Ctrl+Z или начните работу заново.",true);return}
        if(s.action==="cable"){
            if(starting&&Steps.wire(sim.links,s.id,Number(s.extra))){
                if(app.tool==="cable")app.cancelTool()
                app.message("Эти устройства уже соединены. Проверьте индикаторы и переходите дальше.")
                return
            }
            if(app.sourceId===s.id&&app.tool==="cable"){app.cancelTool();return}
            app.cableType="auto"
            app.changeTool("cable");app.sourceId=s.id;app.sourcePort=""
        }else if(s.action==="place"){
            if(s.extra==="cable")app.cableType="auto"
            app.changeTool(s.extra)
        }else if(s.action==="pickPing")app.startProbeTool()
        else if(s.action==="subnet")app.openModal("subnet")
        else if(s.action==="calc"){calculator=s.extra;app.openModal("calc")}
        else if(s.action==="ping")probe(s.id,Number(s.extra))
        else if(s.action==="measure")follow({action:"measure",id:s.id},{},-1,false)
        else if(s.action==="assess"){back();app.checkLab()}
        else if(s.action==="rule"){
            let rule=criterion(sim.lesson.rules[Number(s.extra)],Number(s.extra))
            if(rule)follow(Object.assign({},Guidance.links(rule,sim.practiceId,n=>sim.info(n),sim.devices)[0],{note:s.body,example:s.example,detail:s.tip}),rule,Number(s.extra),false)
        }else if(app.protocolNames.includes(s.action)){
            if(!sim.running)app.beginSimulation(false)
            point({id:s.id,section:"protocols",protocol:s.action,port:s.extra,part:opt.part||"",extra:opt.extra||"",example:s.example,detail:s.tip},s.body)
        }
        else if(s.action==="inspect"){
            if(opt.story)showStory(opt.story)
            else inspect(s.id,s.extra)
        }
        else if(s.action==="coverage"){
            app.board.showCoverage=true
            point({id:s.id,section:"radio",example:s.example,detail:s.tip},s.body)
        }else{
            if((s.action==="cli"||s.action==="web"||s.action==="tools"||s.action==="radio"||opt.check==="lease"||opt.check==="pool")&&!sim.running)app.beginSimulation(false)
            point({id:s.id,section:s.action,port:s.extra,part:opt.part||"",extra:opt.extra||"",command:opt.command||"",form:opt.form,url:opt.url||"",guided:true,example:s.example,detail:s.tip},s.body)
        }
        app.learning.observe()
    }
}
