// Called after the real TCP/UDP header has been displayed. A capture
// can start halfway through a stream, so never guess a JSON boundary.
void performance(const uint8_t* p,size_t n,bool tcp){
    if(!n)return;
    QString fields,why;
    if(!tcp){
        if(n==4&&(rd32(p)==0x39383736||rd32(p)==0x36373839)){
            summary=rd32(p)==0x39383736?"Проверка UDP 5201":"Порт UDP доступен";
            why="TCP уже согласовал тест. Отдельная пара датаграмм проверяет путь для UDP, в том числе через NAT.";
        }else if(n>=128&&n<=8192&&rd32(p+4)<1000000&&rd32(p+8)>0&&rd32(p+8)<=100000){
            summary="UDP №"+number(rd32(p+8))+" · "+number(n)+" байт";
            if(full){
                fields="Метка отправки "+number(rd32(p))+","+QString::number(rd32(p+4)).rightJustified(6,'0')+" с";
                why="Номер помогает заметить потери, дубликаты и изменение порядка. Получатель сравнивает время в пути у соседних датаграмм и вычисляет джиттер.";
            }
        }else return;
    }else if(n==perf::wire::cookieSize&&perf::wire::validCookie(std::string((const char*)p,n))){
        summary="Идентификатор измерения";
        why="Клиент отправляет одинаковые 37 байт в управляющем соединении и во втором потоке TCP. Сервер связывает их с одним измерением.";
    }else if(n<5&&*perf::wire::name(*p)){
        QStringList states;
        for(size_t i=0;i<n;++i){
            auto stage=perf::wire::name(p[i]);
            if(!*stage)return;
            states<<stage;
        }
        summary=states.join(" → ");
        why="Этот байт меняет этап измерения. Клиент и сервер согласуют настройки, открывают поток данных и обмениваются результатами по TCP.";
    }else if(n>4&&rd32(p)>0&&rd32(p)<=perf::wire::limit&&rd32(p)<=n-4&&p[4]=='{'){
        auto length=rd32(p);
        auto json=std::string((const char*)p+4,length);
        perf::Config c;perf::Report r;
        if(perf::wire::parameters(json,c)){
            summary=QString("Параметры · ")+(c.udp?"UDP":"TCP")+(c.reverse?" · обратно":"");
            fields=(c.seconds?number(c.seconds)+" с":number(c.bytes)+" байт")+"    Блок "+number(c.block);
            if(c.rate)fields+="    "+number(c.rate)+" бит/с";
            if(!c.udp)fields+=c.cubic?"    CUBIC":"    NewReno";
            if(c.dscp)fields+="    DSCP "+number(c.dscp);
            why="Первые четыре байта содержат длину JSON. Из этого сообщения сервер узнаёт, какой поток открыть и кто будет передавать данные.";
        }else if(perf::wire::results(json,r)){
            summary="Итоги · "+number(r.bytes)+" байт";
            fields="Скорость "+QString::number(r.mbps(),'f',3)+" Мбит/с";
            if(r.packets)fields+="    Датаграмм "+number(r.packets)+"    Джиттер "+QString::number(r.jitter,'f',3)+" мс";
            if(n>4+length&&p[4+length]==perf::Display)fields+="\nDISPLAY_RESULTS";
            why="Оба конца сообщают свои измерения. Сравните отправленный и принятый объём, чтобы увидеть потери UDP.";
        }else return;
    }else if(p[0]=='n'&&p[n-1]=='n'){
        summary="Поток TCP · "+number(n)+" байт";
        why="Второе соединение передаёт нагрузку. Подтверждения и повторы занимают канал, но повторно доставленные байты не увеличивают полезную скорость.";
    }else return;
    protocol="iPerf3";
    if(full)layer("7 · iPerf3",summary+(fields.isEmpty()?QString():"\n"+fields),why);
}
