// Byte-stream clients bypass the UI helpers so that success cannot depend on
// two complementary parser errors, or on all bytes arriving in one segment.
{
    TelnetNvt server,client;
    auto hello=server.start(true),answer=client.start(false);
    std::string wire,decoded;
    for(char c:hello)wire+=client.read({c},decoded);
    for(char c:answer)wire+=server.read({c},decoded);
    EXPECT(decoded.empty()&&wire.empty());
    EXPECT(client.echoThere()&&server.echoHere());
    EXPECT(client.read(hello,decoded).empty()); // duplicate option, no loop
    EXPECT(server.read(answer,decoded).empty());
    EXPECT(client.read("\xff\xfb\x18",decoded)=="\xff\xfe\x18");
    EXPECT(server.read("\xff\xfd\x18",decoded)=="\xff\xfc\x18");
    EXPECT(server.read("\xff\xfe\x01",decoded)=="\xff\xfc\x01");
    EXPECT(server.read("\xff\xfe\x01",decoded).empty()&&!server.echoHere());
    EXPECT(client.read("\xff\xfc\x01",decoded)=="\xff\xfe\x01"&&!client.echoThere());
    std::string input="one\r\n\xff\xfa\x18secret\r\n\xff\xff\xff\xf0two\xff\xff\r";
    input+='\0';input+="x\xff\xf7y";
    for(char c:input)EXPECT(server.read({c},decoded).empty());
    EXPECT(decoded=="one\ntwo\xff\ry");
    EXPECT(server.read("\xff\xf8",decoded).empty()&&decoded=="one\n");
    std::string message="UTF-8 · схема\nстрока\rтекст\xff";
    decoded.clear();
    for(char c:TelnetNvt::encode(message))server.read({c},decoded);
    EXPECT(decoded==message);
}
{
    Engine engine;
    Host a,b{Node::Kind::Server};
    a.eng=b.eng=&engine;
    a.ip=Ipv4::bytes(10,82,3,111);b.ip=Ipv4::bytes(10,82,3,5);
    a.nic().mac=Mac{{2,1,2,3,1,1}};b.nic().mac=Mac{{2,1,2,3,2,2}};
    auto cable=net::connect(&a.nic(),&b.nic());
    a.wireStacks();b.wireStacks();
    auto run=[&](Ns d=100*MS){EXPECT(engine.runUntil(engine.now()+d,250000));};
    StreamHub sender(a),receiver(b);
    ApplicationServices server(b,receiver,b.services.disk),client(a,sender,a.services.disk);
    ApplicationServices::Settings cfg;cfg.ftp=true;cfg.writable=true;cfg.ssh=secure::supported;
    EXPECT(server.apply(cfg));EXPECT(server.files.write("f.txt","ok\nr\rend"));
    std::string control,body;
    auto ctrl=sender.connect(b.ip,21,[&](Stream& s,Stream::Event e){
        if(e==Stream::Data)control+=std::exchange(s.input,{});
    },150*SEC);
    run();EXPECT(ctrl&&control.find("220 ")==0);
    auto command=[&](std::string c,std::string expected){
        control.clear();EXPECT(ctrl->write(c+"\r\n"));run();
        EXPECT(control.find(expected)!=std::string::npos);
    };
    command("FEAT"," REST STREAM\r\n");
    command("SIZE f.txt","530 ");
    command("USER student\r\nPASS 2406","230 ");
    command("size f.txt","213 10");
    command("TYPE I\r\nSIZE f.txt","213 8");
    command("EPSV 2","522 ");
    command("EPSV ALL","200 ");
    command("PASV","501 ");
    auto passive=[&](){
        command("EPSV","229 ");
        auto pos=control.find("|||");
        auto port=uint16_t(pos==std::string::npos?0:std::atoi(control.c_str()+pos+3));
        EXPECT(port>=32000&&port<32128&&receiver.listening(port));
        return port;
    };
    auto unused=passive();run(31*SEC);EXPECT(!receiver.listening(unused));
    command("RETR f.txt","425 ");
    auto data=[&](){
        auto port=passive();body.clear();
        auto stream=sender.connect(b.ip,port,[&](Stream& s,Stream::Event e){
            if(e==Stream::Data)body+=std::exchange(s.input,{});
        });
        run();EXPECT(stream&&stream->ready&&!receiver.listening(port));return stream;
    };
    auto pending=data();
    command("REST 3","350 ");
    command("RETR f.txt","226 ");
    EXPECT(body=="r\rend"&&pending->finished&&server.filesSent==1);
    pending=data();command("REST 2\r\nSTOR f.txt","150 ");
    EXPECT(control.find("226 ")==std::string::npos);
    EXPECT(pending->write("new"));pending->close();run();
    EXPECT(control.find("226 ")!=std::string::npos&&server.files.files["f.txt"]=="oknew");
    pending=data();command("REST 6\r\nRETR f.txt","551 ");
    pending=data();command("STOR f.txt","150 ");
    EXPECT(pending->write("partial"));run();command("ABOR","426 ");
    EXPECT(control.find("226 ")!=std::string::npos&&server.files.files["f.txt"]=="oknew");
    command("TYPE A","200 ");
    pending=data();command("STOR f.txt","150 ");
    EXPECT(pending->write("one\r\ntwo"));pending->close();run();
    EXPECT(server.files.files["f.txt"]=="one\ntwo");
    pending=data();command("RETR f.txt","226 ");EXPECT(body=="one\r\ntwo");
    pending=data();command("QUIT","221 ");EXPECT(!ctrl->ready||ctrl->finished);
    if(secure::supported){
        auto login=[&](){EXPECT(client.login(b.ip,true,"student","2406"));run(SEC);};
        login();EXPECT(client.terminal.ask);EXPECT(client.verifyHost(true));run(SEC);
        auto first=server.fingerprint();EXPECT(!first.empty()&&client.terminal.ready);
        client.leave();run();
        login();EXPECT(!client.terminal.ask&&client.terminal.ready&&client.terminal.verified);
        client.leave();run();
        server.shellKeys.reset();EXPECT(server.apply(cfg));EXPECT(server.fingerprint()!=first);
        login();EXPECT(client.terminal.ask&&!client.terminal.ready&&client.terminal.previous==first);
        EXPECT(server.logins==2&&client.terminal.proof==server.fingerprint());
        EXPECT(client.verifyHost(false));run();EXPECT(client.knownHosts.at(b.ip.v)==first);
        login();EXPECT(client.terminal.ask);EXPECT(client.verifyHost(true));run(SEC);
        EXPECT(client.terminal.ready&&client.knownHosts.at(b.ip.v)==server.fingerprint());
        client.leave();run();
    }
}
