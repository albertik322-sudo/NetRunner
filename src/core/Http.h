// An HTTP/1.x profile for virtual hosts. Both HTTP and HTTPS use the same
// message framing, conditional requests and status codes.
#pragma once
#include "Tcp.h"
#include "Proxy.h"
#include "Engine.h"
#include <map>
#include <string>
#include <functional>

namespace net {
namespace http {
using Text=std::string;
struct Options {
    bool head=false;
    Text range,validator;
};
struct Response {
    int code=0;
    bool keep=false;
    bool ready=false;
    bool invalid=false;
    size_t body=0,bytes=0;
    Text tag;
};
Text connectionKey(Ipv4 src,Ipv4 dst,const Text& host,uint16_t port);
Text request(const Text& host,const Text& path,const Options& options,bool keep);
Response inspect(const Text& message,bool head=false);
Text reply(const Text& header,const std::map<Text,Text>& pages,Ns time,bool& keep);
struct Browser {
    struct Entry {Text tag,body;};
    struct Idle {uint32_t id;Ns until;};
    std::map<Text,Entry> cache;
    std::map<Text,Idle> idle;
    uint64_t reused=0;
    uint32_t take(TcpStack& tcp,const Text& key,Ns now);
    void retain(TcpStack& tcp,Engine& engine,const Text& key,uint32_t id);
    void clear(TcpStack& tcp);
    void save(const Text& key,const Text& tag,Text body);
};
}
struct HttpServer {
    uint16_t port=80;
    std::map<std::string,std::string> pages;
    bool running=false;
    struct Conn {
        std::string reqBuf;
        unsigned requests=0;
        Ns until=0;
    };
    std::map<uint32_t,Conn> conns;
    uint64_t requests=0,connections=0;
    std::function<Ns()> localTime;
    HttpServer(){
        pages["/"]="<html><body><h1>Сервер работает!</h1><p>Это страница по умолчанию.</p></body></html>";
    }
    void pump(TcpStack& tcp,Engine* eng);
private:
    void arm(TcpStack&,Engine&,uint32_t);
};
struct HttpClient {
    using Callback=std::function<void(bool,const std::string&)>;
    static void get(TcpStack&,Engine*,Ipv4 src,Ipv4 dst,const std::string& host,const std::string& path,Callback done,
                    uint16_t port=80,const proxy::Profile* profile=nullptr,http::Options options={},http::Browser* browser=nullptr,uint32_t opened=0);
};
} // namespace net
