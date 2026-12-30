// Same objectives with client roles reversed for DHCP, another subnet
// size, a router pool and a CNAME. No answer data is linked into the app.
auto media=[&](bool alternate){
    wire(1,4,"",alternate?"Fa0/7":"Fa0/4");
    radio(3,alternate?11:1,alternate?"Reading":"Page");
    radio(2,alternate?11:1,alternate?"Reading":"Page");
    // Either put the AP on the reader's side of the partition or raise
    // its transmit power while keeping the original floor plan.
    if(alternate){
        auto cell=b.info(3)["radio"].toMap();
        cell["op"]="radio";cell["powerDbm"]=22;
        EXPECT(b.configure(3,cell));
    }else b.moveItems({Map{{"id",3},{"x",18},{"y",44}}});
    if(!alternate){
        host(1,"192.168.14.42",24,"192.168.14.1","192.168.14.10");
        EXPECT(b.configure(6,{{"op","services"},{"dhcp",true},{"from","192.168.14.100"},{"to","192.168.14.119"},
            {"prefix",24},{"gateway","192.168.14.1"},{"dns","192.168.14.10"},{"dnsOn",true},{"zone","A books.test 192.168.21.20"}}));
        EXPECT(b.configure(7,{{"op","services"},{"http",true},{"page","Books"}}));
        EXPECT(b.configure(2,{{"op","host"},{"dhcp",true}}));
    }else{
        port(5,0,"172.22.1.30",27);
        port(5,1,"10.56.0.94",27);
        host(6,"172.22.1.29",27,"172.22.1.30");
        host(2,"172.22.1.28",27,"172.22.1.30","10.56.0.70");
        host(7,"10.56.0.70",27,"10.56.0.94");
        EXPECT(b.configure(7,{{"op","services"},{"http",true},{"page","Catalogue"},{"dnsOn",true},
            {"zone","CNAME books.test library.test\nA library.test 10.56.0.70"}}));
        cli(5,"ip dhcp excluded-address 172.22.1.28 172.22.1.30\nip dhcp pool readers\n"
              "network 172.22.1.0 255.255.255.224\ndefault-router 172.22.1.30\ndns-server 10.56.0.70");
        EXPECT(!b.output(5).contains("% "));
        EXPECT(b.configure(1,{{"op","host"},{"dhcp",true}}));
    }
};
auto breakMedia=[&](int row){
    switch(row){
    case 0: host(1,"192.168.14.10",24,"192.168.14.1","192.168.14.10");break;
    case 1: radio(2,1,"Outside");break;
    case 2: host(2,"192.168.14.105",24,"192.168.14.1","192.168.14.10");break;
    case 3: EXPECT(b.configure(7,{{"op","power"}}));break;
    case 4: EXPECT(b.configure(7,{{"op","services"},{"http",false}}));break;
    default: EXPECT(false);
    }
};
