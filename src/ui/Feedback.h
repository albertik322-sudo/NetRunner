#pragma once
#include <QObject>
#include <QString>
#include <memory>
#include <vector>

// UI feedback is local and independent of simulation time or packet rate.
namespace feedback {
constexpr int rate=48000;
enum Tone {Tap, Select, Computer, Router, Switch, Server, Wireless, Plug, Solved, Place, Remove, Wall, Page, Count};
using Samples=std::vector<int16_t>;
Samples render(Tone,int variant=0);
Tone cue(const QString& key);
#ifdef NETTRACER_QA
bool silentOutputCheck();
#endif
}

class Feedback final:public QObject {
    Q_OBJECT
    Q_PROPERTY(bool supported READ supported CONSTANT)
#ifdef NETTRACER_QA
    Q_PROPERTY(int count READ count NOTIFY played)
    Q_PROPERTY(QString latest READ latest NOTIFY played)
    int serial=0;
    QString last;
    bool quiet=false;
#else
    static constexpr bool quiet=false;
#endif
    struct Player;
    std::unique_ptr<Player> player;
    bool enabled=false;
    int level=32,preview=0;
    qint64 lastAt=-500;
public:
    ~Feedback() override;
    bool supported()const;
#ifdef NETTRACER_QA
    explicit Feedback(bool automated=false,QObject* parent=nullptr);
    int count()const{return serial;}
    QString latest()const{return last;}
    Q_SIGNAL void played();
#else
    explicit Feedback(QObject* parent=nullptr);
#endif
    Q_INVOKABLE void adjust(bool on,int volume);
    Q_INVOKABLE void play(QString key);
};
