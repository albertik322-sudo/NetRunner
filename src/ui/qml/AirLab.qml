import QtQuick
import QtQuick.Layouts

Column {
    id:lab
    required property var graph
    readonly property bool exam:Theme.examMode||graph.app.exam
    readonly property var sample:graph.reading
    readonly property var nodes:graph.originalRadios
    readonly property bool dirty:Object.keys(graph.preview).length>0
    readonly property var peers:sample.neighbors||[]
    readonly property var prime:peers.filter(x=>x.interferes).sort((a,b)=>b.contribution-a.contribution)[0]
    readonly property var receiver:graph.receiverId?graph.points.find(d=>d.id===graph.receiverId):null
    readonly property var choices:nodes.map(d=>({id:d.id,name:(d.id===sample.id?"Своя точка":"Сосед")+"  ·  "+d.name})).concat(
        receiver?[{id:receiver.id,name:"Ответ  ·  "+receiver.name}]:[])
    readonly property int controller:graph.controller
    readonly property int uid:choices.some(d=>d.id===controller)?controller:sample.id||0
    readonly property bool client:!!receiver&&receiver.id===uid
    readonly property bool peer:!!uid&&!client&&uid!==sample.id
    readonly property var device:graph.radios.find(d=>d.id===uid)||({})
    readonly property int band:device.band||24
    readonly property var channels:band===24?Array.from({length:13},(v,i)=>1+i):
        band===50?[36,40,44,48,52,56,60,64,100,104,108,112,116,120,124,128,132,136,140,144,149,153,157,161]:
        Array.from({length:59},(v,i)=>1+4*i)
    readonly property bool safe:Object.keys(graph.preview).every(k=>{
        if(graph.preview[k].band!==60)return true
        const auth=sim.info(Number(k)).radio?.auth||""
        return auth==="wpa3"||auth==="owe"
    })
    spacing:9
    function update(settings){
        if(!uid)return
        graph.locked=true
        graph.tune(uid,Object.assign({},graph.preview[uid]||{},settings))
        if(client)graph.receiverPower=settings.dbm
    }
    function switchBand(n){
        const b=[24,50,60][n]
        if(b===band&&device.rfWidth===20)return
        update({band:b,channel:[6,36,113][n],rfWidth:20})
    }
    function collide(){
        if(exam)return
        let b=sample.band,c=sample.channel
        if(b===24){update({band:b,channel:c<=11?c+2:c-2,rfWidth:20});return}
        let pairs=b===60?Array.from({length:58},(v,i)=>1+4*i):channels5()
        const i=pairs.indexOf(c)
        if(i<0){update({band:b,channel:c,rfWidth:20});return}
        update({band:b,channel:pairs[i%2?i-1:i+1],rfWidth:40})
    }
    function channels5(){return [36,40,44,48,52,56,60,64,100,104,108,112,116,120,124,128,132,136,140,144,149,153,157,161]}
    function separate(){
        if(exam)return
        let sameGroup=sample.band===24
        update({band:sameGroup?50:24,channel:sameGroup?36:6,rfWidth:20})
    }
    function reset(){
        graph.clearTuning()
        graph.receiverPower=receiver?sim.info(receiver.id).radio?.powerDbm??15:15
        graph.readSignal()
    }
    AirScope {id:scope;width:parent.width;sample:lab.sample}
    Para {
        visible:!lab.exam;small:true
        text:lab.sample.upMargin<0&&lab.sample.downMargin>=0?"Сеть слышно, но точка не разбирает ответ. Проверьте мощность клиента и помехи у точки.":
            lab.prime&&lab.sample.downMargin<0?lab.prime.name+" мешает приёму. Убавьте мощность соседа или нажмите «Разнести».":
            lab.prime&&lab.sample.sinr<20?lab.prime.name+" мешает приёму. Сравните разброс точек при разной мощности соседа.":
            lab.prime?"Малиновый цвет показывает передачу соседа. Следите за разбросом точек при смене мощности.":
            lab.peers.some(p=>p.shared)?"Обе точки слышат друг друга и занимают канал по очереди. Они делят время передачи.":
            lab.nodes.length<2?"Усиление своей точки не поднимает шум приёмника. Добавьте вторую точку на соседнем канале, чтобы увидеть помехи.":
            "Мешающих передач нет. Выберите соседа и нажмите «Перекрыть», чтобы сравнить."
    }
    Rule {}
    RowLayout{
        width:parent.width;spacing:6
        Txt {text:"Меняем";muted:true;font.pixelSize:12}
        Choice {
            objectName:"airSource"
            Layout.fillWidth:true;Layout.preferredWidth:180;height:32
            model:lab.choices.map(d=>d.name)
            currentIndex:Math.max(0,lab.choices.findIndex(d=>d.id===lab.uid))
            onActivated:i=>lab.graph.controller=lab.choices[i].id
            help:"Измеритель по-прежнему слушает выбранную сеть. Менять можно любой передатчик."
        }
    }
    RfPower {
        prefix:"air";width:parent.width
        label:lab.client?"Ответ клиента":lab.peer?"Мощность соседа":"Мощность точки"
        ink:lab.peer?scope.foreignInk:scope.signalInk
        dbm:lab.client?lab.graph.receiverPower:lab.device.dbm??15
        onAdjusted:next=>lab.update({dbm:next})
    }
    Column {
        visible:!lab.client;width:parent.width;spacing:7
        SectionTabs {
            prefix:"airBand";names:["2,4 ГГц","5 ГГц","6 ГГц"]
            activeIndex:Math.max(0,[24,50,60].indexOf(lab.band))
            hints:["Канал 6, 20 МГц","Канал 36, 20 МГц","Канал 113, 20 МГц"]
            onPicked:i=>lab.switchBand(i)
        }
        RowLayout{
            width:parent.width;spacing:7
            Txt {text:"Канал";small:true;muted:true}
            Choice {
                objectName:"airChannel";Layout.preferredWidth:78;height:31
                model:lab.channels.map(c=>String(c))
                currentIndex:Math.max(0,lab.channels.indexOf(lab.device.channel))
                onActivated:i=>lab.update({channel:lab.channels[i],rfWidth:20})
                help:"При выборе отдельного канала ширина станет 20 МГц."
            }
            Txt {
                Layout.fillWidth:true;horizontalAlignment:Text.AlignRight;font.pixelSize:12;mono:true
                text:sim.radioLens(lab.device).frequency+" МГц  ·  "+(lab.device.rfWidth||20)+" МГц"
            }
        }
        RowLayout {
            visible:lab.peer&&!lab.exam;width:parent.width;spacing:6
            Btn {objectName:"airCollide";text:"Перекрыть";compact:true;outline:true;Layout.fillWidth:true;onClicked:lab.collide();help:"Поставить соседа на частоту, часть которой уже заняла выбранная точка"}
            Btn {objectName:"airSeparate";text:"Разнести";compact:true;outline:true;Layout.fillWidth:true;onClicked:lab.separate();help:"Перевести соседнюю сеть в другой диапазон"}
        }
    }
    Para {
        visible:!lab.safe;small:true;color:Theme.amber
        text:"Можно проверить 6 ГГц без сохранения. Чтобы применить этот диапазон, сначала выберите WPA3 или Enhanced Open в настройках точки."
    }
    RowLayout {
        width:parent.width;visible:lab.dirty
        Btn {objectName:"airReset";text:"Сбросить";symbol:"arrow-counter-clockwise";compact:true;onClicked:lab.reset()}
        Btn {
            objectName:"airApply";text:"Применить";primary:true;compact:true;enabled:lab.safe;Layout.fillWidth:true
            help:"Сохранить параметры на схеме одним действием. Отменить можно через Ctrl+Z."
            onClicked:if(sim.applyAirPlan(graph.preview)){lab.reset();graph.app.message("Настройки радио применены")}
        }
    }
    Para {small:true;text:lab.dirty?"Предпросмотр для "+Object.keys(lab.graph.preview).map(k=>lab.graph.nodes[k]?.name||"").join(", ")+". Изменения пока видны только в измерителе и на карте.":"Подвигайте ползунок. Сеть продолжит работать с прежними настройками до нажатия «Применить»."}
    Rule {}
    Para {
        small:true
        text:!lab.sample.measured?"У точки включена прежняя учебная калибровка. В её настройках можно перейти на расчёт по измерениям.":
            "На входе точки ответ "+scope.power(lab.sample.reply)+", фон с помехами "+scope.power(lab.sample.returnNoise)+"."
    }
}
