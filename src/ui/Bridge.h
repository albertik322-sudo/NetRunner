#pragma once
#include "Network.h"
#include <QObject>
#include <QTimer>
#include <QElapsedTimer>
#include <QUrl>
#include <deque>
#include <QLockFile>
class QJsonObject;
class Bridge: public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    Q_PROPERTY(QVariantList links READ links NOTIFY changed)
    Q_PROPERTY(QVariantList notes READ notes NOTIFY changed)
    Q_PROPERTY(QVariantList walls READ walls NOTIFY changed)
    Q_PROPERTY(QVariantList materials READ materials CONSTANT)
    Q_PROPERTY(QVariantList specimens READ specimens CONSTANT)
    Q_PROPERTY(QVariantMap lesson READ lesson NOTIFY changed)
    Q_PROPERTY(QVariantMap progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(bool analyzing READ analyzing NOTIFY analyzingChanged)
    Q_PROPERTY(bool planning READ planning NOTIFY suggestionsChanged)
    Q_PROPERTY(QVariantMap plans READ plans NOTIFY suggestionsChanged)
    Q_PROPERTY(int practiceId READ practiceId NOTIFY changed)
    Q_PROPERTY(QVariantMap bestResult READ bestResult NOTIFY progressChanged)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString presetKey READ presetKey NOTIFY changed)
    Q_PROPERTY(QString path READ path NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(bool undoAvailable READ undoAvailable NOTIFY changed)
    Q_PROPERTY(bool redoAvailable READ redoAvailable NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY playback)
    Q_PROPERTY(double speed READ speed NOTIFY playback)
    Q_PROPERTY(bool paced READ paced WRITE setPaced NOTIFY playback)
    Q_PROPERTY(double seconds READ seconds NOTIFY tick)
    Q_PROPERTY(int count READ count NOTIFY traffic)
    Q_PROPERTY(QVariantList library READ library CONSTANT)
    Q_PROPERTY(QString recovery READ recovery NOTIFY recoveryChanged)
public:
    explicit Bridge(QObject* parent=nullptr,bool ephemeral=false,QString recoveryDir={});
    QJsonObject diagnosticTopology(int selected,int focusWire,int frameId) const;
    List devices()const;
    List links()const;
    List notes()const{return net_->notes;}
    List walls()const{return net_->walls;}
    List materials()const{return Network::materials();}
    List specimens()const{return Network::specimens();}
    Q_INVOKABLE int wall(QVariantMap data);
    Q_INVOKABLE bool applyAirPlan(QVariantMap changes);
    Q_INVOKABLE QVariantMap fadingProfile(double x,double y,int id,QVariantMap preview={})const;
    Q_INVOKABLE QVariantMap radioLens(QVariantMap settings)const{
        rf::Site site;
        Network::previewSite(site,settings);
        return {{"frequency",site.band.frequency()},{"one",site.levelAtOneMetre()},
                {"floor",site.floorDbm()},{"threshold",site.threshold()},{"slope",site.slope()},
                {"spacing",rf::c0/site.band.frequency()*4.e-4}};
    }
    Q_INVOKABLE QVariantList measureFor(double x,double y,int id,double tx,int receiver=0)const{
        if(!std::isfinite(tx)||tx< -5||tx>32)return {};
        return net_->measure(x,y,id,false,nullptr,nullptr,tx,receiver);
    }
    Q_INVOKABLE QVariantList measure(double x,double y,int id)const{return net_->measure(x,y,id);}
    Q_INVOKABLE QVariantMap previewRadio(double x,double y,int ap,QVariantMap moved,QVariantList draft,double tx=15.,int receiver=0)const{
        if(ap<0||draft.size()>257||!std::isfinite(tx)||tx< -5||tx>32)return {};
        return net_->measure(x,y,ap,false,&moved,&draft,tx,receiver).value(0).toMap();
    }
    Q_INVOKABLE QVariantList channels(int ap)const{return net_->channels(ap);}
    Q_INVOKABLE QVariantList channelPlan(int ap,int band,int width)const{return net_->channels(ap,band,width);}
    Q_INVOKABLE QVariantList forecastChannels(int ap,int band,int width,QVariantMap settings)const{return net_->channels(ap,band,width,settings);}
    Q_INVOKABLE QVariantList surveyBand(int id,int band)const{return net_->survey(id,band);}
    Map lesson()const;
    QString title()const{return net_->title;}
    QString path()const{return file_;}
    bool dirty()const{return dirty_;}
    bool undoAvailable()const{return !past.empty();}
    bool redoAvailable()const{return !future.empty();}
    bool running()const{return playing;}
    double speed()const{return rate;}
    bool paced()const{return paced_;}
    void setPaced(bool on){paced_=on;hold=0;emit playback();}
    Q_INVOKABLE bool probe(int from,int to,QString portName={});
    Q_INVOKABLE QVariantMap probeStatus() const;
    Q_INVOKABLE void captureFilter(QString protocol,int wire);
    Q_INVOKABLE QVariantMap compareFrames(int before,int after) const;
    Q_INVOKABLE QVariantMap hop(int serial) const;
#ifdef NETTRACER_QA
    Q_INVOKABLE void benchmarkNetwork(int count);
#endif
    double seconds()const{return double(net_->engine.now())/SEC;}
    int count()const{return int(records.size());}
    List library()const;
    QString recovery()const{return recovery_;}
    Q_INVOKABLE QVariantMap info(int id)const;
    Q_INVOKABLE QVariantMap stationInfo(int id)const;
    Q_INVOKABLE QVariantMap providerInfo(int id)const;
    Q_INVOKABLE QVariantMap monitoringInfo(int id)const;
    Q_INVOKABLE QVariantMap applicationInfo(int id)const;
    Q_INVOKABLE QVariantMap ipv6Info(int id)const;
    Q_INVOKABLE QVariantMap firewallInfo(int id)const;
    Q_INVOKABLE QVariantMap firewallTest(int id,const QVariantMap& request)const;
    Q_INVOKABLE QVariantMap arpWalk(bool remote)const;
    Q_INVOKABLE QVariantMap lessonExchange(bool retry);
    Q_INVOKABLE QVariantMap arpPractice(bool again);
    Q_INVOKABLE QString output(int id)const;
    Q_INVOKABLE QString complete(int id,QString command)const;
    Q_INVOKABLE QStringList history(int id)const;
    Q_INVOKABLE void clearOutput(int id);
    Q_INVOKABLE QVariantList commandList(int id,QString prefix)const;
    Q_INVOKABLE bool exportOutput(QUrl file,int id);
    Q_INVOKABLE QString prompt(int id)const;
    Q_INVOKABLE QString webPage(int id)const;
    Q_INVOKABLE QVariantMap webStatus(int id)const;
    Q_INVOKABLE void navigate(int id,int delta);
    Q_INVOKABLE QString newProxyUser()const;
    Q_INVOKABLE QVariantList proxyServers(int id)const;
    Q_INVOKABLE QVariantMap fileData(int id,QString name)const;
    Q_INVOKABLE QString logText(int id)const;
    Q_INVOKABLE QString clockText(int id)const;
    Q_INVOKABLE QVariantList survey(int id)const{return net_->survey(id);}
    Q_INVOKABLE QString config(int id)const;
    Q_INVOKABLE void execute(int id,QString command);
    Q_INVOKABLE void browse(int id,QString url);
    Q_INVOKABLE bool configure(int id,QVariantMap options);
    Q_INVOKABLE QVariantMap dhcpInfo(int id,QVariantMap query={})const{
        return net_->dhcpInfo(id,query);
    }
    Q_INVOKABLE QVariantMap accessInfo(int id,QString name,QVariantMap query={})const{
        auto d=net_->get(id);return d?d->accessInfo(name,query):Map{};
    }
    Q_INVOKABLE QVariantMap routingInfo(int id,QString kind,bool live=false)const{
        auto d=net_->get(id);return d?d->routingInfo(kind,live):Map{};
    }
    Q_INVOKABLE QVariantList guardTest(int id,QString port)const;
    Q_INVOKABLE QVariantMap tunnelSuggestion(int id,int remote)const{return net_->tunnelSuggestion(id,remote);}
    Q_INVOKABLE int add(QString type,double x,double y);
    Q_INVOKABLE int connectPorts(int a,QString pa,int b,QString pb,QString kind,double length=5,bool fixed=false);
    Q_INVOKABLE bool setCableLength(int id,bool fixed,double length=5);
    Q_INVOKABLE int annotate(QString text,double x,double y,double w,double h);
    Q_INVOKABLE void moveItems(QVariantList values);
    Q_INVOKABLE void removeItems(QVariantList ids);
    Q_INVOKABLE QVariantList duplicate(QVariantList ids);
    Q_INVOKABLE bool copySelection(QVariantList ids);
    Q_INVOKABLE QVariantList pasteSelection();
    Q_INVOKABLE void undo(bool forward);
    Q_INVOKABLE void play(bool on,double factor);
    Q_INVOKABLE void step();
    Q_INVOKABLE void clearEvents();
    Q_INVOKABLE QVariantList events(QString filter,int cable)const;
    Q_INVOKABLE QVariantMap details(int serial)const;
    Q_INVOKABLE bool save(QUrl url);
    Q_INVOKABLE bool fileConflict()const{return diskConflict;}
    Q_INVOKABLE bool open(QUrl url);
    QString presetKey()const{return preset_;}
    Q_INVOKABLE QVariantMap previewPreset(QString key)const;
    Q_INVOKABLE bool openPreset(QString key);
    Q_INVOKABLE bool example(int index);
    Q_INVOKABLE bool exportFile(QUrl url,int device,int wire);
    Q_INVOKABLE QVariantList diagnose(){return net_->issues();}
    Q_INVOKABLE QVariantMap calculate(QString ip,QString prefix);
    bool planning()const{return bool(planJob);}
    Map plans()const{return pendingPlans;}
    Q_INVOKABLE void suggest(QVariantList selected);
    Q_INVOKABLE bool applyPlan(int index);
    Q_INVOKABLE void closePlans();
    bool analyzing()const{return bool(failureJob);}
    Q_INVOKABLE void experiment(int wire,int from,int to,int seconds);
    Q_INVOKABLE void cancelExperiment();
    Q_INVOKABLE QVariantList grade();
    Q_INVOKABLE void previewGrade();
    Q_INVOKABLE void rememberSteps(QVariantList steps,int cursor);
    Q_INVOKABLE QVariantMap savedSteps()const;
    Q_INVOKABLE QVariantList assess();
    Q_INVOKABLE QVariantList savedEvaluation()const;
    Q_INVOKABLE bool checkpointLesson();
    Q_INVOKABLE bool safeToLeave();
    Q_INVOKABLE bool resumeLesson(int code,bool best=false);
    Q_INVOKABLE void upgradeScores(QString oldJson);
    Q_INVOKABLE QVariantMap rating(QVariantList results)const;
    Q_INVOKABLE void readProgress();
    Map progress()const{return courseRecords;}
    Map bestResult()const;
    int practiceId()const;
    Q_INVOKABLE bool revealHint(int step);
    Q_INVOKABLE QVariantList inferChecks(QUrl completed);
    Q_INVOKABLE bool inspectPacket(int serial);
    Q_INVOKABLE bool exportTask(QUrl url);
    Q_INVOKABLE bool assign(QVariantMap task);
    Q_INVOKABLE void discardRecovery();
    Q_INVOKABLE bool resolveRecovery(bool restore);
    Q_INVOKABLE QString local(QUrl url)const;
    Q_INVOKABLE void autosave();
    Q_INVOKABLE void pump();
    void advance(Ns span);
    Map snapshot()const{return net_->snapshot();}
    bool load(Map doc,QString file={},QString preset={});
signals:
    void changed();
    void edited();
    void recoveryChanged();
    void progressChanged();
    void previewReady(QVariantList checks);
    void experimentReady(QVariantMap result);
    void analyzingChanged();
    void suggestionsChanged();
    void reset();
    void playback();
    void tick();
    void traffic();
    void problem(QString message);
    void problemSite(QString unit,int line);
    void operation(QString kind,int target);
    void notice(QString message);
    void frame(int id,int direction,QString protocol,int serial);
private:
    struct Record {
        int serial=0,wire=0,dir=0,parent=0,a=0,b=0;bool received=false;
        uint64_t sequence=0;
        Ns time=0,serialization=0,propagation=0,queued=0;
        double metres=0;
        int visualMs=320;
        bool copper=false;
        QString from,to,protocol,summary,decision;
        Frame bytes;
    };
    void observe(int wire,const FrameSight& s);
    void bind();
    void commit(Map before);
    void refresh();
    bool replace(Map doc);
    bool write(QString path,const QByteArray& data);
    // Capture the rejecting call site without recording the error text (it may
    // contain an address, filename or command). Keep only the translation unit.
    bool fail(QString reason,const char* file=__builtin_FILE(),int line=__builtin_LINE()){
        auto unit=QString::fromUtf8(file).replace('\\','/').section('/',-1).section('.',0,0);
        emit problemSite(unit,line);emit problem(reason);return false;
    }
    bool failNet(const char* file=__builtin_FILE(),int line=__builtin_LINE()){return fail(net_->error,file,line);}
    std::unique_ptr<Network> net_;
    std::deque<Record> records;
    std::deque<QByteArray> past,future;
    std::map<std::pair<int,uint64_t>,int> pendingFrames;
    std::unique_ptr<QLockFile> autoLock,recoveryLock;
    bool backupDue=false;
    bool paced_=false;
    double hold=0;
    int deliveredId=0;
    int probeHost=0,probePeer=0,probeIdent=-1;
    Ns previousEcho=0;
    QString filterProtocol;
    int filterWire=0;
    bool matches(const Record& r) const {return (!filterWire||filterWire==r.wire)&&(filterProtocol.isEmpty()||r.protocol==filterProtocol);}
    const Record* record(int id) const;
    QByteArray status;
    void advanceFrame(Ns span);
    bool playing=true,dirty_=false,signalsPending=false,ephemeral_=false;
    double rate=1;
    QString file_,autoPath,recovery_,preset_;
    QTimer clock,backup,draftTimer;
    Map courseRecords;
    Map studySteps;
    QByteArray draftBase;
    bool draftPending=false, previewBusy=false, previewPending=false;
    void scheduleDraft();
    static QByteArray draftRevision(const Map& item);
    quint64 previewRevision=0;
    void invalidatePreview(){++previewRevision;previewPending=false;}
    std::shared_ptr<std::atomic_bool> failureJob,planJob;
    Map pendingPlans,planSource;
    QMap<int,Map> scratchDrafts,scratchBest;
    QString courseDir;
    QString recordKey()const;
    int knownLesson(const Map& task)const;
    bool storeEvaluation(const List& checks,bool draftOnly=false);
    bool writeIndex(const Map& data);
    bool readIndex(Map& destination);
    QElapsedTimer elapsed;
    Ns lastUi=0;
    int serial_=0,burst=0;
    Map initial;
    Map clipboard;
    int pasteIndex=0;
    Map selectionDoc(List ids)const;
    List insert(const Map& doc,double dx,double dy);
    QByteArray saved,diskDigest;
    bool diskConflict=false;
    List cache,cableCache;
    uint64_t fileRevision=0;
    uint64_t fileVersion()const;
    void recache();
    QByteArray dynamicState() const;
    List buildDevices()const;
    List buildLinks()const;
};

