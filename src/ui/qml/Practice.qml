pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
ColumnLayout {
    id:catalog
    required property var app
    property int level:0
    property bool archive:false
    property bool exams:false
    readonly property var subset:app.track.filter(d=>!level||d.level===level)
    readonly property var remaining:subset.filter(d=>d.id&&!app.progress[d.id]?.complete)
    readonly property var completed:subset.filter(d=>d.id&&app.progress[d.id]?.complete)
    readonly property var finals:subset.filter(d=>d.exam)
    readonly property var next:{
        let queue=exams?remaining.filter(d=>d.exam):remaining
        let pending=queue.filter(d=>app.progress[d.id]?.draft)
        pending.sort((a,b)=>app.progress[b.id].updated-app.progress[a.id].updated)
        return pending[0]||queue[0]||null
    }
    readonly property int done:completed.length
    readonly property int total:done+remaining.length
    readonly property var counted:exams?finals:subset.filter(d=>d.id)
    readonly property int achieved:counted.filter(d=>app.progress[d.id]?.complete).length
    readonly property int stars:counted.reduce((sum,d)=>sum+(d.exam||app.progress[d.id]?.complete?app.progress[d.id]?.stars||0:0),0)
    readonly property int capacity:3*counted.length+2*finals.length
    readonly property var introductions:[
        "Любое решение, которое проходит все проверки, засчитывается. Прогресс сохраняется на этом компьютере.",
        "От первого кабеля до офиса с сайтом и опытов с радиоволнами. Подсказки бесплатны.",
        "От поиска помех до настройки служб и резервных линий. Пользуйтесь измерителем и журналом.",
        "Настройте связь между офисами, проверьте резервные маршруты и защиту сети. Команды можно вводить в терминале."
    ]
    function start(d){
        if(!d)return
        if(!d.id){app.loadExample(0);return}
        app.resume(d.id,archive&&!!app.progress[d.id]?.bestSaved)
    }
    spacing:12
    RowLayout{
        Layout.fillWidth:true
        TabStrip {
        objectName:"courseTabs"
        Repeater {
            model:app.levels
            delegate:Btn {
                required property string modelData
                required property int index
                text:modelData;active:catalog.level===index
                objectName:"track"+index
                onClicked:{catalog.level=index;list.positionViewAtBeginning()}
            }
        }
        }
        Item {Layout.fillWidth:true}
        Btn {visible:!app.exam;text:"По теме";symbol:"book-open";help:"Выбрать термин и потренироваться  ·  F1";onClicked:app.openDictionary()}
        Btn {text:"Готовые сети";symbol:"graph";help:"Открыть пример без оценок и заданий";onClicked:app.modal="gallery"}
        Btn {visible:!app.exam;text:"Создать задание";symbol:"chalkboard-teacher";outline:true;onClicked:app.modal="teacher"}
    }
    RowLayout{
        Layout.fillWidth:true;spacing:16
        ColumnLayout {
            Layout.fillWidth:true;spacing:7
            RowLayout{
                Layout.fillWidth:true;spacing:6
                Txt {text:(catalog.exams?"Сдано  ":"Пройдено  ")+catalog.achieved+" из "+catalog.counted.length;strong:true;font.pixelSize:15;Layout.fillWidth:true}
                AwardStar {objectName:"catalogStar";size:19}
                Txt {objectName:"courseStars";text:catalog.stars+" / "+catalog.capacity;strong:true;mono:true}
            }
            Rectangle {
                Layout.preferredHeight:5;Layout.fillWidth:true;color:Theme.edge;radius:2
                Rectangle {height:parent.height;width:parent.width*catalog.achieved/Math.max(1,catalog.counted.length);color:Theme.green;radius:2}
            }
        }
        Btn {
            visible:!!catalog.next
            objectName:"resumeCourse";primary:true
            text:catalog.exams?(app.progress[catalog.next?.id]?.draft?"Продолжить экзамен":"Начать экзамен"):catalog.done||app.progress[catalog.next?.id]?.draft?"Продолжить":"Начать курс"
            symbol:"arrow-right";help:catalog.next?.name||""
            onClicked:catalog.start(catalog.next)
        }
    }
    Para {
        Layout.fillWidth:true
        text:catalog.exams?"Пять условий по одной звезде. Выбирайте своё решение. Подсказок и ограничения времени нет.":
            catalog.archive?"Здесь хранится лучший результат каждой работы. Откройте решение для повторения или начните новую попытку.":catalog.introductions[catalog.level]
    }
    RowLayout{
        Layout.fillWidth:true;spacing:6
        Btn {text:"Осталось  "+catalog.remaining.length;objectName:"pendingLessons";active:!catalog.archive&&!catalog.exams;onClicked:{catalog.exams=false;catalog.archive=false;list.positionViewAtBeginning()}}
        Btn {text:"Выполненные  "+catalog.done;symbol:"check-circle";objectName:"doneLessons";active:catalog.archive;onClicked:{catalog.exams=false;catalog.archive=true;list.positionViewAtBeginning()}}
        Btn {text:"Экзамены  "+catalog.finals.length;symbol:"trophy";objectName:"examFilter";active:catalog.exams;onClicked:{catalog.archive=false;catalog.exams=true;list.positionViewAtBeginning()}}
        Item {Layout.fillWidth:true}
        Field {
            id:query;objectName:"practiceSearch";placeholderText:"Найти по названию или теме";Layout.preferredWidth:280;Layout.minimumWidth:125
            rightPadding:resetSearch.visible?35:8
            onTextChanged:list.positionViewAtBeginning()
            function reset(){clear();forceActiveFocus()}
            Btn {
                id:resetSearch;objectName:"clearPracticeSearch"
                visible:!!query.text;anchors.right:parent.right;anchors.rightMargin:3;anchors.verticalCenter:parent.verticalCenter
                symbol:"x";compact:true;help:"Очистить поиск по работам"
                onClicked:query.reset()
            }
        }
    }
    Rule {Layout.fillWidth:true}
    ListView {
        id:list
        Layout.fillWidth:true;Layout.fillHeight:true;clip:true;boundsBehavior:Flickable.StopAtBounds
        model:catalog.subset.filter(d=>(catalog.exams?d.exam:catalog.archive?!!app.progress[d.id]?.complete:!app.progress[d.id]?.complete&&(d.id||catalog.remaining.length))&&
            ((d.exam?"экзамен ":"")+d.name+" "+d.description+" "+d.keywords).toLowerCase().includes(query.text.trim().toLowerCase()))
        ScrollBar.vertical:ScrollBar {}
        delegate:Rectangle {
            id:row
            objectName:"lesson"+modelData.id
            required property var modelData
            required property int index
            readonly property var result:app.progress[modelData.id]||({})
            readonly property bool finished:!!result.complete
            readonly property int number:app.track.findIndex(d=>d.id===modelData.id)
            width:ListView.view.width-9;height:Math.max(79,details.height+23)
            color:hit.containsMouse||activeFocus?Theme.hover:Theme.paper
            activeFocusOnTab:true
            Accessible.role:Accessible.Button
            Accessible.name:(modelData.exam?"Экзамен. ":"")+modelData.name
            function openLesson(){
                if(Theme.bubble)Theme.bubble.leave(null)
                catalog.start(modelData)
            }
            Keys.onReturnPressed:row.openLesson()
            Keys.onEnterPressed:row.openLesson()
            Keys.onSpacePressed:row.openLesson()
            onActiveFocusChanged:if(activeFocus&&index>=0)ListView.view?.positionViewAtIndex(index,ListView.Contain)
            RowLayout {
                id:body
                anchors.fill:parent;anchors.leftMargin:8;anchors.rightMargin:12;spacing:14
                Txt {text:row.number?String(row.number).padStart(2,"0"):"";font.pixelSize:17;strong:true;color:Theme.sub;mono:true;visible:row.modelData.id>0&&!row.finished&&!row.modelData.exam;Layout.preferredWidth:31}
                Glyph {symbol:row.modelData.exam?"trophy":row.finished?"check-circle":"graph";visible:row.modelData.exam||!row.modelData.id||row.finished;size:31;ink:row.finished?Theme.green:Theme.accent}
                Column {
                    id:details;spacing:5;Layout.fillWidth:true
                    Txt {visible:row.modelData.exam;text:"Экзамен   ·   ≈ "+row.modelData.minutes+" мин";small:true;strong:true;color:Theme.accent}
                    Para {termLayer:hit;termOffsetX:body.x+details.x+x;termOffsetY:body.y+details.y+y;termPrefix:"catalogTerm-";text:row.modelData.name;strong:true;font.pixelSize:15;muted:false}
                    Para {termLayer:hit;termOffsetX:body.x+details.x+x;termOffsetY:body.y+details.y+y;termPrefix:"catalogTerm-";text:row.modelData.description}
                }
                Txt {text:row.modelData.level?app.levels[row.modelData.level]:"Пример";visible:!catalog.level;small:true;muted:true;Layout.preferredWidth:96}
                ColumnLayout {
                    Layout.preferredWidth:108;spacing:3
                    Stars {
                        readonly property var steps:row.result.steps?.checks||[]
                        maximum:row.modelData.exam?5:3
                        value:row.modelData.exam||row.finished?row.result.stars||0:steps.length?(row.result.steps.limit||3)*steps.filter(Boolean).length/steps.length:row.result.fill||0
                        visible:row.modelData.exam||row.finished||!!row.result.draft&&value>0
                        size:row.finished?18:15;Layout.alignment:Qt.AlignRight
                        description:row.modelData.exam?"Лучший результат за экзамен. По одной звезде за каждое условие.":row.finished?"Лучшая оценка за работу":"Предварительный результат. Нажмите «Проверить решение» в задании, чтобы получить оценку."
                    }
                    Txt {
                        text:row.finished?row.result.score+" из 100":!row.modelData.id?"Открыть":row.result.draft?"Продолжить":"Начать"
                        color:row.finished?Theme.green:Theme.accent;strong:true;Layout.alignment:Qt.AlignRight;font.pixelSize:13
                    }
                    Txt {
                        visible:!!row.result.draft&&(!row.finished||catalog.exams&&!row.result.checks?.every(Boolean))
                        small:true;muted:true;Layout.alignment:Qt.AlignRight
                        text:row.result.steps?.checks?.length?row.result.steps.checks.filter(Boolean).length+" из "+row.result.steps.checks.length:
                            row.result.checks?row.result.checks.filter(Boolean).length+" из "+row.result.total:"Черновик"
                    }
                }
                Glyph {symbol:"arrow-right";ink:Theme.accent}
            }
            Rule {anchors.bottom:parent.bottom}
            MouseArea {
                id:hit;anchors.fill:parent;hoverEnabled:true;cursorShape:Qt.PointingHandCursor
                onClicked:row.openLesson()
            }
        }
        Column {
            anchors.centerIn:parent;visible:list.count===0;width:Math.min(460,list.width);spacing:12
            Glyph {symbol:catalog.archive?"archive":catalog.next?"magnifying-glass":"trophy";size:42;anchors.horizontalCenter:parent.horizontalCenter;ink:Theme.sub}
            Para {horizontalAlignment:Text.AlignHCenter;strong:true;text:query.text?"Нет совпадений. Измените запрос или уровень.":catalog.archive?"Пока нет выполненных работ.":catalog.level?"Все задания уровня выполнены.":"Курс пройден. Все задания выполнены."}
            Btn {
                anchors.horizontalCenter:parent.horizontalCenter;outline:true
                text:query.text?"Очистить поиск":catalog.archive?"К заданиям":catalog.level?"Все уровни":"Посмотреть результаты"
                onClicked:{if(query.text)query.reset();else if(catalog.archive)catalog.archive=false;else if(catalog.level)catalog.level=0;else catalog.archive=true}
            }
        }
    }
}
