#include "Feedback.h"
#include <QDataStream>
#include <QFile>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <xaudio2.h>
#endif

namespace feedback {
using namespace std::chrono;
static qint64 clockMs(){return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();}
Tone cue(const QString& key){
    if(key=="pc"||key=="laptop"||key=="printer"||key=="phone")return Computer;
    if(key=="router"||key=="firewall")return Router;
    if(key=="switch")return Switch;
    if(key=="server")return Server;
    if(key=="ap"||key=="camera"||key=="iot")return Wireless;
    if(key=="plug")return Plug;
    if(key=="select"||key=="checkpoint")return Select;
    if(key=="solved")return Solved;
    if(key=="place")return Place;
    if(key=="remove")return Remove;
    if(key=="wall")return Wall;
    if(key=="page")return Page;
    return Tap;
}
// Offline edited mono Foley. Read once on the playback worker. Little-endian
// lengths are checked against the embedded resource before allocating.
using Bank=std::array<std::array<Samples,4>,Count>;
static Bank loadBank(){
    QFile f(":/feedback/soft.ntpcm");
    if(!f.open(QIODevice::ReadOnly)||f.read(4)!="NTF1")return {};
    QDataStream reader(&f);
    reader.setByteOrder(QDataStream::LittleEndian);
    quint16 count=0,variations=0;
    quint32 frequency=0;
    reader>>count>>variations>>frequency;
    if(count!=Count||variations!=4||frequency!=rate)return {};
    Bank bank;
    for(auto& variants:bank)for(auto& sample:variants){
        quint32 length=0;
        reader>>length;
        if(length==0||length>rate||length*2>f.bytesAvailable())return {};
        sample.resize(length);
        if(reader.readRawData(reinterpret_cast<char*>(sample.data()),int(length*2))!=int(length*2))return {};
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
        qFromLittleEndian<qint16>(sample.data(),length,sample.data());
#endif
    }
    if(!f.atEnd()||reader.status()!=QDataStream::Ok)return {};
    return bank;
}
static const Bank& sounds(){
    static const Bank data=loadBank();
    return data;
}
Samples render(Tone tone,int variant){
    return sounds().at(tone).at(std::clamp(variant,0,3));
}

#ifdef Q_OS_WIN
// Own a private XAudio2 graph on a worker thread. The OS mixer and other
// applications are never adjusted. Load only the copy shipped with Windows.
struct Output {
    HMODULE library=nullptr;
    IXAudio2* engine=nullptr;
    IXAudio2MasteringVoice* master=nullptr;
    std::array<IXAudio2SourceVoice*,4> voices{};
    bool com=false;
    bool start(){
        com=SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED));
        library=LoadLibraryExW(L"xaudio2_9.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!library)return false;
        auto create=reinterpret_cast<decltype(&XAudio2Create)>(GetProcAddress(library,"XAudio2Create"));
        if(!create||FAILED(create(&engine,0,XAUDIO2_DEFAULT_PROCESSOR))||
           FAILED(engine->CreateMasteringVoice(&master)))return false;
        WAVEFORMATEX fmt{WAVE_FORMAT_PCM,1,rate,rate*2,2,16,0};
        for(auto& voice:voices){
            if(FAILED(engine->CreateSourceVoice(&voice,&fmt))||FAILED(voice->Start()))return false;
        }
        return true;
    }
    bool submit(const Samples& sample,float gain){
        for(auto voice:voices){
            XAUDIO2_VOICE_STATE state{};
            voice->GetState(&state,XAUDIO2_VOICE_NOSAMPLESPLAYED);
            if(state.BuffersQueued)continue;
            XAUDIO2_BUFFER buf{};
            buf.AudioBytes=UINT32(sample.size()*sizeof(sample[0]));
            buf.pAudioData=reinterpret_cast<const BYTE*>(sample.data());
            buf.Flags=XAUDIO2_END_OF_STREAM;
            return SUCCEEDED(voice->SetVolume(gain))&&SUCCEEDED(voice->SubmitSourceBuffer(&buf));
        }
        return true; // never queue a backlog during fast clicks
    }
    ~Output(){
        for(auto voice:voices)if(voice)voice->DestroyVoice();
        if(master)master->DestroyVoice();
        if(engine)engine->Release();
        if(library)FreeLibrary(library);
        if(com)CoUninitialize();
    }
};
#endif
#ifdef NETTRACER_QA
bool silentOutputCheck(){
#ifdef Q_OS_WIN
    Samples silence(rate/30,0);
    Output out;
    if(!out.start()||!out.submit(silence,0))return false;
    for(int count=0;count<70;++count){
        std::this_thread::sleep_for(milliseconds(10));
        XAUDIO2_VOICE_STATE state{};
        out.voices[0]->GetState(&state,0);
        if(!state.BuffersQueued)return true;
    }
    return false;
#else
    return true;
#endif
}
#endif
}

