import QtQuick
import QtQuick.Layouts

Item {
    id:study
    required property var app
    objectName:"lecture"
    readonly property string scenario:app.study.conversation
    readonly property bool lease:scenario==="dhcp"
    readonly property bool full:scenario==="page"
    property var trace:({})
    property bool details:false
    property int pos:0
    readonly property var frames:trace.frames||[]
    readonly property var frame:frames[pos]||({})
    readonly property string address:trace.ip||""
    readonly property string site:trace.site||"сайта"
    readonly property var lesson:phrases[frame.kind]||["","",""]
    readonly property var phrases:({
        discover:["Поиск сервера","Кто может выдать мне адрес?","ПК ещё без адреса и не знает, кто раздаёт адреса. Он задаёт этот вопрос всем в своей сети. Так начинается обмен DHCP."],
        offer:["Предложение","Могу предложить "+address,"У сервера есть запас свободных адресов. Это пока только предложение. Компьютер ещё не может пользоваться адресом."],
        request:["Выбор адреса","Хочу взять "+address,"ПК сообщает, какой адрес он выбрал и у какого сервера. Это полезно, если на первый вопрос ответили сразу несколько серверов."],
        grant:["Подтверждение","Адрес "+address+" теперь ваш","Сервер закрепил адрес за ПК на время. Это называется арендой. После проверки, что адрес свободен, ПК может начать работу. До конца аренды он попросит продление."],
        ask:["Поиск имени","Какой адрес у "+site+"?","Вы ввели имя сайта в браузере на ПК1. Тот обращается к справочнику DNS. Это как найти номер в контактах по имени."],
        answer:["Ответ DNS","У "+site+" адрес "+address,"Теперь ПК знает, куда обращаться за страницей. Сама страница ещё не получена. Адрес ненадолго останется в памяти ПК."],
        syn:["Вызов","Можем начать разговор?","ПК1 обращается к веб-службе по найденному адресу. Сначала нужно установить соединение TCP. Первый сигнал называют SYN. Представьте, что вы набрали номер."],
        synAck:["Отклик","Да. А вы меня слышите?","Сервер подтверждает, что услышал ПК, и сам просит подтверждения. В кадре два признака — SYN и ACK. Пока это только начало соединения."],
        ack:["Подтверждение","Слышу вас. Начинаем","ПК1 подтверждает ответ сервера. Для этого служит ACK. Теперь обе стороны знают, что могут передавать данные. Соединение TCP готово."],
        get:["Запрос страницы","Пришлите главную страницу","Браузер запрашивает страницу по правилам HTTP. Слово GET означает «получить», а знак / обозначает главную страницу сайта."],
        ok:["Ответ сайта","Готово. Вот ваша страница","Код 200 означает, что запрос выполнен успешно. Вместе с ним сервер передал содержимое страницы. Браузер показал его на ПК1."]
    })
    readonly property bool last:pos+1===frames.length
    readonly property bool ready:!!frame.serial&&!trace.error
    function open(repeat){
        pos=0
        trace=sim.lessonExchange(repeat)
        if(ready)select(0)
    }
    function select(i){
        details=false
        if(!frames[i])return
        pos=i
        if(!sim.hop(frame.serial).serial){
            trace={error:"Эта запись уже вышла из журнала. Повторите опыт, чтобы увидеть новый обмен.",repeat:true}
            return
        }
        sim.inspectPacket(frame.serial)
        if(last&&app.study.step.action==="inspect")app.learning.earned(app.study.index)
        next.forceActiveFocus()
        if(Theme.motion)travel.restart()
    }
    function again(){
        const owner=app,step=scenario==="http"?1:0,start=!trace.repeat&&scenario==="http"
        owner.closeModal()
        owner.study.visit(start?0:step)
    }
    function forward(){
        if(!last){select(pos+1);return}
        let owner=app,dhcp=lease
        owner.closeModal()
        if(dhcp)owner.study.visit(3)
        else {owner.study.back();owner.checkLab()}
    }
    Component.onCompleted:open(false)
    Keys.onLeftPressed:event=>{if(ready&&!details&&pos)select(pos-1);else event.accepted=false}
    Keys.onRightPressed:event=>{if(ready&&!details&&!last)select(pos+1);else event.accepted=false}
    Column {
        visible:!study.ready;spacing:16;width:Math.min(560,parent.width);anchors.centerIn:parent
        Txt {text:"В журнале ещё нет полного обмена";strong:true;font.pixelSize:20}
        Para {text:study.trace.error||"";muted:false;font.pixelSize:16}
        Row {
            spacing:10
            Btn {objectName:"exchangeBack";text:"К заданию";outline:true;symbol:"arrow-left";onClicked:study.again()}
            Btn {
                objectName:"exchangeRepeat";visible:!!study.trace.repeat
                primary:true;symbol:"arrows-clockwise";text:study.lease?"Запросить адрес":"Запросить страницу"
                help:study.lease?"ПК1 повторно запросит адрес по DHCP.":"Снова открыть сайт на ПК1."+(study.full?" Удалить из памяти DNS только запись этого сайта.":"")
                onClicked:study.open(true)
            }
        }
    }
    ColumnLayout {
        anchors.fill:parent;spacing:9;visible:study.details
        Btn {objectName:"exchangeReturn";symbol:"arrow-left";text:"К объяснению";onClicked:{study.details=false;next.forceActiveFocus()}}
        Loader {active:study.details;Layout.fillWidth:true;Layout.fillHeight:true;sourceComponent:Component{PacketView{app:study.app}}}
    }
    Item {
        visible:study.ready&&!study.details;anchors.fill:parent
        Column {
            id:list;width:235;spacing:5
            Para {text:study.lease?"Выдача адреса":study.full?"От имени до страницы":"Получение страницы";strong:true;muted:false;font.pixelSize:17}
            Row {
                spacing:12
                Txt {text:"Шаг "+(study.pos+1)+" из "+study.frames.length;small:true;muted:true}
                Stars {visible:app.learning.active;value:app.learning.fill;animate:true;size:16;description:app.learning.tip}
            }
            Item {width:1;height:10}
            Repeater {
                model:study.frames
                delegate:Btn {
                    required property int index
                    required property var modelData
                    objectName:"message"+index
                    text:(index+1)+"   "+(study.phrases[modelData.kind]?.[0]||"")
                    width:parent.width;alignLeft:true;active:study.pos===index
                    help:modelData.proto+"   ·   "+modelData.summary
                    onClicked:study.select(index)
                }
            }
        }
        Rectangle {x:list.width+18;width:1;color:Theme.edge;y:0;height:footer.y-24}
        Column {
            x:list.width+42;width:parent.width-x;spacing:study.height<540?13:18
            RowLayout {
                width:parent.width
                Txt {text:study.frame.proto||"";color:Theme.protocol(study.frame.proto||"");strong:true;font.pixelSize:16}
                Txt {text:"   ·   "+study.lesson[0];Layout.fillWidth:true;strong:true;font.pixelSize:16}
                Btn {
                    objectName:"exchangeDetail";text:"Кадр № "+(study.frame.serial||"");compact:true;outline:true;symbol:"stack"
                    help:"Открыть этот кадр в журнале. Из него можно вернуться к объяснению."
                    onClicked:{
                        if(!sim.hop(study.frame.serial).serial){study.select(study.pos);return}
                        study.app.packet=study.frame.serial;study.details=true
                    }
                }
            }
            Item {
                width:parent.width;height:study.height<540?92:125
                Column {
                    width:112;anchors.verticalCenter:parent.verticalCenter;spacing:8
                    Glyph {anchors.horizontalCenter:parent.horizontalCenter;symbol:"desktop";ink:Theme.device("pc");size:42}
                    Txt {text:study.trace.client||"";width:parent.width;strong:true;horizontalAlignment:Text.AlignHCenter;elide:Text.ElideRight}
                }
                Item {
                    width:parent.width-224;x:112;height:56;anchors.verticalCenter:parent.verticalCenter
                    Rectangle {width:parent.width;height:2;color:Theme.edge;y:27}
                    Glyph {symbol:study.frame.forward?"arrow-right":"arrow-left";size:28;ink:Theme.sub;x:study.frame.forward?parent.width-width:0;y:14}
                    Rectangle {
                        id:paper;width:46;height:42;radius:6;color:Theme.success;y:7
                        property real progress:.5
                        x:(study.frame.forward?progress:1-progress)*(parent.width-width)
                        Glyph {anchors.centerIn:parent;symbol:"envelope-simple";ink:Theme.green;size:25}
                        NumberAnimation {id:travel;target:paper;property:"progress";from:.03;to:.85;duration:590;easing.type:Easing.InOutSine}
                    }
                }
                Column {
                    width:112;anchors.right:parent.right;anchors.verticalCenter:parent.verticalCenter;spacing:8
                    Glyph {anchors.horizontalCenter:parent.horizontalCenter;symbol:"hard-drives";ink:Theme.device("server");size:42}
                    Txt {text:study.trace.server||"";width:parent.width;strong:true;horizontalAlignment:Text.AlignHCenter;elide:Text.ElideRight}
                }
            }
            Para {objectName:"plainMessage";text:"«"+study.lesson[1]+"»";font.pixelSize:21;muted:false;strong:true}
            Para {text:study.lesson[2];font.pixelSize:15;muted:false}
            Rule {}
            Txt {text:"В журнале";muted:true;small:true}
            Txt {text:study.frame.summary||"";mono:true;width:parent.width;elide:Text.ElideRight;font.pixelSize:15}
        }
        RowLayout{
            id:footer;width:parent.width;anchors.bottom:parent.bottom;spacing:10
            Btn {symbol:"arrow-left";text:"К заданию";onClicked:study.app.closeModal()}
            Item {Layout.fillWidth:true}
            Btn {objectName:"exchangePrev";outline:true;symbol:"caret-left";text:"Назад";enabled:study.pos>0;onClicked:study.select(study.pos-1)}
            Btn {
                id:next;Layout.preferredWidth:211;objectName:"exchangeNext";primary:true;symbol:study.last&&!study.lease?"check-circle":"arrow-right"
                text:study.last?(study.lease?"К проверке связи":"Проверить решение"):"Дальше"
                sound:study.last?"":"page";onClicked:study.forward()
            }
        }
    }
}
