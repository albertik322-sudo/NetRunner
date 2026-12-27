        if(tcp&&n&&!proxy::parse(p,n)){
            bool record=n>=5&&p[0]>=20&&p[0]<=23&&p[1]==3&&p[2]<=3&&rd16(p+3)<=16640;
            if(port(443)||record){
                protocol="TLS";
                summary="Продолжение записи TLS";
                QString explanation="TCP может разделить одну запись TLS на несколько сегментов.";
                if(record){
                    summary=p[0]==20?"ChangeCipherSpec":p[0]==21?"Оповещение TLS":p[0]==23?"Защищённая запись":
                            n>5&&p[5]==1?"ClientHello":n>5&&p[5]==2?"ServerHello":"Согласование параметров";
                    summary+=" · "+number(rd16(p+3))+" Б";
                    explanation=p[0]==22?"ClientHello предлагает версии и алгоритмы. ServerHello сообщает выбор сервера. Дальше в TLS 1.3 браузер проверяет сертификат внутри защищённого канала.":
                        p[0]==23?"Видны длина записи и адреса. Содержимое, в том числе путь и текст страницы HTTPS, зашифровано.":
                        p[0]==21?"Сторона сообщает о завершении или ошибке соединения.":"Служебное сообщение для совместимости.";
                }
                layer("6 · TLS",summary+"\nВ сегменте "+number(n)+" Б",explanation);
                return;
            }
            if(port(22)){
                protocol="SSH";
                bool banner=n>=4&&std::equal(p,p+4,"SSH-");
                bool plain=!banner&&n>=10&&rd32(p)<=35000&&rd32(p)>=6&&p[4]>=4&&uint32_t(p[4])+2u<=rd32(p);
                auto kind=plain?p[5]:0;
                summary=banner?QString::fromLatin1(reinterpret_cast<const char*>(p),qMin<size_t>(n,100)).section("\r\n",0,0):
                    kind==20?"Согласование алгоритмов":kind==21?"Переход к новым ключам":
                    kind==30||kind==31?"Обмен ключами":"Защищённые данные";
                layer("7 · SSH",summary+"\nВ сегменте "+number(n)+" Б",
                    "Сначала участники называют версию SSH и договариваются о ключах. После этого ввод и вывод консоли передаются в зашифрованном виде.");
                return;
            }
            if(port(23)||port(21)){
                bool ftp=port(21);
                protocol=ftp?"FTP":"Telnet";
                auto raw=QString::fromUtf8(reinterpret_cast<const char*>(p),qMin<size_t>(n,300)).trimmed();
                bool iac=!ftp&&p[0]==255;
                summary=iac?"Согласование параметров терминала":raw.startsWith("PASS ")?"PASS · учебный код":raw.section("\n",0,0).trimmed().left(90);
                if(summary.isEmpty())summary="Перевод строки";
                layer("7 · "+protocol,iac?summary:raw,ftp?
                    "Управляющий канал переносит команды в открытом виде. В ответ на EPSV сервер указывает отдельный порт для данных.":
                    "Команды и ответы передаются как обычный текст. Для сравнения выполните ту же команду по SSH.");
                return;
            }
            if((src>=32000&&src<32128)||(dst>=32000&&dst<32128)){
                protocol="FTP-DATA";summary="Файлы · "+number(n)+" Б";
                layer("7 · FTP",summary,"Второе соединение TCP переносит список файлов или содержимое выбранного файла. Итог передачи придёт отдельно на порту 21.");
                return;
            }
        }
