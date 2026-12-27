"""Independent, offline packet checks for test_gallery --pcaps output.

Install dpkt==1.9.8 in a test environment. These checks read synthetic PCAP
files only. They neither capture nor transmit any traffic on the host.
"""
import argparse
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
                if pid == 0x104:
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
                    self.check(len(message) >= 40 and message[0] == 2 and 0 < message[3] <= 32, 'VTP v2 header')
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
            elif ip.nxt == 17:
                self.datagram(body, pseudo)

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
            self.check(flags in (0, 0x2000) and protocol == 0x0800, 'GRE IPv4 profile')
            keyed = flags & 0x2000
            if keyed:
                self.see('GRE.key')
            if depth == 0:
                self.ipv4(body[8 if keyed else 4:], depth+1)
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
            self.check(d.magic == 0x63825363 and d.hln == 6 and d.op == (1 if typ in (1, 3) else 2), 'BOOTP fields')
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
            self.check(data[1] == 2 and (len(data)-4) % 20 == 0, 'RIPv2 header')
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
            self.check(len(data) == 20 and data[0] == 0, 'HSRPv1 length/version')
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

    def dissect(self, folder, executable):
        # Deliberately pass -r (never -i) and suppress host name resolution.
        # Repeated packets and reused addresses are expected across links.
        files = sorted(folder.rglob('*.pcap'))
        frames = warnings = 0
        for path in files:
            self.where = str(path.relative_to(folder))
            args = [str(executable), '-n', '-r', str(path), '-T', 'fields',
                    '-o', 'ip.check_checksum:TRUE', '-o', 'tcp.check_checksum:TRUE',
                    '-o', 'udp.check_checksum:TRUE', '-e', 'frame.number', '-e', '_ws.malformed',
                    '-e', '_ws.expert.severity', '-e', '_ws.expert.message']
            result = subprocess.run(args, check=True, capture_output=True, timeout=60, encoding='utf8', errors='replace')
            lines = result.stdout.splitlines()
            with path.open('rb') as stream:
                self.check(len(lines) == sum(1 for _ in dpkt.pcap.Reader(stream)), 'TShark frame count')
            for line in lines:
                number, malformed, severity, msg = line.split('\t', 3)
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

    def run(self, folder, tshark=None):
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
        self.wires(folder, files)
        if tshark:
            self.dissect(folder, tshark)
        self.where = 'fixtures'
        required = ('ARP.1 ARP.2 IPv4 IPv6 ICMP.0 ICMP.8 ICMPv6.128 ICMPv6.129 ICMPv6.135 ICMPv6.136 '
                    'TCP UDP OSPF.1 OSPF.2 OSPF.3 OSPF.4 OSPF.5 LSA.1 LSA.3 EIGRP.1 EIGRP.5 BGP.1 BGP.2 BGP.4 '
                    'STP RSTP LACP 802.1Q DHCP.1 DHCP.2 DHCP.3 DHCP.5 DHCPv6.1 DHCPv6.7 DNS.0 DNS.1 HTTP RIP HSRP '
                    'MPLS LDP GRE TFTP TFTP.DATA TFTP.ACK NTP Syslog SNMP CoAP RTP RTSP DTP PAgP VTP.1 VTP.2 IPP SIP FTP EPSV Telnet '
                    'SSH TLS EAPOL IKEv2 ESP ESP-in-UDP WireGuard.1 WireGuard.2 WireGuard.4')
        for label in required.split():
            self.check(self.features[label], 'missing ' + label)
        print(f'{len(files)} captures, {self.frames} frames, {self.checks} checks, {self.errors} errors')
        print(' '.join(sorted(self.features)))
        return 1 if self.errors else 0


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--tshark', type=Path, help='Also dissect each capture with a local TShark binary')
    args = parser.parse_args()
    raise SystemExit(Audit().run(args.folder, args.tshark))
