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
    auto* h=dynamic_cast<Host*>(&node);
    if(!h){s.close();return;}
    bool keep=false;
    auto reply=http::reply(message,h->httpServer.pages,Ns(std::max<int64_t>(0,h->services.clock.now(io.clock.now()))),keep);
    ++requests;
    if(pipe.step(2,reply)!=1){s.close(true);return;}
    pipe.step(5);writeBytes(s,pipe);s.close();
}
void ApplicationServices::serveNative(StreamHub& native){
    if(node.powered&&settings.https&&webKeys){
        if(!native.listening(443))native.listen(443,[this](Stream& s,Stream::Event e){web(s,e);});
    }else native.stop(443);
}
void ApplicationServices::browse(Ipv4 dst,uint16_t port,const String& host,const String& path,Result callback,
                                 http::Options options,StreamHub* native,uint32_t opened){
    if(!secure::supported){callback(false,"В этой сборке нет TLS.",{});return;}
    auto peer=dst;auto service=port;
    String prefix;Ns localTime=io.clock.now();
    if(auto* h=dynamic_cast<Host*>(&node)){
        localTime=Ns(std::max<int64_t>(0,h->services.clock.now(io.clock.now())));
        auto& profile=h->webProxy.profile;
        if(native&&profile.is(proxy::Mode::Client)){
            callback(false,"В профиле прокси доступны адреса IPv4.",{});return;
        }
        auto route=profile.is(proxy::Mode::Client)?profile.route(dst):proxy::Path::Direct;
        if(route==proxy::Path::Deny){callback(false,"Доступ к сайту запрещён правилом прокси.",{});return;}
        if(route==proxy::Path::Via){
            auto raw=proxy::request({profile.user,dst,port});
            prefix.assign(raw.begin(),raw.end());peer=profile.relay;service=profile.port;
        }
    }
    auto req=std::make_shared<SecureRequest>(nullptr,host,localTime);
    req->via=!prefix.empty();
    auto authority=host.find(':')==String::npos?host:"["+host+"]";
    String line=http::request(authority+(port==443?String{}:":"+std::to_string(port)),path,options,false);
    if(line.empty()){callback(false,"Некорректный адрес HTTPS.",{});return;}
    auto& hub=native?*native:io;
    if(!hub.connect(peer,service,[req,prefix,line,callback,head=options.head](Stream& s,Stream::Event e){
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
        auto reply=http::inspect(text,head);
        if(reply.invalid){complete(false,"Неверная длина или формат страницы HTTPS.");return;}
        if(reply.ready){
            if(state==1){pipe.step(5);writeBytes(s,pipe);}
            complete(true,text);return;
        }
        if(state==2)complete(false,"Соединение прервано до загрузки страницы.");
    },12*SEC,opened))callback(false,"Нет пути к "+(native?host:peer.str())+". Проверьте адрес и шлюз.",{});
}
