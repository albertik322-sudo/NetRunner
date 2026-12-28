    void labelled(const uint8_t* p,size_t n){
        protocol="MPLS";
        auto packet=mpls::Packet::parse(p,n);
        if(!packet){summary="Повреждён стек меток";return;}
        QStringList labels,lines;
        int i=0;
        for(auto& l:packet->labels){
            ++i;labels<<number(l.value);
            if(full)lines<<number(l.value)+"    TC "+number(l.tc)+"    TTL "+number(l.ttl)+
                (i==int(packet->labels.size())?"    S 1":"    S 0");
        }
        auto top=labels.join("  /  ");summary=top+"   ·   TTL "+number(packet->labels.front().ttl);
        if(!full)return;
        layer("2.5 · MPLS",lines.join("\n"),labels.size()>1?
            "Верхняя метка ведёт через магистраль. После её снятия видна следующая метка. На последней стоит бит S. В примере она выбирает таблицу клиента.":
            "Узел ищет верхнюю метку в LFIB. Он может заменить её, снять перед передачей или направить внутренний пакет в выбранную VRF.");
        auto saved=summary;
        ip4(packet->payload.data(),packet->payload.size());
        protocol="MPLS";summary=saved;
    }
    void distribution(const uint8_t* p,size_t n,bool tcp){
        protocol="LDP";
        QStringList names,rows;
        while(n){
            std::vector<ldp::Message> messages;
            auto size=ldp::Message::pduSize(p,n);
            if(size<=0||size_t(size)>n||!ldp::Message::decode(p,size,messages)){
                names<<(tcp?"Фрагмент потока LDP":"Ошибка формата LDP");break;
            }
            p+=size;n-=size;
            for(auto& msg:messages){
                auto what=qs(msg.name()),info=what;
                if(msg.type==ldp::Hello||msg.type==ldp::Init)info+="   ·   "+number(msg.hold)+" с";
                if(msg.type==ldp::Mapping||msg.type==ldp::Withdraw||msg.type==ldp::Release)info+="    "+qs(msg.prefix.str());
                if(msg.type==ldp::Notification){
                    auto code=msg.status&0x3fffffffU;
                    info+=QString(msg.status&0x80000000U?" · остановка ":" · предупреждение ")+hexNum(code);
                    if(code==9)info+=" · истёк срок Hello";
                    if(code==20)info+=" · истёк срок KeepAlive";
                    if(code==10)info+=" · завершение сеанса";
                }
                if(msg.labelPresent)info+=" → "+number(msg.label)+(msg.label==3?" (PHP)":"");
                if(!msg.addresses.empty())for(auto ip:msg.addresses)info+="   "+ipText(ip);
                names<<info;
                if(full&&rows.size()<12)rows<<ipText(msg.router)+":0    #"+number(msg.id)+"\n"+info;
            }
        }
        summary=names.value(0);
        if(names.size()>1)summary+="    +"+number(names.size()-1);
        if(full)layer("7 · LDP",rows.isEmpty()?summary:rows.join("\n"),tcp?
            "Соседи обмениваются метками по TCP. Для каждой сети выбирается метка от следующего узла. Значение 3 просит снять метку за один шаг до выхода.":
            "Приветствие UDP на адрес 224.0.0.2 ищет соседей только на этой линии. После знакомства маршрутизаторы открывают соединение TCP на порту 646.");
    }
