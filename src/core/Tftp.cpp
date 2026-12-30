#include "Services.h"

namespace net {
namespace {
using Bytes=std::vector<uint8_t>;
using Options=std::map<std::string,unsigned>;
// The virtual disk uses LF. Encode once, before segmenting: retransmitting
// a window must reproduce the same bytes, even if a CR pair was split.
std::string wireFile(const std::string& file,bool netascii){
    if(!netascii)return file;
    std::string out;out.reserve(file.size());
    for(char c:file){
        if(c=='\n')out.append("\r\n");
        else if(c=='\r')out.append("\r\0",2);
        else out.push_back(c);
    }
    return out;
}
size_t wireLimit(bool netascii){return VirtualFiles::maxSize*(netascii?2:1);}
void appendNetascii(std::string& file,bool& pendingCr,const Bytes& packet){
    // RFC 764. Preserve a lone CR like tftp-hpa. Interpret the next byte
    // once, only on acceptance of the next in-order DATA block.
    for(size_t i=4;i<packet.size();++i){
        char c=char(packet[i]);
        if(pendingCr&&c=='\n')file.back()='\n';
        else if(!pendingCr||c!='\0')file.push_back(c);
        pendingCr=c=='\r';
    }
}
void appendOption(Bytes& out,const std::string& name,unsigned number){
    auto s=std::to_string(number);
    out.insert(out.end(),name.begin(),name.end());out.push_back(0);
    out.insert(out.end(),s.begin(),s.end());out.push_back(0);
}
bool validOptions(unsigned block,unsigned window,unsigned timeout){
    return (!block||(block>=8&&block<=65464))&&window<=65535&&timeout<=255;
}
std::optional<Options> parseOptions(const Bytes& data,size_t k,bool response){
    if(k>data.size()||data.size()>512)return {};
    Options out;
    while(k<data.size()){
        size_t first=k;
        while(k<data.size()&&data[k])++k;
        if(first==k||k==data.size())return {};
        std::string key(data.begin()+first,data.begin()+k);
        for(char& c:key)c=char(std::tolower(static_cast<unsigned char>(c)));
        first=++k;while(k<data.size()&&data[k])++k;
        if(first==k||k==data.size()||out.count(key))return {};
        if(key=="timeout"||key=="tsize"||key=="blksize"||key=="windowsize"){
            unsigned val=0;
            auto p=reinterpret_cast<const char*>(data.data());
            auto number=std::from_chars(p+first,p+k,val);
            if(number.ec!=std::errc{}||number.ptr!=p+k||(!val&&key!="tsize"))return {};
            if(key=="blksize"&&(val<8||val>65464))return {};
            if(key=="windowsize"&&val>65535)return {};
            if(key=="timeout"&&val>255)return {};
            out[key]=val;
        }else if(response)return {};
        ++k;
    }
    return out;
}
}
void NetworkServices::closeTransfer(uint16_t port){
    udp->close(port);sessions.erase(port);
}
void NetworkServices::tftpError(uint16_t port,Ipv4 ip,uint16_t remote,uint16_t code,const std::string& msg){
    Bytes e(4);wr16(e.data(),5);wr16(e.data()+2,code);
    e.insert(e.end(),msg.begin(),msg.end());e.push_back(0);
    send(port,ip,remote,e);
}
void NetworkServices::armTransfer(Transfer& t){
    auto port=t.port;auto generation=t.generation=++nonce;
    // Backoff after loss. A completed receiver lingers to repeat its last
    // ACK if it was lost, without committing the same file a second time.
    auto wait=Ns(t.timeout)*SEC*(t.done?3u:(1u<<std::min(t.retries,5u)));
    eng->scheduleFor(owner,wait,[this,port,generation](){
        auto it=sessions.find(port);
        if(it==sessions.end()||it->second.generation!=generation)return;
        auto& current=it->second;
        if(current.done||current.retries++>=5){
            if(!current.done&&current.client)print("TFTP: время ожидания истекло.");
            closeTransfer(port);return;
        }
        // RFC 1123 §4.2.3.1. Once DATA has been acknowledged, let the
        // sender retry. Repeat that ACK only in response to duplicate DATA.
        // Keep the idle expiry, initial handshake and partial-window ACKs.
        if(!current.sending&&current.block&&current.block==current.acknowledged){
            armTransfer(current);return;
        }
        ++tftpRetries;
        if(current.sending&&current.highest)data(current);
        else if(!current.sending&&current.block>current.acknowledged)ack(current);
        else transmit(current);
    });
}
void NetworkServices::transmit(Transfer& t){
    send(t.port,t.peer,t.remote?t.remote:69,t.last,t.local);
    armTransfer(t);
}
void NetworkServices::ack(Transfer& t){
    t.last.assign(4,0);wr16(t.last.data(),4);wr16(t.last.data()+2,t.block);
    t.acknowledged=t.block;++tftpAcks;transmit(t);
}
void NetworkServices::data(Transfer& t){
    // RFC 7440, restart each window at the first unacknowledged block.
    // The local disk is 64 KiB, so even 8-byte blocks never wrap.
    t.highest=t.block;
    for(unsigned i=0;i<t.window;++i){
        size_t start=size_t(t.highest)*t.blockSize;
        if(start>t.data.size())break;
        size_t bytes=std::min<size_t>(t.blockSize,t.data.size()-start);
        t.last.assign(bytes+4,0);
        wr16(t.last.data(),3);wr16(t.last.data()+2,++t.highest);
        std::copy_n(t.data.data()+start,bytes,t.last.data()+4);
        ++tftpBlocks;
        send(t.port,t.peer,t.remote,t.last,t.local);
        if(bytes<t.blockSize)break;
    }
    armTransfer(t);
}
bool NetworkServices::negotiate(Transfer& t,const Options& options){
    for(auto& [key,v]:options){
        if(t.client){
            auto it=t.options.find(key);if(it==t.options.end())return false;
            if((key=="timeout"&&v!=it->second)||(key!="tsize"&&v>it->second))return false;
        }
        if(key=="tsize"){
            if(v>wireLimit(t.netascii)||(t.sending&&v!=t.data.size()))return false;
            if(!t.sending)t.expected=v;
        }
    }
    t.options=options;
    if(options.count("blksize"))t.blockSize=options.at("blksize");
    if(options.count("windowsize"))t.window=options.at("windowsize");
    if(options.count("timeout"))t.timeout=options.at("timeout");
    return true;
}
void NetworkServices::process(uint16_t port,const Datagram& d){
    auto it=sessions.find(port);if(it==sessions.end()||d.data.size()<4)return;
    auto& t=it->second;auto op=rd16(d.data.data()),block=rd16(d.data.data()+2);
    if(d.srcIp!=t.peer||d.dstIp!=t.local||!d.srcPort||(t.remote&&d.srcPort!=t.remote)){
        if(op!=5&&d.srcPort)tftpError(port,d.srcIp,d.srcPort,5,"Unknown transfer ID");
        return;
    }
    if(op==5){
        if(t.client)print("TFTP: ошибка "+std::to_string(block)+" · "+
                          std::string(d.data.begin()+4,std::find(d.data.begin()+4,d.data.end(),0)));
        closeTransfer(port);return;
    }
    if(op==6){
        if(!t.client||t.block)return;
        if(t.remote){
            if(!t.sending)send(t.port,t.peer,t.remote,t.last,t.local);
            return;
        }
        auto options=parseOptions(d.data,2,true);
        if(!t.optionsPending||!options||options->empty()||!negotiate(t,*options)){
            tftpError(port,d.srcIp,d.srcPort,8,"Option negotiation failed");
            print("TFTP: сервер ответил неподходящими параметрами.");
            closeTransfer(port);return;
        }
        t.remote=d.srcPort;t.retries=0;t.optionsPending=false;++tftpOacks;
        print("TFTP · блок "+std::to_string(t.blockSize)+" Б, окно "+std::to_string(t.window)+
              ", ожидание "+std::to_string(t.timeout)+" с"+
              (t.expected?", файл "+std::to_string(*t.expected)+" Б":""));
        if(t.sending)data(t);else ack(t);
        return;
    }
    if(t.sending&&op==4&&d.data.size()==4){
        // A duplicate ACK never starts another unsolicited DATA cycle.
        if(block<t.block||block>t.highest||(block==t.block&&t.highest))return;
        if(!t.remote)t.remote=d.srcPort;
        t.optionsPending=false;t.block=block;t.retries=0;
        if(t.lastBlock()){
            if(t.client)print("TFTP: отправлено "+std::to_string(t.data.size())+
                              (t.netascii?" байт в сети · ":" байт · ")+t.name);
            closeTransfer(port);return;
        }
        data(t);
    }else if(!t.sending&&op==3&&d.data.size()<=t.blockSize+4){
        if(block!=t.block+1||t.done){
            if(t.remote&&t.block&&t.block==t.acknowledged&&block==t.block)
                send(port,t.peer,t.remote,t.last,t.local);
            else if(t.remote&&!t.done&&block>t.block+1&&t.block>t.acknowledged)ack(t);
            return;
        }
        if(!t.remote)t.remote=d.srcPort;
        t.optionsPending=false;t.retries=0;
        // Every preceding DATA block is full. Count transfer octets before
        // converting text; the disk quota applies to the decoded file.
        size_t wireBytes=size_t(t.block)*t.blockSize+d.data.size()-4;
        bool last=d.data.size()<t.blockSize+4;
        if(t.expected&&(wireBytes>*t.expected||(last&&wireBytes!=*t.expected))){
            tftpError(port,t.peer,t.remote,0,"Transfer size mismatch");
            if(t.client)print("TFTP: размер не совпал с согласованным.");
            closeTransfer(port);return;
        }
        if(t.netascii)appendNetascii(t.data,t.pendingCr,d.data);
        else t.data.append(d.data.begin()+4,d.data.end());
        if(t.data.size()>VirtualFiles::maxSize||(last&&!disk.write(t.name,t.data))){
            tftpError(port,t.peer,t.remote,3,"Disk full");
            if(t.client)print("TFTP: нет места на диске.");
            closeTransfer(port);return;
        }
        t.block=block;t.done=last;
        if(last&&t.client)print("TFTP: получено "+std::to_string(t.data.size())+" байт · "+t.name);
        if(last||unsigned(t.block-t.acknowledged)>=t.window)ack(t);
        else if(t.block==t.acknowledged+1)armTransfer(t);
    }
}
NetworkServices::Transfer* NetworkServices::openSession(Ipv4 local,Ipv4 peer,uint16_t remote,const std::string& name,bool sending,bool client,uint16_t sourcePort){
    if(sessions.size()>=48||!local.v)return nullptr;
    auto port=sourcePort?sourcePort:udp->ephemeralPort();
    if(!port||udp->socks.count(port))return nullptr;
    auto& t=sessions[port];t.name=name;t.sending=sending;t.client=client;
    t.local=local;t.port=port;t.remote=remote;t.peer=peer;
    listen(port,[this,port](const Datagram& d){process(port,d);});
    return &t;
}
void NetworkServices::request(const Datagram& d){
    if(d.data.size()<6||d.data.size()>512||!d.srcPort||!d.srcIp.v||d.dstIp.isLimitedBroadcast())return;
    auto op=rd16(d.data.data());
    if(op!=1&&op!=2){if(op!=5)tftpError(69,d.srcIp,d.srcPort,4,"Expected RRQ or WRQ");return;}
    std::string request(d.data.begin()+2,d.data.end());
    auto sep=request.find('\0');if(sep==std::string::npos)return;
    auto second=request.find('\0',sep+1);if(second==std::string::npos)return;
    auto name=request.substr(0,sep),mode=request.substr(sep+1,second-sep-1);
    for(auto& c:mode)c=char(std::tolower(static_cast<unsigned char>(c)));
    bool netascii=mode=="netascii";
    if(!netascii&&mode!="octet"){tftpError(69,d.srcIp,d.srcPort,4,"Use octet or netascii mode");return;}
    if(!VirtualFiles::valid(name)||(op==2&&!writable)){tftpError(69,d.srcIp,d.srcPort,2,"Access violation");return;}
    if(op==1&&!disk.files.count(name)){tftpError(69,d.srcIp,d.srcPort,1,"File not found");return;}
    for(auto& [port,t]:sessions)if(!t.client&&t.peer==d.srcIp&&t.remote==d.srcPort&&t.local==d.dstIp){
        if(t.name!=name||t.sending!=(op==1)||t.netascii!=netascii||t.block)return;
        if(t.sending&&t.highest)data(t);else send(port,t.peer,t.remote,t.last,t.local);
        return;
    }
    auto options=parseOptions(d.data,second+3,false);
    if(!options){tftpError(69,d.srcIp,d.srcPort,8,"Invalid option");return;}
    if(!acceptFileOptions)options->clear();
    if(options->count("tsize")){
        auto value=options->at("tsize");
        if(op==1){
            if(value){tftpError(69,d.srcIp,d.srcPort,8,"Use tsize 0");return;}
            // A text file's disk size is not its wire length. Omit tsize
            // for netascii RRQ per RFC 2347, keeping other accepted options.
            if(netascii)options->erase("tsize");
            else options->at("tsize")=unsigned(disk.files.at(name).size());
        }else if(value>wireLimit(netascii)){tftpError(69,d.srcIp,d.srcPort,3,"Disk full");return;}
    }
    if(options->count("windowsize"))options->at("windowsize")=std::min(32u,options->at("windowsize"));
    auto t=openSession(d.dstIp,d.srcIp,d.srcPort,name,op==1,false);
    if(!t){tftpError(69,d.srcIp,d.srcPort,0,"Server busy");return;}
    t->netascii=netascii;
    if(op==1)t->data=wireFile(disk.files.at(name),netascii);
    if(!options->empty()){
        if(!negotiate(*t,*options)){
            tftpError(t->port,d.srcIp,d.srcPort,8,"Invalid option");closeTransfer(t->port);return;
        }
        t->last={0,6};t->optionsPending=true;
        for(auto& [key,v]:t->options)appendOption(t->last,key,v);
        ++tftpOacks;transmit(*t);
    }else if(op==1)data(*t);
    else ack(*t);
}
void NetworkServices::serveFiles(bool enabled,bool allowWrites){
    tftpServer=enabled;writable=enabled&&allowWrites;
    if(enabled)listen(69,[this](const Datagram& d){request(d);});
    else udp->close(69);
    for(auto it=sessions.begin();it!=sessions.end();){
        auto& t=it->second;
        if(!t.client&&(!enabled||(!t.sending&&!writable))){udp->close(it->first);it=sessions.erase(it);}
        else ++it;
    }
}
std::string NetworkServices::transfer(Ipv4 host,const std::string& name,bool upload,unsigned blockSize,unsigned window,
                                      unsigned seconds,bool askSize,uint16_t localPort,bool netascii){
    if(!udp||!host.v||host.octet(0)>=224||!VirtualFiles::valid(name))return "TFTP: проверьте адрес и имя файла.";
    if(!validOptions(blockSize,window,seconds))return "TFTP: блок 8–65464 байт, окно 1–65535 блоков, ожидание 1–255 с.";
    if(upload&&!disk.files.count(name))return "TFTP: локальный файл не найден.";
    if(localPort&&localPort<1024)return "TFTP: порт клиента от 1024 до 65535.";
    if(localPort&&udp->socks.count(localPort))return "TFTP: порт "+std::to_string(localPort)+" занят. Подождите или укажите другой.";
    auto t=openSession(source(host),host,0,name,upload,true,localPort);
    if(!t)return "TFTP: проверьте IPv4, маршрут или число открытых передач.";
    t->netascii=netascii;
    if(upload)t->data=wireFile(disk.files.at(name),netascii);
    t->last={0,uint8_t(upload?2:1)};
    t->last.insert(t->last.end(),name.begin(),name.end());
    if(netascii)t->last.insert(t->last.end(),{0,'n','e','t','a','s','c','i','i',0});
    else t->last.insert(t->last.end(),{0,'o','c','t','e','t',0});
    if(blockSize)t->options["blksize"]=blockSize;
    if(window)t->options["windowsize"]=window;
    if(seconds)t->options["timeout"]=seconds;
    if(askSize)t->options["tsize"]=unsigned(t->data.size());
    for(auto& [key,v]:t->options)appendOption(t->last,key,v);
    t->optionsPending=!t->options.empty();
    transmit(*t);
    return "TFTP: "+std::string(upload?"отправка ":"загрузка ")+name;
}
} // namespace net
