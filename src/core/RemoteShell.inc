// SSH is a shell channel on a verified SSH-2 transport. Telnet negotiates
// echo and suppress-go-ahead, then carries a readable NVT byte stream.
struct ApplicationServices::Remote {
    std::unique_ptr<secure::Pipe> cipher;
    String text,user,pin,login;
    bool auth=false;
    TelnetNvt telnet;
    int stage=0;
    unsigned version=0;
    Command exec;
    void receive(Stream& s){
        auto response=telnet.read(drain(s),text);
        if(!response.empty())s.write(response);
    }
    bool write(Stream& s,const String& v){
        if(!cipher)return s.write(TelnetNvt::encode(v));
        return cipher->step(2,v)==1&&writeBytes(s,*cipher);
    }
    void close(Stream& s){
        if(cipher){cipher->step(5);writeBytes(s,*cipher);}
        s.close();
    }
};
void ApplicationServices::handleRemote(Stream& s,Stream::Event e){
    bool ssh=s.port==22;
    if(e==Stream::Ready){
        if((ssh&&!settings.ssh)||(!ssh&&!settings.telnet)){s.close(true);return;}
        auto state=std::make_shared<Remote>();s.tag=state;s.timeout=300*SEC;
        if(ssh){
            state->cipher=std::make_unique<secure::Pipe>(shellKeys.get(),22,settings.username,settings.pin,io.clock.now());
            if(!writeBytes(s,*state->cipher))s.close(true);
        }else s.write(state->telnet.start(true)+"NetRunner\r\nlogin: ");
        return;
    }
    if(!s.tag||e!=Stream::Data)return;
    auto r=std::static_pointer_cast<Remote>(s.tag);
    auto prompt="\r\n"+node.hostname+"> ";
    auto welcome=[&]{
        ++logins;r->auth=true;
        if(command)r->exec=command();
        r->write(s,"Доступ к "+node.hostname+". Введите help для списка команд. Для выхода введите exit."+prompt);
    };
    if(ssh){
        auto& p=*r->cipher;int state=p.step(1,drain(s));writeBytes(s,p);
        if(state<0||state==2){s.close();return;}
        if(state!=1)return;
        if(!r->auth)welcome();
        r->text+=p.take(1);
    }else r->receive(s);
    if(r->text.size()>16384){s.close(true);return;}
    while(!s.finished){
        auto pos=r->text.find('\n');if(pos==String::npos)return;
        auto line=trimLines(r->text.substr(0,pos));r->text.erase(0,pos+1);
        if(!r->auth){
            if(!r->stage){r->login=line;r->stage=1;s.write("Password: ");continue;}
            if((r->login!=settings.username||line!=settings.pin)){
                s.write("Login incorrect\r\n");s.close();return;
            }
            welcome();continue;
        }
        if(!ssh&&r->telnet.echoHere())r->write(s,line+"\r\n");
        if(line=="exit"||line=="logout"||line=="quit"){
            r->write(s,"Сеанс завершён.\r\n");r->close(s);return;
        }
        auto response=line=="whoami"?settings.username:r->exec?r->exec(line):"";
        if(response.size()>65536)response.resize(65536);
        if(!r->write(s,networkLines(response)+prompt))s.close(true);
    }
}
void ApplicationServices::display(const String& text){
    terminal.history+=trimLines(text);
    if(terminal.history.size()>65536)terminal.history.erase(0,terminal.history.size()-65536);
}
void ApplicationServices::status(const String& text){
    terminal.state=text;
    if(log)log(text);
}
void ApplicationServices::terminate(const String& reason){
    terminal.active=terminal.ready=terminal.ask=false;
    status(reason);
    terminal.socket.reset();
}
void ApplicationServices::client(Stream& s,Stream::Event e,const std::shared_ptr<Remote>& r){
    if(terminal.version!=r->version){s.close();return;}
    if(e==Stream::Timeout||e==Stream::Failed||e==Stream::Eof){
        terminate(e==Stream::Timeout?"Время ожидания истекло.":e==Stream::Eof?"Сеанс завершён.":"Соединение прервано. Проверьте адрес, службу и правила доступа.");return;
    }
    if(e==Stream::Ready){
        s.timeout=300*SEC;
        if(r->cipher)writeBytes(s,*r->cipher);
        else s.write(r->telnet.start(false));
        status(r->cipher?"SSH · проверка ключа узла":"Telnet · ожидание приглашения");
        return;
    }
    if(e!=Stream::Data)return;
    if(r->cipher){
        auto& pipe=*r->cipher;
        int state=pipe.step(1,drain(s));writeBytes(s,pipe);
        terminal.proof=pipe.take(3);terminal.algorithm=pipe.take(2);
        if(state==3){
            terminal.ask=true;
            auto entry=knownHosts.find(terminal.peer.v);
            if(entry==knownHosts.end())status("Сверьте отпечаток ключа с настройками сервера.");
            else if(entry->second==terminal.proof&&!terminal.proof.empty()){
                terminal.verified=true;verifyHost(true);
            }else{
                terminal.previous=entry->second;
                status("SSH · ключ узла изменился. До сверки нового отпечатка вход приостановлен.");
            }
            return;
        }
        if(state<0){terminate(pipe.error());s.close();return;}
        display(pipe.take(1));
        if(state==2){terminate("Сеанс SSH завершён.");s.close();return;}
        if(state==1&&!terminal.ready){
            if(!terminal.proof.empty()){
                if(knownHosts.size()>=256&&!knownHosts.count(terminal.peer.v))knownHosts.erase(knownHosts.begin());
                knownHosts[terminal.peer.v]=terminal.proof;
            }
            terminal.ready=true;status(terminal.verified?"SSH · знакомый ключ узла":"SSH · защищённое соединение");
        }
    }else{
        r->receive(s);
        if(r->text.size()>131072){s.close(true);terminate("Ответ Telnet слишком велик.");return;}
        if(!r->stage&&r->text.find("login: ")!=String::npos){
            r->text.clear();r->stage=1;s.write(r->user+"\r\n");return;
        }
        if(r->stage==1&&r->text.find("Password: ")!=String::npos){
            r->text.clear();r->stage=2;s.write(r->pin+"\r\n");r->pin.clear();return;
        }
        if(r->stage==2&&r->text.find("Login incorrect")!=String::npos){
            terminate("Telnet · не совпали имя или учебный пароль.");s.close();return;
        }
        if(r->stage==2&&r->text.find("> ")!=String::npos){
            terminal.ready=true;r->stage=3;status("Telnet · данные передаются открыто");
        }
        if(r->stage>=3)display(std::exchange(r->text,{}));
    }
}
bool ApplicationServices::login(Ipv4 dst,bool encrypted,const String& user,const String& pass){
    if(terminal.active||!word(user)||!word(pass)||(encrypted&&!secure::supported))return false;
    terminal=Terminal{};terminal.peer=dst;terminal.encryption=encrypted;
    auto r=std::make_shared<Remote>();
    r->version=terminal.version=++generation;
    if(encrypted)r->cipher=std::make_unique<secure::Pipe>(nullptr,22,user,pass,io.clock.now());
    else{r->user=user;r->pin=pass;}
    auto socket=io.connect(dst,encrypted?22:23,[this,r](Stream& s,Stream::Event e){client(s,e,r);});
    if(!socket)return false;
    terminal.socket=socket;terminal.active=true;socket->tag=r;
    status("Открываем TCP-соединение с "+dst.str()+"…");return true;
}
bool ApplicationServices::verifyHost(bool accept){
    auto s=terminal.socket.lock();
    if(!s||!terminal.ask||!s->tag)return false;
    auto r=std::static_pointer_cast<Remote>(s->tag);
    if(!r->cipher)return false;
    auto& p=*r->cipher;
    terminal.ask=false;
    p.step(accept?3:4);writeBytes(*s,p);
    if(!accept||p.state<0){terminate(p.error());s->close();return true;}
    status("SSH · вход в систему");return true;
}
bool ApplicationServices::line(const String& text){
    auto s=terminal.socket.lock();
    if(!s||!terminal.ready||!s->tag||text.empty()||text.size()>2048||text.find_first_of("\n\r")!=String::npos)return false;
    auto r=std::static_pointer_cast<Remote>(s->tag);
    if(!r->write(*s,text+"\r\n"))return false;
    if(r->cipher||!r->telnet.echoThere())display(text+"\n");
    if(terminal.commands.empty()||terminal.commands.back()!=text)terminal.commands.push_back(text);
    if(terminal.commands.size()>100)terminal.commands.erase(terminal.commands.begin());
    return true;
}
void ApplicationServices::leave(){
    auto s=terminal.socket.lock();
    if(s&&s->tag)std::static_pointer_cast<Remote>(s->tag)->close(*s);
    ++terminal.version;terminate("Сеанс завершён.");
}
