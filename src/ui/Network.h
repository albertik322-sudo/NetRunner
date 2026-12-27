#pragma once
#include <QtCore/QVariant>
#include <atomic>
#include <QtCore/QJsonDocument>
#include <QtCore/QRegularExpression>
#include "Cli.h"
#include "Peripherals.h"
#include "Ipv6.h"
#include "ApplicationServices.h"
#include "Management.h"
#include "Snmp.h"
#include "Ldp.h"
#include "RadioModel.h"

using Map = QVariantMap;
using List = QVariantList;
using namespace net;
inline QString qs(const std::string& s){return QString::fromStdString(s);}
inline QString ipText(Ipv4 a){return a.v?qs(a.str()):QString("");}
inline QString str(const Map& m,const QString& key){return m.value(key).toString().trimmed();}
inline int num(const Map& m,const QString& key,int fallback=0){
    bool ok=false;int v=m.value(key).toString().toInt(&ok);return ok?v:fallback;
}
inline bool flag(const Map& m,const QString& k){return m.value(k).toBool();}
inline Ipv4 address(const QString& text){return Ipv4::parse(text.toStdString()).value_or(Ipv4());}
struct Radio {
    bool enabled=false,secure=false,wifi6=true,reflections=true,measured=false;
    int streams=1,guardNs=800,mcs=-1;
    QString auth;
    QString security()const{return auth.isEmpty()?(secure?"wpa2":"open"):auth;}
    QStringList association;
    int channel=6,radius=300,ap=0,signal=0,mbps=0;
    int band=24,width=20,load=10,noise=-94,snr=0,phy=0,loss=0;
    double power=15;
    std::shared_ptr<Link::Medium> medium;
    rf::Site site(int id,double x,double y)const{
        return {id,{x,y},{band,channel,width},power,load/100.,reflections,wifi6,streams,guardNs,measured};
    }
    QString ssid,key,state;
    int generation=0,associatedFrequency=0;
    rf::ClientMode clientMode()const{return {wifi6,streams};}
    Map data(bool detail)const;
    QString set(const Map& config,bool accessPoint);
};
struct Device {
    int id=0;
    QString type;
    std::unique_ptr<Node> node;
    std::unique_ptr<Cli> cli;
    std::unique_ptr<Peripherals> station;
    std::unique_ptr<v6::Stack> ipv6;
    std::unique_ptr<Management> svi;
    std::unique_ptr<snmp::Service> monitor;
    snmp::Service* monitoring();
    Map monitoringInfo(bool detail)const;
    QString setMonitoring(const Map& o);
    std::unique_ptr<StreamHub> routedSockets;
    std::unique_ptr<ldp::Service> distribution;
    void ensureLdp();
    Map providerInfo()const;
    QString configureProvider(const Map& o);
    std::unique_ptr<ApplicationServices> apps;
    ApplicationServices* applications();
    Map applicationInfo(bool detail)const;
    QString configureApps(const Map& o);
    QString pendingLogin;
    bool terminalApps(QString input);
    v6::Stack* attach6();
    Map ip6Info(bool detail=false)const;
    QString configure6(const Map& o);
    bool terminal6(QString command);
    QString restore6(const Map& o);
    bool accessory()const;
    bool radioClient()const{return type=="laptop"||accessory();}
    void attachStation();
    Map stationInfo(bool detail)const;
    Map screenInfo(bool detail)const;
    QString setScreen(const Map& o);
    QString stationAction(const Map& args);
    int modules=0;
    Map service;
    Radio radio;
    QString console,web;
    QStringList visits;
    int visitIndex=-1;
    Map webStatus;
    Map proxyState(bool detail)const;
    QString configureProxy(const Map& v);
    quint64 webEpoch=0;
    QStringList history;
    Host* host()const{return dynamic_cast<Host*>(node.get());}
    Router* router()const{return dynamic_cast<Router*>(node.get());}
    SwitchL2* sw()const{return dynamic_cast<SwitchL2*>(node.get());}
    QString name()const{return qs(node->hostname);}
    NetworkServices* servicesStack()const{return host()?&host()->services:router()?&router()->services:nullptr;}
    QString running() const;
    void append(const QString& line);
    Map data(bool detail=false)const;
    QString configureProtocol(const Map&);
    Map protocolState()const;
    Map accessInfo(QString name,const Map& query)const;
    Map routingInfo(QString kind,bool live)const;
    Map protectionState()const;
    QString protect(const Map& v);
    QString layerSettings(const Map& v);
    QString configureHost(const Map& values,bool start=true);
    QString services(const Map& values);
    QString utility(const Map& values);
    void addModule();
    void power(bool on);
    void request(QString url,bool addHistory=true);
};
struct Cable {
    int id=0,a=0,b=0;
    QString kind;
    int generationA=0,generationB=0;
    std::unique_ptr<Link> link;
    bool fixed=false;
    void measure();
    Map data(bool detail) const;
};
QString portState(Port* p);
class Network {
public:
    Engine engine;
    std::shared_ptr<vpn::Keyring> tunnelKeys=std::make_shared<vpn::Keyring>();
    std::map<int,Device> devices;
    std::map<int,Cable> cables;
    List notes,walls;
    int setWall(Map spec,int custom=0,bool replace=false);
    static List materials();
    static List specimens();
    static void previewSite(rf::Site& site,const Map& change);
    std::vector<rf::Wall> barriers(const List* preview=nullptr)const;
    std::vector<rf::Site> radios()const;
    List measure(double x,double y,int only=0,bool usable=false,const Map* moved=nullptr,const List* preview=nullptr,double clientPower=15.,int receiver=0)const;
    List channels(int ap,int band=0,int width=0,const Map& forecast={})const;
    QString title="Новая схема";
    Map lesson;
    int next=1;
    QString error;
    std::function<void(int,const FrameSight&)> capture;
    std::function<void(int,uint64_t,const std::string&)> delivery;
    Device* get(int id){auto it=devices.find(id);return it==devices.end()?nullptr:&it->second;}
    int add(QString type,double x,double y,int id=0);
    int link(int a,QString pa,int b,QString pb,QString kind="auto",int id=0,double length=5,bool fixed=false);
    bool setCableLength(int id,bool fixed,double length);
    int note(QString body,double x,double y,int id=0,double w=0,double h=0);
    void remove(int id);
    void linksChanged(int id);
    bool lineStatus(int id,bool enabled);
    void flushLine(Cable& line);
    void peerChanged(int id,Link* link);
    std::function<void(int)> interrupted;
    void syncWireless();
    void beginAssociation(int id);
    void attachCapture(Cable& cable);
    List survey(int client,int band=-1)const;
    void detachRadio(int id);
    Map snapshot()const;
    bool restore(const Map& doc);
    List issues();
    Map dhcpInfo(int id,const Map& query);
    QString configureDhcp(int id,const Map&);
    QString configureTunnel(int id,const Map&);
    Map tunnelSuggestion(int id,int remoteId);
    static Map suggestions(const Map& doc,const List& ids,std::shared_ptr<std::atomic_bool> cancelled={});
    bool applyStep(const Map& step);
    static Map failover(const Map& doc,int wire,int from,int to,int seconds,std::shared_ptr<std::atomic_bool> cancelled={});
    static bool validName(const QString& name);
    static bool accepted(const Map& doc);
    static QString validateLesson(const Map& lesson);
    static QString configure(Device& d,QString text);
    static QString subnet(QString ip,int prefix);
    int fail(QString reason){error=reason;return -1;}
private:
    int allocate(int custom);
};

