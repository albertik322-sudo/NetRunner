// Concurrent IPP requests share a real FIFO, including while pages are
// already inside the engine. A remote status is a snapshot from the wire.
{
    Engine engine;
    Host a,b;
    a.eng=b.eng=&engine;
    a.ip=Ipv4::bytes(10,12,11,101);b.ip=Ipv4::bytes(10,12,11,111);
    a.nic().mac=Mac{{2,1,2,3,1,1}};b.nic().mac=Mac{{2,1,2,3,2,2}};
    auto cable=net::connect(&a.nic(),&b.nic());
    Peripherals pc(a),printer(b,Peripherals::Kind::Printer);
    auto run=[&](Ns d=50*MS){EXPECT(engine.runUntil(engine.now()+d,250000));};
    auto action=[&](std::string task,std::string body=""){EXPECT(pc.request(task,b.ip,body).empty());run();};
    action("printer");EXPECT(pc.lastPrint.queued==0&&pc.lastPrint.ppm==20);
    action("print","Title\fPage 2\fPage 3");
    auto first=pc.lastPrint.id;
    EXPECT(first==1&&pc.lastPrint.pages==3&&pc.lastPrint.state==5&&!pc.lastPrint.busy);
    action("print","Wait");EXPECT(pc.lastPrint.state==3);
    action("printer");EXPECT(pc.lastPrint.queued==2);
    action("cancelJob");EXPECT(pc.lastPrint.state==7&&printer.jobs[1].state==7);
    action("job");EXPECT(pc.lastPrint.state==7);
    run(3*SEC);pc.lastPrint.id=first;action("job");
    EXPECT(pc.lastPrint.state==5&&pc.lastPrint.printed==1);
    printer.settings.enabled=false;printer.configure();run(4*SEC);
    EXPECT(printer.jobs[0].state==6&&printer.jobs[0].printed==1);
    printer.settings.enabled=true;printer.configure();run(7*SEC);
    EXPECT(pc.lastPrint.state==5);action("job");EXPECT(pc.lastPrint.state==9&&pc.lastPrint.printed==3);
    action("cancelJob");EXPECT(pc.lastPrint.state==9&&pc.result.find("завершено")!=std::string::npos);
    EXPECT(printer.total==1);
    for(int i=0;i<24;i++)action("print","queue");
    EXPECT(printer.jobs.size()==24&&printer.jobs.front().state==5&&printer.jobs.back().state==3);
    action("print","overflow");EXPECT(pc.result.find("заполнена")!=std::string::npos);
    EXPECT(printer.request("clear",{}).empty()&&printer.jobs.size()==24);
    pc.lastPrint.id=printer.jobs.front().id;action("cancelJob");
    EXPECT(printer.jobs[0].state==7&&printer.jobs[1].state==5);
    run(72*SEC);action("printer");EXPECT(pc.lastPrint.queued==0&&printer.total==24);
    EXPECT(printer.request("clear",{}).empty()&&printer.jobs.empty());
}
