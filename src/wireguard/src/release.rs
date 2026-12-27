//! Ed25519 verification for signed release metadata, separate from simulated networks.
use ring::signature::{UnparsedPublicKey, ED25519};
use std::slice;

/// # Safety
/// Caller provides a 32-byte public key, a 64-byte signature and len bytes of data.
#[no_mangle]
pub unsafe extern "C" fn nt_verify_release(
    public_key: *const u8,
    signature: *const u8,
    data: *const u8,
    len: usize,
) -> i32 {
    if public_key.is_null() || signature.is_null() || data.is_null() || len == 0 || len > 16 * 1024
    {
        return 0;
    }
    let key = UnparsedPublicKey::new(&ED25519, slice::from_raw_parts(public_key, 32));
    i32::from(
        key.verify(
            slice::from_raw_parts(data, len),
            slice::from_raw_parts(signature, 64),
        )
        .is_ok(),
    )
}
