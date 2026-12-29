#include "WindowsChannel.h"
#include "ReleaseCatalog.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonDocument>

#ifdef Q_OS_WIN
#include <windows.h>
#include <winhttp.h>

namespace {
struct Deleter {
    void operator()(HINTERNET handle) const { if(handle)WinHttpCloseHandle(handle); }
};
using Internet=std::unique_ptr<void,Deleter>;

// WinHTTP can finish a callback on a different thread after a handle is
// closed. Use a short-lived numeric key, never a pointer as the context.
// Hold the lock only while looking up / copying fixed-size observations.
class RequestTrace {
    struct Data {
        qint64 resolving=-1,resolved=-1,connecting=-1,connected=-1,sent=-1,received=-1;
        DWORD secure=0;
    } data;
    const QElapsedTimer& clock;
    DWORD_PTR id=0;
    RequestTrace* next=nullptr;
    inline static SRWLOCK guard=SRWLOCK_INIT;
    inline static RequestTrace* active=nullptr;
    inline static DWORD_PTR sequence=0;
    static void CALLBACK observe(HINTERNET,DWORD_PTR token,DWORD status,LPVOID detail,DWORD length) noexcept {
        if(!token)return;
        AcquireSRWLockExclusive(&guard);
        for(auto* trace=active;trace;trace=trace->next){
            if(trace->id!=token)continue;
            const auto time=trace->clock.elapsed();
            auto& d=trace->data;
            auto mark=[time](qint64& at){if(at<0)at=time;};
            // Details of connection callbacks include addresses. Read only
            // the numeric mask provided for a certificate / channel failure.
            switch(status){
            case WINHTTP_CALLBACK_STATUS_RESOLVING_NAME:mark(d.resolving);break;
            case WINHTTP_CALLBACK_STATUS_NAME_RESOLVED:mark(d.resolved);break;
            case WINHTTP_CALLBACK_STATUS_CONNECTING_TO_SERVER:mark(d.connecting);break;
            case WINHTTP_CALLBACK_STATUS_CONNECTED_TO_SERVER:mark(d.connected);break;
            case WINHTTP_CALLBACK_STATUS_REQUEST_SENT:mark(d.sent);break;
            case WINHTTP_CALLBACK_STATUS_RESPONSE_RECEIVED:mark(d.received);break;
            case WINHTTP_CALLBACK_STATUS_SECURE_FAILURE:
                if(detail&&length==sizeof(DWORD))d.secure|=*static_cast<const DWORD*>(detail);
                break;
            }
            break;
        }
        ReleaseSRWLockExclusive(&guard);
    }
public:
    explicit RequestTrace(const QElapsedTimer& source):clock(source){}
    RequestTrace(const RequestTrace&)=delete;
    RequestTrace& operator=(const RequestTrace&)=delete;
    DWORD_PTR attach(HINTERNET request){
        const DWORD flags=WINHTTP_CALLBACK_FLAG_RESOLVE_NAME|WINHTTP_CALLBACK_FLAG_CONNECT_TO_SERVER|
                          WINHTTP_CALLBACK_FLAG_SEND_REQUEST|WINHTTP_CALLBACK_FLAG_RECEIVE_RESPONSE|
                          WINHTTP_CALLBACK_FLAG_SECURE_FAILURE;
        if(WinHttpSetStatusCallback(request,observe,flags,0)==WINHTTP_INVALID_STATUS_CALLBACK)return 0;
        AcquireSRWLockExclusive(&guard);
        id=++sequence;
        next=active;active=this;
        ReleaseSRWLockExclusive(&guard);
        return id;
    }
    void append(QJsonObject& result) const {
        if(!id)return;
        AcquireSRWLockShared(&guard);
        const Data d=data;
        ReleaseSRWLockShared(&guard);
        auto add=[&](const QString& name,qint64 at){if(at>=0)result[name]=at;};
        add("resolvingMs",d.resolving);add("resolvedMs",d.resolved);
        add("connectingMs",d.connecting);add("connectedMs",d.connected);
        add("sentMs",d.sent);add("receivedMs",d.received);
        if(d.secure)result["secureFlags"]=qint64(d.secure);
    }
    ~RequestTrace(){
        if(!id)return;
        AcquireSRWLockExclusive(&guard);
        for(auto** link=&active;*link;link=&(*link)->next){
            if(*link==this){*link=next;break;}
        }
        ReleaseSRWLockExclusive(&guard);
    }
};

bool set(HINTERNET request,DWORD option,DWORD value){
    return WinHttpSetOption(request,option,&value,sizeof(value));
}
QString header(HINTERNET request,DWORD name){
    wchar_t buffer[256]{};
    DWORD size=sizeof(buffer);
    if(!WinHttpQueryHeaders(request,name,WINHTTP_HEADER_NAME_BY_INDEX,buffer,&size,WINHTTP_NO_HEADER_INDEX))
        return GetLastError()==ERROR_WINHTTP_HEADER_NOT_FOUND?QString():QStringLiteral("invalid");
    return QString::fromWCharArray(buffer,int(size/sizeof(wchar_t))).section(';',0,0).trimmed().toLower();
}
}
#endif

