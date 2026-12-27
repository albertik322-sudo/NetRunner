import QtQuick
import QtQuick.Layouts

Column {
    id:panel
    required property var app
    required property var lineData
    readonly property int lineId:lineData.id||0
    readonly property real metres:Number(lineData.length||0)
    readonly property bool fixed:!!lineData.fixed
    readonly property bool overLimit:metres>100
    readonly property var a:app.board.nodes[lineData.a]||({})
    readonly property var b:app.board.nodes[lineData.b]||({})
    readonly property bool direct:Theme.hosts.includes(a.type)&&Theme.hosts.includes(b.type)&&!!a.ip&&!!b.ip
    property bool editing:false
    onLineIdChanged:editing=false
    spacing:7
    RowLayout {
        width:parent.width
        Txt {text:Theme.distanceLabel(panel.metres);font.pixelSize:20;strong:true;color:panel.overLimit?Theme.amber:Theme.accent}
        Txt {text:(panel.lineData.speed||0)+" Мбит/с";muted:true;Layout.fillWidth:true;small:true}
        Btn {
            objectName:"editCableLength";compact:true;active:panel.editing;symbol:"pencil-simple"
            text:panel.fixed?"Вручную":"По схеме"
            help:"Изменить длину кабеля или вернуть расчёт по схеме"
            onClicked:{
                panel.editing=!panel.editing
                if(panel.editing){
                    distance.text=String(Math.min(100,Math.max(1,Math.round(panel.metres*100)/100))).replace(".",",")
                    distance.forceActiveFocus();distance.selectAll()
                }
            }
        }
    }
    Column {
        visible:panel.editing;width:parent.width;spacing:7
        RowLayout {
            width:parent.width
            Field {
                id:distance;objectName:"editMetres";Layout.fillWidth:true;Layout.preferredWidth:76
                maximumLength:8;help:"Длина кабеля в метрах от 1 до 100. Например, 12,5"
                Keys.onEscapePressed:panel.editing=false
                onAccepted:pin.clicked()
            }
            Txt {text:"м"}
            Btn {id:pin;objectName:"pinLength";text:"Закрепить";compact:true;primary:true
                onClicked:if(sim.setCableLength(panel.lineId,true,Number(distance.text.replace(",","."))))panel.editing=false}
        }
        Btn {width:parent.width;visible:panel.fixed;objectName:"measureLength";outline:true;compact:true;text:"Вернуть длину по схеме"
            onClicked:if(sim.setCableLength(panel.lineId,false))panel.editing=false}
        Para {small:true;text:"Закрепите длину от 1 до 100 м, чтобы менять расположение устройств без изменения задержки."}
    }
    Para {
        objectName:"lineDelay";small:true;muted:false
        text:"Сигнал в одну сторону "+Theme.nsLabel(panel.lineData.propagationNs)+
             "  ·  туда и обратно "+Theme.nsLabel(2*panel.lineData.propagationNs)
    }
    Para {
        small:true;visible:panel.overLimit||panel.fixed
        color:panel.overLimit?Theme.amber:Theme.sub
        text:panel.overLimit?"Для витой пары обычно допустимо до 100 м. Здесь линия идеальная. В реальной сети добавьте коммутатор или оптику.":"Длина закреплена и не меняется при переносе устройств."
    }
    Btn {
        visible:panel.direct&&!panel.lineData.cut
        width:parent.width;objectName:"pingCable";compact:true;outline:true;symbol:"pulse"
        text:"Измерить ping"
        help:"Проверить время от отправки до ответа. Кроме пути сигнала, ping учитывает передачу кадров и ожидание порта. Первый запрос может включать поиск адреса по ARP."
        onClicked:app.sendProbe(panel.a.id,panel.b.id,false,panel.lineData.pb)
    }
}
