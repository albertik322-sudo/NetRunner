import QtQuick
import "StudySteps.js" as Steps

// The walkthrough contains observations as well as configuration steps.
// Only the isolated grader in Lessons.cpp can mark an assignment complete.
Item {
    id:meter
    visible:false
    required property var app
    readonly property var tutor:app.study
    readonly property bool guided:tutor.starting
    readonly property bool active:!!sim.lesson.rules?.length
    readonly property bool watchNetwork:guided&&!!tutor.guide?.steps.some(s=>["lease","wifi","wave"].includes(s.options?.check))
    readonly property var rules:sim.lesson.rules||[]
    readonly property int count:guided?tutor.count:rules.length
    readonly property bool complete:!!app.award.complete
    readonly property int cost:sim.lesson.hintPrice||0
    readonly property int limit:app.exam?5:cost?Math.max(1,3-(sim.lesson.used||[]).length):3
    readonly property int done:complete?count:Math.min(count,checks.filter(Boolean).length)
    readonly property real fill:complete?app.award.stars:count?limit*done/count:0
    readonly property int percent:count?Math.round(done*100/count):0
    readonly property string tip:app.exam?(app.results.length?"За эту попытку — "+done+" из 5.":"Оценка появится после сдачи экзамена."):
        complete?"Выполнено. Звёзд за эту попытку — "+app.award.stars+" из 3.":
        (guided?"Пройдены шаги":"Выполнены условия")+" — "+done+" из "+count+". "+
        (limit<3?"После платных подсказок можно получить "+limit+" из 3 звёзд. ":"")+
        "Нажмите «Проверить решение», чтобы сохранить оценку."
    property var checks:[]
    property bool reviewed:false
    property int pendingProbe:-1
    property int pendingIndex:-1
    property bool quiet:false
    property int lastSound:0

    function reset(){
        checkLater.stop();note.stop()
        checks=[];reviewed=false;pendingProbe=-1;pendingIndex=-1;quiet=false;lastSound=0
        if(active&&sim.dirty)schedule(true)
    }
    function restore(){
        if(!active)return
        reviewed=complete
        if(app.exam){checks=app.results.slice();return}
        let draft=sim.savedSteps()
        if(draft?.checks?.length===count){
            checks=draft.checks.slice()
            lastSound=checks.filter(Boolean).length
            if(guided)tutor.index=Math.max(0,Math.min(count-1,draft.cursor||0))
        }
        if(!guided&&app.results.length===count)checks=app.results.slice()
        if(!complete&&sim.bestResult.draft)schedule(true)
    }
    function schedule(silent=false){
        if(app.exam||!active||complete||reviewed)return
        quiet=silent
        checkLater.interval=guided?85:245
        checkLater.restart()
    }
    function store(){
        if(!sim.practiceId||complete||reviewed||checks.length!==count)return
        sim.rememberSteps(checks,guided?tutor.index:0)
    }
    function accept(updated,silent=false){
        if(app.exam||reviewed||complete||!active||updated.length!==count)return
        let previous=done
        if(updated.every((v,i)=>!!v===!!checks[i]))return
        checks=updated
        store()
        if(!silent&&done>previous&&done>lastSound)note.restart()
        lastSound=Math.max(lastSound,done)
    }
    function earned(i){
        if(!guided||i<0||i>=count||checks[i]||complete||reviewed)return
        let next=Array.from({length:count},(_,n)=>n===i||!!checks[n])
        accept(next)
    }
    // A repeat visit or the Next arrow cannot award a command, probe or quiz.
    function command(id,line){
        let s=tutor.step
        if(!guided||s.action!=="cli"||s.id!==id||!s.options?.command)return
        const norm=t=>t.trim().toLowerCase().replace(/\s+/g," ")
        if(norm(line)===norm(s.options.command)&&sim.info(id).power)earned(tutor.index)
    }
    function observe(){
        if(!guided||complete||reviewed)return
        let s=tutor.step
        if(s.action==="coverage"&&app.board.showCoverage)earned(tutor.index)
        if((s.action==="table"||s.action==="config"&&!s.options?.check)&&app.pane==="device"&&
            app.selected===s.id&&app.section===s.action&&sim.info(s.id).power)earned(tutor.index)
    }
    function probe(id){
        if(!guided||tutor.step.action!=="ping")return
        pendingIndex=tutor.index;pendingProbe=id
    }
    function pollProbe(){
        let s=tutor.resolveStep(tutor.guide?.steps[pendingIndex]||{})
        let state=Steps.status(s,sim.practiceId,sim,true,pendingProbe)
        if(state?.waiting)return
        if(state?.ok)earned(pendingIndex)
        pendingProbe=-1;pendingIndex=-1
    }
    function refresh(){
        if(app.exam||!active||complete||reviewed)return
        if(!guided){sim.previewGrade();return}
        let devices=sim.devices,links=sim.links,seen=sim.lesson.inspected||[]
        const survey=sim.lesson.wavePractice?tutor.survey||sim.waveSurvey(1.5,false):null
        let next=tutor.guide.steps.map((raw,i)=>{
            let s=Steps.resolve(raw,devices,links,sim,sim.practiceId),k=s.action
            if(k==="inspect"){
                if(s.options?.story)return !!checks[i]
                return seen.some(n=>rules[n]?.type==="inspect"&&rules[n].value===s.extra)
            }
            if(k==="cable"||k==="place"||s.options?.check&&k!=="web"){
                return !!Steps.status(s,sim.practiceId,sim,false,-1,survey)?.ok
            }
            return !!checks[i]
        })
        accept(next,quiet)
        quiet=false
    }
    function assessed(){
        checkLater.stop();note.stop()
        pendingProbe=-1;pendingIndex=-1
        if(app.exam){checks=app.results.slice();reviewed=complete;return}
        if(complete){reviewed=true;return}
        if(!guided&&app.results.length)accept(app.results.slice(),true)
        else if(guided)refresh()
    }
    Timer {id:checkLater;onTriggered:meter.refresh()}
    Timer {running:meter.pendingProbe>=0;interval:85;repeat:true;onTriggered:meter.pollProbe()}
    Timer {id:note;interval:115;onTriggered:if(!meter.complete&&!meter.reviewed)uiAudio.play("checkpoint")}
    Connections {
        target:sim
        function onEdited(){if(meter.app.exam)meter.reset();else meter.schedule()}
        // A lease or a Wi-Fi association can settle after the student has
        // opened the next step. Observe changes, never poll at frame rate.
        function onChanged(){if(meter.watchNetwork&&!checkLater.running)meter.schedule()}
        function onPreviewReady(checks){if(!meter.guided)meter.accept(checks,meter.quiet);meter.quiet=false}
    }
    Connections {
        target:meter.tutor
        function onFeedbackChanged(){
            if(!meter.guided||!meter.tutor.feedback?.ok||meter.complete||meter.reviewed)return
            let action=meter.tutor.step.action
            if(action==="web"&&meter.tutor.tried===meter.tutor.index)meter.earned(meter.tutor.index)
            if(action!=="ping"&&action!=="web"&&!checkLater.running&&!meter.checks[meter.tutor.index])meter.schedule()
        }
    }
}
