// Http.h -- HTTP/1.1 сервер и клиент поверх настоящего TCP (RFC 9112, базовый
// профиль): сервер раздаёт страницы из виртуальной файловой системы хоста,
// клиент делает GET и печатает результат. Как в Packet Tracer — простые страницы,
// но весь транспорт под ними настоящий: handshake, окна, ретрансляции, FIN.
#pragma once
#include "Tcp.h"
#include "Proxy.h"
#include "Engine.h"
#include <map>
#include <string>
#include <functional>

namespace net {

// ---------------- HTTP-сервер на устройстве ----------------
// Живёт внутри Host'а/Server'а: слушает порт 80 через TcpStack
struct HttpServer {
    uint16_t port = 80;
    std::map<std::string, std::string> pages; // путь -> html
    bool running = false;
    // соединение -> буфер запроса
    struct Conn {
        std::string reqBuf;
        bool answered = false;
    };
    std::map<uint32_t, Conn> conns;

    HttpServer() {
        pages["/"] = "<html><body><h1>Сервер работает!</h1><p>Это страница по умолчанию.</p></body></html>";
    }

    // обработать события TCP-стека; вызывается тиком хоста
    void pump(TcpStack& tcp, Engine* eng) {
        if (!running) {
            if (tcp.listen(port)) running = true;
            else return;
        }
        // принять новые соединения
        while (auto id = tcp.accept(port)) {
            conns[*id];
            if(eng)eng->scheduleFor(&tcp,10*SEC,[this,&tcp,key=*id]{
                auto it=conns.find(key);
                if(it!=conns.end()&&!it->second.answered){
                    tcp.abortConn(key);
                    conns.erase(it);
                }
            });
        }
        // читать запросы, отвечать
        std::vector<uint32_t> done;
        for (auto& [id, c] : conns) {
            if(!tcp.conns.count(id)){done.push_back(id);continue;}
            auto data = tcp.recv(id, 65536);
            if (!data.empty())
                c.reqBuf.append((char*)data.data(), data.size());
            if(c.reqBuf.size()>16384){tcp.abortConn(id);done.push_back(id);continue;}
            if (!c.answered && c.reqBuf.find("\r\n\r\n") != std::string::npos) {
                // разбор request line: GET /path HTTP/1.1
                std::string path = "/";
                if (c.reqBuf.rfind("GET ", 0) == 0) {
                    size_t sp = c.reqBuf.find(' ', 4);
                    if (sp != std::string::npos) path = c.reqBuf.substr(4, sp - 4);
                }
                if(auto query=path.find('?');query!=std::string::npos)path.resize(query);
                std::string body;
                int status = 200;
                std::string statusText = "OK";
                auto it = pages.find(path);
                if (it != pages.end()) body = it->second;
                else {
                    status = 404; statusText = "Not Found";
                    body = "<html><body><h1>404</h1><p>Страница не найдена</p></body></html>";
                }
                std::string resp = "HTTP/1.1 " + std::to_string(status) + " " + statusText + "\r\n"
                    "Content-Type: text/html; charset=utf-8\r\n"
                    "Content-Length: " + std::to_string(body.size()) + "\r\n"
                    "Connection: close\r\n\r\n" + body;
                tcp.send(id, (uint8_t*)resp.data(), resp.size());
                c.answered = true;
                // TCP queues FIN after all bytes, including over a slow link.
                tcp.closeConn(id);
            }
            while(auto ev=tcp.pollEvent(id)){
                if(ev->kind==SockEvent::PeerClosed)tcp.closeConn(id);
                if(ev->kind==SockEvent::Closed||ev->kind==SockEvent::Reset||ev->kind==SockEvent::ConnUnreachable)
                    done.push_back(id);
            }
        }
        for (uint32_t id : done) conns.erase(id);
    }
};

// ---------------- HTTP-клиент ----------------
// GET http://host/path — резолвит имя, открывает TCP, печатает результат
struct HttpClient {
    struct Request {
        uint32_t connId = 0;
        std::string host, path;
        std::string respBuf;
        proxy::Bytes prefix;
        std::function<void(bool ok, const std::string&)> done;
    };

