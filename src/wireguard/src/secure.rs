//! TLS 1.3 and SSH-2 for the isolated virtual network. jflib-netpkt owns the
//! protocol state. Each endpoint only reads the bytes delivered by its TCP peer.
use jfcrypto::ed25519::Keypair;
use netpkt::{
    ssh, tls,
    x509::{Cert, CertSpec, IpAddr},
};
use rand_core::{OsRng, RngCore};
use std::{
    panic::{catch_unwind, AssertUnwindSafe},
    ptr, slice,
    sync::OnceLock,
};
use subtle::ConstantTimeEq;
use zeroize::Zeroizing;

const EPOCH: i64 = 1_767_225_600; // 2026-01-01 UTC in the simulator
const DAY: i64 = 86400;
const MAX: usize = 512 * 1024;
fn seed() -> Zeroizing<[u8; 32]> {
    let mut value = Zeroizing::new([0u8; 32]);
    OsRng.fill_bytes(&mut *value);
    value
}
fn serial() -> [u8; 16] {
    let mut id = [0; 16];
    OsRng.fill_bytes(&mut id);
    id[0] = (id[0] & 0x3f) | 1;
    id
}
fn clock(s: u64) -> i64 {
    EPOCH + (s.min(50 * 365 * DAY as u64) as i64)
}
fn lab() -> &'static (Cert, Keypair) {
    static CA: OnceLock<(Cert, Keypair)> = OnceLock::new();
    CA.get_or_init(|| {
        let key = Keypair::from_seed(&seed());
        let root = CertSpec {
            serial: serial(),
            cn: "NetRunner Lab CA".to_string(),
            org: "NetRunner".to_string(),
            not_before: EPOCH - 10 * 365 * DAY,
            not_after: EPOCH + 60 * 365 * DAY,
            is_ca: true,
            public_key: key.public,
            ..Default::default()
        }
        .sign(None, &key);
        (Cert::parse(&root).expect("internal laboratory CA"), key)
    })
}
pub struct Keys {
    tls: Option<tls::Identity>,
    ssh: Zeroizing<[u8; 32]>,
}
impl Keys {
    fn issue(names: &str, mode: u32, at: u64, days: u32) -> Option<Self> {
        if names.is_empty() {
            return Some(Self {
                tls: None,
                ssh: seed(),
            });
        }
        if !(1..=3650).contains(&days) || mode > 3 {
            return None;
        }
        let mut dns = Vec::new();
        let mut ips = Vec::new();
        let names = names.split(',').map(str::trim).collect::<Vec<_>>();
        if names.is_empty() || names.len() > 16 {
            return None;
        }
        for name in &names {
            if name.is_empty() || name.len() > 253 || !name.is_ascii() {
                return None;
            }
            if let Some(ip) = IpAddr::parse(name) {
                ips.push(ip);
            } else {
                dns.push(name.to_ascii_lowercase());
            }
        }
        let ca = lab();
        let key = Keypair::from_seed(&seed());
        let now = clock(at);
        let valid = i64::from(days) * DAY;
        let start = match mode {
            2 => now - valid - DAY,
            3 => now + DAY,
            _ => now - 1,
        };
        let spec = CertSpec {
            serial: serial(),
            cn: names[0].to_string(),
            org: "NetRunner".to_string(),
            dns,
            ips,
            not_before: start,
            not_after: start + valid,
            public_key: key.public,
            server_auth: true,
            ..Default::default()
        };
        let der = if mode == 1 {
            spec.sign(None, &key)
        } else {
            spec.sign(Some(&ca.0), &ca.1)
        };
        Some(Self {
            tls: Some(tls::Identity {
                chain: vec![der],
                key,
            }),
            ssh: seed(),
        })
    }
    fn fingerprint(&self) -> String {
        ssh::fingerprint(&ssh::KeyPair::ed25519(&self.ssh).blob())
    }
}
enum Session {
    Web(Box<tls::Core>),
    Console(Box<ssh::Core>),
}
pub struct Pipe {
    session: Session,
    user: String,
    pass: Zeroizing<String>,
    server: bool,
    channel: Option<u32>,
    ready: bool,
    closed: bool,
    question: bool,
    proof: String,
    info: String,
    code: i32,
    data: Vec<u8>,
    wire: Vec<u8>,
}
impl Pipe {
    fn new(keys: Option<&Keys>, proto: u32, name: &str, password: &str, at: u64) -> Option<Self> {
        let session = match proto {
            443 => Session::Web(Box::new(if let Some(k) = keys {
                tls::Core::server(k.tls.clone()?, &seed())
            } else {
                tls::Core::client(
                    tls::ClientCfg {
                        name: name.to_string(),
                        anchors: vec![lab().0.clone()],
                        now: clock(at),
                        ..Default::default()
                    },
                    &seed(),
                )
            })),
            22 => {
                let cfg = ssh::Config {
                    ident: "SSH-2.0-NetRunner".to_string(),
                    methods: "password".to_string(),
                    ..Default::default()
                };
                Session::Console(Box::new(if let Some(k) = keys {
                    ssh::Core::server(cfg, vec![ssh::KeyPair::ed25519(&k.ssh)], &seed())
                } else {
                    ssh::Core::client(cfg, &seed())
                }))
            }
            _ => return None,
        };
        let mut result = Self {
            session,
            user: name.to_string(),
            pass: Zeroizing::new(password.to_string()),
            server: keys.is_some(),
            channel: None,
            ready: false,
            closed: false,
            question: false,
            proof: String::new(),
            info: String::new(),
            code: 0,
            data: Vec::new(),
            wire: Vec::new(),
        };
        result.step(0, &[]);
        Some(result)
    }
    // op: 0 poll, 1 bytes from TCP, 2 application data, 3 confirm SSH key,
    //     4 reject key, 5 graceful shutdown.
    fn step(&mut self, op: u32, bytes: &[u8]) -> i32 {
        if self.code < 0 {
            return self.code;
        }
        if self.closed {
            return 2;
        }
        if bytes.len() > MAX || self.data.len() > MAX || self.wire.len() > MAX {
            self.code = -1;
            return -1;
        }
        match &mut self.session {
            Session::Web(c) => {
                match op {
                    0 => {}
                    1 => c.push(bytes),
                    2 => {
                        if !c.send(bytes) {
                            return -2;
                        }
                    }
                    5 => {
                        c.close();
                        self.closed = true
                    }
                    _ => return -3,
                }
                for event in c.take_events() {
                    match event {
                        tls::Event::Certificate { faults } => {
                            if let Some(cert) = c.peer_certs().first() {
                                self.info = format!(
                                    "{}\n{}\n{}\n{}\n{}\n{}",
                                    cert.subject_cn,
                                    cert.issuer_cn,
                                    cert.not_before,
                                    cert.not_after,
                                    cert.fingerprint(),
                                    faults
                                );
                            }
                        }
                        tls::Event::Established => self.ready = true,
                        tls::Event::Failed(_) => {
                            self.code = if c.faults() != 0 {
                                -100 - (c.faults() as i32)
                            } else {
                                -4
                            }
                        }
                        tls::Event::PeerClosed => self.closed = true,
                        _ => {}
                    }
                }
                self.data.extend(c.read());
                self.wire.extend(c.take_out());
            }
            Session::Console(c) => {
                match op {
                    0 => {}
                    1 => c.push(bytes),
                    2 => {
                        if !self.ready {
                            return -2;
                        }
                        if let Some(channel) = self.channel {
                            c.send(channel, bytes)
                        } else {
                            return -2;
                        }
                    }
                    3 | 4 if self.question => {
                        self.question = false;
                        c.host_key_verdict(op == 3);
                        if op == 4 {
                            self.code = -7
                        }
                    }
                    5 => {
                        if let Some(channel) = self.channel {
                            c.eof(channel);
                            c.close(channel)
                        } else {
                            c.disconnect(11, "Session ended");
                        }
                        self.closed = true;
                    }
                    _ => return -3,
                }
                for _ in 0..32 {
                    let events = c.take_events();
                    if events.is_empty() {
                        break;
                    }
                    for event in events {
                        use ssh::Event::*;
                        match event {
                            Algos(algs) => {
                                self.info =
                                    format!("{}\n{}\n{}", algs.kex, algs.host_key, algs.enc_cs)
                            }
                            HostKey { blob, .. } => {
                                let proof = ssh::fingerprint(&blob);
                                if self.proof.is_empty() {
                                    self.proof = proof;
                                    self.question = true;
                                } else {
                                    c.host_key_verdict(proof == self.proof);
                                }
                            }
                            AuthReady => c.auth_password(&self.user, &self.pass),
                            AuthRequest { user, method } => {
                                let valid = match method {
                                    ssh::AuthMethod::Password(password) => {
                                        let p = Zeroizing::new(password);
                                        user == self.user
                                            && !p.is_empty()
                                            && bool::from(p.as_bytes().ct_eq(self.pass.as_bytes()))
                                    }
                                    _ => false,
                                };
                                if valid {
                                    c.auth_accept()
                                } else {
                                    c.auth_reject()
                                }
                            }
                            AuthSuccess if !self.server => {
                                self.channel = Some(c.open_session());
                            }
                            AuthFailure { .. } => {
                                self.code = -5;
                                c.disconnect(11, "Login failed");
                            }
                            ChannelOpen { channel, kind } if self.server => {
                                if kind == "session" && c.authenticated() && self.channel.is_none()
                                {
                                    self.channel = Some(channel);
                                    c.accept_channel(channel)
                                } else {
                                    c.refuse_channel(channel, 1, "Only one shell");
                                }
                            }
                            ChannelOpened { channel }
                                if !self.server && self.channel == Some(channel) =>
                            {
                                c.request(channel, &ssh::Request::Shell, true);
                            }
                            ChannelRequest {
                                channel,
                                request,
                                want_reply,
                            } if self.server => {
                                let ok = c.authenticated()
                                    && self.channel == Some(channel)
                                    && matches!(request, ssh::Request::Shell);
                                if want_reply {
                                    c.reply(channel, ok)
                                }
                                if ok {
                                    self.ready = true
                                }
                            }
                            ChannelReply { channel, ok } if self.channel == Some(channel) => {
                                if ok {
                                    self.ready = true
                                } else {
                                    self.code = -6
                                }
                            }
                            Data { channel, data, .. }
                                if self.ready && self.channel == Some(channel) =>
                            {
                                self.data.extend(data)
                            }
                            Eof { channel } => {
                                c.close(channel);
                                self.closed = true;
                            }
                            Closed { .. } | Disconnected { .. } => self.closed = true,
                            ChannelRefused { .. } | Failed { .. } => {
                                if self.code == 0 {
                                    self.code = -6
                                }
                            }
                            _ => {}
                        }
                    }
                }
                self.wire.extend(c.take_out());
            }
        }
        if self.code < 0 {
            self.code
        } else if self.closed {
            2
        } else if self.question {
            3
        } else if self.ready {
            1
        } else {
            0
        }
    }
}

