// HTTPS reuses the site's content, with an independent listener on port 443.
// Only a complete authenticated response is passed to the virtual browser.
namespace {
struct SecureRequest {
    secure::Pipe pipe;
    String text;
    bool saved=false,via=false;
    SecureRequest(const secure::Keys* k,const String& name,Ns now):pipe(k,443,name,"",now){}
};
}
void ApplicationServices::web(Stream& s,Stream::Event e){
    if(e==Stream::Ready){
        if(!webKeys||!settings.https){s.close(true);return;}
        s.tag=std::make_shared<SecureRequest>(webKeys.get(),"",io.clock.now());return;
    }
    if(e!=Stream::Data||!s.tag)return;
    auto req=std::static_pointer_cast<SecureRequest>(s.tag);
    auto& pipe=req->pipe;
    int state=pipe.step(1,drain(s));
    if(!writeBytes(s,pipe)||state<0){s.close();return;}
    req->text+=pipe.take(1);
    auto& message=req->text;
    if(message.size()>16384){s.close();return;}
    if(message.find("\r\n\r\n")==String::npos)return;
    if(message.rfind("GET ",0)!=0){s.close();return;}
    auto path=message.substr(4,message.find(' ',4)-4);
    if(auto pos=path.find('?');pos!=String::npos)path.resize(pos);
    auto* h=dynamic_cast<Host*>(&node);
    if(!h){s.close();return;}
    auto& pages=h->httpServer.pages;
    bool ok=pages.count(path);
    auto body=ok?pages.at(path):String("<h1>404</h1><p>Страница не найдена.</p>");
    auto reply=String("HTTP/1.1 ")+(ok?"200 OK":"404 Not Found")+"\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: "+
         std::to_string(body.size())+"\r\nConnection: close\r\n\r\n"+body;
    ++requests;
    if(pipe.step(2,reply)!=1){s.close(true);return;}
    pipe.step(5);writeBytes(s,pipe);s.close();
}
void ApplicationServices::browse(Ipv4 dst,uint16_t port,const String& host,const String& path,Result callback){
    if(!secure::supported){callback(false,"В этой сборке нет TLS.",{});return;}
    auto peer=dst;auto service=port;
    String prefix;
    if(auto* h=dynamic_cast<Host*>(&node)){
        auto& profile=h->webProxy.profile;
        auto route=profile.is(proxy::Mode::Client)?profile.route(dst):proxy::Path::Direct;
        if(route==proxy::Path::Deny){callback(false,"Доступ к сайту запрещён правилом прокси.",{});return;}
        if(route==proxy::Path::Via){
            auto raw=proxy::request({profile.user,dst,port});
            prefix.assign(raw.begin(),raw.end());peer=profile.relay;service=profile.port;
        }
    }
    auto req=std::make_shared<SecureRequest>(nullptr,host,io.clock.now());
    req->via=!prefix.empty();
    String line="GET "+path+" HTTP/1.1\r\nHost: "+host+(port==443?String{}:":"+std::to_string(port))+"\r\nConnection: close\r\n\r\n";
    if(!io.connect(peer,service,[req,prefix,line,callback](Stream& s,Stream::Event e){
        auto& pipe=req->pipe;
        auto complete=[&](bool ok,const String& response){
            callback(ok,response,pipe.take(2));
            s.close();
        };
        if(e==Stream::Ready){
            auto hello=prefix+pipe.take(0);
            if(pipe.state<0||!s.write(hello))complete(false,"Не удалось передать ClientHello.");
            return;
        }
        if(e!=Stream::Data){
            complete(false,e==Stream::Timeout?"Истекло время ожидания HTTPS.":"Нет ответа HTTPS. Проверьте адрес, порт и включение службы.");
            return;
        }
        if(req->via){
            if(s.input.size()<2)return;
            if(s.input[0]||s.input[1]){complete(false,"Прокси не подтвердил подключение.");return;}
            s.input.erase(0,2);req->via=false;
        }
        if(s.input.empty())return;
        int state=pipe.step(1,drain(s));writeBytes(s,pipe);
        if(state<0){complete(false,"TLS · "+pipe.error());return;}
        if(state==1&&!req->saved){
            req->saved=true;
            if(pipe.step(2,line)<0||!writeBytes(s,pipe)){complete(false,"Не удалось передать запрос по HTTPS.");return;}
        }
        auto& text=req->text;text+=pipe.take(1);
        if(text.size()>262144){complete(false,"Слишком большой ответ.");return;}
        auto body=text.find("\r\n\r\n"),key=text.find("\r\nContent-Length: ");
        if(body!=String::npos&&key!=String::npos&&key<body&&text.rfind("HTTP/1.1 ",0)==0){
            size_t length=0;auto off=key+18;
            if(off>body){complete(false,"Неверный размер ответа HTTPS.");return;}
            auto parsed=std::from_chars(text.data()+off,text.data()+body,length);
            if(parsed.ec!=std::errc{}||parsed.ptr>=text.data()+text.size()||*parsed.ptr!='\r'||length>262144){complete(false,"Неверная длина страницы.");return;}
            if(length+body+4==text.size()){
                if(state==1){pipe.step(5);writeBytes(s,pipe);}
                complete(true,text);return;
            }
        }
        if(state==2)complete(false,"Соединение прервано до загрузки страницы.");
    },12*SEC))callback(false,"Нет пути к "+peer.str()+". Проверьте адрес и шлюз.",{});
}
