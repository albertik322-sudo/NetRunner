pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Column {
    id:lab
    objectName:"labData"
    required property string entry
    readonly property bool bits:entry==="bit"||entry==="byte"
    readonly property string objective:({
        bit:"Измените один бит, чтобы из 8 получить 9.",
        byte:"Соберите число 170 из восьми битов. У каждого разряда свой вес.",
        checksum:"Измените один бит адреса получателя. Сравните контрольные суммы и обновите заголовок.",
        l5:"Завершите загрузку четырёх частей после обрыва. Первые две не должны передаваться повторно.",
        l6:"На другом конце ждут слово «КОТ». Выберите кодировку, в которой его отправили."
    })[entry]||""
    readonly property bool solved:bits?value===(entry==="bit"?9:170):entry==="checksum"?changed&&replaced:
        entry==="l5"?progress===4&&resumed:decoder===1
    property int value:entry==="bit"?8:0
    property bool changed:false
    property bool replaced:false
    property int decoder:-1
    property int progress:2
    property bool connected:false
    property bool resumed:false
    readonly property var header:entry==="checksum"?topics.headerExample(changed?9:8):({})
    function hex(n){return "0x"+Number(n).toString(16).padStart(4,"0").toUpperCase()}
    spacing:9

    Column {
        visible:lab.bits;width:parent.width;spacing:10
        RowLayout {
            width:parent.width
            Txt {text:"Значение разрядов";strong:true;Layout.fillWidth:true}
            Txt {objectName:"dataValue";text:"Число   "+lab.value;strong:true;mono:true;color:Theme.accent;font.pixelSize:17}
        }
        RowLayout {
            width:parent.width;spacing:6
            Repeater {
                model:lab.bits?8:0
                delegate:Column {
                    id:digit
                    required property int index
                    readonly property int weight:1<<(7-index)
                    readonly property bool on:!!(lab.value&weight)
                    Layout.fillWidth:true;Layout.preferredWidth:1;spacing:6
                    Txt {width:parent.width;mono:true;small:true;text:String(digit.weight);horizontalAlignment:Text.AlignHCenter;muted:!digit.on}
                    Btn {
                        objectName:"dataBit"+digit.weight
                        width:parent.width;height:47;text:digit.on?"1":"0";primary:digit.on;outline:!digit.on
                        Accessible.name:"Вес "+digit.weight+", бит "+text
                        onClicked:lab.value^=digit.weight
                    }
                    Rectangle {
                        width:parent.width;height:3;radius:2;color:digit.on?Theme.green:Theme.edge
                        Behavior on color {enabled:Theme.motion;ColorAnimation{duration:140}}
                    }
                }
            }
        }
        Txt {
            width:parent.width;mono:true;strong:true
            text:([128,64,32,16,8,4,2,1].filter(n=>lab.value&n).join(" + ")||"0")+" = "+lab.value
        }
        Txt {
            width:parent.width;wrapMode:Text.Wrap;lineHeight:1.17
            text:"Восемь переключателей образуют один байт. Единица прибавляет число над ней, ноль пропускает его. Включите все восемь и получите 255."
        }
    }
    Column {
        visible:lab.entry==="checksum";width:parent.width;spacing:10
        RowLayout {
            width:parent.width
            Glyph {symbol:"envelope-simple";ink:Theme.accent;size:26}
            Txt {text:"IPv4   192.0.2.1   →   203.0.113."+(lab.changed?9:8);mono:true;Layout.fillWidth:true}
            Btn {
                objectName:"changeAddressBit";text:lab.changed?"Вернуть бит":"Изменить бит";outline:true;compact:true
                onClicked:{lab.replaced=false;lab.changed=!lab.changed}
            }
        }
        RowLayout {
            width:parent.width;spacing:10
            Repeater {
                model:2
                delegate:Rectangle {
                    id:sumCard
                    required property int index
                    Layout.fillWidth:true;Layout.preferredWidth:1;implicitHeight:70;radius:5;color:Theme.paper
                    Column {
                        anchors.centerIn:parent;spacing:3
                        Txt {text:sumCard.index?"Вычислено заново":"В заголовке";muted:true;small:true}
                        Txt {
                            anchors.horizontalCenter:parent.horizontalCenter;mono:true;strong:true;font.pixelSize:18
                            text:lab.hex((sumCard.index||lab.replaced?lab.header.checksum:lab.header.original)||0)
                            color:lab.changed&&!lab.replaced?Theme.red:Theme.green
                        }
                    }
                }
            }
        }
        Txt {
            width:parent.width;wrapMode:Text.Wrap;lineHeight:1.16
            text:lab.replaced?"Новая сумма соответствует заголовку. Она проверяет только заголовок IPv4. Содержимое пакета ей не видно.":
                lab.header.accepted?"Получатель повторяет вычисление. Пока адрес прежний, значения совпадают.":
                "В адресе 00001000 стало 00001001. Старая сумма осталась на месте. Получатель отбросит такой пакет."
        }
        Btn {objectName:"updateChecksum";text:"Обновить сумму у отправителя";enabled:lab.changed&&!lab.replaced;outline:true;onClicked:lab.replaced=true}
    }
    Column {
        visible:lab.entry==="l5";width:parent.width;spacing:12
        Txt {text:"Передача альбома   ·   "+lab.progress+" из 4";strong:true}
        RowLayout {
            width:parent.width;spacing:6
            Repeater {
                model:4
                delegate:Rectangle {
                    id:partCard
                    required property int index
                    readonly property bool received:index<lab.progress
                    implicitHeight:56;Layout.preferredWidth:1;Layout.fillWidth:true;radius:6
                    color:received?Theme.tint:Theme.paper;border.color:received?Theme.accent:Theme.edge
                    Behavior on color {enabled:Theme.motion;ColorAnimation{duration:180}}
                    Txt {anchors.centerIn:parent;text:"Часть "+(partCard.index+1)+(partCard.received?"  ✓":"");color:partCard.received?Theme.accent:Theme.sub}
                }
            }
        }
        Txt {
            width:parent.width;wrapMode:Text.Wrap;lineHeight:1.13
            text:!lab.connected?"Связь прервалась. Обе стороны сохранили номер сеанса и последней принятой части.":
                lab.resumed?"Приложение узнало сеанс и сохранило первые две части. Такое восстановление должно поддерживаться обеими сторонами.":
                "Начат другой сеанс. Получатель ждёт всё с начала. Сравните с возобновлением прежнего сеанса."
        }
        Row {
            spacing:8
            Btn {objectName:"sessionNew";text:"Новый сеанс";outline:true;visible:!lab.connected;onClicked:{lab.resumed=false;lab.progress=0;lab.connected=true}}
            Btn {objectName:"sessionResume";text:"Возобновить";outline:true;visible:!lab.connected;onClicked:{lab.resumed=true;lab.connected=true}}
            Btn {objectName:"sessionNext";text:lab.progress<4?"Передать часть "+(lab.progress+1):"Передача завершена";primary:true;visible:lab.connected;enabled:lab.progress<4;onClicked:++lab.progress}
        }
    }
    Column {
        visible:lab.entry==="l6";width:parent.width;spacing:12
        Txt {text:"Один и тот же набор байтов";strong:true}
        RowLayout {
            width:parent.width;spacing:8
            Repeater {
                model:["D0 9A","D0 9E","D0 A2"]
                delegate:Rectangle {
                    id:letterCard
                    required property string modelData
                    required property int index
                    Layout.fillWidth:true;Layout.preferredWidth:1;implicitHeight:84;radius:6;color:Theme.paper
                    Column {
                        anchors.centerIn:parent;spacing:6
                        Txt {text:letterCard.modelData;mono:true;small:true;muted:true}
                        Txt {
                            anchors.horizontalCenter:parent.horizontalCenter;font.pixelSize:22;strong:true
                            text:lab.decoder<0?"?":lab.decoder===1?"КОТ"[letterCard.index]:["Рљ","Рћ","Рў"][letterCard.index]
                            color:lab.decoder===1?Theme.green:Theme.ink
                        }
                    }
                }
            }
        }
        Row {
            spacing:8
            Btn {objectName:"decodeLegacy";active:lab.decoder===0;outline:true;text:"Windows-1251";onClicked:lab.decoder=0}
            Btn {objectName:"decodeUtf8";active:lab.decoder===1;outline:true;text:"UTF-8";onClicked:lab.decoder=1}
        }
        Txt {
            text:lab.decoder===1?"В UTF-8 на каждую из этих букв приходится по два байта. Шесть байтов снова стали тремя буквами.":
                lab.decoder===0?"Программа прочитала каждый байт как отдельную букву. Данные дошли, но стороны по-разному понимают их формат.":
                "Получатель должен знать, как превратить байты в буквы. Сравните две кодировки."
            width:parent.width;wrapMode:Text.Wrap;lineHeight:1.16
        }
    }
}
