import QtQuick
import QtQuick.Layouts

Column {
    id:rules
    required property var pane
    readonly property var cfg:pane.setup
    spacing:9
    function fill(){
        limit.value=String(cfg.paths||4)
        updateEvery.value=String(cfg.update||30)
        invalid.value=String(cfg.invalid||180)
        hold.value=String(cfg.hold||0)
        flush.value=String(cfg.flush||300)
        summarize.checked=!!cfg.summary
        originate.checked=!!cfg.originate
    }
    function save(){
        if(pane.panel.apply("rip",{action:"policy",paths:limit.value,update:updateEvery.value,invalid:invalid.value,
                hold:hold.value,flush:flush.value,originate:originate.checked,summary:summarize.checked})){
            pane.page=2
            pane.poll()
        }
    }
    Component.onCompleted:fill()
    RowLayout {
        width:parent.width
        Btn {compact:true;text:"Назад";symbol:"caret-left";onClicked:rules.pane.page=0}
        Txt {text:"RIPv2";strong:true;Layout.fillWidth:true;horizontalAlignment:Text.AlignRight}
    }
    ConfigField {id:limit;label:"Равных путей";hint:"Сколько путей одинаковой стоимости можно установить для одной сети. От 1 до 16."}
    Para {
        small:true
        text:Number(limit.value)===1?"Если линия оборвётся, новая дорога может появиться только после следующего объявления.":
            "Разные пары адресов могут идти разными путями. Один разговор обычно остаётся на одной линии."
    }
    Check {id:originate;objectName:"ripDefault";width:parent.width;text:"Объявлять 0.0.0.0/0"
        help:"Сообщить соседям, что к неизвестным сетям можно идти через этот узел. Команда default-information originate."}
    Para {small:true;visible:originate.checked;color:Theme.amber
        text:"Маршрут будет объявлен даже без связи с провайдером. Проверьте, есть ли у роутера выход наружу."}
    Check {id:summarize;objectName:"ripSummary";width:parent.width;text:"Объединять подсети"
        help:"На границе классовой сети действует auto-summary. Например, за пределы сети 172.24.0.0/16 вместо её подсетей уйдёт один маршрут /16."}
    Para {small:true;visible:summarize.checked;text:"Если части одной сети разнесены по разным офисам, суммарный маршрут может увести пакет не в тот офис."}
    Rectangle {width:parent.width;height:1;color:Theme.edge}
    RowLayout {
        width:parent.width
        Txt {strong:true;text:"Таймеры, с";Layout.fillWidth:true}
        Btn {
            compact:true;outline:true;text:"Стандартные";objectName:"ripReset"
            help:"Вернуть 30, 180, 0 и 300 секунд в поля. Для сохранения нажмите «Применить»."
            onClicked:{updateEvery.value="30";invalid.value="180";hold.value="0";flush.value="300"}
        }
    }
    GridLayout {
        width:parent.width;columns:2;rowSpacing:8;columnSpacing:9
        ConfigField {id:updateEvery;Layout.fillWidth:true;label:"Обновление";hint:"Update. Как часто отправлять все сети. Небольшой разброс мешает роутерам передавать одновременно."}
        ConfigField {id:invalid;Layout.fillWidth:true;label:"Тайм-аут";hint:"Invalid. Без нового объявления путь станет недоступен. Выбирайте хотя бы три интервала обновления."}
        ConfigField {id:hold;Layout.fillWidth:true;label:"Удержание";hint:"Hold-down. Как долго после потери последнего пути не принимать от других соседей такой же или худший путь. Ноль отключает ожидание."}
        ConfigField {id:flush;Layout.fillWidth:true;label:"Удаление";hint:"Flush. Через сколько секунд без обновлений запись исчезнет совсем. Должно быть больше тайм-аута."}
    }
    Para {
        small:true
        text:Number(flush.value)>Number(invalid.value)?
            "После потери пути ещё "+(Number(flush.value)-Number(invalid.value))+" с соседям будет уходить метрика 16. По этому пути пакеты уже не идут.":
            "Сначала наступает тайм-аут, только потом запись можно удалить."
    }
    Btn {primary:true;objectName:"ripApply";symbol:"check";text:"Применить и открыть пути";width:parent.width;onClicked:rules.save()}
}
