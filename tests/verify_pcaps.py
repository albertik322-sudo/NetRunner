"""Independent, offline checks for test_gallery --pcaps and test_campus --export.

Install dpkt==1.9.8 in a test environment. These checks read synthetic PCAP
files only. They neither capture nor transmit any traffic on the host.
"""
import argparse
import json
from collections import Counter
from pathlib import Path
import struct
import subprocess
import dpkt


class Audit:
    def __init__(self):
        self.features = Counter()
        self.frames = self.checks = self.errors = 0
        self.where = ''
        self.tftp = None

    def check(self, condition, message):
        self.checks += 1
        if not condition:
            self.errors += 1
            if self.errors <= 25:
                print(self.where, message)
        return bool(condition)

    def see(self, label):
        self.features[label] += 1

    def packet(self, raw):
        eth = dpkt.ethernet.Ethernet(raw)
        self.see('Ethernet')
        self.check(len(raw) >= 14, 'Ethernet header')
        kind, payload = eth.type, raw[14:]
        if kind == 0x8100:
            self.see('802.1Q')
            tag, kind = struct.unpack_from('!HH', payload)
            self.check(0 < (tag & 4095) < 4095, 'VLAN ID')
            payload = payload[4:]
        if kind <= 1500:
            self.check(len(payload) >= kind, '802.3 length')
            if payload.startswith(b'\x42\x42\x03'):
                version, operation = payload[5:7]
                self.see('STP' if version == 0 else 'RSTP')
                self.check(payload[3:5] == b'\0\0' and (version, operation) in
                           ((0, 0), (0, 128), (2, 2)), 'BPDU version and operation')
                self.check(kind >= (39 if version == 2 else 7 if operation == 128 else 38), 'BPDU length')
            elif payload.startswith(b'\xaa\xaa\x03\0\0\x0c'):
                pid, message = int.from_bytes(payload[6:8], 'big'), payload[8:kind]
                if pid == 0x10b:
                    self.see('PVST+')
                    self.check(raw[:6] == b'\x01\x00\x0c\xcc\xcc\xcd', 'PVST+ multicast')
                    self.check(message[:2] == b'\0\0' and message[2:4] in (b'\0\0',b'\0\x80',b'\2\2'),
                               'PVST+ header')
                    pos = 4 if message[2:4] == b'\0\x80' else 36
                    if not self.check(len(message) == pos+6, 'PVID TLV position'):
                        return
                    kind, size, origin = struct.unpack_from('!HHH', message, pos)
                    self.check(kind == 0 and size == 2 and 0 < origin < 4095, 'Originating VLAN')
                    if raw[12:14] == b'\x81\0':
                        self.check((tag & 4095) == origin, 'PVST+ tagged VLAN')
                    if pos == 36:
                        self.check(not message[35], 'BPDU extension length or alignment')
                        for offset in (5,17):
                            self.check(struct.unpack_from('!H',message,offset)[0] & 4095 == origin,
                                       'root/bridge extended system ID')
                elif pid == 0x104:
                    self.see('PAgP')
                    self.check(len(message) >= 46 and message[0] == 1, 'PAgP information header')
                elif pid == 0x2004:
                    self.see('DTP')
                    self.check(message[0] == 1, 'DTP version')
                    pos, kinds = 1, set()
                    while pos < len(message):
                        k, n = struct.unpack_from('!HH', message, pos)
                        if not self.check(4 <= n <= len(message) - pos, 'DTP TLV bounds'):
                            break
                        kinds.add(k)
                        pos += n
                    self.check(kinds >= {1, 2, 3, 4}, 'DTP domain/status/type/neighbor')
                elif pid == 0x2003:
                    self.see('VTP.' + str(message[1]))
                    self.check(message[0] == 2 and 0 < message[3] <= 32 and
                               (len(message) == 38 if message[1] == 3 else len(message) >= 40), 'VTP v2 header')
                    if message[1] == 3:
                        self.check(message[2] == 0, 'VTP request reserved byte')
                    if message[1] == 2:
                        pos = 40
                        while pos < len(message):
                            size, _, media, name_len, vlan = struct.unpack_from('!BBBBH', message, pos)
                            if not self.check(12 + name_len <= size <= len(message) - pos and size % 4 == 0,
                                              'VTP VLAN record bounds'):
                                break
                            self.check(1 <= vlan <= 4094 and media == 1, 'VTP Ethernet VLAN')
                            pos += size
            return
        if kind == 0x806:
            arp = dpkt.arp.ARP(payload)
            self.see('ARP.' + str(arp.op))
            self.check((arp.hrd, arp.pro, arp.hln, arp.pln) == (1, 0x800, 6, 4), 'ARP address format')
            self.check(arp.op in (1, 2) and len(arp.tpa) == 4, 'ARP operation')
        elif kind == 0x888e:
            self.see('EAPOL')
            self.check(payload[0] in (1, 2, 3) and int.from_bytes(payload[2:4], 'big') <= len(payload) - 4,
                       'EAPOL version and bounds')
        elif kind == 0x8809:
            self.see('LACP')
            self.check(len(payload) >= 110 and payload[:4] == b'\x01\x01\x01\x14' and
                       payload[22:24] == b'\x02\x14' and payload[42:44] == b'\x03\x10', 'LACP TLVs')
        elif kind == 0x8847:
            self.see('MPLS')
            for _ in range(16):
                word = struct.unpack_from('!I', payload)[0]
                self.check(word & 255, 'MPLS TTL')
                payload = payload[4:]
                if word & 0x100:
                    break
            self.check(payload[0] >> 4 == 4, 'IPv4 after last MPLS label')
            self.ipv4(payload)
        elif kind == 0x800:
            self.ipv4(payload)
        elif kind == 0x86dd:
            self.ipv6(payload)

    def ipv6(self, payload):
        ip = dpkt.ip6.IP6(payload)
        self.see('IPv6')
        self.check(ip.v == 6 and 40 + ip.plen <= len(payload) and ip.hlim > 0, 'IPv6 header')
        body = payload[40:40 + ip.plen]
        pseudo = struct.pack('!16s16sI3xB', ip.src, ip.dst, len(body), ip.nxt)
        if ip.nxt == 58:
            self.see('ICMPv6.' + str(body[0]))
            self.check(dpkt.in_cksum(pseudo + body) == 0, 'ICMPv6 checksum')
            if 133 <= body[0] <= 137:
                self.check(ip.hlim == 255, 'NDP Hop Limit')
        elif ip.nxt == 89:
            self.check(ip.hlim == 1 and ip.src.startswith(bytes.fromhex('fe80')), 'OSPFv3 link scope')
            self.check(dpkt.in_cksum(pseudo + body) == 0, 'OSPFv3 pseudo-header checksum')
            self.ospf6(body)
        elif ip.nxt in (6, 17):
            self.see('TCPv6' if ip.nxt == 6 else 'UDPv6')
            if ip.nxt == 6:
                self.segment(body, pseudo)
            else:
                self.datagram(body, pseudo)

    def ospf6(self, data):
        if not self.check(len(data) >= 16, 'OSPFv3 header'):
            return
        version, kind, size, rid, area, _, instance, _ = struct.unpack_from('!BBHIIHBB', data)
        self.check(version == 3 and 1 <= kind <= 5 and size == len(data), 'OSPFv3 header')
        self.check(instance < 32 and rid != 0, 'OSPFv3 instance/ID')
        self.see(f'OSPFv3.{kind}')
        body = data[16:]
        if kind == 1:
            self.check(len(body) >= 20 and len(body) % 4 == 0, 'OSPFv3 Hello length')
            link, opts, hello, dead = struct.unpack_from('!IIHH', body)
            self.check(link and opts & 0x13 == 0x13 and 0 < hello < dead, 'OSPFv3 Hello fields')
        elif kind == 2:
            self.check(len(body) >= 12 and (len(body)-12) % 20 == 0, 'OSPFv3 DD headers')
            self.check(struct.unpack_from('!H', body, 4)[0] >= 1280, 'OSPFv3 DD MTU')
        elif kind in (3, 5):
            self.check(len(body) and len(body) % (12 if kind == 3 else 20) == 0, 'OSPFv3 request/ack')
        elif kind == 4:
            count, = struct.unpack_from('!I', body)
            pos = 4
            for _ in range(min(count, 4096)):
                age, typ, lid, adv, seq, checksum, length = struct.unpack_from('!HHIIIHH', body, pos)
                if not self.check(24 <= length <= len(body)-pos, 'LSAv3 size'):
                    break
                msg = body[pos:pos+length]
                pos += length
                self.see(f'LSAv3.{typ:04x}')
                self.check(age <= 3600 and adv and seq != 0x80000000 and checksum, 'LSAv3 identity')
                self.check(sum(msg[2:]) % 255 == 0 and
                           sum((length-i)*v for i, v in enumerate(msg) if i >= 2) % 255 == 0,
                           'LSAv3 Fletcher checksum')
                if typ == 0x2001:
                    self.check((length-24) % 16 == 0, 'Router-LSA descriptors')
                elif typ == 0x2002:
                    self.check(length >= 28 and length % 4 == 0, 'Network-LSA list')
                elif typ == 0x2004:
                    self.check(length == 32 and msg[23] & 0x11 == 0x11, 'Inter-Area-Router options')
                    self.check(0 < int.from_bytes(msg[25:28], 'big') < 0xffffff and any(msg[28:32]), 'ASBR cost and Router ID')
                elif typ == 0x4005:
                    if not self.check(length >= 28 and msg[24] <= 128 and msg[25] & 1 == 0, 'AS-External prefix'):
                        continue
                    self.check(int.from_bytes(msg[21:24], 'big') < 0xffffff, 'external metric')
                    offset = 28 + 4*((msg[24]+31)//32)
                    if msg[20] & 2:
                        address = msg[offset:offset+16]
                        self.check(len(address) == 16 and any(address) and address[0] != 255 and
                                   int.from_bytes(address[:2], 'big') & 0xffc0 != 0xfe80, 'external forwarding address')
                        offset += 16
                    if msg[20] & 1:
                        offset += 4
                    if any(msg[26:28]):
                        offset += 4
                    self.check(offset == length, 'AS-External optional fields')
                else:
                    if typ == 8:
                        start, total = 44, struct.unpack_from('!I', msg, 40)[0]
                        # A DR can relay a Link-LSA on the same broadcast LAN.
                        self.check(msg[24:26] == bytes.fromhex('fe80'), 'Link-LSA address scope')
                    elif typ == 0x2009:
                        total, ref, _, owner = struct.unpack_from('!HHII', msg, 20)
                        self.check(ref in (0x2001, 0x2002) and owner == adv, 'Intra-Area-Prefix reference')
                        start = 32
                    elif typ == 0x2003:
                        start, total = 24, 1
                    else:
                        self.check(False, 'unexpected LSAv3 type')
                        continue
                    for _ in range(min(total, 1024)):
                        bits, flags, metric = struct.unpack_from('!BBH', msg, start)
                        self.check(bits <= 128 and (not flags & 2 or (bits == 128 and not metric)), 'IPv6 prefix')
                        start += 4 + 4*((bits+31)//32)
                    self.check(start == length, 'LSAv3 prefix count')
            self.check(pos == len(body), 'OSPFv3 LSU count')

    def ipv4(self, data, depth=0):
        self.see('IPv4')
        ip = dpkt.ip.IP(data)
        h = ip.hl * 4
        self.check(ip.v == 4 and 20 <= h <= ip.len <= len(data) and ip.ttl, 'IPv4 header')
        self.check(dpkt.in_cksum(data[:h]) == 0, 'IPv4 checksum')
        if ip.mf or ip.offset:
            self.see('fragment')
            self.check(not ip.mf or (ip.len - h) % 8 == 0, 'IPv4 fragment alignment')
            return
        body = data[h:ip.len]
        pseudo = struct.pack('!4s4sBBH', ip.src, ip.dst, 0, ip.p, len(body))
        if ip.p == 6:
            self.segment(body, pseudo)
        elif ip.p == 17:
            self.datagram(body, pseudo)
        elif ip.p == 1:
            self.see('ICMP.' + str(body[0]))
            self.check(dpkt.in_cksum(body) == 0, 'ICMP checksum')
        elif ip.p == 89:
            self.see('OSPF.' + str(body[1]))
            self.check(len(body) >= 24 and body[0] == 2 and body[1] in (1, 2, 3, 4, 5), 'OSPFv2 type')
            self.check(struct.unpack_from('!H', body, 2)[0] == len(body), 'OSPF length')
            self.check(dpkt.in_cksum(body[:16] + body[24:]) == 0, 'OSPF checksum')
            if body[1] == 4:
                count = struct.unpack_from('!I', body, 24)[0]
                off = 28
                for _ in range(min(count, 4096)):
                    size = struct.unpack_from('!H', body, off + 18)[0]
                    if not self.check(20 <= size <= len(body)-off, 'LSA bounds'):
                        break
                    self.see('LSA.' + str(body[off+3]))
                    a = b = 0
                    for value in body[off+2:off+size]:
                        a = (a + value) % 255
                        b = (b + a) % 255
                    self.check(a == b == 0, 'LSA Fletcher checksum')
                    off += size
                self.check(off == len(body), 'LSU count')
        elif ip.p == 88:
            self.see('EIGRP.' + str(body[1]))
            self.check(len(body) >= 20 and body[0] == 2 and dpkt.in_cksum(body) == 0, 'EIGRP header')
        elif ip.p == 47:
            self.see('GRE')
            flags, protocol = struct.unpack_from('!HH', body)
            self.check(flags in (0, 0x2000) and protocol in (0, 0x0800, 0x86dd), 'GRE protocol and flags')
            keyed = flags & 0x2000
            if keyed:
                self.see('GRE.key')
            inner = body[8 if keyed else 4:]
            if not protocol:
                self.see('GRE.keepalive')
                self.check(not inner, 'PT zero must not carry a payload')
            elif depth == 0 and protocol == 0x86dd:
                self.see('GRE.IPv6')
                self.ipv6(inner)
            elif depth == 0:
                self.ipv4(inner, depth+1)
            else:
                self.check(False, 'unexpected additional GRE layer')
        elif ip.p == 50:
            self.see('ESP')
            self.check(len(body) >= 8 and body[:4] != bytes(4), 'ESP header')

    def segment(self, body, pseudo):
        self.see('TCP')
        tcp = dpkt.tcp.TCP(body)
        self.check(dpkt.in_cksum(pseudo + body) == 0, 'TCP checksum')
        self.check(20 <= tcp.off * 4 <= len(body), 'TCP offset')
        data = bytes(tcp.data)
        if not data:
            return
        ports = {tcp.sport, tcp.dport}
        if 179 in ports:
            # The bundled small announcements fit in one TCP segment.
            while data:
                if not self.check(len(data) >= 19 and data[:16] == b'\xff' * 16, 'BGP marker'):
                    break
                size, kind = struct.unpack_from('!HB', data, 16)
                if not self.check(19 <= size <= min(len(data), 4096), 'BGP size'):
                    break
                self.see('BGP.' + str(kind))
                if kind == 1:
                    self.check(data[19] == 4 and 29 + data[28] == size, 'BGP OPEN version/options')
                elif kind == 4:
                    self.check(size == 19, 'BGP KEEPALIVE length')
                elif kind == 2:
                    withdrawn = struct.unpack_from('!H', data, 19)[0]
                    attributes = struct.unpack_from('!H', data, 21+withdrawn)[0]
                    self.check(23 + withdrawn + attributes <= size, 'BGP UPDATE attributes')
                data = data[size:]
        elif 646 in ports:
            self.see('LDP')
            self.check(data[:2] == b'\x00\x01' and len(data) >= 10, 'LDP header')
        elif 80 in ports and data.startswith(b'GET '):
            self.see('HTTP')
            self.check(dpkt.http.Request(data).method == 'GET', 'HTTP GET')
        elif 631 in ports and data.startswith(b'POST '):
            self.see('IPP')
            request = dpkt.http.Request(data)
            self.check(request.headers.get('content-type') == 'application/ipp', 'IPP over HTTP')
            self.check(len(request.body) >= 8 and request.body[2:4] == b'\0\x02', 'IPP Print-Job')
        elif 21 in ports:
            self.see('FTP')
            if data.startswith(b'EPSV'):
                self.see('EPSV')
                self.check(data.startswith(b'EPSV\r\n'), 'FTP extended passive mode')
        elif 23 in ports:
            self.see('Telnet')
        elif 22 in ports and data.startswith(b'SSH-'):
            self.see('SSH')
            self.check(data.startswith(b'SSH-2.0-'), 'SSH banner')
        elif 443 in ports and data[:1] == b'\x16':
            self.see('TLS')
            self.check(data[1:3] in (b'\x03\x01', b'\x03\x03'), 'TLS legacy record version')
        elif 554 in ports and b'RTSP/1.0' in data:
            self.see('RTSP')

    def datagram(self, body, pseudo):
        self.see('UDP')
        udp = dpkt.udp.UDP(body)
        self.check(udp.ulen == len(body), 'UDP length')
        self.check(udp.sum != 0 and dpkt.in_cksum(pseudo + body) == 0, 'UDP checksum')
        ports, data = {udp.sport, udp.dport}, bytes(udp.data)
        if self.tftp and len(pseudo) == 12 and self.tftp['client_port'] in ports:
            # The server switches to a transfer ID after the request to port
            # 69. Addresses distinguish peers even if both use the same TID.
            t = self.tftp
            if pseudo[:4] == t['server'] and pseudo[4:8] == t['client'] and udp.dport == t['client_port']:
                self.see('TFTP.DATA')
                self.check(udp.sport != 69 and data.startswith(b'\x00\x03\x00\x01') and 4 < len(data) < 516,
                           'TFTP single final data block')
                t['server_port'] = udp.sport
                return
            if (pseudo[:4] == t['client'] and pseudo[4:8] == t['server'] and
                    udp.sport == t['client_port'] and udp.dport == t.get('server_port')):
                self.see('TFTP.ACK')
                self.check(data == b'\x00\x04\x00\x01', 'TFTP final acknowledgement')
                self.tftp = None
                return
        if 67 in ports:
            d = dpkt.dhcp.DHCP(data)
            typ = dict(d.opts)[53][0]
            self.see('DHCP.' + str(typ))
            # RFC 2131 tables 2, 3 and 5. Relaying a request does
            # not turn it into a reply. Release uses a client opcode.
            request_types, reply_types = (1, 3, 4, 7, 8), (2, 5, 6)
            self.check(typ in request_types + reply_types and
                       d.magic == 0x63825363 and d.hln == 6 and
                       d.op == (1 if typ in request_types else 2), 'BOOTP fields')
            if typ in (4, 7):
                opts = dict(d.opts)
                self.check(54 in opts and len(opts[54]) == 4 and d.yiaddr == d.siaddr == 0,
                           'decline/release identifies lease server')
                self.check(not ({55, 57, 51} & opts.keys()), 'no parameter, size or lifetime request')
                if typ == 7:
                    self.check(50 not in opts and d.ciaddr and not d.flags,
                               'DHCPRELEASE uses ciaddr with no requested-address option')
                    if not d.giaddr:
                        self.check(udp.sport == 68 and udp.dport == 67 and
                                   pseudo[:8] == struct.pack('!I', d.ciaddr) + opts[54],
                                   'DHCPRELEASE direct unicast from leased address')
                else:
                    self.check(50 in opts and len(opts[50]) == 4 and not d.ciaddr,
                               'DHCPDECLINE identifies conflicting address')
            self.check(d.hrd == 1 and len(data) >= 300, 'DHCP size and Ethernet type')
        elif 53 in ports:
            d = dpkt.dns.DNS(data)
            self.see('DNS.' + str(d.qr))
            self.check(d.qd and d.qd[0].name, 'DNS question')
        elif 546 in ports:
            self.see('DHCPv6.' + str(data[0]))
            self.check(547 in ports and len(data) >= 4, 'DHCPv6 ports')
        elif 520 in ports:
            self.see('RIP')
            self.check(data[:1] in (b'\1',b'\2') and data[1:4] == b'\x02\0\0' and
                       24 <= len(data) <= 504 and (len(data)-4) % 20 == 0, 'RIPv2 header')
            if data[0] == 2:
                for offset in range(4,len(data),20):
                    afi,tag,net,mask,via,cost = struct.unpack_from('!HHIIII',data,offset)
                    self.check(afi == 2 and 1 <= cost <= 16 and (mask == 0 or net & ~mask == 0), 'RIPv2 entry')
        elif 123 in ports:
            self.see('NTP')
            self.check(len(data) >= 48 and data[0] & 7 in (3, 4), 'NTP length and mode')
        elif 69 in ports:
            self.see('TFTP')
            self.tftp = dict(client=pseudo[:4], server=pseudo[4:8], client_port=udp.sport)
            self.check(data == b'\0\x01plan.txt\0octet\0', 'TFTP read request')
        elif 514 in ports:
            self.see('Syslog')
            self.check(data.startswith(b'<') and b'interop' in data, 'Syslog message')
        elif 161 in ports:
            self.see('SNMP')
            self.check(data[0] == 0x30, 'SNMP sequence')
        elif 5060 in ports:
            self.see('SIP')
            head, separator, body = data.partition(b'\r\n\r\n')
            self.check(separator and b'SIP/2.0' in head.splitlines()[0], 'SIP start line')
            fields = dict(line.lower().split(b':', 1) for line in head.splitlines()[1:] if b':' in line)
            self.check({b'via', b'call-id', b'from', b'to', b'cseq'} <= fields.keys(), 'SIP identifiers')
            self.check(int(fields.get(b'content-length', -1)) == len(body), 'SIP Content-Length')
        elif 5004 in ports:
            self.see('RTP')
            self.check(len(data) >= 12 and data[0] >> 6 == 2, 'RTP format')
        elif 5683 in ports:
            self.see('CoAP')
            self.check(len(data) >= 4 and data[0] >> 6 == 1, 'CoAP version')
        elif 1985 in ports:
            self.see('HSRP')
            self.check(udp.sport == udp.dport == 1985 and len(pseudo) == 12, 'HSRP port and family')
            if data[:1] == b'\x01':
                self.see('HSRPv2')
                self.check(pseudo[4:8] == b'\xe0\0\0\x66' and len(data)==52, 'HSRPv2 destination and size')
                self.check(data[:3] == b'\1\x28\2' and data[3] in (0,1,2) and
                           data[4] in (4,5,6) and data[5]==4, 'HSRPv2 Group State TLV')
                self.check(data[30:42] == bytes(12) and data[42:44] == b'\x03\x08', 'virtual IP padding and text TLV')
                self.see('HSRPv2.'+str(data[3]))
            else:
                self.see('HSRPv1')
                self.check(pseudo[4:8] == b'\xe0\0\0\2' and len(data) == 20 and data[0] == 0, 'HSRPv1 length/version')
        elif 51820 in ports:
            self.see('WireGuard.' + str(data[0]))
            self.check(data[:4] in [struct.pack('<I', n) for n in range(1,5)], 'WireGuard message type')
        elif 500 in ports or (4500 in ports and data.startswith(bytes(4))):
            self.see('IKEv2')
            if 4500 in ports:
                data = data[4:]
            self.check(data[17] == 0x20 and struct.unpack_from('!I', data, 24)[0] == len(data), 'IKEv2 version and size')
        elif 4500 in ports:
            if data == b'\xff':
                self.see('NAT-keepalive')
            else:
                self.see('ESP-in-UDP')
                self.check(len(data) >= 8 and data[:4] != bytes(4), 'NAT-T header')

    def wires(self, folder, files):
        # Each cable capture is an ordered, exact subset of the topology.
        # Wireless frames and virtual interfaces need not have a cable.
        count = packets = 0
        for parent in files:
            with parent.open('rb') as stream:
                available = Counter(dpkt.pcap.Reader(stream))
            for path in sorted((folder / 'wires').glob(parent.stem + '-*.pcap')):
                count += 1
                self.where = path.name
                last = -1
                with path.open('rb') as stream:
                    frames = list(dpkt.pcap.Reader(stream))
                self.check(frames, 'empty cable capture')
                for stamp, raw in frames:
                    self.check(stamp >= last, 'cable time order')
                    self.check(available[stamp, raw] > 0, 'not in topology capture or duplicated')
                    available[stamp, raw] -= 1
                    packets += 1
                    last = stamp
        self.check(count > 0, 'no cable captures')
        print(f'{count} individual cables, {packets} matched frames')

    def dual_rtt(self, folder):
        """Rebuild the four ping measurements without the editor's trace metadata."""
        self.where = 'dual-rtt-3.pcap'
        path = folder / 'wires' / self.where
        if not self.check(path.is_file(), 'missing dual-stack line'):
            return
        with path.open('rb') as stream:
            frames = [(int(t * 1_000_000_000), raw) for t, raw in dpkt.pcap.Reader(stream)]
        if not self.check(len(frames) == 12, 'ARP, NS/NA, and four Echo pairs'):
            return
        rtts = []
        # Timestamp is start of preamble. The capture excludes preamble,
        # SFD and FCS. The 10 m patch adds 50 ns in both directions.
        def arrive(i):
            t, raw = frames[i]
            provider = 220_000_000 if i % 2 == 0 else 380_000_000
            return t + (len(raw) + 12) * 80 + 50 + provider
        for start, ethernet, shape, types in (
                (0, 0x0800, [60, 60, 74, 74, 74, 74], [8, 0, 8, 0]),
                (6, 0x86dd, [86, 86, 94, 94, 94, 94], [128, 129, 128, 129])):
            raw = [f[1] for f in frames[start:start+6]]
            self.check(list(map(len, raw)) == shape, 'ND or ARP and Echo lengths')
            for n in (0, 1, 2, 4):
                i = start+n
                self.check(arrive(i) == frames[i+1][0], 'serialisation, propagation and causal order')
            if not start:
                self.check(all(r[12:14] == b'\x08\x06' and int.from_bytes(r[20:22], 'big') == j+1
                               for j, r in enumerate(raw[:2])), 'ARP request and response')
            else:
                self.check(all(r[20] == 58 and r[21] == 255 and r[54] == 135+j for j, r in enumerate(raw[:2])),
                           'NDP solicitation and advertisement')
            pos = 54 if start else 34
            for j, r in enumerate(raw[2:]):
                self.check(int.from_bytes(r[12:14], 'big') == ethernet and r[pos] == types[j] and r[pos+1] == 0,
                           'Echo family, type and code')
            for n in (2, 4):
                self.check(raw[n][pos+4:] == raw[n+1][pos+4:], 'Echo ID, sequence and all 32 data bytes')
                begin = start if n == 2 else start+n
                rtts.append(arrive(start+n+1) - frames[begin][0])
        self.check(rtts == [1200025480, 600013860, 1200032840, 600017060], 'cold and warm RTT for IPv4 and IPv6')
        print('dual-rtt: cold and warm IPv4, then IPv6 in ns', rtts)

    def intercity(self, folder):
        """Reconstruct warm round trips from the transmit time on each wire.
        The final arrival is inferred from 100 Mbps and the 18.6 m patch."""
        frames = {}
        for wire in range(6, 10):
            self.where = f'07-cities-{wire}.pcap'
            path = folder / 'wires' / self.where
            if not self.check(path.is_file(), 'missing intercity circuit'):
                return
            with path.open('rb') as stream:
                for stamp, raw in dpkt.pcap.Reader(stream):
                    if raw[12:14] != b'\x08\x00' or raw[23] != 1 or raw[34] not in (0, 8):
                        continue
                    ident, sequence = struct.unpack_from('!HH', raw, 38)
                    self.check(len(raw) == 74 and sequence == 1, '32-byte ping data')
                    reply = raw[34] == 0
                    client, server = bytes((10, 37, 1, 10)), bytes((10, 37, 2, 10))
                    self.check(raw[26:34] == (server + client if reply else client + server), 'intercity endpoints')
                    initial, hops = (64, 9 - wire) if reply else (128, wire - 6)
                    self.check(raw[22] == initial - hops, 'BGP route hop and sender TTL profile')
                    visits = frames.setdefault(ident, {})
                    self.check((wire, reply) not in visits, 'unexpected duplicate')
                    visits[wire, reply] = int(stamp * 1_000_000_000)
        if not self.check(len(frames) == 4, 'one cold + three warm intercity pings'):
            return
        path = [(wire, False) for wire in range(6, 10)] + [(wire, True) for wire in range(9, 5, -1)]
        times = []
        for sample, ident in enumerate(sorted(frames)[1:]):
            self.where = f'07-cities warm echo {ident}'
            visits = frames[ident]
            if not self.check(set(visits) == set(path), 'forward + return path'):
                return
            # At 1 Gbit/s 86 octets occupy 688 ns. Each 26.17 m
            # local tail adds 131 ns. The changed optical length adds 1 ms.
            extra = 1_000_000 if sample == 1 else 0
            deltas = [6973, 2000819, 4500819 + extra, 6973, 6973, 2500819 + extra, 3000819]
            for i, duration in enumerate(deltas):
                self.check(visits[path[i+1]] - visits[path[i]] == duration, f'intercity hop {i+1}, asymmetric delay')
            times.append(visits[path[-1]] - visits[path[0]] + 6973)
        self.check(times == [12031168, 14031168, 12031168], 'extend the route by 204 km, then restore')
        print('07-cities: intercity RTT in ns', times)

    def gre(self, folder):
        """Check the return packet that was actually prepared by the
        initiator. No test makes a connection to an external system."""
        for wire, key in ((8, 481), (9, 482), (10, 481), (11, 482)):
            self.where = f'48-gre-{wire}.pcap'
            path = folder / 'wires' / self.where
            if not self.check(path.is_file(), 'missing GRE path'):
                continue
            hits = Counter()
            probes, responses = set(), set()
            with path.open('rb') as stream:
                for stamp, raw in dpkt.pcap.Reader(stream):
                    if raw[12:14] != b'\x08\x00':
                        continue
                    ip = dpkt.ip.IP(raw[14:])
                    if not self.check(ip.p == 47 and ip.hl == 5, 'non-GRE traffic on overlay carrier'):
                        continue
                    data = raw[34:14 + ip.len]
                    f, proto, label = struct.unpack_from('!HHI', data)
                    self.check(f == 0x2000 and label == key, 'GRE key on correct cable')
                    inner = data[8:]
                    if proto == 0:
                        self.check(not inner and ip.ttl in (253, 254), 'forwarded GRE reply TTL')
                        responses.add((ip.src, ip.dst, ip.id))
                        hits['reply'] += 1
                        continue
                    if proto == 0x800:
                        packet = dpkt.ip.IP(inner)
                        self.check(ip.tos == packet.tos, 'GRE inner/outer DS field')
                        if packet.p == 47:
                            self.check(packet.src == ip.dst and packet.dst == ip.src and packet.ttl == 255, 'reverse keepalive IP packet')
                            self.check(inner[20:] == struct.pack('!HHI', 0x2000, 0, label), 'empty GRE PT 0 header')
                            probes.add((packet.src, packet.dst, packet.id))
                            hits['probe'] += 1
                        if packet.p == 89:
                            self.check(packet.ttl == 1, 'inner OSPF TTL')
                            hits['OSPF'] += 1
                        if packet.p == 6:
                            hits['data4'] += 1
                    elif proto == 0x86dd:
                        packet = dpkt.ip6.IP6(inner)
                        self.check(ip.tos == packet.fc, 'IPv6 DS field on GRE')
                        if packet.nxt == 89:
                            self.check(packet.hlim == 1, 'inner OSPFv3 Hop Limit')
                            hits['OSPFv3'] += 1
                        if packet.nxt == 6:
                            hits['data6'] += 1
                    self.check(ip.ttl in (63, 64), 'independent outer TTL')
            self.check(responses.issubset(probes), 'unsolicited GRE response')
            self.check(bool(probes - responses) == (key == 481), 'one affected GRE line')
            for item in ('probe', 'reply', 'OSPF', 'OSPFv3', 'data4', 'data6'):
                self.check(hits[item] > 0, 'missing ' + item + ' on GRE path')

    def voice(self, folder):
        """One synthetic call, three wires. Reconstruct the fixed listener's
        playout and check SR/XR bytes without simulator metadata."""
        for case in ('fifo', 'adaptive', 'voice'):
            series = {}
            reports = {}
            signaling = {}
            traffic = Counter()
            for wire in (7, 9, 10, 11):
                label = '47-call' if case == 'voice' else 'shaped-' + case
                path = folder / 'wires' / f'{label}-{wire}.pcap'
                self.where = path.name
                if not self.check(path.is_file(), 'voice fixture missing'):
                    return
                series[wire] = {13: {}, 14: {}}
                reports[wire] = {13: [], 14: []}
                signaling[wire] = []
                with path.open('rb') as stream:
                    for stamp, raw in dpkt.pcap.Reader(stream):
                        ip = dpkt.ethernet.Ethernet(raw).data
                        if not isinstance(ip, dpkt.ip.IP) or ip.p != 17:
                            continue
                        udp = ip.data
                        src = ip.src[-1]
                        if src == 11 and udp.dport == 5201:
                            self.check(ip.tos >> 2 == 8, 'CS1 transfer')
                            traffic[wire] += 1
                            continue
                        if src not in (13, 14):
                            continue
                        data = bytes(udp.data)
                        if udp.sport == 5060:
                            self.check(ip.tos >> 2 == 40, 'CS5 signaling')
                            if b'm=audio ' in data:
                                self.check(b'a=rtcp-xr:de-jitter-buffer\r\n' in data, 'XR negotiation')
                                signaling[wire].append(src)
                            continue
                        self.check(ip.tos >> 2 == 46, 'EF audio and reports')
                        if udp.sport == 4000:
                            self.check(len(data) == 172 and data[0] == 128 and not data[1] & 127, 'PCMU packetization')
                            seq, clock, ssrc = struct.unpack_from('!HII', data, 2)
                            key = (ssrc, seq)
                            self.check(key not in series[wire][src], 'RTP duplicates')
                            series[wire][src][key] = stamp, clock, data
                        elif udp.sport == 4001:
                            self.check(len(data) >= 120 and data[:4] == b'\x81\xc8\x00\x0c', 'SR, one report')
                            count, octets, measured = struct.unpack_from('!3I', data, 20)
                            self.check(0 < count <= 301 and octets == 160*count, 'SR packets and octets')
                            start = 52
                            self.check(data[start+1] == 202, 'SDES after SR')
                            start += 4*(1+int.from_bytes(data[start+2:start+4], 'big'))
                            xr = data[start:start+56]
                            self.check(xr[:4] == b'\x80\xcf\x00\x0d' and xr[4:8] == data[4:8], 'XR header')
                            self.check(xr[8:12] == b'\x0e\0\0\x07' and xr[12:16] == xr[44:48] == data[28:32],
                                       'Measurement Information and buffer SSRC')
                            self.check(xr[40:44] == (b'\x17\x60\0\3' if case == 'adaptive' and src == 14 else b'\x17\x40\0\3'),
                                       'sampled DJB and negotiated mode')
                            first, lo, hi, duration, secs, frac = struct.unpack_from('!6I', xr, 16)
                            self.check(0 <= first <= 65535 and first <= lo <= hi and hi-first < 301,
                                       'extended sequence range')
                            self.check(0 < duration <= secs*65536 + (frac >> 16) + 1 and secs < 7, 'interval vs NTP duration')
                            nominal, cap, peak, minimum = struct.unpack_from('!4H', xr, 48)
                            self.check(cap == 320 and (20 <= minimum <= nominal <= peak <= 240
                                       if case == 'adaptive' and src == 14 else nominal == 60 and minimum == peak == cap),
                                       'fixed or adaptive DJB delays')
                            tail = data[start+56:]
                            self.check(not tail or tail == b'\x81\xcb\0\1'+data[4:8], 'BYE is last')
                            reports[wire][src].append((data, measured, first, hi, bool(tail), stamp))
                            self.see('RTCP.XR')
            self.where = 'shaped-' + case
            self.check(signaling[11] == [14, 13], 'offer and answer')
            self.check(traffic[7] > traffic[11] > 300, 'UDP contention on the wire')
            for src, send, hear in ((13,9,10), (14,10,9)):
                sent = series[send][src]
                delivered = series[hear][src]
                # The far end sends until it *receives* the SIP BYE. Its
                # last packet can cross the caller's final RTCP report.
                self.check(len(sent) == (300 if src == 14 else 301) and series[11][src].keys() == delivered.keys(),
                           'full speech trace')
                base, seq0 = next(iter(sent))
                t0, clock0, _ = next(iter(sent.values()))
                for i, ((ssrc, seq), (t, clock, packet)) in enumerate(sent.items()):
                    self.check(seq == ((seq0+i) & 65535) and ssrc == base and (clock-clock0) % (1 << 32) == 160*i,
                               'RTP continuity, including wrap')
                    self.check(abs(float(t-t0)-.02*i) < .00015, '20 ms pacing at transmitter')
                    self.check((packet[1] == 128) == (i == 0), 'first voice marker')
                first_at = next(iter(delivered.values()))[0]
                late, delays = 0, []
                for key, (t, clock, packet) in delivered.items():
                    self.check(key in sent and packet == sent[key][2], 'unchanged speech bytes')
                    delays.append(float(t-sent[key][0])*1e3)
                    late += float(t-first_at) > ((clock-clock0) % (1 << 32))/8000 + .060
                lost = len(sent)-len(delivered)
                if src == 14 or case == 'voice':
                    self.check(not lost and not late and max(delays) < 9, 'prioritized or uncontended direction')
                else:
                    self.check(lost > 0 and late > 0 and max(delays) > 100, 'unprioritized direction')
                if src == 13:
                    print(f'{case} RTP: {len(sent)} sent, {lost} missing, {late} late for 60 ms, max {max(delays):.3f} ms')
                measured_stream = series[hear][src]
                self.check(len(reports[hear][27-src]) >= 2, 'regular and final RTCP')
                for packet, report_ssrc, first, high, bye, at in reports[hear][27-src]:
                    self.check(report_ssrc == base and first == seq0, 'RTCP references the correct stream')
                    if bye:
                        reported = int.from_bytes(packet[33:36], 'big', signed=True)
                        heard = [p for p, sample in measured_stream.items() if sample[0] < at]
                        self.check(len(measured_stream)-len(heard) == int(src == 13), 'BYE in flight')
                        self.check(high == seq0+299 and reported == 300-len(heard), 'final receiver loss')
            def reports_on(edge, source):
                return [report[0] for report in reports[edge][source]]
            self.check(reports_on(11,14) == reports_on(10,14), 'reverse reports reached the trunk')
            if case == 'voice':
                self.check(reports_on(11,13) == reports_on(9,13), 'priority protected reports')

    def pat_tftp(self, folder):
        """A TID changes only after the request. Match both sides of the translator."""
        from ipaddress import ip_address
        readings = {}
        for edge in (8,9):
            self.where = f'pat-tftp-{edge}.pcap'
            wire = folder / 'wires' / self.where
            if not self.check(wire.is_file(), 'TFTP fixture missing'):
                return
            readings[edge] = []
            with wire.open('rb') as stream:
                for t, frame in dpkt.pcap.Reader(stream):
                    if frame[12:14] != b'\x08\x00' or frame[23] != 17:
                        continue
                    ip = dpkt.ip.IP(frame[14:])
                    udp = ip.data
                    readings[edge].append((ip.src,udp.sport,ip.dst,udp.dport,udp.data))
        lan,wan=readings[8],readings[9]
        if not self.check(len(lan)==len(wan)==6,'two RRQ-DATA-ACK exchanges'):
            return
        global_ip = ip_address('198.51.100.1').packed
        server = ip_address('198.51.100.70').packed
        for n in (0,3):
            host = ip_address('10.46.0.11' if n==0 else '10.46.0.15').packed
            for wire,src in [(lan,host),(wan,global_ip)]:
                request,reply,ack=wire[n:n+3]
                tid,port=reply[1],request[1]
                self.check(request[:4] == (src,port,server,69),'TFTP control socket')
                self.check(tid not in (0,69) and reply[:4]==(server,tid,src,port),'TFTP response from data port')
                self.check(ack[:4]==(src,port,server,tid),'ACK to the selected TID')
                self.check(request[4]==b'\0\x01plan.txt\0octet\0' and reply[4].startswith(b'\0\x03\0\x01') and
                           len(reply[4])>34 and ack[4]==b'\0\x04\0\x01','TFTP payload')
            self.check(lan[n+1][1]==wan[n+1][1],'server selected the same port end to end')
            self.check([x[4] for x in lan[n:n+3]]==[x[4] for x in wan[n:n+3]],'PAT must keep the bytes')
        self.check(50000==lan[0][1]==lan[3][1] and lan[0][1]==wan[0][1] and wan[0][1]!=wan[3][1],
                   'first client preserves port, second obtains its own')
        self.see('TFTP.related')
        print('TFTP: two equal client ports separated by PAT, new server TIDs and matching ACKs')

    def cold_route(self, folder):
        """Rebuild the six probe timelines from raw ICMPv6 and NS/NA only.
        Equipment rates, cable lengths and optical spans come from the lab.
        There are no UI frame numbers or simulated queue timestamps here.
        """
        from ipaddress import IPv6Address
        src = IPv6Address('2001:db8:50:1::10').packed
        dst = IPv6Address('2001:db8:50:2::80').packed
        events = []
        for edge in range(7, 13):
            self.where = f'cold-route-{edge}.pcap'
            wire = folder / 'wires' / self.where
            if not self.check(wire.is_file(), 'missing wire for cold RTT'):
                return
            with wire.open('rb') as stream:
                for t, raw in dpkt.pcap.Reader(stream):
                    if raw[12:14] != b'\x86\xdd' or raw[20] != 58 or raw[54] not in (128, 129, 135, 136):
                        continue
                    # At both LANs the access port is 100 Mbit/s, copper
                    # length 19.5 m. Router interconnects use gigabit,
                    # 25.4 m of copper and 408 or 102 km of fibre.
                    lan = edge in (7, 12)
                    flight = 98 if lan else 127 + (2_000_000 if edge in (8, 10) else 500_000)
                    duration = (len(raw) + 12) * (80 if lan else 8)
                    start = int(t * 1_000_000_000)
                    events.append((start, start + duration + flight, edge, raw))
        events.sort()
        if not self.check(len(events) == 60, '48 Echo frames, six NS and six NA'):
            return
        pos = 0
        high, low = [7, 8, 10, 12], [7, 9, 11, 12]
        measured = []
        for seq in range(1, 7):
            self.where = f'cold-route ping {seq}'
            forward = high if seq <= 2 else low
            reverse = (high if seq <= 4 else low)[::-1]
            first = cursor = events[pos][0]
            way_out = requested = wait = 0
            for index, edge in enumerate(forward + reverse):
                if seq == 1 and index < 4 or seq == 3 and index in (1, 2):
                    ns_time, ns_end, ns_edge, ns = events[pos]
                    na_time, na_end, na_edge, na = events[pos + 1]
                    self.check(ns_edge == na_edge == edge and ns_time == cursor and ns_end == na_time,
                               'resolution must be on next link, following receipt of this Echo')
                    self.check(len(ns) == len(na) == 86 and ns[54] == 135 and na[54] == 136 and
                               ns[21] == na[21] == 255 and ns[62:78] == na[62:78], 'NS/NA target and scope')
                    self.check(ns[:2] == b'\x33\x33' and ns[6:12] == na[:6] and
                               ns[22:38] == na[38:54] and na[6:12] == na[80:86], 'unicast NA to actual sender')
                    if index in (1, 2):
                        self.check(ns[62:64] == b'\xfe\x80', 'link-local next hop from MP-BGP')
                    self.check(na[6:12] == events[pos+2][3][:6], 'next frame uses learned MAC')
                    wait += na_end - cursor
                    cursor = na_end
                    pos += 2
                t, arrival, cable, packet = events[pos]
                if index == 0:
                    requested = t
                inbound = index >= 4
                self.check(t == cursor and cable == edge and len(packet) == 94,
                           'next Echo transition must follow actual arrival')
                self.check(packet[21] == 64 - index % 4 and packet[54] == 128 + int(inbound),
                           'Echo direction and Hop Limit')
                self.check(packet[22:54] == (dst + src if inbound else src + dst) and
                           struct.unpack_from('!HH', packet, 58) == (0x4e54, seq), 'echo endpoints, ID and sequence')
                self.check(packet[62:] == b'abcdefghijklmnopqrstuvwxyzabcdef', 'echoed data')
                cursor = arrival
                if index == 3:
                    way_out = arrival - first
                pos += 1
            rtt = cursor - first
            self.check(wait == {1: 8_035_396, 3: 2_003_644}.get(seq, 0), 'total NDP wait')
            self.check(way_out == wait + (4_000_000 if seq <= 2 else 1_000_000) + 19106, 'request time')
            self.check(rtt - way_out == (4_000_000 if seq <= 4 else 1_000_000) + 19106, 'reply time')
            self.check(cursor - requested == rtt - (15876 if seq == 1 else 0), 'first-bit to last-bit clock')
            measured.append(rtt)
            self.see('NDP.cold-route')
        self.check(measured == [16073608, 8038212, 7041856, 5038212, 2038212, 2038212], 'six cold and warm RTTs')
        print('cold-route: RTT from six wire traces (ns)', measured)

    def native_bgp(self, folder):
        """Independent IPv6-only two-provider case. Reconstruct the path of
        each Echo from the per-cable clocks, without using simulator state."""
        from ipaddress import IPv4Address, IPv6Address
        control = {8: (3, 4), 9: (3, 5), 10: (4, 6), 11: (5, 6)}
        user = IPv6Address('2001:db8:50:1::10').packed
        site = IPv6Address('2001:db8:50:2::80').packed
        echoed, served = {}, Counter()
        web = {e: [] for e in range(7, 13)}
        for edge in web:
            self.where = f'50-native-{edge}.pcap'
            wire = folder / 'wires' / self.where
            if not self.check(wire.is_file(), 'missing IPv6-only cable'):
                continue
            peers = control.get(edge, ())
            talks = {IPv6Address(f'2001:db8:50:{min(peers)}{max(peers)}::{i}').packed: i for i in peers}
            offers, routes, removed = set(), set(), set()
            refresh = 0
            sessions = set()
            with wire.open('rb') as stream:
                for t, frame in dpkt.pcap.Reader(stream):
                    if not self.check(frame[12:14] == b'\x86\xdd', 'non-IPv6 frame on IPv6-only circuit'):
                        continue
                    ip = dpkt.ip6.IP6(frame[14:])
                    if ip.nxt == 58 and ip.data.type in (128, 129):
                        reply = ip.data.type == 129
                        self.check((ip.src, ip.dst) == ((site, user) if reply else (user, site)),
                                   'unexpected Echo endpoints')
                        ident, seq = struct.unpack_from('!HH', frame, 58)
                        self.check(ident == 0x4e54, 'Echo identifier')
                        stamp = round(t * 1_000_000_000)
                        echoed.setdefault((seq, reply), []).append((stamp, edge, ip.hlim, frame[62:54 + ip.plen]))
                    if ip.nxt != 6:
                        continue
                    tcp = ip.data
                    data = bytes(tcp.data)
                    if 179 not in (tcp.sport, tcp.dport):
                        self.check((ip.src, ip.dst) == ((user, site) if tcp.dport == 80 else (site, user))
                                   and 80 in (tcp.sport, tcp.dport), 'unexpected application endpoints')
                        self.check(not tcp.flags & dpkt.tcp.TH_RST, 'unexpected reset during a path change')
                        web[edge].append((ip.src, ip.dst, bytes(tcp)))
                        if data.startswith(b'GET '):
                            served[edge, 'GET'] += 1
                        if data.startswith(b'HTTP/'):
                            served[edge, 'HTTP'] += 1
                        continue
                    if not self.check(set((ip.src, ip.dst)) == set(talks), 'wrong TCP/179 address pair'):
                        continue
                    speaker = talks[ip.src]
                    self.check(ip.hlim == (255 if 4 in peers else 1), 'GTSM Hop Limit or direct eBGP Hop Limit')
                    self.check(ip.fc >> 2 == 48 and ip.flow, 'IPv6 CS6 and flow label')
                    while data:
                        if not self.check(len(data) >= 19 and data[:16] == b'\xff' * 16, 'BGP marker'):
                            break
                        size, kind = struct.unpack_from('!HB', data, 16)
                        if not self.check(19 <= size <= len(data), 'BGP framing'):
                            break
                        b, data = data[19:size], data[size:]
                        if kind == 1:
                            offers.add(speaker)
                            self.check(b[:5] == struct.pack('!BHH', 4, 65000 + speaker, 9), 'BGP ASN/hold')
                            self.check(IPv4Address(b[5:9]) == IPv4Address(f'192.0.2.{speaker}'), 'BGP identifier')
                            caps = b[12:]
                            seen = []
                            while caps:
                                if not self.check(len(caps) >= 2 and len(caps) >= 2 + caps[1], 'OPEN capability'):
                                    break
                                seen.append((caps[0], caps[2:2 + caps[1]]))
                                caps = caps[2 + caps[1]:]
                            self.check(sorted(seen) == [(1, b'\0\2\0\1'), (2, b''),
                                                       (65, struct.pack('!I', 65000 + speaker))],
                                       'OPEN must offer IPv6 unicast only, Route Refresh and AS4')
                            self.see('BGP6.OPEN')
                        elif kind == 5:
                            self.check(b == b'\0\2\0\1' and speaker == 3, 'AFI-specific refresh')
                            refresh += 1
                        elif kind == 2:
                            sessions.add(tuple(sorted((tcp.sport, tcp.dport))))
                            if not self.check(b[:2] == b'\0\0' and int.from_bytes(b[2:4], 'big') == len(b)-4
                                              and len(b) >= 10 and b[4] == 128 and b[5] in (14, 15),
                                              'no IPv4 NLRI or classic withdraw allowed'):
                                continue
                            attr, rest = b[7:7+b[6]], b[7+b[6]:]
                            self.check(attr[:3] == b'\0\2\1', 'MP-BGP IPv6 unicast')
                            site_id = 1 if speaker == min(peers) else 2
                            prefix = b'\x40' + IPv6Address(f'2001:db8:50:{site_id}::').packed[:8]
                            if b[5] == 15:
                                self.check(attr[3:] == prefix and not rest and site_id == 2, 'withdraw only archive')
                                removed.add(speaker)
                                continue
                            self.check(attr[3:20] == b'\x20' + ip.src and attr[36:] == b'\0' + prefix,
                                       'direct next-hop pair and eBGP prefix')
                            mac = frame[6:12]
                            link = b'\xfe\x80' + bytes(6) + bytes([mac[0] ^ 2]) + mac[1:3] + b'\xff\xfe' + mac[3:]
                            self.check(attr[20:36] == link, 'link-local next hop must match this interface')
                            sequence = [65000 + speaker]
                            if speaker in (4, 5):
                                sequence.append(65003 if site_id == 1 else 65006)
                            path = bytes([2, len(sequence)]) + b''.join(struct.pack('!I', i) for i in sequence)
                            self.check(rest == b'\x40\x01\x01\0\x40\x02' + bytes([len(path)]) + path,
                                       'ORIGIN and AS_PATH only, local preference stays in its own AS')
                            routes.add(speaker)
                            self.see('BGP6.UPDATE')
            if peers:
                self.check(offers == routes == set(peers) and len(sessions) == 1, 'one surviving TCP connection per link')
                self.check(removed == {max(peers)} and refresh == int(edge == 8), 'network withdrawal/refresh')
            expected = (3, 3) if edge in (7, 12) else (1, 2) if 4 in peers else (2, 1)
            self.check((served[edge, 'GET'], served[edge, 'HTTP']) == expected, 'HTTP forward and return paths')
        self.where = '50-native paths'
        # Neither provider sees both halves of every HTTP transaction
        # while LOCAL_PREF differs. Check bytes (including TCP options)
        # in wire order at the endpoints and account for each segment once.
        self.check(web[7] == web[12] and len(web[7]) == 26, 'complete HTTP exchange at both endpoints')
        self.check(web[8] == web[10] and web[9] == web[11], 'consistent segments across each provider')
        self.check(Counter(web[8] + web[9]) == Counter(web[7]) and (len(web[8]), len(web[9])) == (16, 10),
                   'each transmitted HTTP segment traversed exactly one provider')
        following, finished = {}, set()
        for src, dst, segment in web[7]:
            tcp = dpkt.tcp.TCP(segment)
            key, reverse = (src, tcp.sport, dst, tcp.dport), (dst, tcp.dport, src, tcp.sport)
            if tcp.flags & dpkt.tcp.TH_SYN:
                self.check(key not in following, 'unexpected duplicate SYN')
                following[key] = tcp.seq
            self.check(tcp.seq == following.get(key), 'HTTP sequence gap during handover')
            if tcp.flags & dpkt.tcp.TH_ACK:
                self.check(tcp.ack == following.get(reverse), 'HTTP ACK of unseen data at endpoint')
            if tcp.flags & dpkt.tcp.TH_FIN:
                self.check(key not in finished, 'duplicate FIN')
                finished.add(key)
            consumed = len(tcp.data) + int(bool(tcp.flags & dpkt.tcp.TH_SYN)) + int(bool(tcp.flags & dpkt.tcp.TH_FIN))
            following[key] = (tcp.seq + consumed) & 0xffffffff
        self.check(len(following) == 4 and finished == set(following), 'orderly close of both web sessions')
        print('50-native: 26 TCP segments at each end, 16 via AS 65004 and 10 via AS 65005')
        upper, lower = [7, 8, 10, 12], [7, 9, 11, 12]
        self.check(len(echoed) == 11, 'six requests, five replies')
        for seq in range(1, 7):
            forward = sorted(echoed.get((seq, False), []))
            back = sorted(echoed.get((seq, True), []))
            if seq == 5:
                self.check([e for _, e, *_ in forward] == [7] and not back, 'withdraw must isolate the site')
                continue
            self.check([e for _, e, *_ in forward] == (lower if seq in (2, 3) else upper), 'request route')
            self.check([e for _, e, *_ in back] == (lower if seq == 3 else upper)[::-1], 'reply route')
            self.check(len({row[3] for row in forward + back}) == 1, 'same Echo payload end to end')
            for path in (forward, back):
                self.check([h for _, _, h, _ in path] == [64, 63, 62, 61], 'Hop Limit across three routers')
                if len(path) == 4:
                    fiber = 2_000_000 if path[1][1] in (8, 10) else 500_000
                    self.check(0 < path[2][0] - path[1][0] - fiber < 10000, 'first optical span and serialization')
                    self.check(0 < path[3][0] - path[2][0] - fiber < 10000, 'second optical span and serialization')
            if forward and back:
                fiber = {2: 5, 3: 2}.get(seq, 8) * 1_000_000
                # Both stamps are at emission. The final LAN reception is later.
                self.check(25_000 < back[-1][0] - forward[0][0] - fiber < 34_000, 'RTT from cable timestamps')
                if seq == 2:
                    self.see('BGP6.asymmetric')

    def provider(self, folder):
        """One client on each side of the router. Verify ingress, PAT and
        the actual first-hop MAC selected for each destination."""
        from ipaddress import ip_address
        internet, stock = [ip_address(n).packed for n in ('203.0.113.80', '198.51.100.80')]
        outer, inner = [ip_address(n).packed for n in ('192.0.2.2', '10.49.0.10')]
        normal, alternate = [ip_address(n).packed for n in ('192.0.2.1', '192.0.2.9')]
        via = {internet: normal, stock: alternate}
        hops, requests, forwards = {}, Counter(), Counter()
        openings, finishes, responses = {}, {}, {}
        released = None
        for edge in (8, 9, 10, 11, 12, 13):
            self.where = f'49-provider-{edge}.pcap'
            wire = folder / 'wires' / self.where
            if not self.check(wire.is_file(), 'missing provider wire'):
                continue
            seen = Counter()
            probes, assigned = [], []
            with wire.open('rb') as stream:
                for t, frame in dpkt.pcap.Reader(stream):
                    if edge == 9 and frame[12:14] == b'\x08\x06':
                        arp = dpkt.arp.ARP(frame[14:])
                        if arp.op == 2 and arp.spa in (normal, alternate):
                            hops[arp.spa] = arp.sha
                        if arp.op == 1 and not any(arp.spa) and arp.tpa == outer:
                            probes.append(t)
                        continue
                    if frame[12:14] != b'\x08\x00':
                        continue
                    ip = dpkt.ip.IP(frame[14:])
                    if ip.p == 6 and (ip.src in via or ip.dst in via):
                        seg = ip.data
                        self.check(not seg.flags & dpkt.tcp.TH_RST, 'spurious reset after DHCP RELEASE')
                        if ip.dst in via and seg.flags & dpkt.tcp.TH_SYN:
                            openings.setdefault((edge, ip.dst), []).append((t, seg.sport, seg.seq))
                        if ip.dst in via and seg.flags & dpkt.tcp.TH_FIN:
                            finishes.setdefault((edge, ip.dst), []).append((t, seg.sport, seg.seq))
                        if ip.src in via and seg.data.startswith(b'HTTP/'):
                            self.check(ip.dst == (inner if edge == 8 else outer), 'HTTP reply was not de-translated')
                            responses.setdefault((edge, ip.src), []).append((seg.dport, seg.data.split()[1]))
                    if ip.dst in via and ip.p in (1, 6):
                        self.check(ip.src == (inner if edge == 8 else outer), 'NAT source on provider path')
                        self.check((edge in (8, 9) or (edge in (10, 12) and ip.dst == internet)
                                    or (edge in (11, 13) and ip.dst == stock)), 'wrong first hop for prefix')
                        data = ip.data
                        if edge == 9:
                            self.check(hops.get(via[ip.dst]) == frame[:6], 'gateway MAC must match ARP and option 121')
                        if (ip.p == 6 and data.data.startswith(b'GET ')) or (ip.p == 1 and data.type == 8):
                            requests[edge, ip.dst, ip.p] += 1
                            if ip.p == 6:
                                forwards[edge, ip.dst, ip.id, data.seq, bytes(data.data)] += 1
                        continue
                    if edge != 9 or ip.p != 17 or 67 not in (ip.data.sport, ip.data.dport):
                        continue
                    msg = dpkt.dhcp.DHCP(ip.data.data)
                    options = dict(msg.opts)
                    kind = options[53][0]
                    if kind in (1, 3):
                        params = options.get(55, b'')
                        self.check(121 in params and 3 in params and params.index(121) < params.index(3),
                                   'request 121 before routers')
                        self.check(options.get(57) == b'\x05\xdc', 'client maximum size')
                        if msg.ciaddr:
                            self.check(ip.src == outer and ip.dst == normal and 54 not in options and 50 not in options,
                                       'direct renewal using existing address')
                            seen['renew'] += 1
                    if kind in (2, 5):
                        self.check(options.get(54) == normal and ip.data.data[16:20] == outer, 'lease server and address')
                        routes = b''.join(v for k, v in msg.opts if k == 121)
                        self.check(routes == b'\0' + normal + b'\x18' + stock[:3] + alternate and 3 not in options,
                                   'default and /24 routes, without duplicate option 3')
                        if kind == 5 and ip.dst == bytes([255] * 4):
                            assigned.append(t)
                        self.see('DHCP.121')
                    if kind == 7:
                        released = t
                        self.check(ip.src == outer and ip.dst == normal and options.get(54) == normal and
                                   options.get(61) == b'\x01' + msg.chaddr and
                                   ip.data.data[12:16] == outer and not msg.flags,
                                   'return address directly to lease server')
                    seen[kind] += 1
            if edge == 9:
                self.check(len(hops) == 2 and len(set(hops.values())) == 2, 'two different neighbors on one cable')
                self.check(seen[1] == seen[2] == 2 and seen[3] == seen[5] == 4 and seen[7] == 1 and seen['renew'] == 2,
                           f'initial request, T1, manual renewal, release and new lease {seen}')
                self.check(len(assigned) == 2 and len(probes) == 6, 'address conflict detection only for fresh leases')
                for i, t in enumerate(assigned):
                    if len(probes) < 3*i+3:
                        break
                    a, b, c = probes[3*i:3*i+3]
                    self.check(0 <= a-t <= 1.001 and 0.999 <= b-a <= 2.001 and 0.999 <= c-b <= 2.001,
                               'ARP probe timing after lease')
        self.where = '49-provider after DHCP RELEASE'
        for dest, path in ((internet, (8,9,10,12)), (stock, (8,9,11,13))):
            before = openings.get((8, dest), [])
            fin = finishes.get((8, dest), [])
            self.check(released is not None and len(before) == 2 and len(fin) > 1 and
                       before[0][0] < released < fin[0][0] < fin[-1][0] < before[1][0] and
                       len(set((p, seq) for _, p, seq in fin)) == 1 and fin[0][1] == before[0][1],
                       'the original socket must retry FIN after releasing the lease')
            for edge in path:
                starts = openings.get((edge, dest), [])
                self.check(not finishes.get((edge, dest)) or edge == 8, 'stale FIN allocated another PAT port')
                self.check(len(starts) == 2 and starts[0][1] != starts[1][1] and
                           [seq for _, _, seq in starts] == [seq for _, _, seq in before],
                           'new SYN before and after the provider lease change')
                self.check(responses.get((edge, dest)) == [(p, code) for (_, p, _), code in
                                                          zip(starts, (b'200', b'304'))],
                           'website data and subsequent cache validation on the new connection')
                self.check(requests[edge,dest,6] == 2 and requests[edge,dest,1] == 1, 'HTTP and echo traversed each hop')
            for (edge, target, ipid, seq, body), count in forwards.items():
                if edge == 8 and dest == target:
                    self.check(all(forwards[k,dest,ipid,seq,body] == count for k in path), 'same HTTP data before and after PAT')

    def circuit(self, folder):
        """Use a separate capture on each side of the snooping switch and relay."""
        from ipaddress import ip_address
        transactions, clients = {}, {}
        upstream = ip_address('10.45.20.2').packed
        downstream = ip_address('10.45.37.1').packed
        for edge in (7,8,9,10):
            self.where = f'circuit-renew-{edge}.pcap'
            wire = folder / 'wires' / self.where
            if not self.check(wire.is_file(), 'missing DHCP wire'):
                continue
            seen = Counter()
            with wire.open('rb') as stream:
                for t, frame in dpkt.pcap.Reader(stream):
                    offset = 18 if frame[12:14] == b'\x81\x00' else 14
                    if frame[offset-2:offset] != b'\x08\x00':
                        continue
                    ip = dpkt.ip.IP(frame[offset:])
                    udp = ip.data
                    if not isinstance(udp,dpkt.udp.UDP) or 67 not in (udp.sport, udp.dport):
                        continue
                    self.check(udp.sum != 0 and dpkt.in_cksum(struct.pack('!4s4sBBH',ip.src,ip.dst,0,17,udp.ulen)+bytes(udp)) == 0,
                               'DHCP UDP checksum after editing')
                    self.check((offset == 18) == (edge == 9), 'VLAN tags only on trunk')
                    if offset == 18:
                        self.check(int.from_bytes(frame[14:16],'big')&4095 == 37,'VLAN of marked packet')
                    raw = udp.data
                    msg = dpkt.dhcp.DHCP(raw)
                    opts = dict(msg.opts)
                    typ, label = opts[53][0], opts.get(82)
                    mac = raw[28:34]
                    if edge in (7,8):
                        self.check(clients.setdefault(mac,edge-6)==edge-6, 'DHCP on another client line')
                    if not self.check(mac in clients,'unknown client'):
                        continue
                    port = clients[mac]
                    during_t1 = bool(msg.ciaddr) or (typ == 5 and ip.src == upstream and ip.dst == raw[16:20])
                    seen[port,typ,during_t1]+=1
                    if during_t1:
                        self.check(label is None and not msg.giaddr, 'unicast T1 must pass without relay')
                        self.check((ip.dst if msg.op == 1 else ip.src) == upstream, 'T1 server address')
                        self.see('DHCP.renew')
                    else:
                        self.check(bool(msg.giaddr) == (edge==10 or msg.op==2), 'giaddr by hop')
                        if msg.giaddr:
                            self.check(raw[24:28] == downstream, 'relay subnet selection')
                        if edge in (9,10):
                            expected = bytes((1,6,0,4,0,37,0,port,2,8,0,6,2,26,0,0,3,1))
                            self.check(label == expected and msg.opts[-1][0] == 82, 'VLAN/port/remote ID or echo')
                            self.see('DHCP.82')
                        else:
                            self.check(label is None,'option 82 leaked to client')
                        if edge==10:
                            self.check(udp.sport == 67 and udp.dport == 67, 'relay port')
                            if msg.op == 1:
                                self.check(raw[3]==1, 'relay hop count')
                    self.check(transactions.setdefault((mac,during_t1),msg.xid)==msg.xid, 'xid end-to-end')
            for port in ([edge-6] if edge<9 else [1,2]):
                for typ in (1,2,3,5):
                    self.check(seen[port,typ,False]==1,f'port {port} initial DHCP {typ}')
                for typ in (3,5):
                    self.check(seen[port,typ,True]==1,f'port {port} unicast renew {typ}')
        self.check(len(clients)==2 and len(transactions)==4,'two complete client leases and renewals')

    def elections(self, folder):
        """Examine each access link without counting copies on other cables."""
        from ipaddress import ip_address
        observers, takeovers = {}, set()
        for edge in (9,10,11,12):
            self.where = 'hsrp-fast-' + str(edge) + '.pcap'
            wire = folder / 'wires' / self.where
            if not self.check(wire.is_file(), 'missing gateway wire'):
                continue
            group = 3210 if edge in (9,10) else 3211
            vip = ip_address(f'10.74.{group-3210}.1').packed
            vmac = (0x00000c9ff000 + group).to_bytes(6,'big')
            times = {}
            with wire.open('rb') as stream:
                for t, raw in dpkt.pcap.Reader(stream):
                    if raw[12:14] != b'\x08\x00' or raw[23] != 17 or raw[36:38] != b'\x07\xc1':
                        continue
                    self.check(raw[:6] == b'\x01\x00\x5e\x00\x00\x66' and raw[22] == 1, 'HSRPv2 TTL or multicast MAC')
                    h = raw[42:]
                    op, role = h[3:5]
                    sender = h[8:14]
                    src = raw[26:30]
                    self.check(h[6:8] == struct.pack('!H',group) and h[26:30] == vip, 'wrong LAN for virtual IP')
                    self.check(sender != vmac and observers.setdefault(src,sender) == sender, 'physical identifier')
                    self.check(raw[6:12] == (vmac if (op,role)==(0,6) else sender), 'HSRPv2 source MAC by role')
                    pri, hello, hold = struct.unpack_from('!III', h,14)
                    self.check(pri in (80,100,120) and (hello,hold)==(250,900), 'tracked priority or fast clocks')
                    if op == 0 and role == 6:
                        times.setdefault((src,pri),[]).append(float(t))
                        if src[-1] == 3:
                            takeovers.add(group)
            intervals = [b-a for stamps in times.values() for a,b in zip(stamps,stamps[1:])]
            self.check(sum(0.2374 <= d <= 0.2501 for d in intervals) >= 10, 'too few measured fast Hello intervals')
        self.check(len(set(observers.values()))==4 and len(takeovers)==2, 'missing sender or active handoff')
        for edge in (8,9):
            self.where = f'rip-balanced-{edge}.pcap'
            wire = folder / 'wires' / self.where
            if not self.check(wire.is_file(), 'missing RIP wire'):
                continue
            seen = set()
            with wire.open('rb') as stream:
                for t, raw in dpkt.pcap.Reader(stream):
                    if raw[12:14] != b'\x08\x00' or raw[23] != 17 or raw[36:38] != b'\x02\x08':
                        continue
                    rip = raw[42:14+int.from_bytes(raw[16:18],'big')]
                    if rip[:2] != b'\x02\x02':
                        continue
                    for offset in range(4,len(rip),20):
                        afi,tag,net,mask,via,cost = struct.unpack_from('!HH4s4s4sI',rip,offset)
                        if net == ip_address('172.24.20.0').packed and mask == b'\xff\xff\xff\x00':
                            seen.add((raw[29],cost))
            self.check({(2,2),(1,16)} <= seen, 'expected valid path and poisoned reverse on both links')

    def delegation(self, folder):
        """Examine the resolver NIC, including both IP families and every referral."""
        from ipaddress import ip_address
        self.where = '39-zones-9.pcap'
        wire = folder / 'wires' / self.where
        if not self.check(wire.is_file(), 'missing recursive DNS wire'):
            return
        trust = {'192.0.2.13': ('test', 'ns.test', '2001:db8:3::14'),
                 '2001:db8:3::14': ('office.test', 'ns.office.test', '192.0.2.15')}
        clients = {'192.0.2.12', '2001:db8:3::12'}
        waiting, seen, replied = {}, [], []
        with wire.open('rb') as stream:
            for _, raw in dpkt.pcap.Reader(stream):
                ip = dpkt.ethernet.Ethernet(raw).data
                if not isinstance(ip, (dpkt.ip.IP, dpkt.ip6.IP6)) or not isinstance(ip.data, dpkt.udp.UDP):
                    continue
                seg = ip.data
                if 53 not in (seg.sport, seg.dport):
                    continue
                msg = dpkt.dns.DNS(bytes(seg.data))
                src, dst = str(ip_address(ip.src)), str(ip_address(ip.dst))
                key = (src, seg.sport, dst, seg.dport, msg.id)
                self.check(len(msg.qd) == 1, 'one DNS question')
                q = msg.qd[0]
                self.check(q.cls == 1 and q.type == 1, 'IN A')
                self.check(any(rr.type == 41 and rr.cls == 1232 for rr in msg.ar), 'EDNS 1232')
                if not msg.qr:
                    self.check(seg.dport == 53 and key not in waiting, 'unique outstanding request')
                    waiting[key] = q.name
                    if src in clients:
                        self.check(not msg.rd and not msg.ra, 'iterative question')
                        seen.append((dst, q.name))
                    else:
                        self.check(msg.rd and src == '192.0.2.11', 'recursive request')
                    continue
                pending = (dst, seg.dport, src, seg.sport, msg.id)
                self.check(waiting.pop(pending, None) == q.name, 'transaction identity and UDP endpoints')
                if src in clients:
                    self.check(msg.rd and msg.ra and not msg.aa and not msg.tc, 'recursive reply flags')
                    replied.append((q.name, len(seen)))
                    if q.name.startswith('missing.'):
                        self.check(msg.rcode == 3 and any(rr.type == 6 and rr.name == 'office.test' for rr in msg.ns),
                                   'negative reply and authority SOA')
                    else:
                        self.check(any(rr.type == 1 and str(ip_address(rr.rdata)) == '192.0.2.16'
                                       and 0 < rr.ttl <= 120 for rr in msg.an), 'cached portal address')
                elif src in trust:
                    cut, name, addr = trust[src]
                    self.check(not (msg.rd or msg.ra or msg.aa or msg.an or msg.rcode), 'referral flags')
                    self.check(len(msg.ns) == 1 and msg.ns[0].name == cut and msg.ns[0].type == 2 and
                               msg.ns[0].nsname == name, 'authority NS')
                    self.check(any(rr.type in (1, 28) and rr.name == name and str(ip_address(rr.rdata)) == addr
                                   for rr in msg.ar), 'matching additional glue')
                else:
                    self.check(src == '192.0.2.15' and msg.aa and not msg.rd and not msg.ra, 'leaf authority')
        portal = 'portal.office.test'
        self.check(seen[:3] == [('192.0.2.13', 'test'), ('2001:db8:3::14', 'office.test'),
                                ('192.0.2.15', portal)], f'minimised names {seen[:3]}')
        self.check(replied[:2] == [(portal, 3), (portal, 3)], 'second answer without additional upstream traffic')
        self.check(len(seen) == 10 and all(n == portal for _, n in seen[-3:]) and not waiting,
                   f'full QNAME and no pending datagrams {seen}')
        self.see('DNS.referral')
        print('DNS: root via IPv4, test via IPv6, office.test via IPv4, cache hit and negative SOA')

    def voice_on_backup(self, folder):
        """Reconstruct forward playout on the campus using input and output wires."""
        from ipaddress import ip_address
        results = []
        for profile in ('fifo', 'qos', 'starved', 'protected'):
            streams = []
            background = []
            reverse = []
            at_end = None
            starved = profile == 'starved'
            self.where = 'campus-' + profile + '-backup.pcap'
            backup = folder / self.where
            if not self.check(backup.is_file(), 'missing control-plane capture'):
                return
            hellos = []
            with backup.open('rb') as file:
                for stamp, raw in dpkt.pcap.Reader(file):
                    ip = dpkt.ethernet.Ethernet(raw).data
                    if not isinstance(ip, dpkt.ip.IP) or ip.p != 89 or ip.src != ip_address('10.255.0.9').packed:
                        continue
                    packet = bytes(ip.data)
                    if packet[:2] == b'\x02\x01':
                        self.check(len(packet) >= 44 and struct.unpack_from('!HxxI', packet, 28) == (1, 4),
                                   'OSPF Hello and Dead intervals changed')
                        hellos.append(float(stamp))
            if not self.check(len(hellos) >= 3, 'missing OSPF Hello stream on the standby'):
                continue
            gap = max(b-a for a,b in zip(hellos, hellos[1:]))
            self.check(gap > 4 if starved else gap < 4, 'four-second OSPF inactivity threshold')
            for part in ('voice','listener','data'):
                label = 'campus-' + profile + ('' if part == 'data' else '-' + part)
                self.where = label + '.pcap'
                path = folder / self.where
                if not self.check(path.is_file(), 'missing campus congestion trace'):
                    return
                rtp, packets = {}, {}
                with path.open('rb') as file:
                    for stamp, raw in dpkt.pcap.Reader(file):
                        ip = dpkt.ethernet.Ethernet(raw).data
                        if not isinstance(ip, dpkt.ip.IP):
                            continue
                        if (part == 'data' and ip.p == 6 and ip.data.dport == 5201
                                and bytes(ip.data.data) == b'\x04' and at_end is None):
                            at_end = len(packets)
                        if ip.p != 17:
                            continue
                        udp = ip.data
                        payload = bytes(udp.data)
                        if udp.dport == 5201 and len(payload) == 1000:
                            seq = int.from_bytes(payload[8:12], 'big')
                            self.check(ip.tos >> 2 == 8 and seq not in packets, 'CS1 transfer on a routed wire')
                            packets[seq] = payload
                        if part == 'voice' and udp.sport == 4000 and ip.dst == ip_address('10.64.40.10').packed:
                            reverse.append(float(stamp))
                        if udp.sport != 4000 or ip.src != ip_address('10.64.40.10').packed:
                            continue
                        self.check(len(payload) == 172 and ip.tos >> 2 == 46, 'campus PCMU EF')
                        seq = int.from_bytes(payload[2:4], 'big')
                        self.check(seq not in rtp, 'unique RTP sequence numbers')
                        rtp[seq] = (stamp, payload)
                streams.append(rtp)
                background.append(packets)
            sent, received, _ = streams
            offered, _, delivered = background
            if not self.check(len(reverse) > 300, 'missing reverse voice stream'):
                continue
            interruption = max(b-a for a,b in zip(reverse, reverse[1:]))
            self.check(interruption > 1 if starved else interruption < .25, 'reverse speech during OSPF failure')
            self.check(len(sent) == 400, 'forward speech source')
            if not self.check(0 < len(received) < 200 if starved else len(received) > 200, 'forward speech observations'):
                continue
            t0 = next(iter(received.values()))[0]
            s0 = next(iter(sent))
            self.check(s0 in received, 'first voice packet before failure')
            late = 0
            for key, (stamp, data) in received.items():
                self.check(key in sent and sent[key][1] == data, 'unchanged RTP packet')
                late += float(stamp-t0) > .060 + .020*((key-s0) % 65536)
            self.check(len(offered) == 1500 and len(offered) > len(delivered), 'UDP offered and received counts')
            self.check(0 < len(delivered) < 900 if starved else len(delivered) > 900, 'UDP delivery during failover')
            self.check(all(offered.get(k) == v for k,v in delivered.items()), 'CS1 payload integrity')
            lost = len(sent)-len(received)
            if not self.check(at_end is not None, 'missing iPerf3 TEST_END'):
                continue
            after_end = len(delivered) - at_end
            self.check(after_end > 0 if profile in ('qos','protected') else after_end == 0,
                       'separate control connection overtakes CS1 only with priority')
            results.append((lost+late, len(offered)-len(delivered)))
            print(f'campus {profile}: {lost}/400 RTP missing, {late} late, {results[-1][1]}/1500 UDP missing, '
                  f'Hello gap {gap:.3f}s, reverse RTP gap {interruption:.3f}s, after TEST_END {after_end}')
        self.check(len(results)==4 and results[0][0]>80 and results[1][0]<12 and results[1][1]>results[0][1],
                   'priority protects speech at the expense of background throughput')
        self.check(len(results)==4 and results[2][0]>200 and results[3][0]<12 and results[2][1]>results[3][1],
                   'protecting OSPF preserves speech and data during sustained overload')

    def outside(self, folder):
        """Check withdrawal and recovery on three independent, timestamped wires."""
        from ipaddress import ip_address
        order = {}
        website = ip_address('2001:db8:51:100::80').packed
        prefix = website[:8]
        flows = {}
        for label in ('bgp6','fw6','abr6'):
            self.where = 'campus-' + label + '.pcap'
            wire = folder / self.where
            if not self.check(wire.is_file(), 'missing campus wire'):
                continue
            trace = order[label] = []
            flows[label] = Counter()
            with wire.open('rb') as stream:
                for t, raw in dpkt.pcap.Reader(stream):
                    pkt = dpkt.ethernet.Ethernet(raw).data
                    if isinstance(pkt, dpkt.ip.IP) and isinstance(pkt.data, dpkt.tcp.TCP):
                        tcp = pkt.data
                        if label != 'bgp6' or 179 not in (tcp.dport, tcp.sport):
                            continue
                        data = bytes(tcp.data)
                        while data:
                            length, kind = struct.unpack_from('!HB', data, 16)
                            if not self.check(19 <= length <= len(data), 'BGP message size'):
                                break
                            b, data = data[19:length], data[length:]
                            if kind != 2 or len(b) < 10 or b[5] not in (14, 15):
                                continue
                            attribute = b[7:7+b[6]]
                            if attribute[-9:] != b'\x40' + prefix:
                                continue
                            self.check(str(ip_address(pkt.src)) == '192.0.2.2' and attribute[:3] == b'\0\2\1',
                                       'provider and AFI/SAFI')
                            trace.append((b[5] == 15, t))
                    if not isinstance(pkt, dpkt.ip6.IP6):
                        continue
                    if pkt.nxt == 6 and website in (pkt.src, pkt.dst):
                        self.check(ip_address('2001:db8:64:1::2').packed in (pkt.src, pkt.dst),
                                   'IPv6 lab client address must be preserved')
                        flows[label][(pkt.src,pkt.dst,raw[54:54+pkt.plen])] += 1
                    if pkt.nxt != 89 or label == 'bgp6':
                        continue
                    data = raw[54:54+pkt.plen]
                    if data[1] != 4:
                        continue
                    self.check(int.from_bytes(data[8:12], 'big') == (10 if label == 'fw6' else 0), 'OSPFv3 area')
                    pos = 20
                    for _ in range(int.from_bytes(data[16:20], 'big')):
                        length = int.from_bytes(data[pos+18:pos+20], 'big')
                        ad = data[pos:pos+length]
                        pos += length
                        if ad[2:4] != b'\x40\x05' or ad[28:36] != prefix:
                            continue
                        self.check(str(ip_address(ad[8:12])) == '10.254.0.5' and ad[20:28] == b'\5\0\0\x23\x40\0\0\0'
                                   and int.from_bytes(ad[36:40], 'big') == 65051, 'same E2, cost=35, tag=65051 on both sides')
                        trace.append((int.from_bytes(ad[:2],'big') == 3600, t))
            self.check([removed for removed,_ in trace] == [True,False], 'withdraw then advertise')
        if all(len(order.get(k,[]))==2 for k in ('bgp6','fw6','abr6')):
            for n in range(2):
                start, transit, finish = (order[k][n][1] for k in ('bgp6','fw6','abr6'))
                self.check(start <= transit <= finish and finish-start < 2, 'causal withdrawal/restoration')
            self.check(flows['bgp6'] == flows['fw6'] == flows['abr6'] and sum(flows['bgp6'].values()) > 10,
                       'end-to-end IPv6 HTTPS without translation')
            print('campus: provider MP-BGP -> area 10 -> area 0, withdraw/re-advertise,',
                  sum(flows['bgp6'].values()), 'identical TCP segments on three cables')

    def multiprotocol(self, folder):
        """Decode MP capabilities, AFI-specific next hops and withdrawals on each BGP link."""
        from ipaddress import IPv4Address, IPv6Address, IPv6Network
        for edge in (7, 8):
            self.where = f'38-mp6-{edge}.pcap'
            path = folder / 'wires' / self.where
            if not self.check(path.is_file(), 'missing dual-stack interconnect'):
                continue
            seen = set()
            sessions = set()
            served = Counter()
            with path.open('rb') as stream:
                for _, raw in dpkt.pcap.Reader(stream):
                    segment = dpkt.ethernet.Ethernet(raw).data
                    if not isinstance(segment, (dpkt.ip.IP, dpkt.ip6.IP6)) or not isinstance(segment.data, dpkt.tcp.TCP):
                        continue
                    tcp = segment.data
                    data = bytes(tcp.data)
                    if tcp.dport == 80 and data.startswith(b'GET '):
                        served[segment.v] += 1
                    if not data or 179 not in (tcp.sport, tcp.dport):
                        continue
                    self.check(segment.v == 4, 'lab transport must be IPv4')
                    speaker = IPv4Address(segment.src)
                    while data:
                        size, kind = struct.unpack_from('!HB', data, 16)
                        if not self.check(19 <= size <= len(data), 'truncated MP-BGP message'):
                            break
                        b, data = data[19:size], data[size:]
                        if kind == 1:
                            self.check(b'\x01\x04\x00\x02\x00\x01' in b[10:], 'IPv6 unicast capability missing')
                            seen.add('OPEN.' + str(speaker))
                        elif kind == 5 and b == b'\x00\x02\x00\x01':
                            seen.add('refresh')
                        elif kind == 2:
                            sessions.add(tuple(sorted((tcp.sport, tcp.dport))))
                            if b[:2] != b'\0\0' or len(b) < 10 or b[5] not in (14, 15):
                                continue
                            self.check(b[4] == 0x80 and int.from_bytes(b[2:4], 'big') == len(b)-4, 'MP first, no IPv4 NLRI')
                            attr = b[7:7+b[6]]
                            self.check(attr[:3] == b'\0\2\1', 'IPv6 unicast AFI/SAFI')
                            if b[5] == 14:
                                n = attr[3]
                                self.check(n in (16, 32) and attr[4+n] == 0, 'next hop length and reserved field')
                                hop = IPv6Address(attr[4:20])
                                local = {7: 31, 8: 45}
                                if n == 32:
                                    self.check(IPv6Address(attr[20:36]).is_link_local, 'second address must be link-local')
                                    self.check(hop in IPv6Network(f'2001:db8:{local[edge]}::/64'), 'wrong subnet for next hop')
                                    seen.add('pair')
                                else:
                                    self.check(edge == 7 and str(hop) == '2001:db8:45::2', 'unexpected preserved next hop')
                                    seen.add('global')
                                attrs = b[7+b[6]:]
                                codes = set()
                                while attrs:
                                    self.check(len(attrs) >= 3, 'short path attribute')
                                    codes.add(attrs[1])
                                    skip = 4 if attrs[0] & 16 else 3
                                    length = int.from_bytes(attrs[2:skip], 'big')
                                    self.check(length + skip <= len(attrs), 'attribute exceeds UPDATE')
                                    attrs = attrs[skip+length:]
                                self.check({1, 2} <= codes and 3 not in codes, 'missing ORIGIN/AS_PATH or stray NEXT_HOP')
                                self.check((5 in codes) == (edge == 7), 'LOCAL_PREF required only on the iBGP leg')
                                nlri = attr[5+n:]
                                self.see('BGP.MP_REACH6')
                            else:
                                nlri = attr[3:]
                                self.check(len(b) == len(attr) + 7, 'unexpected attributes on withdrawal')
                                self.see('BGP.MP_UNREACH6')
                                seen.add('withdraw')
                            self.check(len(nlri) == 9 and nlri[0] == 64, 'test /64 NLRI')
                            prefix = str(IPv6Address(nlri[1:] + bytes(8)))
                            self.check(prefix in ('2001:db8:61::', '2001:db8:62::'), 'unknown MP prefix')
                            if b[5] == 15:
                                self.check(prefix == '2001:db8:62::' and edge == 7, 'withdrawal leaked across policy boundary')
                            seen.add(prefix)
            self.check('pair' in seen and len([t for t in seen if t.startswith('OPEN.')]) == 2, 'missing bidirectional OPEN or scoped next hop')
            self.check({'2001:db8:61::', '2001:db8:62::'} <= seen, 'MP-BGP delivery not bidirectional')
            if edge == 7:
                self.check({'refresh', 'withdraw', 'global'} <= seen, 'expected policy, refresh and next-hop changes')
            self.check(len(sessions) == 1, 'family updates must share one TCP session')
            self.check(served[4] == served[6] == 2, f'unexpected HTTP requests {served}')

    def nssa(self, folder):
        """Check scope, translation and next hops on the four independent cables."""
        expected = {8: (0, 3), 9: (10, 3), 11: (0, 1), 12: (10, 1)}
        announcements = {5: set(), 7: set()}
        withdrawals = set()
        for edge, (area, count) in expected.items():
            self.where = f'37-nssa-{edge}.pcap'
            path = folder / 'wires' / self.where
            if not self.check(path.is_file(), 'missing NSSA capture'):
                continue
            hellos = requests = 0
            with path.open('rb') as stream:
                for _, raw in dpkt.pcap.Reader(stream):
                    segment = dpkt.ethernet.Ethernet(raw).data
                    if not isinstance(segment, dpkt.ip.IP):
                        continue
                    if segment.p == 6 and segment.data.dport == 80:
                        requests += int(segment.data.data.startswith(b'GET '))
                    if segment.p != 89:
                        continue
                    ospf = bytes(segment.data)
                    self.check(int.from_bytes(ospf[8:12], 'big') == area, 'wrong area on cable')
                    if ospf[1] == 1:
                        hellos += 1
                        self.check(ospf[30] & 10 == (8 if area else 2), 'N and E bits in Hello')
                    if ospf[1] != 4:
                        continue
                    p = 28
                    for _ in range(int.from_bytes(ospf[24:28], 'big')):
                        size = int.from_bytes(ospf[p+18:p+20], 'big')
                        if not self.check(20 <= size <= len(ospf)-p, 'NSSA update size'):
                            break
                        h = ospf[p:p+size]
                        p += size
                        if h[3] not in (5, 7):
                            continue
                        self.check(h[3] == (7 if area else 5), 'Type-7 remained in the branch')
                        self.check(size == 36 and h[4:8] == bytes((10,62,0,0)), 'warehouse network')
                        self.check(h[20:24] == bytes((255,255,255,0)) and h[24:28] == bytes((128,0,0,20)),
                                   'preserved E2 metric and mask')
                        self.check(h[28:32] == bytes((10,255,0,5)) and bool(h[2] & 8) == bool(area),
                                   'forwarding address preserved and P removed')
                        if int.from_bytes(h[:2], 'big') >= 3600:
                            withdrawals.add(h[11])
                        else:
                            announcements[h[3]].add(h[11])
            self.check(hellos > 0 and requests == count, f'Hello and {count} GET requests, saw {requests}')
        self.check(announcements[7] == {5} and announcements[5] == {4,6}, 'Type-7 to Type-5 translation')
        self.check(4 in withdrawals, 'previous translator age-out')
        print('OSPF NSSA: Type-7 from R5, Type-5 via R4/R6, forwarding address preserved across failover')

    def filter6(self, folder):
        """One client can ping but its SYN cannot cross the ingress ACL."""
        from ipaddress import IPv6Address
        for edge in (7, 8, 9):
            self.where = f'filter6-block-{edge}.pcap'
            path = folder / 'wires' / self.where
            if not self.check(path.is_file(), 'missing IPv6 ACL cable'):
                continue
            guest = IPv6Address('2001:db8:20::200').packed
            staff = IPv6Address('2001:db8:10::100').packed
            syn, echoes, errors = Counter(), Counter(), 0
            with path.open('rb') as stream:
                for _, raw in dpkt.pcap.Reader(stream):
                    packet = dpkt.ethernet.Ethernet(raw).data
                    if not isinstance(packet, dpkt.ip6.IP6):
                        continue
                    p = packet.data
                    if packet.nxt == 6 and p.dport == 80 and p.flags & dpkt.tcp.TH_SYN:
                        syn[packet.src] += 1
                    if packet.nxt == 58:
                        if p.type == 1 and p.code == 1 and packet.dst == guest:
                            errors += 1
                        if (p.type == 128 and packet.src == guest) or (p.type == 129 and packet.dst == guest):
                            echoes[p.type] += 1
            self.check(echoes[128] == 1 and echoes[129] == 1, 'guest echo pair')
            self.check(bool(syn[guest]) == (edge == 7), 'guest TCP stopped at the first port')
            self.check(bool(syn[staff]) == (edge != 7), 'staff TCP forwarded')
            self.check(bool(errors) == (edge == 7), 'ICMPv6 policy response')
        print('IPv6 ACL: echo crossed all three links, guest SYN seen on input only')

    def eigrp(self, folder):
        """Trace two flows, the stub announcement and a disappearing prefix."""
        from ipaddress import IPv4Address
        received = {8: set(), 9: set()}
        stub = set()
        goodbye = set()
        query = set()
        answers = set()
        via = set()
        for edge in (8, 9, 10, 11):
            self.where = f'eigrp-path-{edge}.pcap'
            wire = folder / 'wires' / self.where
            if not self.check(wire.is_file(), 'missing EIGRP cable'):
                continue
            with wire.open('rb') as stream:
                for stamp, raw in dpkt.pcap.Reader(stream):
                    pkt = dpkt.ethernet.Ethernet(raw).data
                    if not isinstance(pkt, dpkt.ip.IP):
                        continue
                    src = str(IPv4Address(pkt.src))
                    if edge in received and pkt.p == 1 and pkt.data.type == 8:
                        received[edge].add(src)
                    if pkt.p != 88:
                        continue
                    data = bytes(pkt.data)
                    ver, op, _, opts, seq, ack, vrid, asn = struct.unpack_from('!BBHIIIHH', data)
                    self.check(ver == 2 and vrid == 0 and asn == 120 and pkt.ttl == 2, 'classic AS 120')
                    self.check((seq == 0) == (op == 5), 'unsequenced HELLO or ACK')
                    if ack:
                        self.check(len(data) == 20 and op == 5, 'EIGRP standalone ACK')
                    off = 20
                    while off < len(data):
                        kind, size = struct.unpack_from('!HH', data, off)
                        if not self.check(4 <= size <= len(data)-off, 'EIGRP TLV size'):
                            break
                        block = data[off:off+size]
                        if kind == 1 and block[4:9] == bytes([255])*5:
                            self.check(op == 5 and size == 12, 'EIGRP goodbye K values')
                            goodbye.add(src)
                        elif kind == 6:
                            self.check(block[4:] == b'\x00\x01', 'EIGRP connected stub')
                            stub.add(src)
                        elif kind == 0x102:
                            delay, bandwidth, path = struct.unpack_from('!III', block, 8)
                            hops = path & 255
                            plen = block[24]
                            self.check(0 <= plen <= 32 and size == 25+(plen+7)//8, 'classic metric length')
                            if block[25:] == bytes([10, 43, 2]) and delay != 0xffffffff and op == 1 and edge in received:
                                # During reconvergence the other route may be re-advertised by R3.
                                # Its advertised vector already includes the local delay of 113 or 1.
                                towards_r3 = src.endswith('.2')
                                expected = (11, 1) if towards_r3 else (124 if edge == 8 else 12, 2)
                                self.check((delay, bandwidth, hops, path >> 8) == (expected[0]*256, 100*256, expected[1], 1500),
                                           'EIGRP vector per direction and ingress cost')
                                if towards_r3:
                                    via.add(edge)
                            if block[25:] == bytes([10, 43, 1]):
                                if op == 3:
                                    self.check(block[23] & 4 and delay == 0xffffffff, 'active query for missing LAN')
                                    query.add((edge, src))
                                if op == 4:
                                    answers.add((edge, src))
                        off += size
        self.check(received == {8: {'10.43.1.12', '10.43.1.13'}, 9: {'10.43.1.10'}}, 'variance forwarding')
        self.check(via == {8, 9}, 'metrics on both links')
        self.check(goodbye == stub == {'10.43.5.2', '10.43.6.2'}, 'stub and goodbye on both R6 links')
        self.check({(8, '10.43.3.1'), (9, '10.43.4.1')} <= query, 'upstream query')
        self.check(not ({(10, '10.43.5.1'), (11, '10.43.6.1')} & query), 'no query towards stub')
        self.check({(8, '10.43.3.2'), (9, '10.43.4.2')} <= answers, 'two EIGRP replies')
        print('EIGRP: feasible paths, weighted forwarding, stub, query boundary and goodbye')

    def prefix(self, folder):
        """Check IA_PD/IA_NA timing and LAN prefixes without invoking our decoder."""
        from ipaddress import IPv6Address, IPv6Network
        leases = []
        replies = {}
        sequence = []
        seen = set()

        def tlvs(raw):
            out = {}
            pos = 0
            while pos < len(raw):
                if not self.check(pos + 4 <= len(raw), 'DHCPv6 TLV header'):
                    break
                key, n = struct.unpack_from('!HH', raw, pos)
                pos += 4
                if not self.check(pos+n <= len(raw) and key not in out, 'DHCPv6 unique TLV and length'):
                    break
                out[key] = raw[pos:pos+n]
                pos += n
            return out

        for edge in (8, 6, 7, 9):
            self.where = f'pd-path-{edge}.pcap'
            wire = folder / 'wires' / self.where
            if not self.check(wire.is_file(), 'missing PD capture'):
                continue
            with wire.open('rb') as stream:
                for t, raw in dpkt.pcap.Reader(stream):
                    pkt = dpkt.ethernet.Ethernet(raw).data
                    if not isinstance(pkt, dpkt.ip6.IP6):
                        continue
                    data = bytes(pkt.data)
                    src, dst = IPv6Address(pkt.src), IPv6Address(pkt.dst)
                    if edge == 8 and pkt.nxt == 17 and pkt.data.dport in (546, 547):
                        msg = data[8:]
                        kind, xid = msg[0], msg[1:4]
                        sequence.append(kind)
                        opts = tlvs(msg[4:])
                        if not self.check(3 in opts and 25 in opts, 'one IA_NA and IA_PD'):
                            continue
                        address, pd = opts[3], opts[25]
                        self.check(pd[:12] == address[:12], 'common IAID/T1/T2 in this topology')
                        iaid, t1, t2 = struct.unpack_from('!III', pd)
                        self.check(iaid == 3, 'WAN interface identifier')
                        sub = tlvs(pd[12:])
                        if not self.check(26 in sub and len(sub[26]) == 25, 'IA Prefix wire layout'):
                            continue
                        preferred, valid, length, network = struct.unpack('!IIB16s', sub[26])
                        net = IPv6Network((network, length))
                        if kind in (1, 3, 5):
                            self.check(dst == IPv6Address('ff02::1:2') and src.is_link_local, 'PD multicast')
                            replies[xid] = (kind, opts[1])
                            self.check(t1 == t2 == preferred == valid == 0, 'client hints have no lease')
                            expected = '::/60' if kind == 1 else '2001:db8:500::/56'
                            self.check(str(net) == expected, 'hint then actual delegation')
                        elif kind in (2, 7):
                            request = replies.pop(xid, None)
                            self.check(request and request[1] == opts[1] and (request[0] == 1) == (kind == 2),
                                       'matching transaction, message and client')
                            self.check((t1, t2, preferred, valid) == (36, 57, 72, 90), 'delegation lifetimes')
                            self.check(str(net) == '2001:db8:500::/56', 'selected prefix')
                            na = tlvs(address[12:]).get(5, b'')
                            self.check(len(na) == 24 and IPv6Address(na[:16]) == IPv6Address('2001:db8:10::100'),
                                       'WAN address distinct from prefix')
                            if kind == 7:
                                leases.append((float(t), net, preferred, valid))
                    if edge in (6, 7) and pkt.nxt == 58 and data[0] == 134:
                        self.check(src.is_link_local and pkt.hlim == 255, 'RA sender and hop limit')
                        pos = 16
                        while pos < len(data):
                            typ, size = data[pos:pos+2]
                            if not self.check(size and pos+size*8 <= len(data), 'RA option size'):
                                break
                            if typ == 3:
                                pio = data[pos:pos+32]
                                net = IPv6Network((pio[16:], pio[2]))
                                self.check(str(net) == f'2001:db8:500:{edge-5}::/64' and pio[3] == 192,
                                           'on-link and autonomous LAN /64')
                                valid, pref = struct.unpack_from('!II', pio, 4)
                                eligible = [r for r in leases if r[0] <= float(t)]
                                if self.check(eligible, 'no announcement before Reply'):
                                    start, aggregate, upper, limit = eligible[-1]
                                    age = float(t) - start
                                    self.check(net.subnet_of(aggregate), 'LAN subnet within accepted block')
                                    self.check(0 < pref <= valid and pref+age <= upper+.001 and valid+age <= limit+.001,
                                               'RA cannot outlive delegation')
                                    seen.add(edge)
                            pos += size*8
                    if edge == 9 and pkt.nxt == 6 and src in IPv6Network('2001:db8:500:2::/64'):
                        seen.add(edge)
        self.check(sequence == [1, 2, 3, 7, 5, 7] and not replies, 'Solicit, Advertise, Request, Reply and prefix renewal')
        self.check(seen == {6, 7, 9} and len(leases) == 2, 'two LANs, direct HTTP and renewed lease')
        print('DHCPv6-PD: /60 hint, /56 Reply, two /64 PIOs and one shared Renew')

    def relay6(self, folder):
        """Compare bytes on both access links, the backbone and server link."""
        from ipaddress import IPv6Address
        access, middle, server = [], [], []
        for edge in (6, 7, 8, 9):
            self.where = f'relay6-renew-{edge}.pcap'
            path = folder / 'wires' / self.where
            if not self.check(path.is_file(), 'missing DHCPv6 cable'):
                continue
            with path.open('rb') as stream:
                for _, raw in dpkt.pcap.Reader(stream):
                    packet = dpkt.ethernet.Ethernet(raw).data
                    if not isinstance(packet, dpkt.ip6.IP6) or packet.nxt != 17:
                        continue
                    udp = packet.data
                    if 547 not in (udp.sport, udp.dport):
                        continue
                    data = bytes(udp.data)
                    if edge < 8:
                        self.check(546 in (udp.sport, udp.dport), 'client port')
                        access.append((edge-5, data))
                        continue
                    self.check(udp.sport == udp.dport == 547, 'relay transport')
                    level = 0
                    outer = data[0]
                    self.check(outer in (12, 13), 'DHCPv6 relay message')
                    while data and data[0] in (12, 13):
                        self.check(data[0] == outer, 'relay direction')
                        self.see('DHCPv6.' + str(outer))
                        level += 1
                        hop = data[1]
                        link, peer = IPv6Address(data[2:18]), IPv6Address(data[18:34])
                        self.check(hop in (0, 1) and not peer.is_unspecified, 'hop/peer')
                        opts = {}
                        pos = 34
                        while pos < len(data):
                            k, n = struct.unpack_from('!HH', data, pos)
                            pos += 4
                            self.check(k not in opts and pos+n <= len(data), 'relay option length')
                            opts[k] = data[pos:pos+n]
                            pos += n
                        self.check(9 in opts and len(opts.get(18,b'')) == 4, 'message and interface ID')
                        port = int.from_bytes(opts.get(18,b''), 'big')
                        data = opts.get(9,b'')
                        if hop:
                            self.check(port == 1 and not int(link) and peer == IPv6Address('2001:db8:30::1'),
                                       'first relay identified by peer')
                            self.check(data[0] == outer and 79 not in opts, 'nested message')
                        else:
                            self.check(peer.is_link_local and port in (1, 2), 'direct client')
                            self.check(link == IPv6Address(f'2001:db8:{port}0::1'), 'pool selection')
                            if outer == 12:
                                self.check(len(opts.get(79,b'')) == 8 and opts[79][:2] == bytes((0,1)),
                                           'client link layer address')
                            else:
                                self.check(79 not in opts, 'server did not copy link layer address')
                    self.check(level == (2 if edge == 9 and port == 1 else 1), 'relay depth')
                    self.check((data[0] in (2,7)) == (outer == 13), 'client/server message type')
                    (middle if edge == 8 else server).append((port, data))
        self.check(Counter(access) == Counter(middle) == Counter(server), 'relay changed a client message')
        self.check({1, 2, 3, 5, 7, 8} <= {p[0] for _, p in server}, 'incomplete lease lifecycle')
        print(f'DHCPv6: {len(server)} original messages matched on each leg, two pools and one nested relay')

    def pvst(self, folder):
        """One probe per site before the cut and one on the remaining path."""
        expected = {12: {10: 1}, 13: {10: 1}, 14: {20: 2, 10: 1}}
        for edge, counts in expected.items():
            self.where = f'pvst-restore-{edge}.pcap'
            path = folder / 'wires' / self.where
            if not self.check(path.is_file(), 'missing PVST+ trunk'):
                continue
            seen = Counter()
            with path.open('rb') as stream:
                for _, raw in dpkt.pcap.Reader(stream):
                    segment = dpkt.ethernet.Ethernet(raw).data
                    if not isinstance(segment, dpkt.ip.IP) or segment.p != 1 or segment.data.type != 8:
                        continue
                    network = segment.src[2]
                    seen[network] += 1
                    self.check(segment.dst == bytes((10,33,network,80)), 'same VLAN unicast')
                    kind = int.from_bytes(raw[12:14],'big')
                    if network == 10:
                        self.check(kind == 0x0800, 'VLAN 10 uses native trunk')
                    else:
                        self.check(kind == 0x8100 and int.from_bytes(raw[14:16],'big') & 4095 == 20,
                                   'VLAN 20 uses tagged trunk')
            self.check(seen == counts, f'PVST+ expected {counts}, saw {dict(seen)}')
        print('PVST+ probes: separate paths on 13 and 14, VLAN 10 rerouted through 14 and 12')

    def throughput(self, folder):
        """Decode complete control streams independently on the provider cable."""
        self.where = '32-speed-10.pcap'
        path = folder / 'wires' / self.where
        if not self.check(path.is_file(), 'missing external iPerf3 wire'):
            return
        north = bytes((198, 51, 100, 2))
        south = bytes((198, 51, 100, 80))
        streams, datagrams, hits = {}, [], Counter()
        with path.open('rb') as stream:
            for _, raw in dpkt.pcap.Reader(stream):
                ip = dpkt.ethernet.Ethernet(raw).data
                if not isinstance(ip, dpkt.ip.IP) or ip.p not in (6, 17):
                    continue
                seg = ip.data
                if 5201 not in (seg.sport, seg.dport):
                    continue
                down = seg.sport == 5201
                sport = seg.dport if down else seg.sport
                self.check((ip.src, ip.dst) == ((south, north) if down else (north, south)), 'PAT addresses')
                data = bytes(seg.data)
                if ip.p == 6:
                    opts = dict(x for x in dpkt.tcp.parse_opts(seg.opts) if x and x[0] > 1)
                    if seg.flags & dpkt.tcp.TH_SYN:
                        # The PC opens through PAT. The server rounds its SYN-ACK
                        # window down to whole payloads, accounting for timestamps.
                        window = (65536 // 1448) * 1448 if down else 65535
                        self.check(bool(seg.flags & dpkt.tcp.TH_ACK) == down, 'SYN direction')
                        self.check(ip.ttl == (64 if down else 127), 'iPerf3 sender TTL after PAT')
                        self.check(opts.get(2) == struct.pack('!H', 1460)
                                   and opts.get(3) == (b'\x07' if down else b'\x01')
                                   and seg.win == window and opts.get(4) == b'', 'SYN MSS, scale, raw window and SACK')
                        self.check(seg.off == 10, 'SYN TCP options length')
                    else:
                        self.check(3 not in opts and 2 not in opts and 4 not in opts, 'no SYN options after handshake')
                    if not (seg.flags & dpkt.tcp.TH_RST):
                        self.check(len(opts.get(8, b'')) == 8, 'TCP timestamp length')
                    self.check(len(data) <= 1448 and ip.len <= 1500, 'TCP timestamp fits interface MTU')
                    ledger = streams.setdefault(sport, ({}, {}))[down]
                    if data:
                        if seg.seq in ledger:
                            self.check(ledger[seg.seq] == data, 'identical TCP retransmission')
                        ledger[seg.seq] = data
                elif len(data) == 4:
                    self.check(data == (b'6789' if down else b'9876'), 'UDP handshake')
                    hits[down] += 1
                else:
                    self.check(down and len(data) == 1000 and ip.tos >> 2 == 46, 'reverse UDP / DSCP')
                    sec, us, sequence = struct.unpack_from('!III', data)
                    self.check(us < 10**6 and sequence == len(datagrams)+1, 'UDP counter and timestamp')
                    datagrams.append(sec*10**6+us)
        self.check(len(streams) == 3 and hits == {False: 1, True: 1}, 'two control sockets and one data stream')
        self.check(len(datagrams) == 125 and all(b-a == 8000 for a,b in zip(datagrams,datagrams[1:])),
                   '125 × 1000-byte datagrams at 1 Mbit/s')
        def merge(segments):
            cursor, joined = None, bytearray()
            for seq, payload in sorted(segments.items()):
                self.check(cursor is None or seq == cursor, 'TCP data sequence')
                joined.extend(payload)
                cursor = seq + len(payload)
            return bytes(joined)
        def record(data):
            size = int.from_bytes(data[:4], 'big')
            self.check(0 < size <= min(len(data)-4, 16384), 'JSON length')
            return json.loads(data[4:4+size]), data[4+size:]
        control, transfers = {}, []
        for outgoing, incoming in streams.values():
            tx, rx = merge(outgoing), merge(incoming)
            cookie, tx = tx[:37], tx[37:]
            self.check(len(cookie)==37 and cookie[-1] == 0 and cookie[:-1].isalnum(), 'iPerf3 identifier')
            if not rx:
                self.check(tx == b'n'*65536, 'TCP test data')
                transfers.append(cookie)
                continue
            try:
                opts, tx = record(tx)
                self.check(tx[:1] == b'\x04' and rx[:5] == bytes((9,10,1,2,13)), 'control states')
                local, end = record(tx[1:])
                remote, display = record(rx[5:])
                self.check(end == b'\x10' and display == b'\x0e', 'test completion')
                self.check(opts['parallel'] == 1, 'single stream')
                udp = opts.get('udp', False)
                count = 125000 if udp else 65536
                if udp:
                    self.check('congestion' not in opts, 'UDP has no TCP congestion control setting')
                    self.check(opts['reverse'] and opts['bandwidth']==1000000 and opts['time']==1 and
                               opts['len']==1000 and opts['tos']==184, 'UDP settings')
                else:
                    self.check(opts['tcp'] and opts['num']==65536 and opts['congestion']=='cubic', 'TCP settings')
                    sender = local['streams'][0]
                    self.check(sender['nr_peak_cwnd_bytes'] >= sender['nr_cwnd_bytes'] >= 1448 and
                               sender['nr_peak_cwnd_bytes'] >= 14480 and sender['nr_rtt_ms'] > 0,
                               'sender measurement of TCP window and RTT')
                for result in (local, remote):
                    rs = result['streams'][0]
                    self.check(rs['bytes']==count and rs['end_time']>rs['start_time'], 'iPerf3 report totals')
                    if udp:
                        self.check(rs['packets']==125 and rs['errors']==0, 'UDP report totals')
                control[udp]=cookie
            except (TypeError, KeyError, ValueError, IndexError) as err:
                self.check(False, 'iPerf3 JSON '+str(err)[:80])
        self.check(len(control)==2 and transfers==[control.get(False)], 'stream belongs to the TCP control socket')
        self.see('iPerf3')
        print('iPerf3: two control sessions, TCP 65536 bytes, reverse UDP 125 × 1000 bytes behind PAT')

    def failover(self, folder, fast=False):
        # The direct cable has a real gap while the HTTP connection takes
        # the alternate path. Validate every TCP byte at both edges and at
        # the two mutually exclusive exits, in transmission order.
        label = 'hsrp-fast' if fast else 'ospf6-restore'
        def packets(index):
            path = folder / 'wires' / f'{label}-{index}.pcap'
            result = []
            with path.open('rb') as stream:
                for t, raw in dpkt.pcap.Reader(stream):
                    pkt = dpkt.ethernet.Ethernet(raw).data
                    if fast and isinstance(pkt, dpkt.ip.IP) and pkt.p == 6:
                        result.append((t, (pkt.src, pkt.dst, raw[14+pkt.hl*4:14+pkt.len])))
                    elif not fast and isinstance(pkt, dpkt.ip6.IP6) and pkt.nxt == 6:
                        result.append((t, (pkt.src, pkt.dst, raw[54:54 + pkt.plen])))
            return result
        ids = [7,9,8,10,12] if fast else [8,10,12,13,14]
        client, direct, server, backup, second = [packets(i) for i in ids]
        self.where = label
        self.check(direct and backup and direct[0][0] < backup[0][0] < direct[-1][0], 'alternate path exercised')
        def count(rows):
            return Counter(payload for _, payload in rows)
        self.check(count(client) == count(server), 'end to end TCP bytes')
        self.check(count(client) == count(direct + backup), 'combined TCP path bytes')
        self.check(count(backup) == count(second), 'two backup legs')
        if fast:
            self.check(count(direct) == count(packets(11)), 'two primary legs')
        for side in {payload[0] for _, payload in client}:
            def direction(rows):
                return [p for _, p in sorted(rows) if p[0] == side]
            self.check(direction(client) == direction(direct + backup) == direction(server), 'TCP path order')
        main, spare = ('R3','R4') if fast else ('R4-R5','R7')
        print(f'{label}: {len(client)} TCP segments at each end, {len(direct)} via {main}, {len(backup)} via {spare}')

    def compare_layers(self, path, lines, selector):
        """Compare visible (outer) headers, independently of service names."""
        with path.open('rb') as stream:
            frames = ''.join(raw.hex() + '\n' for _, raw in dpkt.pcap.Reader(stream))
        probe = subprocess.run([str(selector), '--layers'], input=frames, capture_output=True,
                               check=True, timeout=60, encoding='ascii').stdout.splitlines()
        self.check(len(lines) == len(probe), 'number of filter results')
        names = ('ip', 'ipv6', 'tcp', 'udp', 'icmp', 'icmpv6', 'vlan', 'mpls')
        for index, (text, flags) in enumerate(zip(lines, probe), start=1):
            # The first listed network header is on the wire. An IP packet
            # nested inside GRE or quoted by ICMP has a different scope.
            stack, ipv4, ipv6, vlan, labels, *_ = text.split('\t', 5)
            parts = stack.split(':')
            layer = next((name for name in parts if name in ('ip', 'ipv6')), None)
            # Some TShark versions omit IP in the protocol column after
            # MPLS, even though the decoded IP version field is present.
            if not layer and labels:
                layer = 'ip' if ipv4 else 'ipv6' if ipv6 else None
            outer = next((name for name in parts if name in
                          ('tcp', 'udp', 'icmp', 'icmpv6', 'gre', 'esp', 'ah')), None)
            wanted = (layer == 'ip', layer == 'ipv6', outer == 'tcp', outer == 'udp',
                      outer == 'icmp', outer == 'icmpv6', bool(vlan), bool(labels))
            self.where = f'{path.name} #{index}'
            if not self.check(len(flags) == len(names), 'header decisions'):
                continue
            for name, actual, expected in zip(names, flags, wanted):
                self.check(actual == ('1' if expected else '0'),
                           f'{name} filter, wanted {int(expected)} got {actual}: {stack[:120]}')
            self.layer_frames += 1

    def backup_context(self, path):
        """Recover the iPerf3 control handshake for a capture that starts at TEST_END.

        The primary route carried the start of this TCP session, so the first
        payload on the spare is one byte, not the 37-byte cookie TShark expects.
        Use only real earlier frames observed at the server. Keep every byte of
        the spare capture, including any malformed frames, in the dissection.
        """
        if path.name not in {f'campus-{profile}-backup.pcap'
                             for profile in ('fifo', 'qos', 'starved', 'protected')}:
            return None, set()

        def trace(file):
            with file.open('rb') as stream:
                return list(dpkt.pcap.Reader(stream))

        def control(frames):
            for stamp, raw in frames:
                ip = dpkt.ethernet.Ethernet(raw).data
                if isinstance(ip, dpkt.ip.IP) and isinstance(ip.data, dpkt.tcp.TCP):
                    tcp = ip.data
                    if 5201 in (tcp.dport, tcp.sport):
                        yield (ip.src, ip.dst, bytes(tcp)), stamp, raw

        original = trace(path)
        partial = list(control(original))
        if not partial:
            return None, set()
        server = path.with_name(path.name.removesuffix('-backup.pcap') + '.pcap')
        whole = list(control(trace(server)))
        observed = [r[0] for r in partial]
        expected = [r[0] for r in whole]
        starts = [i for i in range(len(whole)) if expected[i:i+len(observed)] == observed]
        if not self.check(len(starts) == 1, 'standby control segments differ from the server capture'):
            return None, set()
        start = starts[0]
        if not start:
            return None, set()
        first = dpkt.tcp.TCP(observed[0][2])
        initial = dpkt.tcp.TCP(expected[0][2])
        prefix = [(stamp, raw) for _, stamp, raw in whole[:start]]
        if not self.check(first.dport == 5201 and first.data == b'\x04' and initial.flags & dpkt.tcp.TH_SYN
                          and prefix[-1][0] < partial[0][1], 'unexpected iPerf3 connection boundary'):
            return None, set()

        # Interleave the earlier packets by time without changing the order of
        # the original frames. Only the added context is removed for counting.
        import io
        import heapq
        out = io.BytesIO()
        writer = dpkt.pcap.Writer(out, nano=True)
        added = set()
        source = ((t, False, raw) for t, raw in original)
        context = ((t, True, raw) for t, raw in prefix)
        for n, (stamp, extra, raw) in enumerate(heapq.merge(source, context, key=lambda x:x[0])):
            writer.writepkt(raw, stamp)
            if extra:
                added.add(n)
        print(f'{path.name}: {len(partial)} TCP segments match the server, {len(prefix)} earlier frames for iPerf3')
        return out.getvalue(), added

    def dissect(self, folder, executable, layers=None):
        self.layer_frames = 0
        # Deliberately pass -r (never -i) and suppress host name resolution.
        # Repeated packets and reused addresses are expected across links.
        files = sorted(folder.rglob('*.pcap'))
        frames = warnings = 0
        for path in files:
            self.where = str(path.relative_to(folder))
            capture, added = self.backup_context(path)
            args = [str(executable), '-n', '-r', '-' if capture else str(path), '-T', 'fields',
                    '-o', 'ip.check_checksum:TRUE', '-o', 'tcp.check_checksum:TRUE',
                    '-o', 'udp.check_checksum:TRUE', '-e', 'frame.number', '-e', '_ws.malformed',
                    '-e', '_ws.expert.severity', '-e', '_ws.expert.message']
            compare = layers and path.parent == folder
            if compare:
                before = args.index('-e')
                args[before:before] = ['-e', 'frame.protocols', '-e', 'ip.version', '-e', 'ipv6.version',
                                       '-e', 'vlan.id', '-e', 'mpls.label']
            result = subprocess.run(args, input=capture, check=True, capture_output=True, timeout=60)
            lines = result.stdout.decode('utf8', errors='replace').splitlines()
            if added:
                lines = [text for index, text in enumerate(lines) if index not in added]
            if compare:
                self.compare_layers(path, lines, layers)
                lines = [text.split('\t', 5)[-1] for text in lines]
                self.where = str(path.relative_to(folder))
            with path.open('rb') as stream:
                self.check(len(lines) == sum(1 for _ in dpkt.pcap.Reader(stream)), 'TShark frame count')
            for original, line in enumerate(lines, start=1):
                number, malformed, severity, msg = line.split('\t', 3)
                if added:
                    number = str(original)
                # PI_ERROR and PI_WARN values from Wireshark's expert_info.
                levels = [int(n) for n in severity.split(',') if n]
                self.check(not malformed and not any(level >= 0x800000 for level in levels),
                           'TShark #' + number + ' ' + msg[:130])
                if path.parent.name == 'wires' and 0x600000 in levels:
                    warnings += 1
                    if warnings <= 10:
                        print('TShark warning', path.name, number, msg[:120])
                frames += 1
        print(f'TShark: {len(files)} captures, {frames} frames including cable copies, {warnings} cable warnings')

        if layers:
            print(f'TShark vs. display filters: {self.layer_frames} frames, {8*self.layer_frames} decisions')
            self.check(self.layer_frames == self.frames, 'coverage of header filters')

    def run(self, folder, tshark=None, campus=False, layers=None):
        files = sorted(folder.glob('*.pcap'))
        for source in files:
            self.tftp = None
            with source.open('rb') as stream:
                previous = -1
                reader = dpkt.pcap.Reader(stream)
                self.check(reader.datalink() == dpkt.pcap.DLT_EN10MB, 'Ethernet link type')
                for i, (stamp, raw) in enumerate(reader):
                    self.frames += 1
                    self.where = f'{source.name} #{i+1}'
                    self.check(stamp >= previous, 'packet order')
                    previous = stamp
                    if source.stem in ('01-campus', '04-lacp', '23-reflector', '24-areas'):
                        self.check(len(raw) >= 60, 'short wired Ethernet frame')
                    try:
                        self.packet(raw)
                    except (dpkt.UnpackError, IndexError, KeyError, ValueError, struct.error) as error:
                        self.check(False, f'decode failed ({type(error).__name__})')
        if not campus:
            self.wires(folder, files)
            self.throughput(folder)
            self.pvst(folder)
            self.relay6(folder)
            self.prefix(folder)
            self.eigrp(folder)
            self.filter6(folder)
            self.nssa(folder)
            self.multiprotocol(folder)
            self.delegation(folder)
            self.elections(folder)
            self.circuit(folder)
            self.provider(folder)
            self.native_bgp(folder)
            self.cold_route(folder)
            self.pat_tftp(folder)
            self.voice(folder)
            self.gre(folder)
            self.intercity(folder)
            self.dual_rtt(folder)
            self.failover(folder, fast=True)
        if tshark:
            self.dissect(folder, tshark, layers)
        self.where = 'fixtures'
        required = ('ARP.1 ARP.2 IPv4 IPv6 ICMP.0 ICMP.8 ICMPv6.128 ICMPv6.129 ICMPv6.135 ICMPv6.136 '
                    'TCP UDP OSPF.1 OSPF.2 OSPF.3 OSPF.4 OSPF.5 LSA.1 LSA.3 LSA.5 LSA.7 EIGRP.1 EIGRP.3 EIGRP.4 EIGRP.5 BGP.1 BGP.2 BGP.4 BGP.MP_REACH6 BGP.MP_UNREACH6 BGP6.OPEN BGP6.UPDATE BGP6.asymmetric '
                    'OSPFv3.1 OSPFv3.2 OSPFv3.3 OSPFv3.4 OSPFv3.5 LSAv3.0008 LSAv3.2001 LSAv3.2002 LSAv3.2003 LSAv3.2009 '
                    'STP RSTP LACP 802.1Q DHCP.1 DHCP.2 DHCP.3 DHCP.5 DHCP.82 DHCP.121 DHCP.renew DHCPv6.1 DHCPv6.7 DHCPv6.12 DHCPv6.13 DNS.0 DNS.1 HTTP RIP HSRP HSRPv1 HSRPv2 HSRPv2.0 HSRPv2.1 HSRPv2.2 '
                    'MPLS LDP GRE TFTP TFTP.DATA TFTP.ACK TFTP.related NTP Syslog SNMP CoAP RTP RTCP.XR RTSP DTP PAgP VTP.1 VTP.2 IPP SIP FTP EPSV Telnet '
                    'SSH TLS EAPOL IKEv2 ESP ESP-in-UDP WireGuard.1 WireGuard.2 WireGuard.4')
        if not campus and (folder / 'ospf6-restore.pcap').exists():
            self.failover(folder)
        if campus:
            self.outside(folder)
            self.voice_on_backup(folder)
            required = 'IPv4 IPv6 UDPv6 TCPv6 TLS DNS.0 DNS.1 TCP UDP 802.1Q RTP OSPFv3.4 LSAv3.2004 LSAv3.4005'
        for label in required.split():
            self.check(self.features[label], 'missing ' + label)
        print(f'{len(files)} captures, {self.frames} frames, {self.checks} checks, {self.errors} errors')
        print(' '.join(sorted(self.features)))
        return 1 if self.errors else 0


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--tshark', type=Path, help='Also dissect each capture with a local TShark binary')
    parser.add_argument('--campus', action='store_true', help='Verify cable traces of the independent mixed campus')
    parser.add_argument('--layers', type=Path, help='Also compare header filters using the test_qos executable')
    args = parser.parse_args()
    if args.layers and not args.tshark:
        parser.error('--layers requires --tshark')
    raise SystemExit(Audit().run(args.folder, args.tshark, args.campus, args.layers))
