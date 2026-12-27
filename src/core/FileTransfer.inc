// Passive FTP (RFC 959 and RFC 2428). A new data connection is opened per
// operation. There is deliberately no filesystem path beyond VirtualFiles.
struct ApplicationServices::FtpControl {
    std::weak_ptr<Stream> socket,data;
    bool accepted=false,reading=false,sending=false,started=false;
    uint16_t port=0;
    String user,verb,file;
};
struct ApplicationServices::FtpAgent {
    unsigned version=0;
    std::weak_ptr<Stream> socket,data;
    String user,pin,buffer,verb,file;
    bool received=false,confirmed=false;
    int step=0;
};
void ApplicationServices::sendFile(const std::shared_ptr<FtpControl>& state){
    auto session=state->socket.lock(),data=state->data.lock();
    if(!session||session->finished||!data||data->finished||state->verb.empty()||state->started)return;
    auto& name=state->file;
    state->started=true;
    if(state->verb!="NLST"&&state->verb!="LIST"&&(!VirtualFiles::valid(name)||
       (state->verb=="RETR"&&!files.files.count(name))||(state->verb=="STOR"&&!settings.writable))){
        session->write("550 File unavailable or write disabled\r\n");data->close();return;
    }
    session->write("150 Opening data connection\r\n");
    if(state->verb=="STOR"){state->reading=true;return;}
    String payload;
    if(state->verb=="RETR")payload=files.files.at(name);
    else for(auto& [key,body]:files.files){
        if(state->verb=="LIST")payload+="-rw-r--r-- 1 student users "+std::to_string(body.size())+" Jan 01 00:00 ";
        payload+=key+"\r\n";
    }
    if(!payload.empty()&&!data->write(payload)){
        data->close(true);session->write("426 Connection closed\r\n");return;
    }
    data->close();
    if(state->verb=="RETR")++filesSent;
    session->write("226 Transfer complete\r\n");
}
void ApplicationServices::ftpSession(Stream& s,Stream::Event e){
    if(e==Stream::Ready){
        s.timeout=90*SEC;
        auto state=std::make_shared<FtpControl>();s.tag=state;state->socket=s.shared_from_this();
        s.write("220 NetRunner FTP\r\n");return;
    }
    if(!s.tag)return;
    auto c=std::static_pointer_cast<FtpControl>(s.tag);
    auto stop=[&]{
        if(c->port){io.stop(c->port);c->port=0;}
        if(auto data=c->data.lock();data&&!data->finished)data->close(true);
    };
    if(e!=Stream::Data||s.input.size()>8192){stop();s.close();return;}
    while(!s.finished){
        auto pos=s.input.find('\n');if(pos==String::npos)return;
        auto line=trimLines(s.input.substr(0,pos));s.input.erase(0,pos+1);
        auto sep=line.find(' ');auto verb=line.substr(0,sep),arg=sep==String::npos?"":line.substr(sep+1);
        if(verb=="QUIT"){stop();s.write("221 Goodbye\r\n");s.close();return;}
        if(verb=="USER"){c->user=arg;c->accepted=false;s.write("331 Password required\r\n");}
        else if(verb=="PASS"){
            c->accepted=c->user==settings.username&&arg==settings.pin;
            if(!c->accepted){stop();s.write("530 Login incorrect\r\n");s.close();return;}
            s.write("230 Logged in\r\n");
        }else if(!c->accepted)s.write("530 Login required\r\n");
        else if(verb=="SYST")s.write("215 UNIX Type: L8\r\n");
        else if(verb=="TYPE"&&(arg=="I"||arg=="A"))s.write("200 Type set\r\n");
        else if(verb=="PWD")s.write("257 \"/\"\r\n");
        else if(verb=="EPSV"||verb=="PASV"){
            stop();c->reading=c->started=false;c->verb.clear();c->data.reset();
            for(int step=0;step<128;++step){
                uint16_t port=passivePort;
                passivePort=uint16_t(port>=32127?32000:port+1);
                if(io.tcp.listeners.count(port))continue;
                if(io.listen(port,[this,weak=std::weak_ptr<FtpControl>(c),port](Stream& data,Stream::Event event){
                    auto state=weak.lock();
                    auto ctrl=state?state->socket.lock():nullptr;
                    if(!state||!ctrl||ctrl->finished||data.peer!=ctrl->peer||!settings.ftp){data.close(true);return;}
                    if(event==Stream::Ready){
                        if(port!=state->port||state->data.lock()){data.close(true);return;}
                        state->data=data.shared_from_this();state->port=0;io.consume(port);sendFile(state);return;
                    }
                    if(state->data.lock().get()!=&data){data.close(true);return;}
                    if(event==Stream::Eof&&state->reading){
                        if(settings.writable&&files.write(state->file,data.input)){++filesReceived;ctrl->write("226 Transfer complete\r\n");}
                        else ctrl->write("552 Not enough storage\r\n");
                        state->reading=false;
                    }else if(event==Stream::Timeout||event==Stream::Failed||data.input.size()>VirtualFiles::maxSize){
                        state->reading=false;ctrl->write("426 Data connection failed\r\n");data.close(true);
                    }
                })){c->port=port;break;}
            }
            if(!c->port)s.write("425 Cannot open data connection\r\n");
            else if(verb=="EPSV")s.write("229 Entering Extended Passive Mode (|||"+std::to_string(c->port)+"|)\r\n");
            else{
                auto local=s.local.str();std::replace(local.begin(),local.end(),'.',',');
                s.write("227 Entering Passive Mode ("+local+","+std::to_string(c->port>>8)+","+std::to_string(c->port&255)+")\r\n");
            }
        }else if(verb=="LIST"||verb=="NLST"||verb=="RETR"||verb=="STOR"){
            if((!c->port&&c->data.expired())||c->started){s.write("425 Use EPSV first\r\n");continue;}
            c->verb=verb;c->file=arg;sendFile(c);
        }else s.write("502 Command not implemented\r\n");
    }
}
void ApplicationServices::transferData(const std::shared_ptr<FtpAgent>& req,uint16_t port){
    auto conn=io.connect(transfer.peer,port,[this,req](Stream& data,Stream::Event e){
        auto ctrl=req->socket.lock();
        if(req->version!=transfer.version||!transfer.busy||!ctrl){data.close(true);return;}
        if(e==Stream::Ready){
            ctrl->write(req->verb+(req->file.empty()?String{}:" "+req->file)+"\r\n");
            transfer.state="Канал данных открыт · "+std::to_string(data.port);
        }else if(e==Stream::Eof){
            req->received=true;req->buffer=drain(data);
            transferEvents(*ctrl,Stream::Data,req);
        }else if(e==Stream::Timeout||e==Stream::Failed||data.input.size()>VirtualFiles::maxSize){
            transferEvents(*ctrl,Stream::Failed,req);data.close(true);
        }
    },20*SEC);
    if(!conn){if(auto ctrl=req->socket.lock())transferEvents(*ctrl,Stream::Failed,req);return;}
    req->data=conn;
}
void ApplicationServices::transferEvents(Stream& s,Stream::Event e,const std::shared_ptr<FtpAgent>& req){
    if(req->version!=transfer.version||!transfer.busy){s.close();return;}
    auto finish=[&](bool ok,const String& text){
        transfer.busy=false;transfer.success=ok;transfer.state=text;
        if(log)log(text);
        if(!s.finished){if(ok)s.write("QUIT\r\n");s.close();}
        if(auto data=req->data.lock();data&&!data->finished)data->close(!ok);
    };
    if(e==Stream::Ready)return;
    if(e!=Stream::Data||s.input.size()>8192){
        finish(false,e==Stream::Timeout?"FTP · время ожидания истекло. Проверьте оба соединения.":"FTP · соединение прервано. Проверьте службу и доступность порта.");return;
    }
    while(!s.finished){
        auto pos=s.input.find('\n');if(pos==String::npos)break;
        auto line=trimLines(s.input.substr(0,pos));s.input.erase(0,pos+1);transfer.reply=line;
        if(line.size()<3){finish(false,"Неверный ответ FTP.");return;}
        auto code=line.substr(0,3);
        if(code=="220"&&req->step==0){s.write("USER "+req->user+"\r\n");req->step=1;}
        else if(code=="331"&&req->step==1){s.write("PASS "+req->pin+"\r\n");req->pin.clear();req->step=2;}
        else if(code=="230"&&req->step==2){s.write("TYPE I\r\n");req->step=3;}
        else if(code=="200"&&req->step==3){s.write("EPSV\r\n");req->step=4;}
        else if(code=="229"&&req->step==4){
            size_t start=line.find("(|||"),end=line.rfind("|)");
            if(start==String::npos||end==String::npos||end<=start+4){finish(false,"Некорректный ответ EPSV.");return;}
            uint16_t port=0;auto v=std::from_chars(line.data()+start+4,line.data()+end,port);
            if(v.ec!=std::errc{}||v.ptr!=line.data()+end||port<1024){finish(false,"Некорректный порт EPSV.");return;}
            req->step=5;transferData(req,port);
        }else if(code=="150"&&req->step==5){
            req->step=6;
            if(req->verb=="STOR"){
                auto data=req->data.lock();
                if(!data||(!req->buffer.empty()&&!data->write(req->buffer))){finish(false,"Не удалось передать данные.");return;}
                req->received=true;data->close();
            }
        }else if(code=="226"&&req->step==6)req->confirmed=true;
        else{
            finish(false,code=="530"?"FTP · проверьте имя и учебный пароль.":code=="550"?"FTP · файл не найден или запись запрещена.":
                    code=="552"?"FTP · нет места на диске назначения.":"FTP · сервер ответил "+code+".");return;
        }
    }
    if(!req->received||!req->confirmed)return;
    if(req->verb=="RETR"&&!files.write(req->file,req->buffer)){finish(false,"На локальном диске нет места.");return;}
    if(req->verb=="NLST"){
        transfer.names.clear();
        std::istringstream input(trimLines(req->buffer));String line;
        while(transfer.names.size()<64&&std::getline(input,line))if(VirtualFiles::valid(line))transfer.names.push_back(line);
    }
    transfer.count=req->buffer.size();
    finish(true,req->verb=="NLST"?"Получен список файлов.":"FTP · "+req->file+"    "+std::to_string(transfer.count)+" байт.");
}
bool ApplicationServices::ftp(Ipv4 dst,const String& user,const String& pin,const String& action,const String& name){
    if(transfer.busy||!word(user)||!word(pin)||(action!="list"&&action!="get"&&action!="put"))return false;
    if(action!="list"&&!VirtualFiles::valid(name))return false;
    if(action=="put"&&!files.files.count(name))return false;
    auto job=std::make_shared<FtpAgent>();job->user=user;job->pin=pin;
    job->verb=action=="put"?"STOR":action=="get"?"RETR":"NLST";
    if(action!="list")job->file=name;
    if(action=="put")job->buffer=files.files.at(name);
    auto socket=io.connect(dst,21,[this,job](Stream& s,Stream::Event e){transferEvents(s,e,job);},30*SEC);
    if(!socket)return false;
    if(transfer.peer!=dst)transfer.names.clear();
    job->socket=socket;transfer.version=job->version=++generation;
    transfer.peer=dst;transfer.state="Открываем FTP…";transfer.reply.clear();transfer.busy=true;
    transfer.action=action;transfer.name=name;transfer.count=0;transfer.success=false;
    return true;
}
