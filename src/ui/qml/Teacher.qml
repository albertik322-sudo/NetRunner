import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Dialogs
import QtCore
ColumnLayout {
    id:teacher
    required property var app
    property var rules:sim.lesson.rules?sim.lesson.rules.slice():[]
    property var kinds:[
        ["ping","Есть ответ на ping","Номер второго ПК или сервера"],
        ["deny","Нет ответа на ping","Номер второго ПК или сервера"],
        ["link","Прямой кабель","Номер второго устройства"],
        ["inSubnet","Свободный адрес из подсети","192.168.1.0/24"],
        ["ip","IPv4 узла","192.168.10.11/24"],
        ["gateway","Основной шлюз","192.168.10.1"],
        ["dhcp","Получена аренда DHCP",""],
        ["vlan","Access VLAN","20","Fa0/1"],
        ["trunk","Порт Trunk","","Gi0/1"],
        ["interface","IPv4 активного порта","10.0.0.1/24","Gi0/0"],
        ["staticPath","Статический путь к узлу","10.0.2.10/32"],
        ["vlanGateway","Шлюз VLAN с тегом 802.1Q","10.0.1.1/24","10"],
        ["route","Статический маршрут","10.0.2.0/24"],
        ["dns","Ответ DNS","lab.local 192.168.20.10"],
        ["http","Ответ HTTP 200","lab.local"],
        ["ospf","Маршрут OSPF","10.0.2.0/24"],
        ["eigrp","Маршрут EIGRP","10.0.2.0/24"],
        ["eigrpReserve","Резерв EIGRP после обрыва","Номер второго ПК или сервера"],
        ["rip","Маршрут RIP","10.0.2.0/24"],
        ["nat","Есть трансляция PAT",""],
        ["secureWifi","Подключение по WPA2","Имя сети SSID"],
        ["wifi","Подключение к Wi-Fi","Имя сети SSID"],
        ["signal","Уровень Wi-Fi не ниже","-70 дБм, введите только число"],
        ["clear","Нет пересечений каналов","24, 50 или 60 для 2,4, 5 или 6 ГГц"],
        ["band","Диапазон и канал","24 6 или 50 36"],
        ["ntp","Синхронизация NTP","Номер сервера"],
        ["syslog","Доставка Syslog","Номер сервера"],
        ["file","Копия файла TFTP","2 plan.txt"],
        ["root","Корневой мост STP",""],
        ["loopGuard","Резервная линия STP",""],
        ["blocked","Блокировка порта STP","","Fa0/2"],
        ["rapid","Быстрое схождение STP",""],
        ["lacp","Две активных линии LACP","Номер группы"],
        ["failover","Ping после обрыва канала","Номер второго ПК или сервера"],
        ["dynamic","Транк согласован через DTP","","Gi0/1"],
        ["vtp","VLAN на клиенте VTP","42"],
        ["relay","DHCP Relay","10.0.1.10","Gi0/0"],
        ["abr","Две области OSPF","0 1"],
        ["aclDrop","Отказ ICMP по ACL","Номер второго ПК или сервера"],
        ["fixed","Положение узла","180 -40"],
        ["obstacle","Сохранена преграда","brick"],
        ["power","Питание включено",""]
    ]
    property var kind:kinds[checkType.currentIndex]||[]
    property int editing:-1
    spacing:12
    function addRule(){
        if(source.currentIndex<0||!sim.devices[source.currentIndex])return
        let d=sim.devices[source.currentIndex]
        let rule={type:kind[0],id:d.id,value:kind[2]?value.text.trim():"",port:kind[3]?port.text.trim():"",hint:hint.text.trim(),label:label.text.trim()||d.name+" · "+kind[1]}
        let items=rules.slice()
        if(editing>=0)items[editing]=rule
        else items.push(rule)
        editing=-1;rules=items;label.clear();hint.text="";value.clear();port.clear()
    }
    function editRule(i){
        let r=rules[i];editing=i
        checkType.currentIndex=kinds.findIndex(k=>k[0]===r.type)
        source.currentIndex=sim.devices.findIndex(d=>d.id===r.id)
        port.text=r.port||"";value.text=r.value||"";hint.text=r.hint||"";label.text=r.label||""
    }
    FileDialog {
        id:referenceFile;title:"Выберите готовое решение";nameFilters:["Схема NetRunner (*.ntt)"]
        options:FileDialog.DontUseNativeDialog;currentFolder:StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        onAccepted:{
            let found=sim.inferChecks(selectedFile)
            if(!found.length)return
            let combined=teacher.rules.slice()
            for(let f of found){
                if(combined.length>=32)break
                if(!combined.some(r=>r.type===f.type&&r.id===f.id&&r.port===f.port&&r.value===f.value))combined.push(f)
            }
            teacher.rules=combined
        }
    }
    RowLayout{
        Layout.fillWidth:true;spacing:16
        Para {Layout.fillWidth:true;text:"Текущая схема станет исходной. Загрузите решённую копию для подбора проверок или добавьте их вручную."}
        Btn {compact:true;text:"Из эталона .ntt";symbol:"folder-open";outline:true;onClicked:referenceFile.open();help:"Сравнить номера устройств, кабели, адреса, шлюзы, VLAN и маршруты. Эталон останется отдельным файлом."}
    }
    RowLayout{
        Layout.fillWidth:true;Layout.fillHeight:true;spacing:20
        ColumnLayout {
            Layout.fillHeight:true;Layout.fillWidth:true;spacing:9
            Txt {text:"Цель работы";strong:true}
            Field {id:goal;Layout.fillWidth:true;placeholderText:"Что должен сделать ученик?";text:sim.lesson.goal||""}
            Memo {id:theory;Layout.fillWidth:true;Layout.preferredHeight:80;placeholderText:"Теория или вводные данные";text:sim.lesson.theory||""}
            RowLayout {
                Layout.fillWidth:true
                Choice {id:level;model:app.levels.slice(1);currentIndex:Math.max(0,(sim.lesson.level||1)-1);Layout.preferredWidth:154}
                Item {Layout.fillWidth:true}
                Txt {text:"Подсказка";muted:true;small:true}
                Choice {id:cost;model:["0 б.","1 б.","2 б.","3 б.","4 б.","5 б."];currentIndex:Math.min(5,sim.lesson.hintPrice||0);Layout.preferredWidth:80}
            }
            Txt {text:"Проверки  ·  "+teacher.rules.length;strong:true}
            ListView {
                Layout.fillWidth:true;Layout.fillHeight:true;clip:true;model:teacher.rules
                boundsBehavior:Flickable.StopAtBounds;ScrollBar.vertical:ScrollBar {}
                delegate:Rectangle {
                    id:row
                    required property var modelData
                    required property int index
                    width:ListView.view.width-6;height:Math.max(58,itemName.height+18)
                    color:teacher.editing===index?Theme.tint:Theme.paper
                    Rule {}
                    RowLayout {
                        anchors.fill:parent;anchors.leftMargin:4;anchors.rightMargin:4
                        Txt {text:row.index+1;strong:true;muted:true}
                        Para {id:itemName;Layout.fillWidth:true;text:row.modelData.label;muted:false}
                        Btn {symbol:"pencil-simple";help:"Изменить условие";compact:true;onClicked:teacher.editRule(row.index)}
                        Btn {symbol:"trash";danger:true;compact:true;help:"Удалить условие";onClicked:{teacher.rules=teacher.rules.filter((v,j)=>j!==row.index);teacher.editing=-1}}
                    }
                }
                Para {visible:parent.count===0;text:"Добавьте условие справа. Каждое условие имеет одинаковый вес."}
            }
        }
        Rectangle {Layout.fillHeight:true;implicitWidth:1;color:Theme.edge}
        ColumnLayout{
            Layout.fillHeight:true;Layout.preferredWidth:355;spacing:8
            Txt {text:teacher.editing>=0?"Изменить условие":"Новое условие";strong:true}
            Choice {id:source;Layout.fillWidth:true;model:sim.devices.map(d=>"№ "+d.id+"   ·   "+d.name);Accessible.name:"Устройство";help:currentText}
            Choice {id:checkType;Layout.fillWidth:true;model:teacher.kinds.map(k=>k[1]);Accessible.name:"Тип проверки"}
            GridLayout {
                Layout.fillWidth:true;columns:2;rowSpacing:8;columnSpacing:10
                Txt {id:portLabel;visible:port.visible;text:teacher.kind[0]==="vlanGateway"?"VLAN":"Порт";small:true;muted:true}
                Field {
                    id:port;Layout.fillWidth:true;visible:!!teacher.kind[3]
                    placeholderText:"Например "+(teacher.kind[3]||"")
                    help:portLabel.text+" · "+placeholderText
                }
                Txt {visible:value.visible;text:"Значение";small:true;muted:true}
                Field {
                    id:value;Layout.fillWidth:true;visible:!!teacher.kind[2]
                    placeholderText:teacher.kind[2]||"";help:checkType.currentText+" · "+placeholderText
                }
                Txt {text:"Шаг";small:true;muted:true}
                Field {id:label;Layout.fillWidth:true;placeholderText:"Текст шага для ученика"}
                Txt {text:"Подсказка";small:true;muted:true;Layout.alignment:Qt.AlignTop;Layout.topMargin:10}
                Memo {id:hint;Layout.fillWidth:true;Layout.preferredHeight:76;placeholderText:"Подсказка к этому шагу"}
            }
            Btn {text:teacher.editing>=0?"Обновить условие":"Добавить условие";symbol:"plus";outline:true;Layout.fillWidth:true;enabled:source.currentIndex>=0&&(!value.visible||value.text.trim().length>0)&&(!port.visible||port.text.trim().length>0);onClicked:teacher.addRule()}
            Item {Layout.fillHeight:true}
        }
    }
    Rule {Layout.fillWidth:true}
    RowLayout {
        Layout.fillWidth:true
        Btn {text:"Убрать задание";danger:true;visible:!!sim.lesson.goal;onClicked:{sim.assign({});app.clearPick();app.closeModal()}}
        Item {Layout.fillWidth:true}
        Btn {text:"Отмена";onClicked:app.closeModal()}
        Btn {text:"Применить к схеме";primary:true;enabled:!!goal.text.trim()&&teacher.rules.length>0&&teacher.editing<0
            onClicked:if(sim.assign({goal:goal.text.trim(),theory:theory.text,rules:teacher.rules,level:level.currentIndex+1,hintPrice:cost.currentIndex})){app.clearPick();app.closeModal();app.message("Задание добавлено. Сохраните схему как .ntt.")}
        }
    }
}
