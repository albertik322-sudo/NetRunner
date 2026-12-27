import QtQuick
import QtQuick.Layouts

Item {
    id:lab
    objectName:"subnetLab"
    required property var app
    readonly property bool office:sim.practiceId===30
    readonly property bool compact:height<552
    readonly property var choices:office?[28,27,26]:[25,24]
    property int chosen:choices[0]
    readonly property var prefix:office?"192.168.9.":"192.168.7."
    readonly property var home:sim.calculate(prefix+(office?"1":"10"),String(chosen))
    readonly property var other:sim.calculate(prefix+"200",String(chosen))
    readonly property int places:Number(home.hosts)
    readonly property bool same:home.network===other.network
    readonly property bool match:office?places>=25&&Number(sim.calculate(prefix+"1",String(chosen+1)).hosts)<25:same
    function tail(ip){return "."+String(ip).split(".").pop()}
    function done(){
        if(match)app.learning.earned(app.study.index)
        const goal=app.study.index+1
        const owner=app
        owner.closeModal()
        owner.study.visit(goal)
        owner.study.act()
    }
    Column {
        id:intro;width:parent.width;spacing:lab.compact?9:15
        Para {
            text:lab.office?"Какая сеть вместит 24 ПК и один шлюз?":"Считает ли ПК1 второй компьютер своим соседом?"
            font.pixelSize:21;strong:true;muted:false
        }
        Para {
            text:lab.office?"Каждый квадрат — адрес. Для устройств нужно 25 адресов. Два крайних адреса служебные. Переключайте префикс, чтобы найти самый маленький подходящий вариант.":"Префикс задаёт границу сети. В примере на шкале последние числа адресов у ПК1 и ПК2 — 10 и 200. Меняйте префикс и следите, входит ли ПК2 в сеть первого компьютера."
            font.pixelSize:15
        }
        RowLayout {
            width:parent.width;spacing:8
            Repeater {
                model:lab.choices
                delegate:Btn {
                    required property int modelData
                    text:"/"+modelData;objectName:"prefix"+modelData
                    outline:true;active:lab.chosen===modelData;Layout.preferredWidth:82
                    help:"Показать сеть с префиксом "+modelData
                    Accessible.role:Accessible.RadioButton;Accessible.checked:active
                    onClicked:lab.chosen=modelData
                }
            }
            Item {Layout.fillWidth:true}
            Txt {text:"Сеть ПК1";muted:true;visible:!lab.office}
            Txt {text:lab.home.network;mono:true;strong:true;font.pixelSize:17}
        }
    }
    Item {
        id:graph
        anchors {top:intro.bottom;bottom:result.top;left:parent.left;right:parent.right}
        Item {
            visible:!lab.office
            anchors.centerIn:parent;width:parent.width-60;height:140
            Rectangle {
                id:track
                width:parent.width;y:60;height:37;color:Theme.desk;radius:5;border.color:Theme.edge
                Rectangle {
                    id:span
                    width:parent.width*(lab.places+2)/256;height:parent.height
                    color:Theme.success;radius:5;border.color:Theme.green
                    Behavior on width {enabled:Theme.motion;NumberAnimation {duration:255;easing.type:Easing.OutCubic}}
                    Txt {text:"Сеть ПК1";anchors.centerIn:parent;strong:true;color:Theme.green}
                }
                Txt {visible:!lab.same;x:parent.width*.64-width/2;anchors.verticalCenter:parent.verticalCenter;muted:true;text:"За границей"}
                Repeater {
                    model:[10,200]
                    delegate:Item {
                        id:pin
                        required property int modelData
                        required property int index
                        readonly property color ink:index===0||lab.same?Theme.green:Theme.accent
                        x:Math.round((modelData+.5)*track.width/256)
                        Rectangle {y:-17;width:2;x:-1;height:23;color:pin.ink}
                        Rectangle {y:-3;width:10;height:10;radius:5;x:-5;color:pin.ink}
                        Row {
                            y:-54;spacing:9;x:pin.index===0?-25:-width/2
                            Glyph {symbol:"desktop";ink:pin.ink;size:25}
                            Txt {text:"ПК"+(pin.index+1);strong:true;anchors.verticalCenter:parent.verticalCenter}
                            Txt {text:lab.prefix+pin.modelData;mono:true;anchors.verticalCenter:parent.verticalCenter;font.pixelSize:16}
                        }
                    }
                }
                Repeater {
                    model:[0,127,128,255]
                    delegate:Txt {
                        required property int modelData
                        required property int index
                        visible:!lab.same||index===0||index===3
                        x:index===0?0:index===3?track.width-width:track.width*.5+(index===1?-width-8:8)
                        y:47;mono:true;text:"."+modelData;muted:true
                    }
                }
            }
        }
        Column {
            anchors.centerIn:parent;width:parent.width
            visible:lab.office;spacing:lab.compact?8:12
            Grid {
                id:placeGrid;width:parent.width;columns:16;spacing:5
                Repeater {
                    model:64
                    delegate:Rectangle {
                        required property int index
                        readonly property bool inRange:index<=lab.places+1
                        readonly property bool hovered:cellHover.hovered
                        readonly property bool service:!index||index===lab.places+1
                        width:Math.floor((placeGrid.width-15*placeGrid.spacing)/16);height:lab.compact?26:33
                        radius:3;color:!inRange?Theme.desk:service?Theme.tint:index===1?Theme.navy:Theme.success
                        border.color:index===1?Theme.sub:"transparent"
                        Txt {
                            anchors.centerIn:parent;mono:true;small:true
                            color:!parent.inRange?Theme.sub:parent.service?Theme.accent:parent.index===1?"white":Theme.green
                            text:parent.inRange?"."+parent.index:"–"
                        }
                        HoverHandler {id:cellHover;blocking:false;onHoveredChanged:Theme.explainHover(parent,!parent.inRange?"За границей этой сети":
                            lab.prefix+parent.index+"   ·   "+(!parent.index?"Адрес сети":parent.service?"Обращение ко всем":parent.index===1?"Шлюз":"Место для ПК"))}
                    }
                }
            }
            RowLayout {
                width:parent.width
                Txt {text:"Сеть  .0";strong:true;color:Theme.accent}
                Item {Layout.fillWidth:true}
                Txt {text:"Шлюз  .1";strong:true}
                Item {Layout.fillWidth:true}
                Txt {text:"Для ПК   .2 – "+lab.tail(lab.home.last);strong:true;color:Theme.green}
                Item {Layout.fillWidth:true}
                Txt {text:"Для всех  "+lab.tail(lab.home.broadcast);strong:true;color:Theme.accent}
            }
        }
    }
    Column {
        id:result;width:parent.width;anchors.bottom:parent.bottom;spacing:lab.compact?10:17
        Rule {}
        Para {
            objectName:"subnetConclusion";font.pixelSize:18;strong:true
            color:lab.match?Theme.green:Theme.ink
            text:lab.office?(lab.places+" мест для устройств. "+(lab.match?"Хватает и остаётся ещё 5.":lab.places<25?"Не хватает ещё "+(25-lab.places)+".":"Хватает, но можно взять сеть поменьше.")):
                lab.same?"Оба адреса в одной сети":"ПК2 за границей сети ПК1"
        }
        Para {
            font.pixelSize:15
            text:lab.office?(lab.match?"Шлюз занимает одно место. У компьютеров остаётся 29 мест. Подойдёт любой свободный адрес в рассчитанной подсети шлюза.":lab.places<25?"В этом блоке 16 адресов. Крайние .0 и .15 предназначены для самой сети и для обращения ко всем. Попробуйте /27.":"Здесь 64 адреса. Нужен самый маленький подходящий блок. Попробуйте сравнить с /27."):
                "Адреса для устройств — от "+lab.home.first+" до "+lab.home.last+". "+(lab.same?"Адрес .200 входит в этот промежуток. На своей схеме можно поменять префикс или адреса обоих ПК.":"Адрес .200 больше .126. Напрямую ПК1 до него не доберётся. Попробуйте /24.")
        }
        RowLayout{
            width:parent.width
            Btn {symbol:"arrow-left";text:"К заданию";onClicked:lab.app.closeModal()}
            Item {Layout.fillWidth:true}
            Txt {text:"На схеме пока ничего не изменилось";muted:true;small:true}
            Item {Layout.fillWidth:true}
            Btn {
                primary:true;objectName:"subnetNext";symbol:"arrow-right"
                text:lab.match?"К настройке ПК1":"Попробовать /"+(lab.office?27:24)
                onClicked:if(lab.match)lab.done();else lab.chosen=lab.office?27:24
            }
        }
    }
}
