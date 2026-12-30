#include "Http.h"
#include <charconv>
#include <iomanip>
#include <sstream>
#include <ctime>
namespace net {
namespace http {
namespace {
constexpr size_t maxBody=512*1024;
using Fields=std::map<Text,Text>;
Text lower(Text s){for(auto& c:s)if(c>='A'&&c<='Z')c=char(c+32);return s;}
Text trim(const Text& raw){
    auto start=raw.find_first_not_of(" \t");
    if(start==Text::npos)return {};
    return raw.substr(start,raw.find_last_not_of(" \t")-start+1);
}
bool decimal(const Text& field,size_t& n){
    if(field.empty())return false;
    auto end=field.data()+field.size();auto value=std::from_chars(field.data(),end,n);
    return value.ec==std::errc{}&&value.ptr==end;
}
bool containsToken(const Text& list,const Text& name){
    std::istringstream input(list);Text item;
    while(std::getline(input,item,','))if(lower(trim(item))==name)return true;
    return false;
}
bool parse(const Text& message,size_t end,Text& first,Fields& fields){
    if(end==Text::npos||end>16384)return false;
    auto stop=message.find("\r\n");first=message.substr(0,stop);
    size_t p=stop+2;
    while(p<end){
        stop=message.find("\r\n",p);if(stop>end)return false;
        auto raw=message.substr(p,stop-p);auto colon=raw.find(':');
        if(!colon||colon==Text::npos)return false;
        auto name=lower(raw.substr(0,colon));
        for(auto c:name)if((c<'a'||c>'z')&&(c<'0'||c>'9')&&Text("!#$%&'*+-.^_\x60|~").find(c)==Text::npos)return false;
        auto value=trim(raw.substr(colon+1));
        for(unsigned char c:value)if((c<32&&c!='\t')||c==127)return false;
        if(fields.count(name)){
            if(name=="host"||name=="content-length"||name=="transfer-encoding")return false;
            fields[name]+=", "+value;
        }else fields[name]=value;
        p=stop+2;
    }
    // This profile only accepts fixed-length messages.
    return !fields.count("transfer-encoding");
}
Text tagFor(const Text& data){
    // Opaque representation identifier, not an integrity/authentication check.
    uint64_t tag=14695981039346656037ull;
    for(unsigned char c:data)tag=(tag^c)*1099511628211ull;
    std::ostringstream s;s<<'"'<<std::hex<<tag<<'-'<<data.size()<<'"';return s.str();
}
Text date(Ns time){
    auto seconds=std::time_t(1767225600+time/SEC);
    std::tm utc{};
#ifdef _WIN32
    if(gmtime_s(&utc,&seconds))return {};
#else
    if(!gmtime_r(&seconds,&utc))return {};
#endif
    std::ostringstream s;s.imbue(std::locale::classic());
    s<<std::put_time(&utc,"%a, %d %b %Y %H:%M:%S GMT");return s.str();
}
enum class Match {Strong,Weak};
bool tagMatch(const Text& raw,const Text& tag,Match mode){
    if(raw=="*")return true;
    // RFC 9110 §8.8.3. Commas inside the quoted opaque tag are data.
    // This server generates strong tags. Only If-None-Match accepts W/ equivalents.
    size_t pos=0;
    while((pos=raw.find_first_not_of(" \t,",pos))!=Text::npos){
        const bool weak=raw.compare(pos,2,"W/")==0;
        if(weak)pos+=2;
        if(pos==raw.size()||raw[pos]!='"')return false;
        auto end=raw.find('"',pos+1);
        if(end==Text::npos)return false;
        auto next=raw.find_first_not_of(" \t",end+1);
        if(next!=Text::npos&&raw[next]!=',')return false;
        if((!weak||mode==Match::Weak)&&raw.compare(pos,end+1-pos,tag)==0)return true;
        if(next==Text::npos)break;
        pos=next+1;
    }
    return false;
}
int selectRange(const Text& field,size_t size,size_t& begin,size_t& end){
    if(lower(field.substr(0,6))!="bytes="||field.find(',')!=Text::npos)return 200;
    auto dash=field.find('-',6);if(dash==Text::npos)return 200;
    auto a=field.substr(6,dash-6),b=field.substr(dash+1);
    if(a.empty()){
        size_t count=0;if(!decimal(b,count))return 200;
        if(!count||!size)return 416;
        begin=size-std::min(count,size);end=size-1;
    }else{
        if(!decimal(a,begin))return 200;
        if(!b.empty()&&(!decimal(b,end)||begin>end))return 200;
        if(begin>=size)return 416;
        end=b.empty()?size-1:std::min(end,size-1);
    }
    return 206;
}
}
Text connectionKey(Ipv4 src,Ipv4 dst,const Text& host,uint16_t port){
    return src.str()+" "+dst.str()+" "+host+(port==80?"":":"+std::to_string(port));
}
Text request(const Text& host,const Text& path,const Options& opts,bool keep){
    if(host.empty()||path.empty()||path.front()!='/')return {};
    for(auto& text:{&host,&path,&opts.range,&opts.validator})for(unsigned char c:*text)if(c<32||c==127)return {};
    if(host.find(' ')!=Text::npos||path.find(' ')!=Text::npos)return {};
    auto line=Text(opts.head?"HEAD ":"GET ")+path+" HTTP/1.1\r\nHost: "+host+"\r\n";
    if(!opts.validator.empty())line+="If-None-Match: "+opts.validator+"\r\n";
    if(!opts.range.empty())line+="Range: bytes="+opts.range+"\r\n";
    line+="Connection: ";line+=keep?"keep-alive":"close";line+="\r\n\r\n";
    return line;
}
Text reply(const Text& header,const std::map<Text,Text>& pages,Ns time,bool& keep){
    auto end=header.find("\r\n\r\n");
    Text first,body,more,status="200 OK";Fields fields;
    bool valid=parse(header,end,first,fields);
    auto a=first.find(' '),b=a==Text::npos?Text::npos:first.find(' ',a+1);
    auto method=first.substr(0,a);
    auto version=b==Text::npos?Text{}:first.substr(b+1);
    auto target=b==Text::npos?Text{}:first.substr(a+1,b-a-1);
    bool head=method=="HEAD";
    bool http11=version=="HTTP/1.1";
    auto conn=fields["connection"];
    keep=keep&&(http11||containsToken(conn,"keep-alive"))&&!containsToken(conn,"close");
    size_t payload=0;
    if(!valid||target.empty()||target[0]!='/'||
        (http11&&fields["host"].empty())||fields["host"].find_first_of(" \t/@,")!=Text::npos||
        (fields.count("content-length")&&(!decimal(fields["content-length"],payload)||payload))){
        status="400 Bad Request";keep=false;
    }else if(!http11&&version!="HTTP/1.0"){
        status="505 HTTP Version Not Supported";keep=false;
    }else if(method!="GET"&&!head){
        status="405 Method Not Allowed";more="Allow: GET, HEAD\r\n";keep=false;
    }else{
        auto path=target.substr(0,target.find('?'));
        auto it=pages.find(path);
        if(it==pages.end()){
            status="404 Not Found";body="<html><body><h1>404</h1><p>Страница не найдена</p></body></html>";
        }else{
            auto& data=it->second;
            auto tag=tagFor(data);
            more="ETag: "+tag+"\r\nCache-Control: no-cache\r\nAccept-Ranges: bytes\r\n";
            // RFC 9110 §13.2.2. A stale If-Match prevents a partial reply
            // from a different revision, even if another condition would yield 304.
            if(fields.count("if-match")&&!tagMatch(fields["if-match"],tag,Match::Strong)){
                status="412 Precondition Failed";
            }else if(tagMatch(fields["if-none-match"],tag,Match::Weak)){
                status="304 Not Modified";
            }else{
                size_t start=0,last=0;
                bool rangeAllowed=!head&&(!fields.count("if-range")||fields["if-range"]==tag);
                auto code=rangeAllowed?selectRange(fields["range"],data.size(),start,last):200;
                if(code==416){
                    status="416 Range Not Satisfiable";more+="Content-Range: bytes */"+std::to_string(data.size())+"\r\n";
                }else if(code==206){
                    status="206 Partial Content";body=data.substr(start,last-start+1);
                    more+="Content-Range: bytes "+std::to_string(start)+"-"+std::to_string(last)+"/"+std::to_string(data.size())+"\r\n";
                }else body=data;
            }
        }
    }
    auto s="HTTP/1.1 "+status+"\r\nDate: "+date(time)+"\r\n"+more;
    if(status!="304 Not Modified")s+="Content-Type: text/html; charset=utf-8\r\nContent-Length: "+std::to_string(body.size())+"\r\n";
    s+=keep?"Connection: keep-alive\r\n\r\n":"Connection: close\r\n\r\n";
    if(!head)s+=body;
    return s;
}
Response inspect(const Text& message,bool head){
    Response r;
    auto end=message.find("\r\n\r\n");
    if(end==Text::npos){r.invalid=message.size()>16384;return r;}
    Text first;Fields fields;
    if(!parse(message,end,first,fields)||first.size()<13||(first.rfind("HTTP/1.1 ",0)&&first.rfind("HTTP/1.0 ",0))||
       first[12]!=' '){r.invalid=true;return r;}
    size_t status=0;
    if(!decimal(first.substr(9,3),status)||status<100||status>=600){r.invalid=true;return r;}
    r.code=int(status);r.body=end+4;
    r.keep=first[7]=='1'&&!containsToken(fields["connection"],"close");r.tag=fields["etag"];
    bool empty=head||status==204||status==304||status<200;
    if(!empty&&(!decimal(fields["content-length"],r.bytes)||r.bytes>maxBody)){r.invalid=true;return r;}
    r.ready=r.body+r.bytes==message.size();r.invalid=r.body+r.bytes<message.size();
    return r;
}
uint32_t Browser::take(TcpStack& tcp,const Text& key,Ns now){
    auto it=idle.find(key);if(it==idle.end())return 0;
    auto held=it->second;idle.erase(it);
    auto conn=tcp.conns.find(held.id);tcp.callbacks.erase(held.id);
    if(conn==tcp.conns.end())return 0;
    if(held.until<=now||conn->second.state!=TcpState::Established||conn->second.appClosed||!conn->second.recvBuf.empty()){
        tcp.closeConn(held.id);return 0;
    }
    ++reused;return held.id;
}
void Browser::retain(TcpStack& tcp,Engine& engine,const Text& key,uint32_t id){
    auto old=idle.find(key);
    if(old==idle.end()&&idle.size()>=8)old=idle.begin();
    if(old!=idle.end()){
        tcp.callbacks.erase(old->second.id);tcp.closeConn(old->second.id);idle.erase(old);
    }
    auto until=engine.now()+5*SEC;
    idle[key]={id,until};
    auto retire=[this,&tcp,key,id,until]{
        auto it=idle.find(key);
        if(it==idle.end()||it->second.id!=id||it->second.until!=until)return;
        idle.erase(it);tcp.callbacks.erase(id);tcp.closeConn(id);
    };
    engine.scheduleFor(&tcp,5*SEC,retire);
    tcp.callbacks[id]=[&tcp,id,retire]{
        auto it=tcp.conns.find(id);
        if(it==tcp.conns.end()||it->second.state!=TcpState::Established||!it->second.recvBuf.empty())retire();
        else it->second.events.clear();
    };
}
void Browser::clear(TcpStack& tcp){
    for(auto& [key,conn]:idle){tcp.callbacks.erase(conn.id);tcp.closeConn(conn.id);}
    idle.clear();cache.clear();
}
void Browser::save(const Text& key,const Text& tag,Text body){
    if(tag.empty()||body.size()>65536){cache.erase(key);return;}
    if(cache.size()>=32&&!cache.count(key))cache.erase(cache.begin());
    cache[key]={tag,std::move(body)};
}
} // namespace http

void HttpServer::arm(TcpStack& tcp,Engine& engine,uint32_t id){
    auto when=conns.at(id).until;
    engine.scheduleFor(&tcp,when>engine.now()?when-engine.now():1,[this,&tcp,&engine,id]{
        auto it=conns.find(id);if(it==conns.end())return;
        if(it->second.until>engine.now()){arm(tcp,engine,id);return;}
        if(it->second.requests)tcp.closeConn(id);else tcp.abortConn(id);
        conns.erase(it);
    });
}
void HttpServer::pump(TcpStack& tcp,Engine* eng){
    if(!running){
        if(!tcp.listen(port))return;
        running=true;
    }
    while(auto id=tcp.accept(port)){
        if(conns.size()>=512){tcp.abortConn(*id);continue;}
        ++connections;auto& state=conns[*id];
        if(eng){state.until=eng->now()+10*SEC;arm(tcp,*eng,*id);}
    }
    for(auto it=conns.begin();it!=conns.end();){
        auto id=it->first;auto& c=it->second;
        auto found=tcp.conns.find(id);
        if(found==tcp.conns.end()||found->second.state==TcpState::Closed){it=conns.erase(it);continue;}
        auto& socket=found->second;
        auto data=tcp.recv(id,65536);
        if(!data.empty())c.reqBuf.append(reinterpret_cast<const char*>(data.data()),data.size());
        socket.events.clear();
        bool done=false;
        while(!done){
            auto end=c.reqBuf.find("\r\n\r\n");
            if(end==std::string::npos){
                if(c.reqBuf.size()>16384){tcp.abortConn(id);done=true;}
                break;
            }
            ++requests;++c.requests;
            bool keep=c.requests<100&&socket.state==TcpState::Established;
            auto now=eng?eng->now():0;
            auto reply=http::reply(c.reqBuf.substr(0,end+4),pages,localTime?localTime():now,keep);
            c.reqBuf.erase(0,end+4);
            if(socket.sendBuf.size()+reply.size()>1024*1024||
               !tcp.send(id,reinterpret_cast<const uint8_t*>(reply.data()),reply.size())){
                tcp.abortConn(id);done=true;break;
            }
            c.until=now+10*SEC;
            if(!keep){tcp.closeConn(id);done=true;}
        }
        if(!done&&socket.state==TcpState::CloseWait){tcp.closeConn(id);done=true;}
        if(done)it=conns.erase(it);else ++it;
    }
}
void HttpClient::get(TcpStack& tcp,Engine* eng,Ipv4 srcIp,Ipv4 dstIp,const std::string& host,
                     const std::string& path,Callback done,uint16_t port,const proxy::Profile* profile,
                     http::Options options,http::Browser* browser,uint32_t opened){
    if(!done)return;
    if(!eng){done(false,"Нет часов симуляции.");return;}
    const bool client=profile&&profile->is(proxy::Mode::Client);
    const auto via=client?profile->route(dstIp):proxy::Path::Direct;
    if(via==proxy::Path::Deny){done(false,"Правило прокси на этом устройстве блокирует сайт "+dstIp.str()+".");return;}
    const bool proxying=via==proxy::Path::Via;
    if(!srcIp.v){
        done(false,proxying?"Нет пути к прокси "+profile->relay.str()+". Проверьте адрес, шлюз и подключение."
                           :"Нет пути к "+dstIp.str()+". Проверьте шлюз и подключение.");
        return;
    }
    const uint16_t peerPort=proxying?profile->port:port;
    if(proxying)browser=nullptr; // one connection pair per virtual proxy request
    auto authority=host+(port==80?"":":"+std::to_string(port));
    auto line=http::request(authority,path,options,browser!=nullptr);
    if(line.empty()){done(false,"Некорректный адрес HTTP.");return;}
    auto key=http::connectionKey(srcIp,dstIp,host,port);
    if(opened){
        auto it=tcp.conns.find(opened);
        if(proxying||it==tcp.conns.end()||it->second.localIp!=srcIp||it->second.remoteIp!=dstIp||
           it->second.remotePort!=port||it->second.state!=TcpState::Established){
            done(false,"Путь к сайту изменился. Откройте страницу ещё раз.");return;
        }
    }
    auto held=opened?opened:browser?browser->take(tcp,key,eng->now()):0;
    const uint32_t id=held?held:tcp.connect(srcIp,proxying?profile->relay:dstIp,peerPort);
    if(!id){done(false,"Нет свободного порта TCP.");return;}
    if(proxying){
        auto prefix=proxy::request({profile->user,dstIp,port});
        line.insert(0,reinterpret_cast<const char*>(prefix.data()),prefix.size());
    }
    struct Request {
        std::string response,line;
        Callback done;
        bool sent=false,via=false;
    };
    auto req=std::make_shared<Request>();
    req->done=std::move(done);req->line=std::move(line);req->via=proxying;
    std::weak_ptr<Request> pending=req;
    eng->scheduleFor(&tcp,10*SEC,[&tcp,id,pending]{
        if(auto r=pending.lock();r&&r->done){
            tcp.callbacks.erase(id);tcp.abortConn(id);
            auto inform=std::move(r->done);inform(false,"HTTP: истекло время ожидания");
        }
    });
    tcp.callbacks[id]=[&tcp,req,id,eng,browser,key,head=options.head,port=peerPort,proxying]{
        auto finish=[&](bool ok,const std::string& message,bool keep=false){
            tcp.callbacks.erase(id);
            auto t=tcp.conns.find(id);
            if(ok&&browser&&keep&&t!=tcp.conns.end()&&t->second.state==TcpState::Established)
                browser->retain(tcp,*eng,key,id);
            else if(ok)tcp.closeConn(id);
            else tcp.abortConn(id);
            auto inform=std::move(req->done);if(inform)inform(ok,message);
        };
        auto it=tcp.conns.find(id);
        if(!req->sent&&it!=tcp.conns.end()&&it->second.state==TcpState::Established){
            req->sent=true;
            if(!tcp.send(id,reinterpret_cast<const uint8_t*>(req->line.data()),req->line.size())){
                finish(false,"Не удалось передать запрос HTTP.");return;
            }
        }
        auto data=tcp.recv(id,65536);
        if(!data.empty())req->response.append(reinterpret_cast<const char*>(data.data()),data.size());
        if(req->via&&req->response.size()>=2){
            if(req->response[0]||req->response[1]){
                finish(false,"Не получен ответ VLESS. Проверьте режим и порт прокси.");return;
            }
            req->response.erase(0,2);req->via=false;
        }
        if(!req->via&&!req->response.empty()){
            auto reply=http::inspect(req->response,head);
            if(reply.invalid){finish(false,"Неверная длина или формат ответа HTTP.");return;}
            // If the server chose Connection: close, it initiates shutdown.
            // Waiting for its FIN avoids simultaneous close and TIME_WAIT
            // on both endpoints for every short transfer.
            if(reply.ready&&(reply.keep||(it!=tcp.conns.end()&&it->second.state==TcpState::CloseWait))){
                finish(true,req->response,reply.keep);return;
            }
        }
        while(auto ev=tcp.pollEvent(id)){
            switch(ev->kind){
            case SockEvent::ConnRefused:finish(false,"Соединение отклонено. Закрыт порт "+std::to_string(port));return;
            case SockEvent::ConnUnreachable:finish(false,"Узел недоступен");return;
            case SockEvent::Reset:finish(false,proxying?"Прокси закрыл соединение. Сверьте UUID и посмотрите причину на сервере в разделе «Прокси».":"Соединение разорвано");return;
            case SockEvent::PeerClosed:
            case SockEvent::Closed:finish(false,req->via?"Не получен ответ VLESS.":"Страница передана не полностью.");return;
            default:break;
            }
        }
    };
    if(held)tcp.notifyReady(id);
}
} // namespace net