QJsonObject ntupdate::windowsRequest(const QByteArray& payload,const CancelFlag& cancelled){
    QElapsedTimer clock;
    clock.start();
#ifdef Q_OS_WIN
    RequestTrace trace(clock);
#endif
    QJsonObject outcome{{"at",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}};
    auto finish=[&](const QString& code,const QString& step,quint32 error=0){
        outcome["code"]=code;
        outcome["step"]=step;
#ifdef Q_OS_WIN
        trace.append(outcome);
#endif
        outcome["ms"]=clock.elapsed();
        if(error)outcome["winError"]=qint64(error);
        return outcome;
    };
#ifdef Q_OS_WIN
    auto winFailure=[&](const char* step,DWORD error=GetLastError()){
        return finish("network",QString::fromLatin1(step),error);
    };
    const bool sending=!payload.isEmpty();
    const auto id=QJsonDocument::fromJson(payload).object().value("id").toString();
    if(sending&&(payload.size()>maxReportBytes||id.size()!=32))return finish("invalid","request");
    auto stopped=[&]{return cancelled->load()||clock.elapsed()>14000;};
    if(stopped())return finish("timeout","session");
#ifdef NETTRACER_QA
    constexpr auto checkAgent=L"NetRunner-Windows-QA";
#else
    constexpr auto checkAgent=L"NetTracer-Windows-Check";
#endif
    Internet session(WinHttpOpen(sending?L"NetTracer-Reports":checkAgent,
                                 WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    if(!session)return winFailure("session");
    if(!WinHttpSetTimeouts(session.get(),4000,5000,5000,6000)||
       !set(session.get(),WINHTTP_OPTION_CONNECT_RETRIES,1))return winFailure("options");
    Internet host(WinHttpConnect(session.get(),L"entingof.space",INTERNET_DEFAULT_HTTPS_PORT,0));
    if(!host)return winFailure("connect");
    Internet req(WinHttpOpenRequest(host.get(),sending?L"POST":L"GET",
        sending?L"/nettracer-reports/v1":L"/nettracer-updates/windows-x64/stable.json",
        nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH));
    if(!req)return winFailure("request");
    // Retain the platform's certificate validation. Do not retry with weaker options.
    if(!set(req.get(),WINHTTP_OPTION_DISABLE_FEATURE,WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION)||
       !set(req.get(),WINHTTP_OPTION_AUTOLOGON_POLICY,WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH)||
       !set(req.get(),WINHTTP_OPTION_REDIRECT_POLICY,WINHTTP_OPTION_REDIRECT_POLICY_NEVER)||
       !set(req.get(),WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE,32768))
        return winFailure("options");
    const auto headers=sending?
        L"Content-Type: application/json\r\nX-NetTracer-Report: 1\r\nAccept: application/json\r\nAccept-Encoding: identity\r\nCache-Control: no-store\r\n":
        L"Accept: application/json\r\nAccept-Encoding: identity\r\nCache-Control: no-cache\r\n";
    if(stopped())return finish("timeout","send");
    const DWORD size=DWORD(payload.size());
    const DWORD_PTR context=sending?0:trace.attach(req.get());
    if(!WinHttpSendRequest(req.get(),headers,DWORD(-1),sending?const_cast<char*>(payload.constData()):nullptr,size,size,context))
        return winFailure("send");
    if(stopped())return finish("timeout","receive");
    if(!WinHttpReceiveResponse(req.get(),nullptr))return winFailure("receive");
    DWORD status=0,n=sizeof(status);
    if(!WinHttpQueryHeaders(req.get(),WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,
                            &status,&n,WINHTTP_NO_HEADER_INDEX))return winFailure("headers");
    if(status>=100&&status<=599)outcome["http"]=int(status);
    if(status!=200&&(!sending||status!=201))return finish("http","headers");
    const auto encoding=header(req.get(),WINHTTP_QUERY_CONTENT_ENCODING);
    if(header(req.get(),WINHTTP_QUERY_CONTENT_TYPE)!="application/json"||(!encoding.isEmpty()&&encoding!="identity"))
        return finish("invalid","headers");
    QByteArray bytes;
    const auto limit=sending?2048:maxFeed;
    for(;;){
        if(stopped())return finish("timeout","read");
        char block[2048];
        DWORD got=0;
        if(!WinHttpReadData(req.get(),block,sizeof(block),&got))return winFailure("read");
        if(!got)break;
        bytes.append(block,got);
        if(bytes.size()>limit)return finish("oversize","read");
    }
    outcome["bytes"]=qint64(bytes.size());
    if(sending){
        const auto ack=QJsonDocument::fromJson(bytes).object();
        return finish(ack.value("accepted").toBool()&&ack.value("id").toString()==id?"ok":"invalid","receipt");
    }
    Release candidate;
    const auto verdict=decode(bytes,releaseKey(),QDateTime::currentSecsSinceEpoch(),candidate);
    if(verdict==Invalid::None)outcome["version"]=candidate.version;
    return finish(verdict==Invalid::None?"ok":verdict==Invalid::Signature?"signature":verdict==Invalid::Stale?"expired":
                  verdict==Invalid::Future?"future":"invalid","verify");
#else
    Q_UNUSED(payload); Q_UNUSED(cancelled);
    return finish("unsupported","session");
#endif
}
