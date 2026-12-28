import QtQuick
import QtQuick.Layouts

Column {
    id:form
    required property var cable
    required property int duplex
    property int direction:0
    property bool opened:false
    readonly property string a:cable.a.name||cable.lineData.pa||"A"
    readonly property string b:cable.b.name||cable.lineData.pb||"Б"
    width:parent.width
    spacing:8
    function expand(){opened=true;bring.restart()}
    function restore(pair){
        opened=false
        direction=pair?.[1]?.priority||pair?.[1]?.kbps?1:0
        if(pair?.[0]?.priority||pair?.[0]?.kbps)direction=0
        for(let i=0;i<2;++i)forms.itemAt(i).restore(pair?.[i]||{})
    }
    function collect(){
        let result=[]
        for(let i=0;i<2;++i){
            const entry=forms.itemAt(i).read()
            if(!entry){
                direction=i;opened=true
                return null
            }
            result.push(entry)
        }
        return result
    }
    Btn {
        objectName:"lineTraffic"
        symbol:form.opened?"caret-down":"caret-right"
        compact:true
        text:"Полоса и приоритет"
        help:"Можно ограничить скорость в одном направлении и проверить, как звонок конкурирует с передачей файла."
        onClicked:{form.opened=!form.opened;if(form.opened)bring.start()}
    }
    Timer {id:bring;interval:60;onTriggered:if(form.opened)form.cable.app.revealGoal(form)}
    Column {
        visible:form.opened
        width:parent.width
        spacing:8
        Para {
            text:"Два направления настраиваются отдельно. Ограничение имитирует тариф провайдера, скорость самого порта сохраняется."
            small:true
        }
        SectionTabs {
            prefix:"trafficDir"
            activeIndex:form.direction
            names:["Туда","Обратно"]
            hints:[form.a+" → "+form.b,form.b+" → "+form.a]
            onPicked:index=>form.direction=index
        }
        Para {strong:true;muted:false;text:form.direction?form.b+"  →  "+form.a:form.a+"  →  "+form.b}
        Repeater {
            id:forms
            model:2
            delegate:Column {
                id:side
                required property int index
                visible:index===form.direction
                width:parent.width;spacing:8
                property bool more:false
                function restore(data){
                    more=false
                    rate.value=data.kbps?String(data.kbps/1000).replace(".",","):""
                    priority.checked=!!data.priority
                    share.value=String(data.voice||20)
                    video.value=String(data.video||3)
                    normal.value=String(data.normal||2)
                    burst.value=String(data.burst||3072)
                }
                function read(){
                    let r=rate.value.trim().replace(",",".")
                    if(!r&&!priority.checked)return {}
                    function warn(text){form.cable.app.message(text,true);return null}
                    if(form.duplex!==0)return warn("Для приоритета и ограничения полосы нужен полный дуплекс. Измените дуплекс или сбросьте параметры направления.")
                    if(r&&(!/^\d{1,4}(\.\d{1,3})?$/.test(r)||Number(r)<.064||Number(r)>1000))
                        return warn("Введите от 0,064 до 1000 Мбит/с или оставьте поле пустым.")
                    function correct(v,max,min=1){return /^\d+$/.test(v)&&Number(v)>=min&&Number(v)<=max}
                    if(priority.checked&&!correct(share.value,90))return warn("Для голоса укажите от 1 до 90 процентов.")
                    if(priority.checked&&(!correct(video.value,16)||!correct(normal.value,16))){
                        more=true;return warn("Для каждого веса введите целое число от 1 до 16.")
                    }
                    if(r&&!correct(burst.value,1048576,1538)){
                        more=true;return warn("Укажите запас от 1538 до 1 048 576 байт.")
                    }
                    return {priority:priority.checked,kbps:Math.round(Number(r)*1000),burst:r?Number(burst.value):3072,
                            voice:priority.checked?Number(share.value):20,video:priority.checked?Number(video.value):3,
                            normal:priority.checked?Number(normal.value):2}
                }
                ConfigField {
                    id:rate;label:"Лимит, Мбит/с";placeholder:"Без ограничения"
                    hint:"Например, 2 или 0,512. При превышении лимита кадры ждут в очереди. Если она заполнена, новые кадры теряются."
                }
                Check {
                    id:priority;objectName:"linePriority"+side.index
                    text:"Учитывать приоритет DSCP";width:parent.width
                    help:"Голосовые кадры EF идут первыми. Видео, обычные и фоновые данные делят оставшуюся полосу по весам."
                }
                Para {visible:form.duplex!==0;small:true;color:Theme.amber;text:"Ограничение скорости и приоритет работают в полном дуплексе."}
                ConfigField {
                    id:share;visible:priority.checked;label:"Доля голоса при перегрузке, %"
                    hint:"От 1 до 90. Если поток EF долго превышает эту долю на занятой линии, новые кадры голоса отбрасываются."
                }
                Para {
                    visible:priority.checked;small:true
                    text:"Метка EF даёт право пройти первым после текущего кадра. Для четырёх классов нужно не меньше четырёх мест в очереди."
                }
                Btn {objectName:"trafficMore"+side.index;visible:!!rate.value||priority.checked;compact:true;symbol:side.more?"caret-down":"caret-right";text:"Точная настройка";onClicked:side.more=!side.more}
                ConfigField {
                    id:burst;visible:side.more&&!!rate.value;label:"Запас на всплеск, байт"
                    hint:"После паузы порт может сразу потратить этот запас. Учитываются преамбула, кадр с FCS и пауза. После исчерпания запаса действует лимит полосы."
                }
                RowLayout {
                    visible:side.more&&priority.checked;width:parent.width
                    ConfigField {id:video;label:"Вес видео";hint:"Сюда также попадают служебные пакеты с меткой CS6.";Layout.fillWidth:true}
                    ConfigField {id:normal;label:"Вес данных";hint:"Вес обычной очереди. Диапазон от 1 до 16.";Layout.fillWidth:true}
                }
                Para {
                    visible:side.more&&priority.checked;small:true
                    text:{
                        const v=Number(video.value),d=Number(normal.value)
                        if(!(v>=1&&v<=16&&d>=1&&d<=16&&Number.isInteger(v)&&Number.isInteger(d)))
                            return "Введите целые веса от 1 до 16. Вес фона всегда равен 1."
                        const total=v+d+1
                        function percent(x){return (100*x/total).toFixed(1).replace(/\.0$/,"").replace(".",",")+" %"}
                        return "После голоса видео получит "+percent(v)+", данные "+percent(d)+", фон "+percent(1)+". Вес фона равен 1. Пустая очередь уступает свою долю остальным."
                    }
                }
                Btn {visible:!!rate.value||priority.checked;compact:true;outline:true;text:"Сбросить направление";onClicked:side.restore({})}
            }
        }
        Rule {}
    }
}
