#pragma once
#include "Types.h"
#include <memory>
#include <string>
namespace net::secure {
#ifdef NETTRACER_WIREGUARD
extern "C" {
    void* ntapp_identity(const char*,size_t,uint32_t,uint64_t,uint32_t);
    size_t ntapp_fingerprint(const void*,char*,size_t);
    void ntapp_forget(void*);
    void* ntapp_start(const void*,uint32_t,const char*,size_t,const char*,size_t,uint64_t);
    void ntapp_free(void*);
    int32_t ntapp_step(void*,uint32_t,const char*,size_t);
    size_t ntapp_take(void*,uint32_t,char*,size_t);
}
inline constexpr bool supported=true;
#else
inline constexpr bool supported=false;
#endif
class Keys {
    void* handle=nullptr;
    friend class Pipe;
public:
    Keys(const Keys&)=delete;
    Keys(const std::string& names,int mode,Ns now,int days){
#ifdef NETTRACER_WIREGUARD
        handle=ntapp_identity(names.data(),names.size(),mode,now/SEC,days);
#else
        (void)names;(void)mode;(void)now;(void)days;
#endif
    }
    ~Keys(){
#ifdef NETTRACER_WIREGUARD
        ntapp_forget(handle);
#endif
    }
    bool valid()const{return handle!=nullptr;}
    std::string proof()const{
#ifdef NETTRACER_WIREGUARD
        char buffer[256];auto n=ntapp_fingerprint(handle,buffer,sizeof buffer);
        if(n<=sizeof buffer)return {buffer,n};
#endif
        return {};
    }
};
class Pipe {
    void* handle=nullptr;
public:
    int state=0;
    Pipe(const Pipe&)=delete;
    Pipe(const Keys* keys,uint32_t proto,const std::string& name,const std::string& pass,Ns now){
#ifdef NETTRACER_WIREGUARD
        if(!keys||keys->valid())handle=ntapp_start(keys?keys->handle:nullptr,proto,name.data(),name.size(),pass.data(),pass.size(),now/SEC);
#else
        (void)keys;(void)proto;(void)name;(void)pass;(void)now;
#endif
        if(!handle)state=-1;
    }
    ~Pipe(){
#ifdef NETTRACER_WIREGUARD
        ntapp_free(handle);
#endif
    }
    int step(unsigned action,const std::string& bytes={}){
#ifdef NETTRACER_WIREGUARD
        state=handle?ntapp_step(handle,action,bytes.data(),bytes.size()):-1;
#else
        (void)action;(void)bytes;
#endif
        return state;
    }
    std::string take(unsigned which){
#ifdef NETTRACER_WIREGUARD
        size_t n=ntapp_take(handle,which,nullptr,0);
        if(!n||n>2*1024*1024)return {};
        std::string buf(n,'\0');
        if(ntapp_take(handle,which,buf.data(),buf.size())==n)return buf;
#else
        (void)which;
#endif
        return {};
    }
    std::string error()const{
        if(state== -5)return "SSH · не совпали имя или учебный пароль.";
        if(state== -6)return "SSH · сеанс завершился во время согласования.";
        if(state== -7)return "SSH · ключ сервера отклонён.";
        if(state< -100){
            auto faults=-100-state;
            if(faults&1)return "Срок действия сертификата истёк.";
            if(faults&2)return "Сертификат ещё не вступил в силу.";
            if(faults&4)return "Это имя или IP-адрес не указаны в сертификате.";
            if(faults&8)return "Сертификат подписан самим сервером.";
            if(faults&16)return "Неизвестный центр сертификации.";
            return "Проверка сертификата не пройдена.";
        }
        return state<0?"Не удалось установить защищённое соединение.":std::string{};
    }
};
}
