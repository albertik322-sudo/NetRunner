// IPP/1.1 over HTTP. One engine per printer, all status transitions are
// driven by the event queue. A client sees only what crossed the network.
namespace {
void ippAttr(Bytes& b,uint8_t tag,const std::string& key,const std::string& value){
    b.push_back(tag);put16(b,uint16_t(key.size()));append(b,key);
    put16(b,uint16_t(value.size()));append(b,value);
}
std::string binary32(uint32_t n){Bytes data;put32(data,n);return text(data);}
Bytes ippHeader(uint16_t code,uint32_t id){
    Bytes b{1,1};put16(b,code);put32(b,id);b.push_back(1);
    ippAttr(b,0x47,"attributes-charset","utf-8");
    ippAttr(b,0x48,"attributes-natural-language","ru");
    return b;
}
struct IppFields {
    std::map<std::string,std::string> attributes;
    std::map<std::string,uint8_t> types;
    size_t pos=0;
    uint32_t id=0;
    uint16_t code=0;
    uint32_t number(const std::string& name){
        auto it=attributes.find(name);
        if(it==attributes.end()||it->second.size()!=4)return 0;
        return rd32(reinterpret_cast<const uint8_t*>(it->second.data()));
    }
    bool parse(const std::string& body){
        if(body.size()<10||body[0]!=1||body[1]!=1||body[8]!=1)return false;
        auto p=reinterpret_cast<const uint8_t*>(body.data());
        id=rd32(p+4);code=rd16(p+2);
        if(!id||id>0x7fffffff)return false;
        std::string last;
        for(pos=9;pos<body.size();){
            auto tag=p[pos++];
            if(tag==3)return attributes["attributes-charset"]=="utf-8"&&
                !attributes["attributes-natural-language"].empty();
            if(tag==2||tag==4||tag==5){if(attributes.size()<2)return false;last.clear();continue;}
            if(tag<0x10||pos+2>body.size()||attributes.size()>64)return false;
            size_t key=rd16(p+pos);pos+=2;
            if(key>255||pos+key+2>body.size())return false;
            auto name=key?body.substr(pos,key):last;pos+=key;
            size_t len=rd16(p+pos);pos+=2;
            if(name.empty()||len>1024||pos+len>body.size())return false;
            if((tag==0x21||tag==0x23)&&len!=4)return false;
            if(tag==0x22&&len!=1)return false;
            if(attributes.empty()&&(name!="attributes-charset"||tag!=0x47))return false;
            if(attributes.size()==1&&(name!="attributes-natural-language"||tag!=0x48))return false;
            if(key){
                if(attributes.count(name))return false;
                attributes[name]=body.substr(pos,len);types[name]=tag;last=name;
            }else if(types[name]!=tag)return false;
            pos+=len;
        }
        return false;
    }
};
uint32_t countPages(const std::string& document){
    // Virtual text paper: 60 lines x 80 code points, manual page breaks.
    unsigned pages=1,x=0,y=0;
    for(uint8_t c:document){
        if(c=='\r'||(c&0xc0)==0x80)continue;
        if(c=='\f'){++pages;x=y=0;continue;}
        if(c=='\n'){++y;x=0;continue;}
        if(x==80){++y;x=0;}
        if(y>=60){pages+=y/60;y%=60;}
        ++x;
    }
    return pages;
}
}
void Peripherals::printNext(){
    if(kind!=Kind::Printer||!settings.enabled||!host.powered)return;
    for(auto& job:jobs){
        if(!job.active())continue;
        if(job.state==5)return;
        job.state=5;
        auto interval=60*SEC/std::clamp(settings.pagesPerMinute,5,120);
        host.eng->scheduleFor(&io,interval,[this,id=job.id,n=++printEpoch]{
            if(n!=printEpoch||!settings.enabled)return;
            for(auto& next:jobs){
                if(next.id!=id||next.state!=5)continue;
                if(++next.printed>=next.pages){
                    next.state=9;next.done=true;++total;
                    message("Задание №"+std::to_string(id)+" напечатано.");
                }else next.state=3;
                break;
            }
            printNext();
        });
        return;
    }
}
bool Peripherals::print(Ipv4 target,const std::string& document,uint16_t op){
    if(++sequence>0x7fffffff)sequence=1;
    auto id=sequence;
    auto b=ippHeader(op,id);
    auto url="ipp://"+target.str()+":631/ipp/print";
    ippAttr(b,0x45,"printer-uri",url);
    uint32_t jobIdSent=lastPrint.id;
    if(op==8||op==9)ippAttr(b,0x21,"job-id",binary32(jobIdSent));
    ippAttr(b,0x42,"requesting-user-name","student");
    if(op==2){
        ippAttr(b,0x42,"job-name","Документ "+std::to_string(id));
        ippAttr(b,0x49,"document-format","text/plain");
    }
    b.push_back(3);if(op==2)append(b,document);
    auto payload="POST /ipp/print HTTP/1.1\r\nHost: "+target.str()+":631\r\nConnection: close\r\n"+mediaBody(text(b),"application/ipp");
    auto conn=io.connect(target,631,[this,id,op,jobIdSent,payload](Stream& s,Stream::Event e){
        if(e==Stream::Ready){s.write(payload);return;}
        if(e!=Stream::Data){
            lastPrint.busy=false;message("IPP · не получили ответа. Проверьте адрес принтера, службу и TCP 631.");return;
        }
        std::string headers,body;
        if(!popMessage(s,headers,body)){
            if(s.finished){lastPrint.busy=false;message("IPP · неверный размер ответа.");}
            return;
        }
        IppFields fields;lastPrint.busy=false;
        if(first(headers)!="HTTP/1.1 200 OK"||field(headers,"Content-Type")!="application/ipp"||
           !fields.parse(body)||fields.id!=id||fields.pos!=body.size()){
            message("IPP · неверный ответ принтера.");
        }else if(fields.code>0xff){
            message(fields.code==0x0404?"IPP · задание уже завершено. Запросите статус.":
                    fields.code==0x0406?"IPP · задание не найдено.":
                    fields.code==0x0507?"IPP · очередь заполнена. Повторите позже.":
                    fields.code==0x0403?"IPP · это задание отправлено с другого адреса.":"IPP · принтер отклонил запрос.");
        }else if(op==11){
            if(lastPrint.peer!=s.peer)lastPrint={};
            lastPrint.peer=s.peer;lastPrint.ppm=fields.number("pages-per-minute");
            lastPrint.queued=fields.number("queued-job-count");
            message("IPP · "+s.peer.str()+" · "+std::to_string(lastPrint.ppm)+" стр/мин · заданий в очереди "+std::to_string(lastPrint.queued)+".");
        }else if(op==8){
            lastPrint.state=7;message("IPP · задание №"+std::to_string(jobIdSent)+" отменено.");
        }else{
            uint32_t number=fields.number("job-id"),state=fields.number("job-state");
            if(!number||state<3||state>9||(op==9&&number!=jobIdSent))message("IPP · неверный ответ на запрос задания.");
            else{
                lastPrint.peer=s.peer;lastPrint.id=number;lastPrint.state=state;
                lastPrint.pages=fields.number("job-impressions");
                lastPrint.printed=fields.number("job-impressions-completed");
                if(op==2){++total;message("IPP · "+s.peer.str()+" принял задание №"+std::to_string(number)+".");}
                else{
                    std::string label=state==9?"напечатано":state==7?"отменено":state==5?"идёт печать":state==6?"остановлено":"ожидает";
                    message("IPP · №"+std::to_string(number)+" · "+label+" · страниц "+std::to_string(lastPrint.printed)+" из "+std::to_string(lastPrint.pages)+".");
                }
            }
        }
        s.close();
    });
    if(conn){lastPrint.busy=true;message("IPP · подключение к "+target.str()+" по TCP 631.");}
    return bool(conn);
}
void Peripherals::servePrint(Stream& s,Stream::Event e){
    if(e!=Stream::Data)return;
    std::string header,body;
    if(!popMessage(s,header,body))return;
    if(first(header)!="POST /ipp/print HTTP/1.1"||field(header,"Host").empty()||
       field(header,"Content-Type")!="application/ipp"){
        s.write("HTTP/1.1 400 Bad Request\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");s.close();return;
    }
    IppFields fields;
    bool valid=fields.parse(body);
    auto& attrs=fields.attributes;
    auto op=fields.code;uint16_t status=0;
    auto uri="ipp://"+field(header,"Host")+"/ipp/print";
    Job* found=nullptr;
    auto active=[&]{return uint32_t(std::count_if(jobs.begin(),jobs.end(),[](auto& job){return job.active();}));};
    if(!valid||fields.types["printer-uri"]!=0x45||attrs["printer-uri"]!=uri)status=0x0400;
    else if(op!=2&&fields.pos!=body.size())status=0x0400;
    else if(op==2||op==4){
        if(attrs["document-format"]!="text/plain")status=0x040a;
        else if(op==2){
            if(fields.pos>=body.size())status=0x0400;
            else if(body.size()-fields.pos>8192)status=0x0408;
            else if(active()>=24)status=0x0507;
            else{
                auto data=body.substr(fields.pos);
                if(jobs.size()>=24)
                    jobs.erase(std::find_if(jobs.begin(),jobs.end(),[](auto& j){return !j.active();}));
                if(++jobId>0x7fffffff)jobId=1;
                jobs.push_back({jobId,s.peer,attrs["job-name"].substr(0,255),data});
                found=&jobs.back();found->pages=countPages(data);
                message("IPP · задание №"+std::to_string(jobId)+" получено от "+s.peer.str()+".");
                printNext();
            }
        }
    }else if(op==8||op==9){
        auto id=fields.number("job-id");
        if(!id||fields.types["job-id"]!=0x21)status=0x0400;
        else{
            for(auto& job:jobs)if(job.id==id){found=&job;break;}
            if(!found)status=0x0406;
            else if(found->source!=s.peer)status=0x0403;
            else if(op==8){
                if(!found->active())status=0x0404;
                else{
                    if(found->state==5)++printEpoch;
                    found->state=7;message("IPP · задание №"+std::to_string(id)+" отменено.");printNext();
                }
            }
        }
    }else if(op!=11)status=0x0501;
    auto response=ippHeader(status,fields.id);
    if(status==0&&found&&(op==2||op==9)){
        response.push_back(2);
        ippAttr(response,0x45,"job-uri",uri+"/"+std::to_string(found->id));
        ippAttr(response,0x21,"job-id",binary32(found->id));ippAttr(response,0x23,"job-state",binary32(found->state));
        ippAttr(response,0x44,"job-state-reasons",found->state==7?"job-canceled-by-user":found->state==9?"job-completed-successfully":"none");
        ippAttr(response,0x21,"job-impressions",binary32(found->pages));
        ippAttr(response,0x21,"job-impressions-completed",binary32(found->printed));
        ippAttr(response,0x42,"job-name",found->title);
    }else if(status==0&&op==11){
        response.push_back(4);
        ippAttr(response,0x45,"printer-uri-supported",uri);
        ippAttr(response,0x42,"printer-name",host.hostname);
        ippAttr(response,0x23,"printer-state",binary32(active()?4:3));
        ippAttr(response,0x44,"printer-state-reasons","none");
        ippAttr(response,0x22,"printer-is-accepting-jobs",std::string(1,char(active()<24)));
        ippAttr(response,0x21,"queued-job-count",binary32(active()));
        ippAttr(response,0x21,"pages-per-minute",binary32(settings.pagesPerMinute));
        ippAttr(response,0x49,"document-format-supported","text/plain");
        for(int code:{2,4,8,9,11})ippAttr(response,0x23,code==2?"operations-supported":"",binary32(code));
    }
    response.push_back(3);
    s.write("HTTP/1.1 200 OK\r\nConnection: close\r\n"+mediaBody(text(response),"application/ipp"));s.close();
}