// The C++ owner keeps blobs alive for a call only. Input lengths are explicit,
// outputs are copied to caller-provided storage. No borrowed Rust data escapes.
unsafe fn input<'a>(p: *const u8, n: usize) -> Option<&'a [u8]> {
    if n == 0 {
        Some(&[])
    } else if p.is_null() || n > MAX {
        None
    } else {
        Some(slice::from_raw_parts(p, n))
    }
}
unsafe fn text<'a>(p: *const u8, n: usize) -> Option<&'a str> {
    std::str::from_utf8(input(p, n)?).ok()
}
unsafe fn copy(out: *mut u8, n: usize, data: &[u8]) -> usize {
    if n >= data.len() && !out.is_null() && !data.is_empty() {
        ptr::copy_nonoverlapping(data.as_ptr(), out, data.len());
    }
    data.len()
}
/// # Safety
/// Names points to a readable UTF-8 byte buffer of the supplied length.
#[no_mangle]
pub unsafe extern "C" fn ntapp_identity(
    names: *const u8,
    n: usize,
    mode: u32,
    at: u64,
    days: u32,
) -> *mut Keys {
    catch_unwind(|| {
        let keys = Keys::issue(text(names, n)?, mode, at, days)?;
        Some(Box::into_raw(Box::new(keys)))
    })
    .ok()
    .flatten()
    .unwrap_or(ptr::null_mut())
}
/// # Safety
/// A live key handle and writable output buffer of size n.
#[no_mangle]
pub unsafe extern "C" fn ntapp_fingerprint(keys: *const Keys, out: *mut u8, n: usize) -> usize {
    catch_unwind(|| {
        keys.as_ref()
            .map_or(0, |k| copy(out, n, k.fingerprint().as_bytes()))
    })
    .unwrap_or(0)
}
/// # Safety
/// Takes ownership of a key handle, once.
#[no_mangle]
pub unsafe extern "C" fn ntapp_forget(keys: *mut Keys) {
    if !keys.is_null() {
        drop(Box::from_raw(keys))
    }
}
/// # Safety
/// Keys is null (client) or a live identity. Strings must be readable for their lengths.
#[no_mangle]
pub unsafe extern "C" fn ntapp_start(
    keys: *const Keys,
    proto: u32,
    name: *const u8,
    n: usize,
    pass: *const u8,
    m: usize,
    at: u64,
) -> *mut Pipe {
    catch_unwind(|| {
        if n > 1024 || m > 1024 {
            return None;
        }
        let endpoint = Pipe::new(keys.as_ref(), proto, text(name, n)?, text(pass, m)?, at)?;
        Some(Box::into_raw(Box::new(endpoint)))
    })
    .ok()
    .flatten()
    .unwrap_or(ptr::null_mut())
}
/// # Safety
/// Takes ownership of a live pipe, once.
#[no_mangle]
pub unsafe extern "C" fn ntapp_free(p: *mut Pipe) {
    if !p.is_null() {
        drop(Box::from_raw(p))
    }
}
/// # Safety
/// p must be exclusively owned and data must be readable for n bytes.
#[no_mangle]
pub unsafe extern "C" fn ntapp_step(p: *mut Pipe, op: u32, data: *const u8, n: usize) -> i32 {
    let Some(s) = p.as_mut() else { return -1 };
    let Some(bytes) = input(data, n) else {
        return -1;
    };
    catch_unwind(AssertUnwindSafe(|| s.step(op, bytes))).unwrap_or_else(|_| {
        s.code = -1;
        -1
    })
}
/// # Safety
/// A live pipe and an exclusive output buffer, or null to measure first.
#[no_mangle]
pub unsafe extern "C" fn ntapp_take(p: *mut Pipe, which: u32, out: *mut u8, n: usize) -> usize {
    let Some(s) = p.as_mut() else { return 0 };
    match which {
        0 | 1 => {
            let src = if which == 0 { &mut s.wire } else { &mut s.data };
            let len = copy(out, n, src);
            if !out.is_null() && n >= len {
                src.clear()
            }
            len
        }
        2 => copy(out, n, s.info.as_bytes()),
        3 => copy(out, n, s.proof.as_bytes()),
        _ => 0,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn pump(a: &mut Pipe, b: &mut Pipe, trust: bool) -> Vec<u8> {
        let mut transcript = Vec::new();
        for _ in 0..100 {
            if a.wire.is_empty() && b.wire.is_empty() {
                break;
            }
            for data in std::mem::take(&mut a.wire).chunks(29) {
                transcript.extend_from_slice(data);
                b.step(1, data);
            }
            for data in std::mem::take(&mut b.wire).chunks(37) {
                transcript.extend_from_slice(data);
                if a.step(1, data) == 3 {
                    a.step(if trust { 3 } else { 4 }, &[]);
                }
            }
        }
        transcript
    }
    #[test]
    fn tls_session() {
        for hostname in ["site.test", "192.0.2.1"] {
            let keys = Keys::issue("site.test,192.0.2.1", 0, 0, 180).unwrap();
            let mut a = Pipe::new(None, 443, hostname, "", 1).unwrap();
            let mut b = Pipe::new(Some(&keys), 443, "", "", 1).unwrap();
            pump(&mut a, &mut b, true);
            assert!(a.ready && b.ready, "{:?} {:?} {}", a.code, b.code, a.info);
            assert!(a.info.contains("NetRunner Lab CA"));
            let body = b"GET /private-page HTTP/1.1\r\nHost: site.test\r\n\r\n";
            assert_eq!(a.step(2, body), 1);
            let wire = pump(&mut a, &mut b, true);
            assert!(!wire.windows(body.len()).any(|x| x == body));
            assert_eq!(b.data, body);
            b.step(2, b"HTTP/1.1 200 OK\r\n\r\nlocal page");
            b.step(5, &[]);
            pump(&mut a, &mut b, true);
            assert_eq!(a.data, b"HTTP/1.1 200 OK\r\n\r\nlocal page");
            assert!(a.closed);
        }
    }
    #[test]
    fn certificate_errors() {
        for (server, name, issue, time, fault) in [
            ("site.test", "other.test", 0, 1, 4),
            ("site.test", "site.test", 1, 1, 8),
            ("site.test", "site.test", 2, 3, 1),
            ("site.test", "site.test", 3, 1, 2),
            ("site.test", "site.test", 0, 90000, 1),
        ] {
            let keys = Keys::issue(server, issue, 0, 1).unwrap();
            let mut a = Pipe::new(None, 443, name, "", time).unwrap();
            let mut b = Pipe::new(Some(&keys), 443, "", "", time).unwrap();
            pump(&mut a, &mut b, true);
            assert!(
                !a.ready && !b.ready && a.code < -100,
                "{} {}",
                a.info,
                a.code
            );
            assert_ne!((-100 - a.code) & fault, 0);
        }
    }
    #[test]
    fn ssh_session() {
        let keys = Keys::issue("", 0, 0, 1).unwrap();
        for (ok, trust) in [(true, true), (false, true), (true, false)] {
            let mut a = Pipe::new(
                None,
                22,
                "student",
                if ok { "fictional-token" } else { "invalid" },
                0,
            )
            .unwrap();
            let mut b = Pipe::new(Some(&keys), 22, "student", "fictional-token", 0).unwrap();
            let wire = pump(&mut a, &mut b, trust);
            assert_eq!(a.proof, keys.fingerprint());
            assert!(!wire
                .windows(b"fictional-token".len())
                .any(|x| x == b"fictional-token"));
            if !trust {
                assert!(!a.ready && !b.ready && a.code < 0);
                continue;
            }
            if !ok {
                assert_eq!(a.code, -5);
                assert!(!b.ready);
                continue;
            }
            assert!(a.ready && b.ready, "{} {} {}", a.code, b.code, a.info);
            let text = "show ipv6 route\r\n".as_bytes();
            assert_eq!(a.step(2, text), 1);
            let wire = pump(&mut a, &mut b, true);
            assert!(!wire.windows(text.len()).any(|x| x == text));
            assert_eq!(b.data, text);
            let answer = "Принято\r\n".as_bytes();
            b.step(2, answer);
            pump(&mut a, &mut b, true);
            assert_eq!(a.data, answer);
            a.step(5, &[]);
            pump(&mut a, &mut b, true);
            assert!(b.closed);
        }
    }
}
