#include "Bridge.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <cmath>

namespace {
QByteArray studyJson(const Map& data){
    return QJsonDocument::fromVariant(data).toJson(QJsonDocument::Compact);
}
constexpr qsizetype maxPracticeDoc=16*1024*1024;
constexpr qsizetype maxPracticeIndex=4*1024*1024;
QString studyFile(const QString& dir,int id,bool best=false){
    return QDir(dir).filePath(QString::number(id)+(best?"-best.ntt":"-draft.ntt"));
}
bool improves(const Map& before,const Map& after){
    if(flag(after,"complete")!=flag(before,"complete"))return flag(after,"complete");
    if(num(after,"stars")!=num(before,"stars"))return num(after,"stars")>num(before,"stars");
    return !before.contains("score")||num(after,"score")>num(before,"score");
}
}

// Preserve the fingerprint of saved work made before the ARP rewrite.
// Recognise only the exact old built-in assignment, never teacher variants.
static bool originalArpTask(Map task){
    if(num(task,"code")!=26||!str(task,"goal").startsWith("Отправьте ping с ПК1 и откройте"))return false;
    task.remove("used");task.remove("inspected");
    return QCryptographicHash::hash(studyJson(task),QCryptographicHash::Sha256).toHex()==
        "4e94795569c9c169860534601bdabea8cd201c002dff0acaf5b8cf430474defc";
}
Map Bridge::lesson()const{
    const auto& original=net_->lesson;
    const int code=num(original,"code");
    if(original.contains("edition")&&code!=6&&code!=11&&code!=39&&code!=40)return original;
    const int id=knownLesson(original);
    if(!id)return original;
    auto revised=library().at(id).toMap()["doc"].toMap()["lesson"].toMap();
    for(auto key:{"used","inspected"})if(original.contains(key))revised[key]=original.value(key);
    return revised;
}
// Match the assignment itself, never a learner's network or a command transcript.
// A teacher-edited assignment with a copied numeric code gets its own history.
int Bridge::knownLesson(const Map& task)const{
    const int id=num(task,"code");
    if(id<=0)return 0;
    const auto list=library();
    if(id>=list.size())return 0;
    const auto item=list.at(id).toMap();
    auto actual=task;actual.remove("used");actual.remove("inspected");
    const auto expected=item.value("doc").toMap().value("lesson").toMap();
    // The original OSPF paragraph shipped both before and after the edition field.
    // Match the entire assignment below so a teacher's changes stay separate.
    if(id==11&&str(actual,"theory")=="Область 0 объединяет соседей. Обмен LSA описывает связи, затем каждый роутер рассчитывает кратчайшие пути.")
        actual["theory"]=expected.value("theory");
    if(!actual.contains("edition")){
        const auto hash=QCryptographicHash::hash(studyJson(actual),QCryptographicHash::Sha256).toHex();
        return hash==item.value("previous").toByteArray()||originalArpTask(actual)?id:0;
    }
    auto bytes=studyJson(actual);
    if(bytes==studyJson(expected))return id;
    auto prior=item.value("prior").toByteArray();
    return !prior.isEmpty()&&QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()==prior?id:0;
}
int Bridge::practiceId()const{return knownLesson(lesson());}
QString Bridge::recordKey()const{
    auto t=lesson();if(t.isEmpty())return {};
    if(int code=knownLesson(t))return QString::number(code);
    t.remove("used");t.remove("inspected");t.remove("code");
    return "own-"+QString::fromLatin1(QCryptographicHash::hash(studyJson(t),QCryptographicHash::Sha256).toHex());
}
Map Bridge::bestResult()const{return courseRecords.value(recordKey()).toMap();}
Map Bridge::rating(List results)const{
    int total=lesson().value("rules").toList().size();
    int done=0;
    if(total<1||results.size()!=total)return {};
    for(const auto& item:results)if(item.toBool())++done;
    int price=num(lesson(),"hintPrice");
    int paid=price>0?int(lesson().value("used").toList().size()):0;
    int score=std::max(0,int(std::lround(100.*done/total))-paid*price);
    // All valid solutions are equal. A free hint never affects the award.
    int limit=flag(net_->lesson,"exam")?5:std::max(1,3-paid);
    double fill=double(limit)*done/total;
    int stars=limit*done/total;
    return {{"complete",done==total},{"score",score},{"stars",stars},{"fill",fill},{"limit",limit},{"done",done},{"total",total}};
}
bool Bridge::readIndex(Map& destination){
    if(ephemeral_){destination=courseRecords;return true;}
    QFile file(QDir(courseDir).filePath("progress.json"));
    if(!file.exists()){destination.clear();return true;}
    if(!file.open(QIODevice::ReadOnly)||file.size()>maxPracticeIndex)return fail("Не удалось открыть журнал практикума.");
    auto data=QJsonDocument::fromJson(file.readAll());
    if(!data.isObject())return fail("Журнал практикума повреждён. Файлы решений сохранены отдельно.");
    destination=data.object().toVariantMap();
    return true;
}
bool Bridge::writeIndex(const Map& data){
    if(!ephemeral_){
        auto json=studyJson(data);
        if(json.size()>maxPracticeIndex)return fail("Журнал практикума заполнен. Сохраните работу в отдельный файл.");
        if(!write(QDir(courseDir).filePath("progress.json"),json))return false;
    }
    courseRecords=data;emit progressChanged();
    return true;
}
void Bridge::readProgress(){
    Map data;
    if(readIndex(data)&&data!=courseRecords){courseRecords=data;emit progressChanged();}
}
void Bridge::upgradeScores(QString oldJson){
    if(oldJson.size()>65536||oldJson=="{}"||ephemeral_)return;
    auto old=QJsonDocument::fromJson(oldJson.toUtf8()).object().toVariantMap();
    if(old.isEmpty())return;
    QLockFile lock(QDir(courseDir).filePath("progress.lock"));
    if(!lock.tryLock(150))return;
    Map data;
    if(!readIndex(data))return;
    bool changed=false;
    const auto items=library();
    for(int id=1;id<items.size();++id){
        QString key=QString::number(id);auto entry=old.value(key).toMap();
        if(!flag(entry,"complete")||data.contains(key)||flag(items[id].toMap(),"exam"))continue;
        int score=qBound(0,num(entry,"score"),100);
        auto task=items[id].toMap().value("doc").toMap().value("lesson").toMap();
        int count=task.value("rules").toList().size();
        int price=num(task,"hintPrice");
        int paid=price?(100-score+price-1)/price:0;
        data[key]=Map{{"score",score},{"stars",std::max(1,3-paid)},{"complete",true},
                      {"done",count},{"total",count},{"attempts",1}};
        changed=true;
    }
    if(changed)writeIndex(data);
}
// The baseline belongs to this editor and this attempt. Reading a newer course
// index to refresh the library must not grant ownership of another window's draft.
QByteArray Bridge::draftRevision(const Map& item){
    if(!flag(item,"draft"))return {};
    return studyJson({{"digest",item.value("digest")},{"steps",item.value("steps")}});
}
void Bridge::scheduleDraft(){
    if(!file_.isEmpty()||!net_->lesson.contains("code"))return;
    draftPending=true;
    if(!ephemeral_)draftTimer.start();
}
bool Bridge::storeEvaluation(const List& checks,bool draftOnly){
    auto key=recordKey();if(key.isEmpty())return false;
    int code=practiceId();
    auto award=rating(checks);
    if(!draftOnly&&award.isEmpty())return false;
    QLockFile lock(QDir(courseDir).filePath("progress.lock"));
    if(!ephemeral_&&!lock.tryLock(150))return fail("Журнал открыт в другом окне. Повторите сохранение через секунду.");
    Map data;
    if(!readIndex(data))return false;
    auto item=data.value(key).toMap();
    bool better=!draftOnly&&improves(item,award);
    // Never replace a practice draft when grading a separately saved .ntt file.
    // The highest grade and its own snapshot are still shared across attempts.
    const bool diverged=code && draftBase!=draftRevision(item);
    const bool writeDraft=code && file_.isEmpty() && !diverged;
    if(diverged&&file_.isEmpty()&&draftPending)
        return fail("В другом окне уже сохранена другая версия работы. Сохраните эту схему отдельно через «Сохранить как».");
    if(code){
        const auto doc=snapshot();
        const auto bytes=studyJson(doc);
        if(bytes.size()>maxPracticeDoc)return fail("Решение больше 16 МБ. Уменьшите схему и сохраните её отдельно.");
        const auto fingerprint=QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
        if(writeDraft){
            bool same=item.value("digest").toString()==fingerprint;
            if(!same||(!ephemeral_&&!QFile::exists(studyFile(courseDir,code)))){
                if(ephemeral_)scratchDrafts[code]=doc;
                else if(!write(studyFile(courseDir,code),bytes))return false;
            }
            if(!same)item.remove("checks");
            // Observations are draft metadata only, never proof of a solution.
            if(studySteps.isEmpty()||flag(net_->lesson,"exam"))item.remove("steps");
            else{
                auto path=studySteps;
                auto paid=num(lesson(),"hintPrice")>0?int(lesson().value("used").toList().size()):0;
                path["limit"]=std::max(1,3-paid);
                item["steps"]=path;
            }
            item["digest"]=fingerprint;item["draft"]=true;
        }
        if(flag(award,"complete")&&(better||!flag(item,"bestSaved"))){
            if(ephemeral_)scratchBest[code]=doc;
            else if(!write(studyFile(courseDir,code,true),bytes))return false;
            item["bestSaved"]=true;
        }
    }
    item["updated"]=QDateTime::currentMSecsSinceEpoch();
    item["total"]=lesson().value("rules").toList().size();
    if(!draftOnly){
        if(better)for(auto i=award.cbegin();i!=award.cend();++i)item[i.key()]=i.value();
        if(!code||writeDraft)item["checks"]=checks;
        item["attempts"]=num(item,"attempts")+1;
        item["lastScore"]=num(award,"score");item["lastStars"]=num(award,"stars");
    }
    data[key]=item;
    if(!writeIndex(data))return false;
    if(writeDraft)draftBase=draftRevision(item);
    draftPending=false;
    draftTimer.stop();
    return true;
}
List Bridge::savedEvaluation()const{
    const auto item=bestResult();
    if(!item.contains("checks")||!item.contains("digest"))return {};
    const auto now=QCryptographicHash::hash(studyJson(snapshot()),QCryptographicHash::Sha256).toHex();
    if(item.value("digest").toString()!=QString::fromLatin1(now))return {};
    return item.value("checks").toList();
}
void Bridge::rememberSteps(List steps,int cursor){
    if(flag(net_->lesson,"exam"))return;
    if(steps.empty()||steps.size()>128||cursor<0||cursor>=steps.size()||!file_.isEmpty()||!practiceId())return;
    List checked;
    for(const auto& step:steps)checked.append(step.toBool());
    Map data{{"checks",checked},{"cursor",cursor}};
    if(studySteps==data)return;
    studySteps=data;
    scheduleDraft();
}
Map Bridge::savedSteps()const{
    if(!studySteps.isEmpty())return studySteps;
    const auto item=bestResult();
    if(!item.contains("steps")||!item.contains("digest"))return {};
    const auto hash=QCryptographicHash::hash(studyJson(snapshot()),QCryptographicHash::Sha256).toHex();
    if(item.value("digest").toString()!=QString::fromLatin1(hash))return {};
    return item.value("steps").toMap();
}
List Bridge::assess(){
    invalidatePreview();
    auto checks=grade();
    if(!checks.empty()&&!storeEvaluation(checks))return {};
    return checks;
}
bool Bridge::checkpointLesson(){
    if(!file_.isEmpty()||!practiceId())return false;
    // dirty_ tracks the original document. A change back to that document
    // (e.g. Undo after autosave) is nevertheless a change to the disk draft.
    if(!draftPending)return dirty_;
    return storeEvaluation({},true);
}
bool Bridge::safeToLeave(){
    if(!dirty_&&!draftPending)return true;
    if(file_.isEmpty()&&practiceId())return checkpointLesson();
    return !dirty_;
}
bool Bridge::resumeLesson(int code,bool best){
    if(code<=0||code>=library().size())return false;
    Map doc,data;
    bool useDraft=false;
    {
        QLockFile lock(QDir(courseDir).filePath("progress.lock"));
        if(!ephemeral_&&!lock.tryLock(150))return fail("Практикум сохраняется в другом окне. Откройте работу ещё раз.");
        if(!readIndex(data))return false;
        const auto item=data.value(QString::number(code)).toMap();
        best=(best||!flag(item,"draft"))&&flag(item,"bestSaved");
        useDraft=flag(item,"draft")||best;
        if(useDraft){
            if(ephemeral_)doc=(best?scratchBest:scratchDrafts).value(code);
            else{
                QFile f(studyFile(courseDir,code,best));
                if(f.open(QIODevice::ReadOnly)&&f.size()<=maxPracticeDoc)doc=QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
            }
        }
    }
    courseRecords=data;
    if(!useDraft)return example(code);
    if(knownLesson(doc.value("lesson").toMap())==code&&load(doc)){
        if(!best)studySteps=savedSteps();
        return true;
    }
    if(!example(code))return false;
    emit problem("Копия решения недоступна или условие изменилось. Открыта исходная схема, награды сохранены.");
    return true;
}
