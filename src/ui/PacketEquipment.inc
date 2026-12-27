        if(tcp&&n&&port(631)){
            protocol="IPP";
            bool request=dst==631;
            auto msg=QByteArray::fromRawData(reinterpret_cast<const char*>(p),int(n));
            auto boundary=msg.indexOf("\r\n\r\n");
            summary=request?"Печать · Print-Job":"Ответ принтера";
            auto info=QString("TCP 631    %1 Б").arg(n);
            if(boundary>=0&&size_t(boundary)+12<=n){
                auto data=p+boundary+4;
                auto status=rd16(data+2);
                info="IPP "+number(data[0])+"."+number(data[1])+"    ID "+number(rd32(data+4))+"\n"+
                     (request?"Код операции ":"Статус ")+hexNum(status)+"    "+number(n-boundary-4)+" Б";
                if(!request)summary=status?"IPP · задание отклонено":"IPP · задание принято";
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
        if(!tcp&&n>=12&&(port(4000)||port(5004)||port(5006))&&p[0]==0x80&&((p[1]&127)==0||(p[1]&127)==96)){
            protocol="RTP";
            bool sound=(p[1]&127)==0;
            summary=(sound?"Звук PCMU · ":"Видео RGB · ")+QString("SEQ ")+number(rd16(p+2));
            layer("7 · RTP",summary+"\nМетка времени "+number(rd32(p+4))+"    SSRC "+hexNum(rd32(p+8))+"\n"+
                  (sound?"160 отсчётов · 20 мс":QString("Строки кадра · ")+((p[1]&128)?"последний пакет":"продолжение")),
                  "Номер пакета помогает заметить потери и восстановить порядок. Метка времени указывает момент воспроизведения.");
            return;
        }
        if(!tcp&&port(5683)&&n>=8&&(p[0]==0x44||p[0]==0x64)){
            protocol="CoAP";
            auto code=p[1];
            summary=code==1?"GET":code==3?"PUT":code==68?"2.04 Changed":code==69?"2.05 Content":"Ошибка";
            if((code==1||code==3)&&n>9&&(p[8]>>4)==11&&9u+(p[8]&15u)<=n)
                summary+=" /"+QString::fromLatin1(reinterpret_cast<const char*>(p+9),p[8]&15);
            if(code==69&&n>10&&p[9]==255)summary+=" · "+QString::fromLatin1(reinterpret_cast<const char*>(p+10),int(n-10));
            layer("7 · CoAP",summary+QString(p[0]==0x44?"\nCON · запрос":"\nACK · подтверждение")+"\nID "+number(rd16(p+2))+"    Токен "+hexNum(rd32(p+4)),
                  "GET запрашивает показание, PUT меняет состояние. Токен помогает отличить ответ от сообщения о другом запросе.");
            return;
        }
