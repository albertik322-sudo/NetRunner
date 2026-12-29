// Part of --screen-check. Inspect layout-only formats in the real, selectable TextEdit.
{
    auto document=[&](){return terminalDocument(item("terminalText"));};
    auto colour=[&](const QString& fragment){return terminalColour(document(),fragment);};
    auto submit=[&](QString text){
        click("consoleInput");type(text);key(Qt::Key_Return,"\r");settle(170);
    };
    show("terminalpc");
    w->setProperty("widePanel",false);
    b->clearOutput(1);settle(80);
    submit("help");
    auto output=item("terminalText"),viewport=item("terminalViewport");
    expect(output&&viewport&&document(),"selectable terminal document");
    if(!output||!viewport||!document())return 7;
    const auto text=output->property("text").toString();
    expect(output->property("textFormat").toInt()==Qt::PlainText&&text==document()->toPlainText()
           &&text.endsWith(b->output(1))&&text.contains("route get <IPv4>"),"help text stays plain and exact");
    const auto command=colour("ipconfig /renew"),parameter=colour("/renew"),note=colour("запросить адрес DHCP");
    expect(command.isValid()&&parameter.isValid()&&note.isValid()&&command!=parameter&&
           parameter!=note&&command!=note,"command, arguments and explanation use distinct colours");
    expect(colour("ss -i")==command&&colour("type <имя>")==command&&colour("<IP или имя>")==parameter,
           "secondary examples and literal placeholders");
    const int first=int(text.indexOf("ipconfig  "));
    QRectF firstRect;
    const auto top=viewport->property("contentY").toReal();
    expect(first>=0&&QMetaObject::invokeMethod(output,"positionToRectangle",Q_RETURN_ARG(QRectF,firstRect),Q_ARG(int,first))
           &&firstRect.top()>=top-1&&firstRect.bottom()<=top+viewport->height()+1,
           "first command visible when help opens");
    frame("help-pc-");
    const auto jump=item("terminalEnd");
    auto overlaps=[](const QQuickItem* a,const QQuickItem* b){
        return a->mapRectToScene(a->boundingRect()).intersects(b->mapRectToScene(b->boundingRect()));
    };
    expect(jump&&!overlaps(jump,viewport),"jump to end never obscures help or the scroll bar");
    if(jump){
        click("terminalEnd");settle(90);
        expect(!item("terminalEnd")&&viewport->property("contentY").toReal()+viewport->height()>=
               viewport->property("contentHeight").toReal()-2,"jump returns to the last output and hides");
    }
    click("searchTerminal");type("renew");settle(100);
    expect(output->property("selectedText").toString()=="renew","search selects exact plain-text positions");
    click("Закрыть поиск");
    w->setProperty("widePanel",true);settle(100);
    submit("help");frame("help-pc-wide-");
    submit("ipconfig");
    viewport=item("terminalViewport");
    expect(viewport&&viewport->property("contentY").toReal()+viewport->height()>=viewport->property("contentHeight").toReal()-2,
           "ordinary command resumes following the end");
    const QString literal="<b>plain</b> & <img src='no-image'>";
    b->execute(1,"unknown "+QString(1600,'x')+literal);settle(110);
    expect(document()&&document()->toPlainText().contains(literal)&&!colour(literal).isValid(),
           "user-supplied markup is literal and does not inherit help styling");
    b->execute(1,"ipv6 help\niperf3 --help");settle(130);
    expect(colour("[-l байт]")==parameter&&colour("--dscp 46")==parameter,"IPv6 and iPerf arguments");
    b->clearOutput(1);settle(110);
    expect(document()&&!document()->toPlainText().contains("ipconfig")&&!colour("Введите").isValid(),
           "clear discards help styling");
    expect(b->configure(1,{{"op","name"},{"name","ПК-2.этаж_1"}}),"rename PC with supported punctuation");
    submit("HELP");
    expect(colour("ipconfig /renew")==command&&b->output(1).contains("ПК-2.этаж_1> HELP"),
           "case-insensitive help on a renamed PC");
    show("terminal");
    b->clearOutput(4);settle(80);
    click("consoleInput");key(Qt::Key_Question,"?");settle(160);
    expect(colour("show ")==command&&document()&&document()->toPlainText().endsWith(b->output(4)),
           "IOS question mark highlights the original aligned list");
    frame("help-ios-");
}
