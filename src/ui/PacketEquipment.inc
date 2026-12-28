        if(tcp&&n&&port(631)){
            protocol="IPP";
            bool request=dst==631;
            auto msg=QByteArray::fromRawData(reinterpret_cast<const char*>(p),int(n));
            auto boundary=msg.indexOf("\r\n\r\n");
            summary=request?"Запрос к принтеру":"Ответ принтера";
            auto info=QString("TCP 631    %1 Б").arg(n);
            if(boundary>=0&&size_t(boundary)+12<=n){
                auto data=p+boundary+4;
                auto status=rd16(data+2);
                info="IPP "+number(data[0])+"."+number(data[1])+"    ID "+number(rd32(data+4))+"\n"+
                     (request?"Код операции ":"Статус ")+hexNum(status)+"    "+number(n-boundary-4)+" Б";
                if(request)summary=status==2?"Печать · Print-Job":status==4?"Проверка · Validate-Job":
                    status==8?"Отмена · Cancel-Job":status==9?"Статус · Get-Job-Attributes":
                    status==11?"Очередь · Get-Printer-Attributes":"Запрос IPP";
                else summary=status>0xff?"IPP · запрос отклонён":"IPP · запрос выполнен";
            }else summary="IPP · часть сообщения";
            layer("7 · IPP",info,"Программа передаёт документ по HTTP в очереди печати. Идентификатор запроса связывает ответ с отправителем.");
            return;
        }
        if((tcp&&port(554)&&n)||(!tcp&&port(5060)&&n>=8)){
            protocol=tcp?"RTSP":"SIP";
            auto msg=QString::fromUtf8(reinterpret_cast<const char*>(p),qMin<size_t>(n,1500));
            summary=msg.section("\r\n",0,0).left(96);
            layer("7 · "+protocol,msg,tcp?"Клиент запрашивает описание камеры, согласует порты и запускает поток. Видео идёт отдельно по RTP.":
                  "Устройства договариваются о звонке. INVITE вызывает абонента, 200 OK и ACK подтверждают соединение. Голос передают отдельно по RTP.");
            return;
        }
        if(!tcp&&n>=8&&(port(4001)||port(5005)||port(5007))&&(p[0]>>6)==2&&(p[1]==200||p[1]==201)){
            protocol="RTCP";
            bool sender=p[1]==200;
            summary=sender?"SR · отчёт отправителя":"RR · отчёт получателя";
            auto info=summary+"\nSSRC "+hexNum(rd32(p+4));
            size_t start=sender?28:8;
            size_t bytes=(1u+rd16(p+2))*4;
            if(sender&&bytes>=28&&n>=bytes)
                info+="\nМетка RTP "+number(rd32(p+16))+"\nОтправлено "+number(rd32(p+20))+" пакетов, "+number(rd32(p+24))+" Б";
            if((p[0]&31)&&bytes>=start+24&&n>=bytes){
                auto r=p+start;auto lost=int(rd32(r+4)&0xffffffU);if(lost&0x800000)lost-=0x1000000;
                info+="\nИсточник "+hexNum(rd32(r))+"\nПотеряно всего "+QString::number(lost)+"    За интервал "+
                    QString::number(r[4]*100./256,'f',1)+" %\nПоследний номер "+number(rd32(r+8))+"\nДжиттер "+
                    QString::number(rd32(r+12)*1000./(port(4001)?8000:90000),'f',2)+" мс";
                auto xr=media::bufferReport(p,n,rd32(r));
                if(xr.valid){
                    auto ms=[](uint16_t val)->QString{return val==65535?"нет замера":val==65534?"> 65 533 мс":QString::number(val)+" мс";};
                    summary+=" · XR";
                    info+=QString("\nRTCP XR · буфер ")+(xr.adaptive?"с авторегулировкой":"с фиксированной задержкой")+
                        "\nНоминальная задержка "+ms(xr.nominal)+"    Максимум "+ms(xr.maximum);
                    if(xr.adaptive)info+="\nЗа интервал от "+ms(xr.low)+" до "+ms(xr.high);
                }
                if(rd32(r+16))info+="\nLSR "+hexNum(rd32(r+16))+"    DLSR "+QString::number(rd32(r+20)*1000./65536,'f',2)+" мс";
            }
            for(size_t offset=bytes;offset+4<=n;){
                auto size=(1u+rd16(p+offset+2))*4;
                if(offset+size>n)break;
                if(p[offset+1]==202&&size>=12&&p[offset+8]==1&&size>=10u+p[offset+9])
                    info+="\nSDES   "+QString::fromUtf8(reinterpret_cast<const char*>(p+offset+10),p[offset+9]);
                if(p[offset+1]==203){summary+=" · BYE";info+="\nBYE · конец сеанса";}
                offset+=size;
            }
            layer("7 · RTCP",info,"Участники обмениваются измерениями потока. Нерегулярное прибытие пакетов увеличивает джиттер, пропуски влияют на долю потерь.");
            return;
        }
        if(!tcp&&n>=12&&(port(4000)||port(5004)||port(5006))&&p[0]==0x80&&((p[1]&127)==0||(p[1]&127)==96)){
            protocol="RTP";
            bool sound=(p[1]&127)==0;
            summary=(sound?"Звук PCMU · ":"Видео RGB · ")+QString("SEQ ")+number(rd16(p+2));
            layer("7 · RTP",summary+"\nМетка времени "+number(rd32(p+4))+"    SSRC "+hexNum(rd32(p+8))+"\n"+
                  (sound?"160 отсчётов · 20 мс":QString("Строки кадра · ")+((p[1]&128)?"последний пакет":"продолжение")),
                  "Номер пакета помогает заметить потери и восстановить порядок. Метка времени указывает момент воспроизведения.");
            return;
        }
        if(!tcp&&port(5683)&&n>=4){
            auto m=coap::read(p,n);if(!m)return;
            protocol="CoAP";
            auto code=m->code;
            summary=code==1?"GET":code==3?"PUT":code==68?"2.04 Changed":code==69?"2.05 Content":
                !code?(m->type==coap::Reset?"RST":"ACK"):QString("%1.%2").arg(code>>5).arg(code&31,2,10,QChar('0'));
            if(!m->path.empty())summary+=" /"+qs(m->path);
            if(!m->payload.empty())summary+=" · "+qs(m->payload).left(32);
            auto type=m->type==coap::Con?"CON · нужно подтверждение":m->type==coap::Non?"NON · без подтверждения":
                m->type==coap::Ack?"ACK · подтверждение":"RST · сброс";
            auto fields=summary+"\n"+type+"\nID "+number(m->id);
            if(!m->token.empty())fields+="    Токен 0x"+QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(m->token.data()),int(m->token.size())).toHex());
            if(m->observe)fields+="\nObserve   "+number(*m->observe)+(code!=1?" · номер состояния":*m->observe?" · отписка":" · подписка");
            layer("7 · CoAP",fields,m->observe?
                  "Подписка позволяет датчику присылать изменения. Номер состояния отличает свежие показания от запоздалых.":
                  "GET запрашивает показание, PUT меняет состояние. По ID датчик узнаёт повтор, по токену ПК сопоставляет ответ с запросом.");
            return;
        }
