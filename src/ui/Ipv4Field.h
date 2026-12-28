#pragma once
#include <QString>
#include "Types.h"

inline QString ipv4FieldError(const QString& s,int prefix){
    auto ip=net::Ipv4::parse(s.toStdString());
    if(!ip||!ip->octet(0)||ip->octet(0)>=224||ip->octet(0)==127)
        return "Введите IPv4 узла, например 192.168.10.2.";
    uint32_t mask=net::maskBits(prefix);
    if(prefix<31 && (ip->v&~mask)==0)return "Это адрес сети. Выберите первый доступный адрес узла.";
    if(prefix<31 && (ip->v&~mask)==~mask)return "Это широковещательный адрес. Возьмите адрес на единицу меньше.";
    return {};
}
