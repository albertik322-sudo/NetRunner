#pragma once

#include <QGuiApplication>
#include <QPointer>
#include <QQuickTextDocument>
#include <QSyntaxHighlighter>
#include <QtQml/qqmlregistration.h>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextDocument>

// The document stays plain text. QTextLayout stores the colours separately, so
// copying, searching and exporting all use the original characters and offsets.
class ConsoleHighlight : public QSyntaxHighlighter {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickTextDocument* source READ source WRITE setSource NOTIFY sourceChanged FINAL)

public:
    explicit ConsoleHighlight(QObject* parent=nullptr):QSyntaxHighlighter(parent){
        command_.setForeground(QColor("#73f2d5"));
        command_.setFontWeight(QFont::DemiBold);
        group_=command_;
        group_.setBackground(QColor("#17404a"));
        argument_.setForeground(QColor("#ffd795"));
        note_.setForeground(QColor("#d0e0ec"));
        note_.setFontFamilies(QGuiApplication::font().families());
        prompt_.setForeground(QColor("#a8c4ff"));
        prompt_.setFontWeight(QFont::DemiBold);
    }

    QQuickTextDocument* source() const{return source_.data();}
    void setSource(QQuickTextDocument* source){
        if(source_==source)return;
        if(source_)disconnect(source_,nullptr,this,nullptr);
        source_=source;
        if(source){
            connect(source,&QQuickTextDocument::textDocumentChanged,this,&ConsoleHighlight::bindDocument);
            connect(source,&QObject::destroyed,this,[this]{setDocument(nullptr);emit sourceChanged();});
        }
        bindDocument();
        emit sourceChanged();
    }

    // Only the trailing response can affect scrolling. Never search earlier
    // output for a command that might also occur in a file or a log message.
    Q_INVOKABLE int helpStart(const QString& command,bool pc) const{
        if(!document()||request(command,pc)==Plain)return -1;
        auto block=document()->lastBlock();
        if(block.length()==1)block=block.previous();
        if(!block.isValid()||block.userState()<HelpRow)return -1;
        while(block.previous().isValid()&&block.previous().userState()>=HelpRow)block=block.previous();
        return block.position();
    }

signals:
    void sourceChanged();

private:
    enum State { Plain=-1, HelpPrompt, V6Prompt, PerfPrompt, HelpRow, V6Row, PerfRow, LastRow };
    QPointer<QQuickTextDocument> source_;
    QTextCharFormat prompt_,command_,group_,argument_,note_;

    void bindDocument(){setDocument(source_?source_->textDocument():nullptr);}

    // Local C:\host>, IOS hostname(config)# and the simulated SSH/Telnet host>.
    static int promptEnd(QStringView line){
        const int space=int(line.left(64).indexOf(u' '));
        if(space<2||(line[space-1]!=u'>'&&line[space-1]!=u'#'))return -1;
        auto name=line.left(space-1);
        if(name.startsWith(u"C:\\"))name=name.sliced(3);
        if(name.isEmpty()||!name.front().isLetterOrNumber())return -1;
        for(auto ch:name)
            if(!ch.isLetterOrNumber()&&!QStringView(u"._-()").contains(ch))return -1;
        return space+1;
    }

    static State request(QStringView command,bool pc){
        const auto cmd=command.trimmed();
        if(cmd.compare(u"ipv6 help",Qt::CaseInsensitive)==0||cmd==u"ipv6 ?")return V6Prompt;
        if(cmd==u"iperf3"||cmd==u"iperf3 -h"||cmd==u"iperf3 --help")return PerfPrompt;
        if(cmd.compare(u"help",Qt::CaseInsensitive)==0||cmd==u"?"||(!pc&&cmd.endsWith(u'?')))return HelpPrompt;
        return Plain;
    }

    void example(QStringView syntax,int offset,bool first){
        const auto word=syntax.left(syntax.indexOf(u' '));
        const int count=int(word.size());
        const bool option=word.startsWith(u'-')||word.startsWith(u'/')||word.startsWith(u'<');
        setFormat(offset,count,option?argument_:first?group_:command_);
        if(syntax.size()>count)setFormat(offset+count,int(syntax.size())-count,argument_);
    }

    void highlightBlock(const QString& text) override{
        setCurrentBlockState(Plain);
        const QStringView line(text);
        if(line.isEmpty())return;
        const int start=promptEnd(line);
        if(start>=0){
            const auto state=request(line.sliced(start),line.startsWith(u"C:\\"));
            if(state!=Plain){
                setCurrentBlockState(state);
                setFormat(0,int(line.size()),prompt_);
            }
            return;
        }

        const int previous=previousBlockState();
        if(previous==Plain||previous==LastRow||line.size()>2048)return;
        const auto state=previous==V6Prompt||previous==V6Row?V6Row:
                         previous==PerfPrompt||previous==PerfRow?PerfRow:HelpRow;
        if(state==PerfRow&&line.startsWith(u"Сначала ")){
            setCurrentBlockState(LastRow);
            setFormat(0,int(line.size()),note_);
            return;
        }

        const int indent=line.startsWith(u"  ")?2:0;
        const auto row=line.sliced(indent);
        if(row.isEmpty())return;
        const auto initial=row.front();
        if(!(initial>=u'a'&&initial<=u'z')&&!(initial>=u'A'&&initial<=u'Z')&&
           !(indent&&(initial==u'<'||initial==u'-')))return;
        const auto separator=row.indexOf(u"  ");
        if(separator<0&&state!=V6Row&&!row.startsWith(u"tftp "))return;
        setCurrentBlockState(state);

        // A new command family gets a subtle backing. Keep the original
        // monospace padding up to the description, including IOS columns.
        const auto syntax=row.left(separator);
        const auto word=syntax.left(syntax.indexOf(u' '));
        const bool first=previous!=state||!currentBlock().previous().text().mid(indent).startsWith(word);
        example(syntax,indent,first);
        if(separator<0)return;
        auto detail=separator;
        while(detail<row.size()&&row[detail]==u' ')++detail;
        if(detail==row.size())return;
        setFormat(indent+int(detail),int(row.size()-detail),note_);

        // Several host entries contain a second command, e.g.
        // "dir  файлы, type <имя>  прочитать". Commas in prose stay plain.
        auto next=row.indexOf(u"  ",detail);
        while(next>=0){
            const auto comma=row.lastIndexOf(u", ",next);
            if(comma>=detail&&comma+2<next){
                auto extra=row.sliced(comma+2,next-comma-2);
                example(extra,indent+int(comma)+2,false);
            }
            detail=next+2;
            next=row.indexOf(u"  ",detail);
        }
    }
};
