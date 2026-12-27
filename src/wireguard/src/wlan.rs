//! Authentication of two virtual radios. No system Wi-Fi hardware is used.
//! Only the protocol outcome and public frame lengths cross the FFI boundary.
use hkdf::Hkdf;
use p256::ecdh::EphemeralSecret;
use rand_core::{OsRng, RngCore};
use sha2::Sha256;
use std::{panic::catch_unwind, slice};
use subtle::ConstantTimeEq;
use wpa_core::{EntropyError, Mode, PweMethod, Sae, SaeStatus};
use zeroize::Zeroizing;

fn sae(ap: [u8; 6], sta: [u8; 6], ssid: &[u8], server: &[u8], client: &[u8]) -> Option<[u16; 4]> {
    let ie = Mode::Wpa3(PweMethod::Direct).station_ie();
    let extension = [244, 1, 0x20]; // SAE H2E
    let mut random = |out: &mut [u8; 32]| OsRng.try_fill_bytes(out).map_err(|_| EntropyError);
    let mut client = Sae::new(sta, ap, ssid, client, ie, Some(&extension), &mut random).ok()?;
    let mut server = Sae::new(ap, sta, ssid, server, ie, Some(&extension), &mut random).ok()?;
    let first = client.initiate_sae();
    let start = first.frames().first()?.as_rx();
    let offer = server.handle_frame(sta, start);
    let answer = offer.frames().first()?.as_rx();
    let proof = client.handle_frame(ap, answer);
    let station_confirm = proof.frames().first()?.as_rx();
    let ap_confirm = offer.frames().get(1)?.as_rx();
    let accepted = server.handle_frame(sta, station_confirm).status == SaeStatus::Accepted
        && client.handle_frame(ap, ap_confirm).status == SaeStatus::Accepted;
    if !accepted {
        return None;
    }
    client.take_association()?;
    server.take_association()?;
    Some([
        start.body.len() as u16,
        answer.body.len() as u16,
        station_confirm.body.len() as u16,
        ap_confirm.body.len() as u16,
    ])
}

// RFC 8110, group 19. The parties independently compute the same PMK.
// This verification is local to the simulator. The session keys aren't saved.
fn owe() -> Option<[u16; 4]> {
    let client = EphemeralSecret::random(&mut OsRng);
    let server = EphemeralSecret::random(&mut OsRng);
    let a = server.public_key();
    let c = client.public_key();
    let mut context = [0u8; 66];
    context[..32].copy_from_slice(&c.to_sec1_bytes()[1..33]);
    context[32..64].copy_from_slice(&a.to_sec1_bytes()[1..33]);
    context[64..].copy_from_slice(&19u16.to_le_bytes());
    let derive = |shared: p256::ecdh::SharedSecret| {
        let mut key = Zeroizing::new([0u8; 32]);
        let kdf = Hkdf::<Sha256>::new(Some(&context), shared.raw_secret_bytes().as_slice());
        kdf.expand(b"OWE Key Generation", &mut *key).ok()?;
        Some(key)
    };
    let k1 = derive(client.diffie_hellman(&a))?;
    let k2 = derive(server.diffie_hellman(&c))?;
    if bool::from(k1.ct_eq(&*k2)) {
        Some([37, 37, 0, 0])
    } else {
        None
    }
}

/// # Safety
/// Caller supplies 6-byte MACs, valid input spans and four writable u16 values.
#[no_mangle]
pub unsafe extern "C" fn nt_wlan_auth(
    mode: u32,
    ap: *const u8,
    sta: *const u8,
    ssid: *const u8,
    ssid_len: usize,
    a: *const u8,
    a_len: usize,
    b: *const u8,
    b_len: usize,
    report: *mut u16,
) -> i32 {
    if report.is_null()
        || ap.is_null()
        || sta.is_null()
        || ssid.is_null()
        || ssid_len == 0
        || ssid_len > 32
        || a_len > 63
        || b_len > 63
    {
        return 0;
    }
    let result = catch_unwind(|| {
        if mode == 1 {
            return owe();
        }
        if mode != 2 || a.is_null() || b.is_null() || a_len == 0 || b_len == 0 {
            return None;
        }
        sae(
            *(ap as *const [u8; 6]),
            *(sta as *const [u8; 6]),
            slice::from_raw_parts(ssid, ssid_len),
            slice::from_raw_parts(a, a_len),
            slice::from_raw_parts(b, b_len),
        )
    });
    if let Ok(Some(stats)) = result {
        std::ptr::copy_nonoverlapping(stats.as_ptr(), report, stats.len());
        1
    } else {
        0
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn local_association() {
        let check = |secret: &[u8]| {
            sae(
                [2, 0, 0, 0, 1, 1],
                [2, 0, 0, 0, 2, 1],
                b"Classroom",
                b"example-123",
                secret,
            )
        };
        let sizes = check(b"example-123").unwrap();
        assert_eq!(sizes[0], sizes[1]);
        assert!(sizes[0] > 64 && sizes[2] > 20);
        assert!(check(b"different-key").is_none());
        assert_eq!(owe(), Some([37, 37, 0, 0]));
    }
}
