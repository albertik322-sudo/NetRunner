#include "Bridge.h"
#include <QFile>
#include <QJsonObject>
#include <QSet>

bool Bridge::inspectPacket(int serial){
    const auto* entry=record(serial);
    if(!entry||net_->lesson.isEmpty())return false;
    auto rules=net_->lesson.value("rules").toList();
    auto seen=net_->lesson.value("inspected").toList();
    bool added=false;
    for(int i=0;i<rules.size();++i){
        auto m=rules.at(i).toMap();
        if(str(m,"type")!="inspect"||seen.contains(i)||str(m,"value")!=entry->protocol)continue;
        if(entry->a!=num(m,"id")&&entry->b!=num(m,"id"))continue;
        seen<<i;added=true;
    }
    if(!added)return false;
    net_->lesson["inspected"]=seen;
    dirty_=true;backupDue=true;
    emit changed();emit edited();
    return true;
}
bool Bridge::revealHint(int step){
    auto list=lesson().value("rules").toList();
    if(step<0||step>=list.size()||str(list.at(step).toMap(),"hint").isEmpty())return false;
    auto used=lesson().value("used").toList();
    if(used.contains(step))return true;
    used<<step;net_->lesson["used"]=used;
    dirty_=true;backupDue=true;scheduleDraft();emit changed();
    return true;
}
bool Bridge::exportTask(QUrl url){
    auto task=lesson();
    if(task.empty())return fail("Сначала добавьте задание к схеме.");
    auto doc=task.value("starter").toMap();
    if(doc.empty())doc=initial;
    task.remove("used");task.remove("inspected");doc["lesson"]=task;
    auto data=QJsonDocument::fromVariant(doc).toJson(QJsonDocument::Compact);
    if(data.size()>16*1024*1024)return fail("Задание превышает 16 МБ.");
    auto path=local(url);if(path.isEmpty())return fail("Выберите локальный файл.");
    if(!path.endsWith(".ntt",Qt::CaseInsensitive))path+=".ntt";
    if(!write(path,data))return false;
    emit notice("Исходная схема и условия сохранены в отдельный файл.");return true;
}
// Use device IDs shared by two revisions of the same network. Only checks
// supported by the grader are proposed. Never embed target configs or keys.
List Bridge::inferChecks(QUrl completed){
    QFile file(local(completed));
    if(!file.open(QIODevice::ReadOnly)||file.size()>16*1024*1024){fail("Не удалось прочитать эталонную схему до 16 МБ.");return {};}
    auto document=QJsonDocument::fromJson(file.readAll());
    Network target;
    if(!document.isObject()||!target.restore(document.object().toVariantMap())){
        fail("Эталон должен быть рабочей схемой .ntt.");return {};
    }
    List checks;
    auto suggest=[&](QString type,const Device& d,QString value,QString label,QString hint,QString port=""){
        if(checks.size()>=32)return;
        checks<<Map{{"type",type},{"id",d.id},{"value",value},{"label",d.name()+" · "+label},{"hint",hint},{"port",port}};
    };
    for(auto& [id,c]:target.cables){
        if(c.kind=="wifi"||!net_->get(c.a)||!net_->get(c.b))continue;
        bool exists=false;
        for(auto& [_,link]:net_->cables)if((link.a==c.a&&link.b==c.b)||(link.a==c.b&&link.b==c.a)){exists=true;break;}
        if(!exists)suggest("link",*net_->get(c.a),QString::number(c.b),"Соедините с "+net_->get(c.b)->name(),"Выберите инструмент «Кабель» и укажите оба устройства.");
    }
    for(auto& [id,d]:target.devices){
        auto start=net_->get(id);if(!start||start->type!=d.type)continue;
        if(!start->node->powered&&d.node->powered)suggest("power",*start,"","Включите питание","Откройте вкладку «Корпус».");
        if(auto h=d.host()){
            auto old=start->host();
            if(h->dhcpClientOn&&!old->dhcpClientOn)suggest("dhcp",*start,"","Получите аренду DHCP","Включите DHCP на вкладке IPv4 и проверьте доступность сервера.");
            if(!h->dhcpClientOn&&h->ip.v&&(h->ip!=old->ip||h->prefixLen!=old->prefixLen||old->dhcpClientOn)){
                QString subnet=ipText(h->ip)+"/"+QString::number(h->prefixLen);
                suggest("ip",*start,subnet,"Укажите "+subnet,"Откройте IPv4 и выберите ручную настройку.");
            }
            if(!h->dhcpClientOn&&h->gateway.v&&h->gateway!=old->gateway)
                suggest("gateway",*start,ipText(h->gateway),"Укажите шлюз "+ipText(h->gateway),"Проверьте адрес интерфейса ближайшего маршрутизатора.");
            if(d.radioClient()&&d.radio.enabled&&(!start->radio.enabled||start->radio.ssid!=d.radio.ssid))
                suggest("wifi",*start,d.radio.ssid,"Подключитесь к сети "+d.radio.ssid,"Откройте Wi-Fi на ноутбуке и выберите сеть.");
        }
        if(auto sw=d.sw();sw&&d.type=="switch"){
            for(auto& p:d.node->ports){
                auto old=start->node->port(p->name);
                if(!old)continue;
                auto& a=start->sw()->portCfg.at(old);auto& b=sw->portCfg.at(p.get());
                auto name=qs(p->name);
                if(b.mode==SwitchL2::PortMode::Trunk&&a.mode!=b.mode)
                    suggest("trunk",*start,"","Настройте транк "+name,"Выберите режим Trunk.",name);
                if(b.mode==SwitchL2::PortMode::Access&&(a.accessVlan!=b.accessVlan||a.mode!=b.mode)){
                    QString vlan=QString::number(b.accessVlan);
                    suggest("vlan",*start,vlan,"Назначьте "+name+" в VLAN "+vlan,"Выберите Access и введите номер VLAN.",name);
                }
            }
        }
        if(auto r=d.router()){
            for(size_t i=0;i<r->ports.size();++i){
                auto& p=r->ports[i];auto& cfg=r->ifaces[i];
                auto old=start->node->port(p->name);if(!cfg.ip.v||!p->up)continue;
                if(old&&old->up){
                    auto& original=start->router()->ifaces.at(start->router()->ifIndexOf(*old));
                    if(original.ip==cfg.ip&&original.prefixLen==cfg.prefixLen)continue;
                }
                auto value=ipText(cfg.ip)+"/"+QString::number(cfg.prefixLen);
                suggest("interface",*start,value,"Назначьте "+qs(p->name)+" адрес "+value,"Проверьте маску и включите порт.",qs(p->name));
            }
            for(auto& route:r->staticRoutes){
                bool known=false;
                for(auto& rt:start->router()->staticRoutes)if(rt.net==route.net&&rt.mask==route.mask)known=true;
                auto value=qs(route.net.str())+"/"+QString::number(route.prefixLen());
                if(!known)suggest("route",*start,value,"Добавьте маршрут в "+value,"В разделе «Маршруты» укажите доступный следующий узел.");
            }
        }
    }
    if(checks.empty())fail("Нет различий в поддерживаемых условиях. Выберите готовую копию этой схемы с теми же номерами устройств.");
    else if(checks.size()==32)emit notice("Предложены первые 32 условия. Уберите лишние проверки.");
    return checks;
}

