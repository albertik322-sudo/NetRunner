#pragma once
#include <QObject>
#include <QHash>
#include <QFile>
#include <QDebug>
#include <QVariant>
#include <QTextStream>
#include <QStringView>

// Match entire words in plain text, including Russian case forms. Longer names
// such as "маска подсети" must win over the single words they contain.
class Glossary final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries CONSTANT)
    QVariantList terms;
    // A compact prefix index avoids PCRE2's compiled pattern-size limit.
    // Positions refer to UTF-16 in the original string, as QML expects.
    struct Ending {int index;bool inflect;QString spelling;};
    struct Prefix {QHash<QChar,int> next;QList<Ending> endings;};
    QList<Prefix> prefixes{Prefix{}};
    static QChar normalized(QChar c){
        if(c==u'‑'||c==u'‐'||c==u'–')return u'-';
        if(c==u'\t'||c==u'\u180e'||c.category()==QChar::Separator_Space)return u' ';
        return c.toCaseFolded();
    }
    static bool word(QStringView text,qsizetype i){
        if(i<0||i>=text.size())return false;
        auto c=text[i];
        if(c.isLowSurrogate()&&i&&text[i-1].isHighSurrogate())--i;
        if(text[i].isHighSurrogate()&&i+1<text.size()&&text[i+1].isLowSurrogate())
            return QChar::isLetterOrNumber(QChar::surrogateToUcs4(text[i],text[i+1]));
        return c==u'_'||c.isLetterOrNumber();
    }
    void add(QString name,int index){
        bool inflect=name.endsWith('*');
        if(inflect)name.chop(1);
        if(name.isEmpty())return;
        int at=0;
        for(auto c:name){
            auto key=normalized(c);
            int next=prefixes.at(at).next.value(key,-1);
            if(next<0){
                next=int(prefixes.size());
                prefixes[at].next.insert(key,next);
                prefixes.append(Prefix{});
            }
            at=next;
        }
        prefixes[at].endings.append({index,inflect,name});
    }
    static qsizetype ending(QStringView text,qsizetype pos,bool inflect){
        if(inflect)for(int n=0;n<7&&pos<text.size();++n){
            auto ch=text[pos].toCaseFolded();
            if(ch!=u'ё'&&(ch<u'а'||ch>u'я'))break;
            ++pos;
        }
        return word(text,pos)?-1:pos;
    }
public:
    explicit Glossary(QString path=":/art/terms.txt",QObject* parent=nullptr):QObject(parent){
        QFile data(path);
        if(!data.open(QIODevice::ReadOnly)){qWarning()<<"Missing glossary";return;}
        QTextStream input(&data);input.setEncoding(QStringConverter::Utf8);
        while(!input.atEnd()){
            auto text=input.readLine().trimmed();
            if(text.isEmpty()||text.startsWith('#'))continue;
            auto cell=text.split('|');
            if(cell.size()!=7){qWarning()<<"Invalid glossary entry"<<text.left(35);continue;}
            int index=terms.size();
            terms.append(QVariantMap{{"key",cell[0]},{"name",cell[1]},{"english",cell[2]},
                {"meaning",cell[3]},{"example",cell[4]},{"aliases",cell[5]},{"life",cell[6]}});
            for(auto name:cell[5].split(',',Qt::SkipEmptyParts))add(name.trimmed(),index);
        }
    }
    QVariantList entries()const{return terms;}
    Q_INVOKABLE QVariantList spans(const QString& text)const{
        QVariantList ranges;
        for(qsizetype start=0;start<text.size()&&ranges.size()<1500;){
            if(word(text,start-1)){++start;continue;}
            int at=0,index=-1;
            qsizetype pos=start,last=start;
            // Each deeper valid terminal outranks every shorter prefix.
            // For an ambiguous abbreviation prefer its exact case (Gi vs GI).
            while(pos<text.size()){
                auto key=normalized(text[pos]);
                at=prefixes.at(at).next.value(key,-1);
                if(at<0)break;
                ++pos;
                if(key==u' ')while(pos<text.size()&&normalized(text[pos])==u' ')++pos;
                bool found=false;
                for(const auto& candidate:prefixes.at(at).endings){
                    auto end=ending(text,pos,candidate.inflect);
                    if(end<0)continue;
                    if(found&&QStringView(text).mid(start,pos-start)!=candidate.spelling)continue;
                    last=end;index=candidate.index;found=true;
                }
            }
            if(index<0){++start;continue;}
            ranges<<QVariantMap{{"start",start},{"end",last},{"index",index}};
            start=last;
        }
        return ranges;
    }
};
