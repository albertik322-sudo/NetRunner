// Exam 53 starts with both transit paths wired. Configure the devices through
// the same terminal and service forms as a student. The caller opens the exam.
auto branch=[&](bool alternate){
    const int staff=alternate?317:110,guest=alternate?429:120;
    cli(3,QString("interface Fa0/1\nswitchport mode access\nswitchport access vlan %1\n"
                  "interface Fa0/2\nswitchport mode access\nswitchport access vlan %2\n"
                  "interface Gi0/1\nswitchport mode trunk").arg(staff).arg(guest));
    EXPECT(b.configure(8,{{"op","services"},{"http",true},{"page","Branch portal"}}));
    if(!alternate){
        // Keep the starter addresses. Only employee traffic matches the PAT rule.
        cli(4,"access-list 121 deny icmp any host 10.68.80.80 echo\n"
              "access-list 121 permit ip any any\n"
              "interface Gi0/0\nno shutdown\n"
              "interface Gi0/0.110\nencapsulation dot1q 110\nip address 10.68.10.1 255.255.255.0\n"
              "interface Gi0/0.120\nencapsulation dot1q 120\nip address 10.68.20.1 255.255.255.0\n"
              "ip access-group 121 in");
        for(int n:{4,5,6})cli(n,"router ospf 53\nnetwork 10.68.0.0 0.0.255.255 area 0");
        cli(7,"router ospf 53\nnetwork 10.68.51.0 0.0.0.255 area 0\n"
              "network 10.68.52.0 0.0.0.255 area 0\nnetwork 10.68.80.0 0.0.0.255 area 0\nexit\n"
              "access-list 46 permit 10.68.10.0 0.0.0.255\n"
              "interface Gi0/1\nip nat inside\ninterface Gi0/2\nip nat inside\n"
              "interface Gi0/0\nip nat outside\nexit\n"
              "ip nat inside source list 46 interface Gi0/0 overload");
    }else{
        // Different prefixes throughout, /30 transit links and a named HTTP-only
        // policy for the portal. The server sees a pool address instead of R7.
        host(1,"172.25.40.68",27,"172.25.40.94");
        host(2,"172.25.41.17",26,"172.25.41.62");
        host(8,"172.25.80.90",27,"172.25.80.94");
        port(4,1,"172.25.0.1",30);port(5,0,"172.25.0.2",30);
        port(4,2,"172.25.0.5",30);port(6,0,"172.25.0.6",30);
        port(5,1,"172.25.0.9",30);port(7,1,"172.25.0.10",30);
        port(6,1,"172.25.0.13",30);port(7,2,"172.25.0.14",30);
        port(7,0,"172.25.80.94",27);
        cli(4,"ip access-list extended visitors\n"
              "permit tcp any host 172.25.80.90 eq 80\ndeny ip any host 172.25.80.90\n"
              "permit ip any any\nexit\ninterface Gi0/0\nno shutdown\n"
              "interface Gi0/0.31\nencapsulation dot1q 317\nip address 172.25.40.94 255.255.255.224\n"
              "interface Gi0/0.42\nencapsulation dot1q 429\nip address 172.25.41.62 255.255.255.192\n"
              "ip access-group visitors in");
        cli(7,"access-list 72 permit 172.25.40.64 0.0.0.31\n"
              "ip nat pool staff 172.25.80.81 172.25.80.82 netmask 255.255.255.224\n"
              "interface Gi0/1\nip nat inside\ninterface Gi0/2\nip nat inside\n"
              "interface Gi0/0\nip nat outside\nexit\nip nat inside source list 72 pool staff");
        for(int n:{4,5,6,7})cli(n,"router eigrp 416\nno auto-summary\nnetwork 172.25.0.0 0.0.255.255");
    }
    for(int n:{3,4,5,6,7})EXPECT(!b.output(n).contains("% "));
};

// Each fault starts from a fresh branch(false). Keep as much of the working
// network as possible so a generic successful ping cannot satisfy every rule.
auto breakBranch=[&](int row){
    switch(row){
    case 0: // Both VLANs still exist, but the guest is plugged into the staff VLAN.
        cli(3,"interface Fa0/2\nswitchport access vlan 110");
        break;
    case 1: // The portal is reachable via static routes, not learned by R4.
        cli(7,"router ospf 53\nno network 10.68.80.0 0.0.0.255 area 0");
        cli(5,"ip route 10.68.80.0 255.255.255.0 10.68.51.2");
        cli(6,"ip route 10.68.80.0 255.255.255.0 10.68.52.2");
        cli(4,"ip route 10.68.80.0 255.255.255.0 10.68.41.2");
        break;
    case 2: // Keep the ACL definition but stop enforcing it on the guest VLAN.
        cli(4,"interface Gi0/0.120\nno ip access-group 121 in");
        break;
    case 3: // PAT is active for guest HTTP, never for the employee's echo.
        cli(7,"access-list 47 permit 10.68.20.0 0.0.0.255\n"
              "ip nat inside source list 47 interface Gi0/0 overload");
        break;
    case 4: // Two physical paths remain, but only R5 can exchange routes.
        cli(6,"no router ospf 53");
        break;
    default: EXPECT(false);
    }
    for(int n:{3,4,5,6,7})EXPECT(!b.output(n).contains("% "));
};

// Apply after branch(false). R7 sees the guest's translated source and
// ICMP identifier on either transit path. HTTP must still reach the portal.
auto translatedGuest=[&](){
    cli(4,"interface Gi0/0.120\nno ip access-group 121 in");
    for(int n:{5,6})cli(n,"access-list 47 permit 10.68.20.0 0.0.0.255\n"
                           "interface Gi0/0\nip nat inside\ninterface Gi0/1\nip nat outside\nexit\n"
                           "ip nat inside source list 47 interface Gi0/1 overload");
    cli(7,"access-list 131 deny icmp host 10.68.51.1 host 10.68.80.80 echo\n"
          "access-list 131 deny icmp host 10.68.52.1 host 10.68.80.80 echo\n"
          "access-list 131 permit ip any any\n"
          "interface Gi0/1\nip access-group 131 in\n"
          "interface Gi0/2\nip access-group 131 in");
    for(int n:{4,5,6,7})EXPECT(!b.output(n).contains("% "));
};

// R5 is preferred in both directions. R6 still carries OSPF and ICMP,
// but an HTTP-only fault becomes visible when R5 is powered off.
auto portalAfterFailure=[&](){
    id=53;EXPECT(b.example(id));branch(false);
    for(int n:{4,7})cli(n,"interface Gi0/2\nip ospf cost 100");
    cli(6,"access-list 132 deny tcp any host 10.68.80.80 eq 80\n"
          "access-list 132 permit ip any any\n"
          "interface Gi0/0\nip access-group 132 in");
    for(int n:{4,6,7})EXPECT(!b.output(n).contains("% "));
    const auto blocked=b.grade();
    EXPECT(blocked.size()==5&&blocked.count(true)==4&&!blocked.value(4).toBool());
    cli(6,"interface Gi0/0\nno ip access-group 132 in");
    EXPECT(!b.output(6).contains("% "));
    const auto restored=b.grade();
    EXPECT(restored.size()==5&&!restored.contains(false));
};
