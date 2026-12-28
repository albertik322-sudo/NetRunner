#pragma once
#include "Network.h"

// Only offer to replace a simple source selector that names exactly the
// *outside* subnet. A non-local ACL can be intentional (routed customers).
inline Map patAdvice(const Router& router){
    if(router.natPort<0||router.natInside.size()!=1||router.natOutside.size()!=1||
        !router.natOutside.count(router.natPort))return {};
    const int entry=router.findAcl(router.natList);
    if(entry<0)return {};
    const auto& list=router.acls.at(entry);
    if(list.extended||list.entries.size()!=1)return {};
    const auto& rule=list.entries.front();
    const int i=*router.natInside.begin(),o=router.natPort;
    const auto& lan=router.ifaces[i];
    const auto& outside=router.ifaces[o];
    if(!rule.permit||!rule.remark.empty()||!lan.ip.v||!outside.ip.v||
       lan.prefixLen<1||lan.prefixLen>30||outside.prefixLen<1||outside.prefixLen>30||
       ~rule.srcWild.v!=outside.mask.v||((rule.src.v^outside.ip.v)&outside.mask.v)||
       !((outside.ip.v^lan.ip.v)&(outside.mask.v&lan.mask.v)))return {};
    auto prefix=[](const auto& nic){
        return ipText(Ipv4(nic.ip.v&nic.mask.v))+"/"+QString::number(nic.prefixLen);
    };
    const auto insidePort=qs(router.ports[i]->name),outsidePort=qs(router.ports[o]->name);
    const auto network=prefix(lan),old=prefix(outside),acl=qs(router.natList);
    return {{"inside",insidePort},{"outside",outsidePort},{"network",network},{"previous",old},{"acl",acl},
            {"guard",QStringList{acl,old,network,insidePort,outsidePort}.join('|')},
            {"message","Список "+acl+" выбирает адреса внешней сети "+old+". На "+insidePort+
                " подключена сеть "+network+". Её пакеты уходят без подмены адреса."}};
}
