//! IKEv2 and ESP tunnel mode between two virtual routers.
//! One fixed set of transforms for classroom endpoints. No system networking,
//! persistent secrets, raw key export, or user-supplied key material.
use p256::{ecdh::EphemeralSecret, elliptic_curve::sec1::ToEncodedPoint, PublicKey};
use rand_core::{OsRng, RngCore};
use ring::{aead, hmac};
use std::{
    collections::VecDeque,
    panic::{catch_unwind, AssertUnwindSafe},
    ptr, slice,
};
use subtle::ConstantTimeEq;
use zeroize::Zeroizing;

const INIT: u8 = 34;
const AUTH: u8 = 35;
const INFO: u8 = 37;
const I: u8 = 8;
const R: u8 = 32;
const SA: u8 = 33;
const KE: u8 = 34;
const IDI: u8 = 35;
const IDR: u8 = 36;
const MAC: u8 = 39;
const NONCE: u8 = 40;
const NOTIFY: u8 = 41;
const NAT_SOURCE: u16 = 16388;
const NAT_DESTINATION: u16 = 16389;
const TSI: u8 = 44;
const TSR: u8 = 45;
const SK: u8 = 46;
const LIFETIME: u64 = 3_600_000;
const REAUTH: u64 = 3_300_000;
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(i32)]
enum Fault {
    Format = -1,
    Internal = -2,
    Integrity = -3,
    Replay = -4,
    Selector = -5,
    Timeout = -6,
    Authentication = -7,
    Full = -8,
    Unknown = -9,
}
type Result<T> = std::result::Result<T, Fault>;
type Secret = Zeroizing<[u8; 32]>;
fn random<const N: usize>() -> Result<[u8; N]> {
    let mut value = [0u8; N];
    OsRng
        .try_fill_bytes(&mut value)
        .map_err(|_| Fault::Internal)?;
    Ok(value)
}
fn read16(data: &[u8]) -> u16 {
    u16::from_be_bytes([data[0], data[1]])
}
fn read32(data: &[u8]) -> u32 {
    u32::from_be_bytes([data[0], data[1], data[2], data[3]])
}
fn put16(b: &mut Vec<u8>, n: usize) {
    b.extend_from_slice(&(n as u16).to_be_bytes());
}
fn put32(b: &mut Vec<u8>, n: u32) {
    b.extend_from_slice(&n.to_be_bytes());
}
fn mac(k: &[u8], parts: &[&[u8]]) -> Secret {
    let key = hmac::Key::new(hmac::HMAC_SHA256, k);
    let mut state = hmac::Context::with_key(&key);
    for piece in parts {
        state.update(piece);
    }
    let mut result = Secret::default();
    result.copy_from_slice(state.sign().as_ref());
    result
}
// RFC 7296 section 2.13. T1, T2 ... are consecutive HMAC-SHA-256 results.
fn expand<const N: usize>(key: &[u8], seed: &[u8]) -> Zeroizing<[u8; N]> {
    let mut material = Zeroizing::new([0; N]);
    let mut block = Secret::default();
    for (i, piece) in material.chunks_mut(32).enumerate() {
        let previous = if i == 0 { &[][..] } else { block.as_slice() };
        block = mac(key, &[previous, seed, &[(i + 1) as u8]]);
        piece.copy_from_slice(&block[..piece.len()]);
    }
    material
}
struct Cipher {
    key: aead::LessSafeKey,
    salt: [u8; 4],
}
impl Cipher {
    fn new(secret: &[u8]) -> Result<Self> {
        if secret.len() != 36 {
            return Err(Fault::Internal);
        }
        let key = aead::UnboundKey::new(&aead::AES_256_GCM, &secret[..32])
            .map_err(|_| Fault::Internal)?;
        let mut salt = [0; 4];
        salt.copy_from_slice(&secret[32..]);
        Ok(Self {
            key: aead::LessSafeKey::new(key),
            salt,
        })
    }
    fn nonce(&self, iv: [u8; 8]) -> aead::Nonce {
        let mut raw = [0; 12];
        raw[..4].copy_from_slice(&self.salt);
        raw[4..].copy_from_slice(&iv);
        aead::Nonce::assume_unique_for_key(raw)
    }
    fn wrap(&self, mut header: Vec<u8>, iv: u64, mut text: Vec<u8>) -> Result<Vec<u8>> {
        let bytes = iv.to_be_bytes();
        self.key
            .seal_in_place_append_tag(self.nonce(bytes), aead::Aad::from(&header), &mut text)
            .map_err(|_| Fault::Internal)?;
        header.extend_from_slice(&bytes);
        header.append(&mut text);
        Ok(header)
    }
    fn open(&self, packet: &[u8], start: usize) -> Result<Vec<u8>> {
        if packet.len() < start + 24 {
            return Err(Fault::Format);
        }
        let mut iv = [0; 8];
        iv.copy_from_slice(&packet[start..start + 8]);
        let mut text = packet[start + 8..].to_vec();
        let plain = self
            .key
            .open_in_place(self.nonce(iv), aead::Aad::from(&packet[..start]), &mut text)
            .map_err(|_| Fault::Integrity)?;
        let n = plain.len();
        text.truncate(n);
        Ok(text)
    }
}
#[derive(Clone, Copy)]
struct Selectors {
    local_ip: u32,
    peer_ip: u32,
    local: [u32; 2],
    peer: [u32; 2],
}
impl Selectors {
    fn contains(&self, packet: &[u8], outgoing: bool) -> bool {
        if packet.len() < 20 || packet[0] != 0x45 || read16(&packet[2..]) as usize != packet.len() {
            return false;
        }
        let (src, dst) = if outgoing {
            (self.local, self.peer)
        } else {
            (self.peer, self.local)
        };
        (src[0]..=src[1]).contains(&read32(&packet[12..]))
            && (dst[0]..=dst[1]).contains(&read32(&packet[16..]))
    }
}
struct Child {
    tx: Cipher,
    rx: Cipher,
    spi_in: u32,
    spi_out: u32,
    serial: u32,
    highest: u32,
    seen: u64,
}
impl Child {
    // ESP with AES-GCM-16, explicit 64-bit IV and non-extended sequence
    // numbers. The two directions have different keys, salts and SPIs.
    fn wrap(&mut self, mut body: Vec<u8>) -> Result<Vec<u8>> {
        let mut header = Vec::with_capacity(8);
        self.serial = self.serial.checked_add(1).ok_or(Fault::Timeout)?;
        put32(&mut header, self.spi_out);
        put32(&mut header, self.serial);
        let padding = ((4 - (body.len() + 2) % 4) % 4) as u8;
        body.extend(1..=padding);
        body.extend_from_slice(&[padding, 4]); // next header = IPv4
        self.tx.wrap(header, self.serial.into(), body)
    }
    fn open(&mut self, packet: &[u8]) -> Result<Vec<u8>> {
        if packet.len() < 36 || packet.len() % 4 != 0 {
            return Err(Fault::Format);
        }
        if read32(packet) != self.spi_in {
            return Err(Fault::Unknown);
        }
        let seq = read32(&packet[4..]);
        if seq == 0 {
            return Err(Fault::Replay);
        }
        if seq <= self.highest {
            let diff = self.highest - seq;
            if diff >= 64 || self.seen & (1_u64 << diff) != 0 {
                return Err(Fault::Replay);
            }
        }
        let mut text = self.rx.open(packet, 8)?;
        if text.pop() != Some(4) {
            return Err(Fault::Format);
        }
        let pad = text.pop().ok_or(Fault::Format)? as usize;
        if pad > text.len() || !text[text.len() - pad..].iter().copied().eq(1..=pad as u8) {
            return Err(Fault::Format);
        }
        text.truncate(text.len() - pad);
        // Only authenticated records advance the receive window.
        if seq > self.highest {
            self.seen = self.seen.checked_shl(seq - self.highest).unwrap_or(0) | 1;
            self.highest = seq;
        } else {
            self.seen |= 1_u64 << (self.highest - seq);
        }
        Ok(text)
    }
}
fn selector(range: [u32; 2]) -> Vec<u8> {
    let mut value = vec![1, 0, 0, 0, 7, 0, 0, 16, 0, 0, 0xff, 0xff];
    put32(&mut value, range[0]);
    put32(&mut value, range[1]);
    value
}
fn identity(ip: u32) -> Vec<u8> {
    let mut id = vec![1, 0, 0, 0];
    put32(&mut id, ip);
    id
}
fn proposal(spi: Option<u32>) -> Vec<u8> {
    // One fixed proposal per protocol. AUTH is implicit in AEAD.
    let mut proposal = vec![0, 0, 0, 0, 1];
    if let Some(spi) = spi {
        proposal.extend_from_slice(&[3, 4, 2]);
        put32(&mut proposal, spi);
    } else {
        proposal.extend_from_slice(&[1, 0, 3]);
    }
    proposal.extend_from_slice(&[3, 0, 0, 12, 1, 0, 0, 20, 0x80, 14, 1, 0]); // AES_GCM_16 (256)
    if spi.is_some() {
        proposal.extend_from_slice(&[0, 0, 0, 8, 5, 0, 0, 0]); // NO_ESN
    } else {
        proposal.extend_from_slice(&[3, 0, 0, 8, 2, 0, 0, 5]); // PRF_HMAC_SHA2_256
        proposal.extend_from_slice(&[0, 0, 0, 8, 4, 0, 0, 19]); // ECP 256
    }
    let n = proposal.len() as u16;
    proposal[2..4].copy_from_slice(&n.to_be_bytes());
    proposal
}
type Parts = Vec<(u8, Vec<u8>)>;
fn payloads(list: &Parts) -> Vec<u8> {
    let mut data = Vec::new();
    for (i, (_, part)) in list.iter().enumerate() {
        data.push(list.get(i + 1).map(|p| p.0).unwrap_or(0));
        data.push(0);
        put16(&mut data, part.len() + 4);
        data.extend_from_slice(part);
    }
    data
}
fn split(mut kind: u8, mut data: &[u8], expected: &[u8]) -> Result<Vec<Vec<u8>>> {
    let mut values = Vec::new();
    for &tag in expected {
        if kind != tag || data.len() < 4 {
            return Err(Fault::Format);
        }
        let n = read16(&data[2..]) as usize;
        if n < 4 || n > data.len() {
            return Err(Fault::Format);
        }
        values.push(data[4..n].to_vec());
        kind = data[0];
        data = &data[n..];
    }
    if kind != 0 || !data.is_empty() {
        return Err(Fault::Format);
    }
    Ok(values)
}
#[derive(Clone, Copy, Default)]
struct Header {
    a: [u8; 8],
    b: [u8; 8],
    flags: u8,
    exchange: u8,
    id: u32,
}
impl Header {
    fn encode(&self, kind: u8, payload: usize) -> Vec<u8> {
        let mut buf = Vec::with_capacity(payload + 28);
        buf.extend_from_slice(&self.a);
        buf.extend_from_slice(&self.b);
        buf.extend_from_slice(&[kind, 0x20, self.exchange, self.flags]);
        put32(&mut buf, self.id);
        put32(&mut buf, (28 + payload) as u32);
        buf
    }
    fn parse(data: &[u8]) -> Result<Self> {
        if data.len() < 28
            || data.len() > 1480
            || data[17] != 0x20
            || read32(&data[24..]) as usize != data.len()
            || data[..8] == [0; 8]
            || data[19] & !(I | R) != 0
        {
            return Err(Fault::Format);
        }
        let mut h = Header {
            flags: data[19],
            exchange: data[18],
            id: read32(&data[20..]),
            ..Self::default()
        };
        h.a.copy_from_slice(&data[..8]);
        h.b.copy_from_slice(&data[8..16]);
        Ok(h)
    }
}
// RFC 7296 §2.23. A NAT detection hash is an address/port comparison,
// independent of the authenticated peer identity and the selectors. It covers
// the two SPIs exactly as transmitted, including the zero responder SPI.
#[derive(Clone, Copy)]
struct Path {
    source: u32,
    destination: u32,
    local_port: u16,
    remote_port: u16,
}
impl Path {
    fn initial(cfg: Selectors) -> Self {
        Self {
            source: cfg.local_ip,
            destination: cfg.peer_ip,
            local_port: 500,
            remote_port: 500,
        }
    }
    fn notify(h: Header, typ: u16, ip: u32, port: u16) -> Vec<u8> {
        let mut bytes = [0u8; 22];
        bytes[..8].copy_from_slice(&h.a);
        bytes[8..16].copy_from_slice(&h.b);
        bytes[16..20].copy_from_slice(&ip.to_be_bytes());
        bytes[20..].copy_from_slice(&port.to_be_bytes());
        let hash = ring::digest::digest(&ring::digest::SHA1_FOR_LEGACY_USE_ONLY, &bytes);
        let mut result = vec![0, 0];
        result.extend_from_slice(&typ.to_be_bytes());
        result.extend_from_slice(hash.as_ref());
        result
    }
    fn changed(&self, h: Header, parts: &[Vec<u8>]) -> Result<u8> {
        if parts.len() == 3 {
            return Ok(0);
        }
        if parts.len() != 5
            || parts[3].len() != 24
            || parts[4].len() != 24
            || read32(&parts[3]) != u32::from(NAT_SOURCE)
            || read32(&parts[4]) != u32::from(NAT_DESTINATION)
        {
            return Err(Fault::Format);
        }
        let remote = parts[3] != Self::notify(h, NAT_SOURCE, self.destination, self.remote_port);
        let local = parts[4] != Self::notify(h, NAT_DESTINATION, self.source, self.local_port);
        Ok(u8::from(local) | (u8::from(remote) << 1))
    }
}
struct Offer {
    secret: EphemeralSecret,
    nonce: [u8; 32],
    packet: Vec<u8>,
}
impl Offer {
    fn new(h: Header, path: Path) -> Result<Self> {
        let secret = EphemeralSecret::random(&mut OsRng);
        let point = secret.public_key().to_encoded_point(false);
        let nonce = random()?;
        let mut ke = vec![0, 19, 0, 0];
        ke.extend_from_slice(&point.as_bytes()[1..]);
        let mut body = payloads(&vec![
            (SA, proposal(None)),
            (KE, ke),
            (NONCE, nonce.to_vec()),
            (
                NOTIFY,
                Path::notify(h, NAT_SOURCE, path.source, path.local_port),
            ),
            (
                NOTIFY,
                Path::notify(h, NAT_DESTINATION, path.destination, path.remote_port),
            ),
        ]);
        let mut packet = h.encode(SA, body.len());
        packet.append(&mut body);
        Ok(Self {
            secret,
            nonce,
            packet,
        })
    }
}
struct Exchange {
    header: Header,
    nat: u8,
    initiator: bool,
    first: Vec<u8>,
    second: Vec<u8>,
    nonces: [u8; 64],
    tx: Cipher,
    rx: Cipher,
    send_iv: u64,
    skd: Secret,
    pi: Secret,
    pr: Secret,
    local_spi: u32,
    peer_spi: u32,
}
impl Exchange {
    fn derive(h: Header, local: Offer, peer: &[u8], initiator: bool, path: Path) -> Result<Self> {
        let visible = Header::parse(peer)?;
        let parts = split(peer[16], &peer[28..], &[SA, KE, NONCE, NOTIFY, NOTIFY])
            .or_else(|_| split(peer[16], &peer[28..], &[SA, KE, NONCE]))?;
        let nat = path.changed(visible, &parts)?;
        if parts[0] != proposal(None)
            || parts[1].len() != 68
            || parts[1][..4] != [0, 19, 0, 0]
            || parts[2].len() != 32
        {
            return Err(Fault::Format);
        }
        let mut point = [4u8; 65];
        point[1..].copy_from_slice(&parts[1][4..]);
        let public = PublicKey::from_sec1_bytes(&point).map_err(|_| Fault::Format)?;
        let shared = local.secret.diffie_hellman(&public);
        let mut nonces = [0; 64];
        let (first, second) = if initiator {
            nonces[..32].copy_from_slice(&local.nonce);
            nonces[32..].copy_from_slice(&parts[2]);
            (local.packet, peer.to_vec())
        } else {
            nonces[..32].copy_from_slice(&parts[2]);
            nonces[32..].copy_from_slice(&local.nonce);
            (peer.to_vec(), local.packet)
        };
        let seed = mac(&nonces, &[shared.raw_secret_bytes().as_slice()]);
        let mut input = nonces.to_vec();
        input.extend_from_slice(&h.a);
        input.extend_from_slice(&h.b);
        // RFC 5282: AEAD omits SK_ai and SK_ar. Each encryption key
        // includes a four-octet per-direction salt.
        let material = expand::<168>(seed.as_slice(), &input);
        let mut skd = Secret::default();
        skd.copy_from_slice(&material[..32]);
        let ei = Cipher::new(&material[32..68])?;
        let er = Cipher::new(&material[68..104])?;
        let (tx, rx) = if initiator { (ei, er) } else { (er, ei) };
        let mut pi = Secret::default();
        pi.copy_from_slice(&material[104..136]);
        let mut pr = Secret::default();
        pr.copy_from_slice(&material[136..]);
        Ok(Self {
            header: h,
            nat,
            initiator,
            first,
            second,
            nonces,
            tx,
            rx,
            send_iv: 0,
            skd,
            pi,
            pr,
            local_spi: u32::from_be_bytes(random()?) | 0x100,
            peer_spi: 0,
        })
    }
    fn seal(&mut self, exchange: u8, id: u32, response: bool, items: Parts) -> Result<Vec<u8>> {
        let flags = (if self.initiator { I } else { 0 }) | (if response { R } else { 0 });
        let h = Header {
            flags,
            exchange,
            id,
            ..self.header
        };
        let mut inside = payloads(&items);
        let padding = ((4 - (inside.len() + 1) % 4) % 4) as u8;
        inside.extend(1..=padding);
        inside.push(padding);
        let len = 4 + 8 + inside.len() + 16;
        let mut header = h.encode(SK, len);
        header.push(items.first().map(|x| x.0).unwrap_or(0));
        header.push(0);
        put16(&mut header, len);
        self.send_iv = self.send_iv.checked_add(1).ok_or(Fault::Timeout)?;
        self.tx.wrap(header, self.send_iv, inside)
    }
    fn matches(&self, h: Header) -> bool {
        h.a == self.header.a && h.b == self.header.b && (h.flags & I != 0) != self.initiator
    }
    fn unseal(&self, h: Header, data: &[u8], expected: &[u8]) -> Result<Vec<Vec<u8>>> {
        if !self.matches(h)
            || data.len() < 60
            || data[16] != SK
            || read16(&data[30..]) as usize != data.len() - 28
        {
            return Err(Fault::Format);
        }
        let mut body = self.rx.open(data, 32)?;
        let pad = body.pop().ok_or(Fault::Format)? as usize;
        if pad > body.len() {
            return Err(Fault::Format);
        }
        body.truncate(body.len() - pad);
        split(data[28], &body, expected)
    }
    fn proof(&self, psk: &Secret, is_i: bool, id: &[u8]) -> Secret {
        let (message, nonce, prf) = if is_i {
            (&self.first, &self.nonces[32..], &self.pi)
        } else {
            (&self.second, &self.nonces[..32], &self.pr)
        };
        let key = mac(psk.as_slice(), &[b"Key Pad for IKEv2"]);
        let identity = mac(prf.as_slice(), &[id]);
        mac(key.as_slice(), &[message, nonce, identity.as_slice()])
    }
    fn auth(&mut self, selector: Selectors, psk: &Secret) -> Result<Vec<u8>> {
        let id = identity(selector.local_ip);
        let code = self.proof(psk, self.initiator, &id);
        let mut proof = vec![2, 0, 0, 0];
        proof.extend_from_slice(code.as_slice());
        let (tsi, tsr) = if self.initiator {
            (selector.local, selector.peer)
        } else {
            (selector.peer, selector.local)
        };
        self.seal(
            AUTH,
            1,
            !self.initiator,
            vec![
                (if self.initiator { IDI } else { IDR }, id),
                (MAC, proof),
                (SA, proposal(Some(self.local_spi))),
                (TSI, crate::ipsec::selector(tsi)),
                (TSR, crate::ipsec::selector(tsr)),
            ],
        )
    }
    fn authenticate(
        &mut self,
        h: Header,
        data: &[u8],
        cfg: Selectors,
        psk: &Secret,
    ) -> Result<Child> {
        let is_i = !self.initiator;
        let parts = self.unseal(h, data, &[if is_i { IDI } else { IDR }, MAC, SA, TSI, TSR])?;
        if parts[0] != identity(cfg.peer_ip) || parts[1].len() != 36 || parts[1][0] != 2 {
            return Err(Fault::Authentication);
        }
        let expected = self.proof(psk, is_i, &parts[0]);
        if !bool::from(expected.as_slice().ct_eq(&parts[1][4..])) {
            return Err(Fault::Authentication);
        }
        let (tsi, tsr) = if is_i {
            (cfg.peer, cfg.local)
        } else {
            (cfg.local, cfg.peer)
        };
        if parts[3] != selector(tsi) || parts[4] != selector(tsr) {
            return Err(Fault::Selector);
        }
        if parts[2].len() < 12 {
            return Err(Fault::Format);
        }
        let remote = read32(&parts[2][8..]);
        if remote < 256 || parts[2] != proposal(Some(remote)) {
            return Err(Fault::Format);
        }
        self.peer_spi = remote;
        let mat = expand::<72>(self.skd.as_slice(), &self.nonces);
        let ii = Cipher::new(&mat[..36])?;
        let rr = Cipher::new(&mat[36..])?;
        let (tx, rx) = if self.initiator { (ii, rr) } else { (rr, ii) };
        Ok(Child {
            tx,
            rx,
            spi_in: self.local_spi,
            spi_out: remote,
            serial: 0,
            highest: 0,
            seen: 0,
        })
    }
}
struct Outstanding {
    request: Vec<u8>,
    retry: u64,
    count: u8,
}
struct Active {
    keys: Exchange,
    child: Child,
    since: u64,
    last_rx: u64,
    last_tx: u64,
    my_id: u32,
    their_id: u32,
    answer: Option<(Vec<u8>, Vec<u8>)>,
}
enum Transition {
    Idle,
    Offered(Offer),
    Verify(Box<Exchange>, u64),
}
enum Output {
    Ike(Vec<u8>),
    Esp(Vec<u8>),
    Inner(Vec<u8>),
}
pub struct Peer {
    cfg: Selectors,
    path: Path,
    psk: Secret,
    interval: u64,
    pending: Transition,
    session: Option<Active>,
    request: Option<Outstanding>,
    queue: VecDeque<Vec<u8>>,
    out: VecDeque<Output>,
    start_again: u64,
    failures: u32,
}
impl Peer {
    fn new(cfg: Selectors, psk: Secret, keep: u32) -> Self {
        Self {
            cfg,
            path: Path::initial(cfg),
            psk,
            interval: u64::from(keep) * 1000,
            pending: Transition::Idle,
            session: None,
            request: None,
            queue: VecDeque::new(),
            out: VecDeque::new(),
            start_again: 0,
            failures: 0,
        }
    }
    fn send_request(&mut self, data: Vec<u8>, now: u64) {
        self.out.push_back(Output::Ike(data.clone()));
        self.request = Some(Outstanding {
            request: data,
            retry: now + 1000,
            count: 0,
        });
    }
    fn initiate(&mut self, now: u64) -> Result<()> {
        if !matches!(self.pending, Transition::Idle) || self.request.is_some() {
            return Ok(());
        }
        let mut h = Header {
            a: random()?,
            flags: I,
            exchange: INIT,
            ..Header::default()
        };
        if h.a == [0; 8] {
            h.a[7] = 1;
        }
        let path = Path {
            source: self.path.source,
            ..Path::initial(self.cfg)
        };
        let offer = Offer::new(h, path)?;
        self.send_request(offer.packet.clone(), now);
        self.pending = Transition::Offered(offer);
        Ok(())
    }
    fn setup(&mut self, h: Header, packet: &[u8], now: u64) -> Result<()> {
        if h.id != 0 || packet[16] != SA {
            return Err(Fault::Format);
        }
        if h.flags == I && h.b == [0; 8] {
            if let Transition::Verify(x, _) = &self.pending {
                if !x.initiator && x.first == packet {
                    self.out.push_back(Output::Ike(x.second.clone()));
                    return Ok(());
                }
            }
            if let Some(active) = &self.session {
                if active.keys.first == packet {
                    return Ok(());
                }
            }
            // Resolve simultaneous starts deterministically; the endpoint
            // with the larger address retains its request.
            let started = match &self.pending {
                Transition::Offered(_) => true,
                Transition::Verify(x, _) => x.initiator,
                _ => false,
            };
            if started && self.cfg.local_ip > self.cfg.peer_ip {
                return Ok(());
            }
            let mut answer = Header {
                flags: R,
                b: random()?,
                ..h
            };
            if answer.b == [0; 8] {
                answer.b[7] = 1;
            }
            let offer = Offer::new(answer, self.path)?;
            let x = Exchange::derive(answer, offer, packet, false, self.path)?;
            self.out.push_back(Output::Ike(x.second.clone()));
            self.pending = Transition::Verify(Box::new(x), now + 30_000);
            self.request = None;
        } else if h.flags == R && h.b != [0; 8] {
            if let Transition::Verify(x, _) = &self.pending {
                if x.initiator && packet == x.second {
                    if let Some(request) = &self.request {
                        self.out.push_back(Output::Ike(request.request.clone()));
                    }
                    return Ok(());
                }
            }
            let Transition::Offered(offer) = &self.pending else {
                return Err(Fault::Unknown);
            };
            if offer.packet[..8] != h.a {
                return Err(Fault::Unknown);
            }
            let Transition::Offered(offer) = std::mem::replace(&mut self.pending, Transition::Idle)
            else {
                return Err(Fault::Internal);
            };
            self.request = None;
            let mut x = Exchange::derive(h, offer, packet, true, self.path)?;
            let auth = x.auth(self.cfg, &self.psk)?;
            self.pending = Transition::Verify(Box::new(x), now + 30_000);
            self.send_request(auth, now);
        } else {
            return Err(Fault::Format);
        }
        Ok(())
    }
    fn complete(&mut self, h: Header, packet: &[u8], now: u64) -> Result<()> {
        if h.id != 1 {
            return Err(Fault::Format);
        }
        if let Some(active) = &self.session {
            if active.keys.matches(h) {
                if let Some((request, reply)) = &active.answer {
                    if request == packet {
                        self.out.push_back(Output::Ike(reply.clone()));
                    }
                }
                return Ok(());
            }
        }
        let Transition::Verify(x, _) = &mut self.pending else {
            return Err(Fault::Unknown);
        };
        if !x.matches(h) || x.initiator != (h.flags & R != 0) {
            return Err(Fault::Unknown);
        }
        let child = x.authenticate(h, packet, self.cfg, &self.psk)?;
        let answer = if x.initiator {
            None
        } else {
            let reply = x.auth(self.cfg, &self.psk)?;
            self.out.push_back(Output::Ike(reply.clone()));
            Some((packet.to_vec(), reply))
        };
        let (my_id, their_id) = if x.initiator { (2, 0) } else { (0, 2) };
        let Transition::Verify(done, _) = std::mem::replace(&mut self.pending, Transition::Idle)
        else {
            return Err(Fault::Internal);
        };
        self.session = Some(Active {
            keys: *done,
            child,
            since: now,
            last_rx: now,
            last_tx: now,
            my_id,
            their_id,
            answer,
        });
        self.request = None;
        while let Some(body) = self.queue.pop_front() {
            self.transmit(body, now)?;
        }
        Ok(())
    }
    fn info(&mut self, h: Header, data: &[u8], now: u64) -> Result<()> {
        let session = self.session.as_mut().ok_or(Fault::Unknown)?;
        if !session.keys.matches(h) {
            return Err(Fault::Unknown);
        }
        let response = h.flags & R != 0;
        if !response {
            if let Some((original, answer)) = &session.answer {
                if original == data {
                    self.out.push_back(Output::Ike(answer.clone()));
                    return Ok(());
                }
            }
            if h.id != session.their_id {
                return Err(Fault::Replay);
            }
        } else if h.id != session.my_id
            || !self.request.as_ref().is_some_and(|p| p.request[18] == INFO)
        {
            return Err(Fault::Replay);
        }
        session.keys.unseal(h, data, &[])?;
        session.last_rx = now;
        if response {
            session.my_id = session.my_id.checked_add(1).ok_or(Fault::Timeout)?;
            self.request = None;
        } else {
            let answer = session.keys.seal(INFO, h.id, true, vec![])?;
            self.out.push_back(Output::Ike(answer.clone()));
            session.their_id = session.their_id.checked_add(1).ok_or(Fault::Timeout)?;
            session.answer = Some((data.to_vec(), answer));
        }
        Ok(())
    }
    fn transmit(&mut self, data: Vec<u8>, now: u64) -> Result<()> {
        if !self.cfg.contains(&data, true) {
            return Err(Fault::Selector);
        }
        if let Some(s) = &mut self.session {
            if now.saturating_sub(s.since) < LIFETIME && s.child.serial < u32::MAX {
                let b = s.child.wrap(data)?;
                self.out.push_back(Output::Esp(b));
                s.last_tx = now;
                return Ok(());
            }
        }
        self.session = None;
        if self.queue.len() >= 64 {
            return Err(Fault::Full);
        }
        self.queue.push_back(data);
        self.initiate(now)
    }
    fn tick(&mut self, now: u64) -> Result<()> {
        if self
            .session
            .as_ref()
            .is_some_and(|s| now.saturating_sub(s.since) >= LIFETIME)
        {
            self.session = None;
            if self.request.as_ref().is_some_and(|p| p.request[18] == INFO) {
                self.request = None;
            }
        }
        if let Some(p) = &mut self.request {
            if now >= p.retry {
                if p.count >= 4 {
                    let dpd = p.request[18] == INFO;
                    self.request = None;
                    self.pending = Transition::Idle;
                    if dpd {
                        self.session = None;
                    }
                    self.failures = self.failures.saturating_add(1);
                    self.queue.clear();
                    self.start_again = now + 5_000;
                    return Err(Fault::Timeout);
                }
                self.out.push_back(Output::Ike(p.request.clone()));
                p.count += 1;
                p.retry = now + (1000u64 << p.count.min(3));
            }
            return Ok(());
        }
        if let Transition::Verify(_, expires) = &self.pending {
            if *expires < now {
                self.pending = Transition::Idle;
                if !self.queue.is_empty() {
                    self.initiate(now)?;
                }
            }
            return Ok(());
        }
        if now < self.start_again {
            return Ok(());
        }
        if let Some(s) = &mut self.session {
            if s.keys.initiator
                && (now.saturating_sub(s.since) >= REAUTH || s.child.serial >= u32::MAX - 4096)
            {
                return self.initiate(now);
            }
            if self.interval > 0
                && now.saturating_sub(s.last_rx) >= self.interval
                && now.saturating_sub(s.last_tx) >= self.interval
            {
                let packet = s.keys.seal(INFO, s.my_id, false, vec![])?;
                s.last_tx = now;
                self.send_request(packet, now);
            }
        } else if self.interval > 0 || !self.queue.is_empty() {
            self.initiate(now)?;
        }
        Ok(())
    }
    fn run(&mut self, op: u32, data: &[u8], now: u64) -> Result<()> {
        if data.len() > 1500 || self.out.len() > 70 {
            return Err(Fault::Full);
        }
        match op {
            0 => self.transmit(data.to_vec(), now),
            1 => {
                let h = Header::parse(data)?;
                match h.exchange {
                    INIT => self.setup(h, data, now),
                    AUTH => self.complete(h, data, now),
                    INFO => self.info(h, data, now),
                    _ => Err(Fault::Format),
                }
            }
            2 => {
                let s = self.session.as_mut().ok_or(Fault::Unknown)?;
                if now.saturating_sub(s.since) >= LIFETIME {
                    return Err(Fault::Timeout);
                }
                let packet = s.child.open(data)?;
                if !self.cfg.contains(&packet, false) {
                    return Err(Fault::Selector);
                }
                s.last_rx = now;
                self.out.push_back(Output::Inner(packet));
                Ok(())
            }
            3 => self.tick(now),
            4 => Ok(()), // drain
            5 => self.initiate(now),
            _ => Err(Fault::Format),
        }
    }
    // The active data SA must keep its own transport while reauthenticating.
    fn nat(&self) -> u32 {
        let active = self.session.as_ref().map_or(0, |s| u32::from(s.keys.nat));
        let exchange = if let Transition::Verify(x, _) = &self.pending {
            u32::from(x.nat)
        } else {
            active
        };
        active | (exchange << 8)
    }
    fn status(&self, now: u64) -> [u32; 10] {
        let mut report = [0; 10];
        report[0] = match &self.pending {
            Transition::Offered(_) => 1,
            Transition::Verify(_, _) => 2,
            Transition::Idle => {
                if self.session.is_none() {
                    0
                } else if self.request.is_some() {
                    4
                } else {
                    3
                }
            }
        };
        if let Some(s) = &self.session {
            report[1] = s.child.spi_in;
            report[2] = s.child.spi_out;
            report[3] = s.child.highest;
            report[4] = s.child.serial;
            report[5] = (now.saturating_sub(s.since) / 1000) as u32;
            report[6] = u32::from(s.keys.initiator);
        }
        report[7] = self.queue.len() as u32;
        report[8] = self.request.as_ref().map(|p| p.count as u32).unwrap_or(0);
        report[9] = self.failures;
        report
    }
}
// The C++ network owns a different ephemeral PSK for each classroom pair.
// Only endpoint handles and public session counters cross the ABI.
pub struct Pair(Secret);
#[no_mangle]
pub extern "C" fn ntike_pair() -> *mut Pair {
    catch_unwind(|| {
        random::<32>()
            .map(|v| Box::into_raw(Box::new(Pair(Secret::new(v)))))
            .unwrap_or(ptr::null_mut())
    })
    .unwrap_or(ptr::null_mut())
}
/// # Safety
/// Caller owns a pair handle from ntike_pair. Free it once.
#[no_mangle]
pub unsafe extern "C" fn ntike_free_pair(pair: *mut Pair) {
    if !pair.is_null() {
        drop(Box::from_raw(pair));
    }
}
/// # Safety
/// Pair must remain valid during this call. Addresses holds six host-order words.
#[no_mangle]
pub unsafe extern "C" fn ntike_new(
    pair: *const Pair,
    addresses: *const u32,
    keep: u32,
) -> *mut Peer {
    if pair.is_null() || addresses.is_null() {
        return ptr::null_mut();
    }
    catch_unwind(|| {
        let a = slice::from_raw_parts(addresses, 6);
        let spec = Selectors {
            local_ip: a[0],
            peer_ip: a[1],
            local: [a[2], a[3]],
            peer: [a[4], a[5]],
        };
        Box::into_raw(Box::new(Peer::new(spec, (*pair).0.clone(), keep)))
    })
    .unwrap_or(ptr::null_mut())
}
/// # Safety
/// The caller owns a valid, exclusively borrowed simulated endpoint. Ports
/// are as seen at the receiver, after any address translation on the path.
#[no_mangle]
pub unsafe extern "C" fn ntike_path(
    endpoint: *mut Peer,
    source: u32,
    local_port: u16,
    remote_port: u16,
) {
    if let Some(p) = endpoint.as_mut() {
        p.path.source = source;
        p.path.local_port = local_port;
        p.path.remote_port = remote_port;
    }
}
/// # Safety
/// Endpoint is a live handle. No output buffer or session material is exposed.
#[no_mangle]
pub unsafe extern "C" fn ntike_nat(endpoint: *const Peer) -> u32 {
    endpoint.as_ref().map_or(0, Peer::nat)
}
/// # Safety
/// The endpoint belongs to the calling virtual device. Free it once.
#[no_mangle]
pub unsafe extern "C" fn ntike_free(endpoint: *mut Peer) {
    if !endpoint.is_null() {
        drop(Box::from_raw(endpoint));
    }
}
/// # Safety
/// Endpoint is exclusively borrowed. No buffer aliases. Input is either empty
/// or readable for n bytes, output can hold cap bytes and status has 10 words.
#[no_mangle]
pub unsafe extern "C" fn ntike_step(
    endpoint: *mut Peer,
    now_ms: u64,
    op: u32,
    data: *const u8,
    n: usize,
    output: *mut u8,
    cap: usize,
    written: *mut usize,
    status: *mut u32,
) -> i32 {
    if endpoint.is_null()
        || written.is_null()
        || output.is_null()
        || status.is_null()
        || n > 1500
        || (data.is_null() && n != 0)
    {
        return -2;
    }
    catch_unwind(AssertUnwindSafe(|| {
        *written = 0;
        let s = &mut *endpoint;
        let payload = if n == 0 {
            &[][..]
        } else {
            slice::from_raw_parts(data, n)
        };
        let result = s.run(op, payload, now_ms);
        ptr::copy_nonoverlapping(s.status(now_ms).as_ptr(), status, 10);
        if let Err(f) = result {
            return f as i32;
        }
        let (kind, bytes) = match s.out.pop_front() {
            Some(Output::Ike(b)) => (1, b),
            Some(Output::Esp(b)) => (2, b),
            Some(Output::Inner(b)) => (3, b),
            None => return 0,
        };
        if bytes.len() > cap {
            return -2;
        }
        ptr::copy_nonoverlapping(bytes.as_ptr(), output, bytes.len());
        *written = bytes.len();
        kind
    }))
    .unwrap_or(-2)
}