struct Feedback::Player {
    std::mutex guard;
    std::condition_variable changed;
    int pending=-1;
    int level=0;
    bool stop=false;
    std::thread worker;
    Player():worker([this]{run();}){}
    void queue(int note,int volume){
        {std::lock_guard lock(guard);pending=note;level=volume;}
        changed.notify_one();
    }
    void run(){
#ifdef Q_OS_WIN
        using namespace feedback;
        auto& bank=sounds();
        if(bank.front().front().empty())return;
        std::unique_ptr<Output> out;
        auto boot=[&]{
            out=std::make_unique<Output>();
            if(!out->start())out.reset();
        };
        boot();
        qint64 lastTry=clockMs();
        std::array<unsigned,Count> variations{};
        uint32_t state=uint32_t(clockMs())|1;
        for(;;){
            std::unique_lock lock(guard);
            changed.wait(lock,[this]{return stop||pending>=0;});
            if(stop)break;
            int id=pending,vol=level;
            pending=-1;lock.unlock();
            if(!out&&clockMs()-lastTry>3000){lastTry=clockMs();boot();}
            state^=state<<13;state^=state>>17;state^=state<<5;
            auto& v=variations[id];v=(v+1+(state%3))%4;
            if(out&&!out->submit(bank[id][v],vol/100.f))out.reset();
        }
#endif
    }
    ~Player(){
        {std::lock_guard lock(guard);stop=true;}
        changed.notify_one();
        if(worker.joinable())worker.join();
    }
};

#ifdef NETTRACER_QA
Feedback::Feedback(bool automated,QObject* parent):QObject(parent),quiet(automated){}
#else
Feedback::Feedback(QObject* parent):QObject(parent){}
#endif
Feedback::~Feedback()=default;
bool Feedback::supported()const{
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}
void Feedback::adjust(bool on,int volume){
    enabled=on;
    level=std::clamp(volume,0,100);
    if(enabled&&level&&!quiet&&supported()&&!player)player=std::make_unique<Player>();
    if(!enabled||!level){if(player)player->queue(-1,0);lastAt=-500;}
}
void Feedback::play(QString key){
    if(!enabled||!level||key.isEmpty())return;
    auto now=feedback::clockMs();
    auto tone=feedback::cue(key);
    if(now-lastAt<48&&tone!=feedback::Solved&&tone!=feedback::Plug&&key!="preview")return;
    int gain=level;
    if(key=="preview"){
        static constexpr auto demo=std::array{feedback::Computer,feedback::Router,feedback::Plug,feedback::Place,feedback::Solved};
        tone=demo[preview];preview=(preview+1)%int(demo.size());
    }else if(tone!=feedback::Solved&&tone!=feedback::Plug&&now-lastAt<230){
        // Device selection may be rapid. Keep the first sound in front.
        gain=std::max(1,int(std::lround(level*(.61+.39*(now-lastAt)/230.))));
    }
    if(key=="checkpoint")gain=std::max(1,gain*2/3);
    lastAt=now;
    if(player)player->queue(int(tone),gain);
#ifdef NETTRACER_QA
    last=key;++serial;
    emit played();
#endif
}