    // выполнить запрос через TCP-стек; ip — уже разрешённый адрес
    static void get(TcpStack& tcp, Engine* eng, Ipv4 srcIp, Ipv4 dstIp,
                    const std::string& host, const std::string& path,
                    std::function<void(bool, const std::string&)> done, uint16_t port=80, const proxy::Profile* profile=nullptr) {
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
        const uint32_t id=tcp.connect(srcIp,proxying?profile->relay:dstIp,peerPort);
        if(!id){done(false,"Нет свободного порта TCP.");return;}
        auto req=std::make_shared<Request>();
        req->connId=id;req->host=host+(port==80?"":":"+std::to_string(port));req->path=path;
        if(proxying)req->prefix=proxy::request({profile->user,dstIp,port});
        req->done=std::move(done);
        std::weak_ptr<Request> pending=req;
        // A single deadline replaces 50 polls/sec. Only the socket keeps
        // the transaction alive, so a completed download releases the body.
        eng->scheduleFor(&tcp,10*SEC,[&tcp,id,pending]{
            if(auto req=pending.lock()){
                tcp.callbacks.erase(id);
                tcp.abortConn(id);
                req->done(false,"HTTP: истекло время ожидания");
            }
        });
        tcp.callbacks[id]=[&tcp,req,id,port=peerPort]{
            auto finish=[&](bool ok,const std::string& message){
                tcp.callbacks.erase(id);
                req->done(ok,message);
            };
            auto data=tcp.recv(id,65536);
            if(!data.empty())req->respBuf.append((char*)data.data(),data.size());
            if(req->respBuf.size()>512*1024){
                tcp.abortConn(id);finish(false,"Ответ превышает 512 КиБ.");return;
            }
            while(auto ev=tcp.pollEvent(id)){
                switch(ev->kind){
                case SockEvent::Connected:{
                    auto request="GET "+req->path+" HTTP/1.1\r\nHost: "+req->host+"\r\nConnection: close\r\n\r\n";
                    if(!req->prefix.empty())request.insert(0,reinterpret_cast<const char*>(req->prefix.data()),req->prefix.size());
                    tcp.send(id,reinterpret_cast<const uint8_t*>(request.data()),request.size());
                    break;
                }
                case SockEvent::ConnRefused:finish(false,"Соединение отклонено. Закрыт порт "+std::to_string(port));return;
                case SockEvent::ConnUnreachable:finish(false,"Узел недоступен");return;
                case SockEvent::Reset:finish(false,req->prefix.empty()?"Соединение разорвано":"Прокси закрыл соединение. Сверьте UUID и посмотрите причину на сервере в разделе «Прокси».");return;
                case SockEvent::PeerClosed:
                case SockEvent::Closed:{
                    if(ev->kind==SockEvent::PeerClosed)tcp.closeConn(id);
                    if(!req->prefix.empty()){
                        if(req->respBuf.size()<2||req->respBuf[0]||req->respBuf[1]){
                            finish(false,"Не получен ответ VLESS. Проверьте режим и порт прокси.");return;
                        }
                        req->respBuf.erase(0,2);
                    }
                    const auto& buf=req->respBuf;
                    auto end=buf.find("\r\n\r\n");
                    bool valid=end!=std::string::npos && buf.rfind("HTTP/",0)==0;
                    const std::string key="\r\nContent-Length: ";
                    auto length=buf.find(key);
                    if(valid&&length<end){
                        length+=key.size();
                        valid=buf.substr(length,buf.find("\r\n",length)-length)==std::to_string(buf.size()-end-4);
                    }
                    if(valid)finish(true,buf);
                    else finish(false,"Страница передана не полностью.");
                    return;
                }
                default:break;
                }
            }
        };
    }
};

} // namespace net
