#pragma once
#include <QObject>
#include <QHash>
#include <QVariant>
#include <QSet>
#include <QStringList>

// The dictionary, the text tooltips and practice share stable term IDs.
// Knowledge checks are recorded independently of graded course work.
class Knowledge final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList chapters READ chapters CONSTANT)
    Q_PROPERTY(int count READ count CONSTANT)
    Q_PROPERTY(int solved READ solved NOTIFY changed)
    Q_PROPERTY(int total READ total CONSTANT)
    Q_PROPERTY(QVariantMap marks READ marks NOTIFY changed)
public:
    Knowledge(const QString& path,const QVariantList& terms,bool ephemeral);
    QStringList chapters() const { return sections; }
    int count() const { return index.size(); }
    int solved() const { return completed.size(); }
    int total() const { return questions; }
    QVariantMap marks() const { return scores; }
    QStringList errors() const { return problems; }
    Q_INVOKABLE QVariantList find(const QString& query,int chapter,bool protocols) const;
    Q_INVOKABLE QVariantMap topic(const QString& key) const;
    Q_INVOKABLE QVariantMap reflection(int band,int cm,bool metal) const;
    Q_INVOKABLE QVariantMap channelExample(int band,int cm,bool metal,int width) const;
    Q_INVOKABLE QVariantMap onAir(int dbm,int arrangement) const;
    Q_INVOKABLE QVariantMap wireExample(int localMbps,int remoteMbps,int copperM,int fiberKm,int queued) const;
    Q_INVOKABLE QVariantMap headerExample(int lastOctet) const;
    Q_INVOKABLE int tunnelPayload(int extraBytes) const;
    Q_INVOKABLE QVariantMap screenEdge(int band,int cm) const;
    Q_INVOKABLE void refreshMarks();
    Q_INVOKABLE bool answer(const QString& key,int number,int choice);
signals:
    void changed();
private:
    struct Row {
        QString key,title,english,body;
        QStringList aliases;
        int section = 0;
        bool protocol = false;
        QVariantMap item;
    };
    void recount(const Row& row);
    bool scratch;
    int questions = 0;
    QStringList sections,problems;
    QList<Row> rows;
    QHash<QString,int> index;
    QSet<QString> completed;
    QVariantMap scores;
};
