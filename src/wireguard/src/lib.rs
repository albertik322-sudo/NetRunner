//! C ABI for BoringTun in an isolated, virtual-time network.
//! No TUN device, OS sockets, filesystem access or real VPN credentials.
mod ipsec;
mod release;
mod secure;
mod wlan;
use boringtun::{
    noise::{Tunn, TunnResult},
    x25519::{PublicKey, StaticSecret},
};
use mock_instant::MockClock;
use rand_core::OsRng;
use std::{
    panic::{catch_unwind, AssertUnwindSafe},
    ptr, slice,
    time::Duration,
};

pub struct Identity {
    key: StaticSecret,
    public: PublicKey,
}

pub struct Endpoint {
    tunnel: Tunn,
    last_time: u64,
    failed: bool,
}

#[no_mangle]
pub extern "C" fn ntwg_identity() -> *mut Identity {
    catch_unwind(|| {
        let key = StaticSecret::random_from_rng(OsRng);
        let public = PublicKey::from(&key);
        Box::into_raw(Box::new(Identity { key, public }))
    })
    .unwrap_or(ptr::null_mut())
}

/// # Safety
/// Caller owns a valid identity returned by ntwg_identity. No other references.
#[no_mangle]
pub unsafe extern "C" fn ntwg_free_identity(p: *mut Identity) {
    if !p.is_null() {
        drop(Box::from_raw(p));
    }
}

/// Short, display-only prefix of a generated test public key.
/// # Safety
/// p must reference a live identity or be null.
#[no_mangle]
pub unsafe extern "C" fn ntwg_tag(p: *const Identity) -> u32 {
    p.as_ref().map_or(0, |id| {
        let mut bytes = [0; 4];
        bytes.copy_from_slice(&id.public.as_bytes()[..4]);
        u32::from_be_bytes(bytes)
    })
}

/// # Safety
/// Both identities must remain valid during this call. Neither is retained.
#[no_mangle]
pub unsafe extern "C" fn ntwg_create(
    local: *const Identity,
    remote: *const Identity,
    keepalive: u16,
    index: u32,
    now: u64,
) -> *mut Endpoint {
    let (Some(a), Some(b)) = (local.as_ref(), remote.as_ref()) else {
        return ptr::null_mut();
    };
    if ptr::eq(local, remote) || index >= 1 << 24 {
        return ptr::null_mut();
    }
    catch_unwind(AssertUnwindSafe(|| {
        MockClock::set_time(Duration::from_nanos(now));
        let tunnel = Tunn::new(
            a.key.clone(),
            b.public,
            None,
            (keepalive != 0).then_some(keepalive),
            index,
            None,
        );
        Box::into_raw(Box::new(Endpoint {
            tunnel,
            last_time: now,
            failed: false,
        }))
    }))
    .unwrap_or(ptr::null_mut())
}

/// # Safety
/// p is either null or uniquely owned. Called once per successful ntwg_create.
#[no_mangle]
pub unsafe extern "C" fn ntwg_destroy(p: *mut Endpoint) {
    if !p.is_null() {
        drop(Box::from_raw(p));
    }
}

/// Returns 0 (nothing), 1 (send UDP), 2 (deliver IPv4), -1 (dropped), -2 (invalid).
/// # Safety
/// p points to a live, exclusively borrowed endpoint. src[0..len], dst[0..capacity],
/// written and age_ns are valid, non-overlapping buffers for the duration of this call.
#[no_mangle]
pub unsafe extern "C" fn ntwg_event(
    p: *mut Endpoint,
    now: u64,
    op: u32,
    src: *const u8,
    len: usize,
    dst: *mut u8,
    capacity: usize,
    written: *mut usize,
    age_ns: *mut u64,
) -> i32 {
    let Some(state) = p.as_mut() else { return -2 };
    if state.failed
        || now < state.last_time
        || capacity != 4096
        || len > 2048
        || dst.is_null()
        || written.is_null()
        || age_ns.is_null()
        || (len != 0 && src.is_null())
    {
        return -2;
    }
    *written = 0;
    *age_ns = u64::MAX;
    let input = if len == 0 {
        &[]
    } else {
        slice::from_raw_parts(src, len)
    };
    let output = slice::from_raw_parts_mut(dst, capacity);
    let status = catch_unwind(AssertUnwindSafe(|| {
        // The clock is thread-local. Reset it on *every* call, since an editor
        // preview and a saved topology may have different virtual clocks.
        state.last_time = now;
        MockClock::set_time(Duration::from_nanos(now));
        let result = match op {
            0 if len >= 20 => state.tunnel.encapsulate(input, output),
            1 => state.tunnel.decapsulate(None, input, output),
            2 if len == 0 => state.tunnel.update_timers(output),
            3 if len == 0 => state.tunnel.format_handshake_initiation(output, false),
            _ => return -2,
        };
        let code = match result {
            TunnResult::Done => 0,
            TunnResult::WriteToNetwork(buf) => {
                *written = buf.len();
                1
            }
            TunnResult::WriteToTunnelV4(buf, _) => {
                *written = buf.len();
                2
            }
            TunnResult::WriteToTunnelV6(..) | TunnResult::Err(_) => -1,
        };
        if let Some(age) = state.tunnel.time_since_last_handshake() {
            *age_ns = age.as_nanos().min(u64::MAX as u128) as u64;
        }
        code
    }));
    status.unwrap_or_else(|_| {
        state.failed = true;
        -2
    })
}