#[cfg(test)]
mod tests {
    use super::*;
    fn pair() -> (Peer, Peer) {
        let key = Secret::new(random().unwrap());
        let a = Selectors {
            local_ip: 0xc0000201,
            peer_ip: 0xc0000202,
            local: [0x0a010000, 0x0a0100ff],
            peer: [0x0a020000, 0x0a0200ff],
        };
        let b = Selectors {
            local_ip: a.peer_ip,
            peer_ip: a.local_ip,
            local: a.peer,
            peer: a.local,
        };
        (Peer::new(a, key.clone(), 0), Peer::new(b, key, 0))
    }
    fn inner(dir: bool, n: usize) -> Vec<u8> {
        let mut p = vec![0xa5; n];
        p[0] = 0x45;
        p[2..4].copy_from_slice(&(n as u16).to_be_bytes());
        p[12..20].copy_from_slice(&[
            10,
            if dir { 1 } else { 2 },
            0,
            7,
            10,
            if dir { 2 } else { 1 },
            0,
            8,
        ]);
        p
    }
    fn ike(node: &mut Peer, kind: u8) -> Vec<u8> {
        let Some(Output::Ike(packet)) = node.out.pop_front() else {
            panic!("missing IKE")
        };
        let h = Header::parse(&packet).unwrap();
        assert_eq!(h.exchange, kind);
        packet
    }
    fn esp(node: &mut Peer) -> Vec<u8> {
        let Some(Output::Esp(packet)) = node.out.pop_front() else {
            panic!("missing ESP")
        };
        packet
    }
    fn incoming(node: &mut Peer) -> Vec<u8> {
        let Some(Output::Inner(packet)) = node.out.pop_front() else {
            panic!("missing IP")
        };
        packet
    }
    fn handshake(a: &mut Peer, b: &mut Peer, now: u64) {
        for k in [INIT, AUTH] {
            let request = ike(a, k);
            b.run(1, &request, now).unwrap();
            let response = ike(b, k);
            b.run(1, &request, now + 1).unwrap();
            // The original reply can release an IP packet queued by the responder.
            // A repeated request appends only the saved IKE reply behind that packet.
            let Some(Output::Ike(repeat)) = b.out.pop_back() else {
                panic!("missing cached response");
            };
            assert_eq!(repeat, response);
            a.run(1, &response, now + 2).unwrap();
        }
        assert_eq!(a.status(now)[0], 3);
        assert_eq!(b.status(now)[0], 3);
        assert_eq!(a.status(now)[1], b.status(now)[2]);
        assert_eq!(a.status(now)[2], b.status(now)[1]);
    }
    #[test]
    fn nat_observed_on_the_wire() {
        for (ip_change, port_change) in [(false, false), (true, false), (false, true), (true, true)]
        {
            let (mut a, mut b) = pair();
            if ip_change {
                a.path.source = 0x0a0a0001;
            }
            if port_change {
                b.path.remote_port = 12345;
            }
            a.run(5, &[], 0).unwrap();
            let init = ike(&mut a, INIT);
            assert_eq!(init[8..16], [0; 8]);
            let items = split(init[16], &init[28..], &[SA, KE, NONCE, NOTIFY, NOTIFY]).unwrap();
            assert_eq!(items[3].len(), 24);
            assert_eq!(read32(&items[3]), 16388);
            assert_eq!(read32(&items[4]), 16389);
            b.run(1, &init, 1).unwrap();
            let needed = u32::from(ip_change || port_change);
            assert_eq!(b.nat(), needed << 9);
            a.run(1, &ike(&mut b, INIT), 2).unwrap();
            assert_eq!(a.nat(), needed << 8);
            b.run(1, &ike(&mut a, AUTH), 3).unwrap();
            a.run(1, &ike(&mut b, AUTH), 4).unwrap();
            assert_eq!(a.nat(), needed * 0x101);
            assert_eq!(b.nat(), needed * 0x202);
            a.run(0, &inner(true, 88), 5).unwrap();
            b.run(2, &esp(&mut a), 6).unwrap();
            assert_eq!(incoming(&mut b), inner(true, 88));
        }
    }
    #[test]
    fn encrypted_datagrams() {
        let (mut a, mut b) = pair();
        a.run(0, &inner(true, 88), 0).unwrap();
        handshake(&mut a, &mut b, 0);
        let packet = esp(&mut a);
        assert_eq!(read32(&packet[4..]), 1);
        assert_eq!(packet.len(), 124);
        assert_eq!(packet.len() % 4, 0);
        b.run(2, &packet, 10).unwrap();
        assert_eq!(incoming(&mut b), inner(true, 88));
        assert_eq!(b.run(2, &packet, 15), Err(Fault::Replay));
        let mut pending = Vec::new();
        for n in 1436..=1446 {
            b.run(0, &inner(false, n), 20).unwrap();
            let out = esp(&mut b);
            assert!(out.len() + 20 <= 1500);
            pending.push((n, out));
        }
        for (n, out) in pending.into_iter().rev() {
            a.run(2, &out, 30).unwrap();
            assert_eq!(incoming(&mut a), inner(false, n));
        }
        assert_eq!(a.status(30)[3], 11);
        assert_eq!(b.status(30)[4], 11);
        assert_eq!(a.run(0, &inner(false, 80), 40), Err(Fault::Selector));
        let saved = a.status(100);
        a.tick(REAUTH + 100).unwrap();
        handshake(&mut a, &mut b, REAUTH + 105);
        assert_ne!(saved[1], a.status(REAUTH + 110)[1]);
        assert_eq!(a.status(REAUTH + 110)[3], 0);
        a.run(0, &inner(true, 96), REAUTH + 120).unwrap();
        b.run(2, &esp(&mut a), REAUTH + 121).unwrap();
        assert_eq!(incoming(&mut b), inner(true, 96));
    }
    #[test]
    fn incompatible_profiles() {
        for mismatch in [true, false] {
            let (mut a, mut b) = pair();
            if mismatch {
                b.psk = Secret::new(random().unwrap())
            } else {
                b.cfg.local[1] -= 5;
            }
            a.run(0, &inner(true, 100), 0).unwrap();
            b.run(1, &ike(&mut a, INIT), 1).unwrap();
            a.run(1, &ike(&mut b, INIT), 2).unwrap();
            let request = ike(&mut a, AUTH);
            assert_eq!(
                b.run(1, &request, 3),
                Err(if mismatch {
                    Fault::Authentication
                } else {
                    Fault::Selector
                })
            );
            assert!(
                b.session.is_none() && a.session.is_none() && a.out.is_empty() && b.out.is_empty()
            );
            for n in [1100, 3100, 7100, 15100] {
                a.tick(n).unwrap();
                assert_eq!(ike(&mut a, AUTH), request);
            }
            assert_eq!(a.tick(23100), Err(Fault::Timeout));
            assert!(a.out.is_empty() && a.queue.is_empty() && a.session.is_none());
        }
    }
    #[test]
    fn simultaneous_start_and_liveness() {
        let (mut a, mut b) = pair();
        a.run(0, &inner(true, 96), 0).unwrap();
        b.run(0, &inner(false, 96), 0).unwrap();
        b.run(1, &ike(&mut a, INIT), 1).unwrap();
        handshake(&mut b, &mut a, 10);
        a.run(2, &esp(&mut b), 20).unwrap();
        b.run(2, &esp(&mut a), 20).unwrap();
        assert_eq!(incoming(&mut a), inner(false, 96));
        assert_eq!(incoming(&mut b), inner(true, 96));
        a.interval = 10000;
        b.interval = 10000;
        a.tick(11000).unwrap();
        b.tick(11000).unwrap();
        let ar = ike(&mut a, INFO);
        let br = ike(&mut b, INFO);
        b.run(1, &ar, 11005).unwrap();
        a.run(1, &br, 11005).unwrap();
        let ac = ike(&mut a, INFO);
        let bc = ike(&mut b, INFO);
        a.run(1, &bc, 11010).unwrap();
        b.run(1, &ac, 11010).unwrap();
        assert!(a.request.is_none() && b.request.is_none());
        b.run(1, &ar, 11015).unwrap();
        assert_eq!(bc, ike(&mut b, INFO));
        a.tick(22000).unwrap();
        assert_eq!(a.status(22000)[0], 4);
        for n in [23000, 25000, 29000, 37000] {
            a.tick(n).unwrap();
        }
        assert_eq!(a.tick(45000), Err(Fault::Timeout));
        assert!(a.session.is_none());
    }
}
