// RFC 8010 §3/§4 and RFC 8011 §4.2.1, text/plain Print-Job on TCP 631.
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
bool ippRead(const std::string& body,std::map<std::string,std::string>& attrs,size_t& pos){
    if(body.size()<10||body[0]!=1||body[1]!=1||body[8]!=1)return false;
    auto p=reinterpret_cast<const uint8_t*>(body.data());
    for(pos=9;pos<body.size();){
        auto tag=p[pos++];
        if(tag==3)return attrs["attributes-charset"]=="utf-8"&&attrs.count("attributes-natural-language");
        if(tag==2)continue;
        if(tag<0x10||pos+2>body.size()||attrs.size()>18)return false;
        size_t key=rd16(p+pos);pos+=2;
        if(key>255||!key||pos+key+2>body.size())return false;
        auto name=body.substr(pos,key);pos+=key;
        size_t len=rd16(p+pos);pos+=2;
        if(len>1024||pos+len>body.size())return false;
        attrs[name]=body.substr(pos,len);pos+=len;
    }
    return false;
}
}
bool Peripherals::print(Ipv4 target,const std::string& document){
    auto id=++sequence;
    auto b=ippHeader(2,id);
    auto url="ipp://"+target.str()+":631/ipp/print";
    ippAttr(b,0x45,"printer-uri",url);
    ippAttr(b,0x42,"requesting-user-name","student");
    ippAttr(b,0x42,"job-name","Документ "+std::to_string(id));
    ippAttr(b,0x49,"document-format","text/plain");
    b.push_back(3);append(b,document);
    auto payload="POST /ipp/print HTTP/1.1\r\nHost: "+target.str()+":631\r\nConnection: close\r\n"+mediaBody(text(b),"application/ipp");
    auto conn=io.connect(target,631,[this,id,payload](Stream& s,Stream::Event e){
        if(e==Stream::Ready){s.write(payload);return;}
        if(e!=Stream::Data){message("IPP · не получили ответа. Проверьте адрес принтера, службу и TCP 631.");return;}
        std::string headers,body;
        if(!popMessage(s,headers,body))return;
        auto p=reinterpret_cast<const uint8_t*>(body.data());
        size_t pos=0;std::map<std::string,std::string> attributes;
        if(first(headers)!="HTTP/1.1 200 OK"||!ippRead(body,attributes,pos)||rd32(p+4)!=id||
           rd16(p+2)!=0||attributes["job-id"].size()!=4)message("IPP · принтер отклонил задание.");
        else{
            auto number=rd32(reinterpret_cast<const uint8_t*>(attributes["job-id"].data()));
            ++total;message("IPP · "+s.peer.str()+" принял задание №"+std::to_string(number)+".");
        }
        s.close();
    });
    if(conn)message("IPP · подключение к "+target.str()+" по TCP 631.");
    return bool(conn);
}
void Peripherals::servePrint(Stream& s,Stream::Event e){
    if(e!=Stream::Data)return;
    std::string header,body;
    if(!popMessage(s,header,body))return;
    std::map<std::string,std::string> attributes;size_t pos=0;
    auto p=reinterpret_cast<const uint8_t*>(body.data());
    bool valid=first(header)=="POST /ipp/print HTTP/1.1"&&field(header,"Content-Type")=="application/ipp"&&
            ippRead(body,attributes,pos)&&rd16(p+2)==2&&attributes["document-format"]=="text/plain"&&
            attributes["printer-uri"].rfind("ipp://",0)==0&&pos<body.size()&&body.size()-pos<=8192;
    auto response=ippHeader(valid?0:0x0400,body.size()<8?0:rd32(p+4));
    if(valid){
        uint32_t id=++jobId;
        if(jobs.size()>=24)jobs.pop_front();
        jobs.push_back({id,s.peer,attributes["job-name"],body.substr(pos),false});
        message("IPP · задание №"+std::to_string(id)+" получено от "+s.peer.str()+".");
        response.push_back(2);
        ippAttr(response,0x45,"job-uri","ipp://"+s.local.str()+":631/ipp/print/"+std::to_string(id));
        ippAttr(response,0x21,"job-id",binary32(id));ippAttr(response,0x23,"job-state",binary32(3));
        ippAttr(response,0x44,"job-state-reasons","none");
        host.eng->scheduleFor(&host,450*MS,[this,id]{
            for(auto& job:jobs)if(job.id==id){job.done=true;++total;message("Задание №"+std::to_string(id)+" напечатано.");break;}
        });
    }
    response.push_back(3);
    s.write("HTTP/1.1 200 OK\r\nConnection: close\r\n"+mediaBody(text(response),"application/ipp"));s.close();
}
