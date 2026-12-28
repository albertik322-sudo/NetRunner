// Deliberately lose the first ACK. A second operator then changes the lamp.
// Replaying the first PUT must return its cached response without rewriting it.
{
    using namespace net;
    using namespace net::coap;
    Engine engine;
    Host a,b;
    a.eng=b.eng=&engine;
    a.ip=Ipv4::bytes(10,12,11,101);b.ip=Ipv4::bytes(10,12,11,111);
    a.nic().mac=Mac{{2,1,2,3,1,1}};b.nic().mac=Mac{{2,1,2,3,2,2}};
    auto cable=net::connect(&a.nic(),&b.nic());
    Peripherals pc(a),sensor(b,Peripherals::Kind::Sensor);
    auto run=[&](Ns d=100*MS){EXPECT(engine.runUntil(engine.now()+d,250000));};
    auto deliver=b.udp.output;
    bool lost=false;
    b.udp.output=[&](Ipv4 src,Ipv4 dst,const Bytes& wire){
        if(!lost&&wire.size()>11&&wire[9]==68){lost=true;return;}
        deliver(src,dst,wire);
    };
    EXPECT(pc.request("lamp",b.ip,"1").empty());run();
    EXPECT(lost&&sensor.settings.lamp);
    sensor.settings.lamp=false;sensor.configure();run(4*SEC);
    EXPECT(!sensor.settings.lamp&&sensor.total==1&&sensor.duplicateMessages==1);
    EXPECT(pc.repeatedMessages==1&&pc.result.find("2.04")!=std::string::npos);
    EXPECT(pc.request("observe",b.ip).empty());run();
    EXPECT(pc.following.value=="22.0"&&sensor.observerCount()==1);
    auto before=sensor.total;run(66*SEC);
    EXPECT(sensor.total==before+1&&sensor.observerCount()==1&&pc.following.changes==1);
    auto returnAck=a.udp.output;bool noAck=true;
    a.udp.output=[&](Ipv4 src,Ipv4 dst,const Bytes& wire){
        if(noAck&&wire.size()==12&&wire[8]==0x60){noAck=false;return;}
        returnAck(src,dst,wire);
    };
    sensor.settings.temperature=216;sensor.configure();run(4*SEC);
    EXPECT(!noAck&&sensor.repeatedMessages==1&&pc.duplicateMessages==1);
    EXPECT(pc.following.changes==2&&pc.following.value=="21.6");
    auto forged=[&](Bytes bytes){
        a.udp.socks.at(49110).onReceive({b.ip,5683,a.ip,bytes});
    };
    auto key=token(pc.following.token);
    forged(encode(Con,69,123,key,"","11.0",0));
    EXPECT(pc.following.value=="21.6"&&pc.duplicateMessages==2);
    forged(encode(Con,69,124,token(pc.following.token+2),"","33.0",5));
    EXPECT(pc.following.value=="21.6");run();
    EXPECT(pc.request("unobserve",{}).empty());run();
    EXPECT(!sensor.observerCount()&&!pc.following.token);
    EXPECT(newer(1,0xffffff)&&!newer(0xffffff,1)&&!newer(15,15)&&!newer(0x800000,0));
    for(auto count:{0,1,4,8})for(unsigned v:{0U,1U,255U,256U,65535U,65536U,16777215U}){
        auto msg=encode(Con,69,4231,Bytes(count,23),"","20.0",v);
        auto decoded=read(msg.data(),msg.size());
        EXPECT(decoded&&decoded->token==Bytes(count,23)&&decoded->id==4231&&decoded->observe==v&&decoded->payload=="20.0");
    }
    for(auto bytes:{Bytes{0x49,1,0,1},Bytes{0x40,1,0,1,0xff},Bytes{0x40,1,0,1,0xed,5},Bytes{0x60,1,0,1}}){
        EXPECT(!read(bytes.data(),bytes.size()));
    }
    Bytes response;
    EXPECT(a.udp.bind(49230));a.udp.socks[49230].onReceive=[&](const UdpSock::Dgram& d){response=d.data;};
    auto request=[&](Bytes bytes,int code){
        response.clear();a.udp.sendTo(a.ip,49230,b.ip,5683,bytes.data(),bytes.size());run();
        auto reply=read(response.data(),response.size());EXPECT(reply&&reply->code==code);
    };
    request({0x40,1,0,1,0xd0,14},130); // Unsupported critical option 27
    request(encode(Con,1,2,key,"other"),132);
    request(encode(Con,3,3,key,"lamp","x"),128);
    request(encode(Con,3,4,key,"temperature","x"),133);
    request(encode(Con,0,5),0);
    request(encode(Non,1,6,key,"lamp"),69);
    EXPECT(response.size()>=4&&response[0]==0x54);
    run(248*SEC);
    request(encode(Con,3,3,key,"lamp","1"),68);EXPECT(sensor.settings.lamp);
}
