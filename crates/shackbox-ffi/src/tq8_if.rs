//! C interface for the ARRL logbook signer (works with LoTW; see
//! `include/shackbox_tq8.h` and the `tq8` crate). Integers and pointers
//! only, no float by value. These functions let C name a file's kind, ask
//! whether a `.p12` needs a password, read a certificate's public fields,
//! and seal or open the radio's own key store. Signing a whole log is the
//! Rust `tq8::writer` driven from the host tool; the firmware screens and
//! the signing session are a later (beta.4) piece and are not here.

extern crate alloc;

use alloc::boxed::Box;
use core::ffi::c_int;
use tq8::secret::Secret;

/// File-kind codes from [`sbx_tq8_file_kind`].
pub const SBX_TQ8_KIND_P12: c_int = 0;
pub const SBX_TQ8_KIND_TQ6: c_int = 1;
pub const SBX_TQ8_KIND_TQ5: c_int = 2;
pub const SBX_TQ8_KIND_GZIP: c_int = 3;
pub const SBX_TQ8_KIND_PEM: c_int = 4;
pub const SBX_TQ8_KIND_UNKNOWN: c_int = 5;

/// Password-state codes from [`sbx_tq8_p12_password_state`].
pub const SBX_TQ8_PW_NEEDED: c_int = 0;
pub const SBX_TQ8_PW_NONE: c_int = 1;

fn slice<'a>(ptr: *const u8, len: c_int) -> Option<&'a [u8]> {
    if ptr.is_null() || len < 0 {
        return None;
    }
    // SAFETY: the caller promises `ptr` points to `len` readable bytes.
    Some(unsafe { core::slice::from_raw_parts(ptr, len as usize) })
}

/// Name a file by content: one of `SBX_TQ8_KIND_*`, or -1 for bad args.
///
/// # Safety
/// `ptr` points to `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_file_kind(ptr: *const u8, len: c_int) -> c_int {
    let Some(b) = slice(ptr, len) else {
        return -1;
    };
    use tq8::filekind::FileKind::*;
    match tq8::filekind::detect(b) {
        Pkcs12 => SBX_TQ8_KIND_P12,
        TqslCertReply => SBX_TQ8_KIND_TQ6,
        TqslRequest => SBX_TQ8_KIND_TQ5,
        Gzip => SBX_TQ8_KIND_GZIP,
        Pem => SBX_TQ8_KIND_PEM,
        Unknown => SBX_TQ8_KIND_UNKNOWN,
    }
}

/// Does a `.p12` need a password? `SBX_TQ8_PW_NEEDED`, `SBX_TQ8_PW_NONE`,
/// or a negative `tq8::Error` code (e.g. the old format).
///
/// # Safety
/// `ptr` points to `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_p12_password_state(ptr: *const u8, len: c_int) -> c_int {
    let Some(b) = slice(ptr, len) else {
        return -1;
    };
    match tq8::p12::classify(b) {
        Ok(tq8::p12::PwState::NeedPassword) => SBX_TQ8_PW_NEEDED,
        Ok(tq8::p12::PwState::NoPassword) => SBX_TQ8_PW_NONE,
        Err(e) => e.code(),
    }
}

/// A certificate's public fields, filled by [`sbx_tq8_p12_info`].
#[repr(C)]
pub struct SbxTq8CertInfo {
    pub call: [u8; 16],
    pub call_len: u32,
    pub dxcc: i32, // -1 if none
    pub not_before_y: u16,
    pub not_before_m: u8,
    pub not_before_d: u8,
    pub not_after_y: u16,
    pub not_after_m: u8,
    pub not_after_d: u8,
    pub serial: [u8; 32],
    pub serial_len: u32,
}

/// Open a `.p12` with `pass` and fill `out` with the certificate's public
/// fields. 0 on success, or a negative `tq8::Error` code. The private key
/// is not exposed. A 12 kB scratch is taken from the heap for the call.
///
/// # Safety
/// `p12`/`pass` point to their lengths of readable bytes; `out` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_p12_info(
    p12: *const u8,
    p12_len: c_int,
    pass: *const u8,
    pass_len: c_int,
    out: *mut SbxTq8CertInfo,
) -> c_int {
    let (Some(p), Some(pw)) = (slice(p12, p12_len), slice(pass, pass_len)) else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    let mut scratch = Box::new(tq8::p12::Scratch::new());
    let opened = match tq8::p12::open(p, pw, &mut scratch) {
        Ok(o) => o,
        Err(e) => return e.code(),
    };
    let info = match tq8::cert::parse(opened.cert_der) {
        Ok(i) => i,
        Err(e) => return e.code(),
    };
    // SAFETY: `out` is a valid, writable pointer as the caller promises.
    let o = unsafe { &mut *out };
    *o = SbxTq8CertInfo {
        call: [0; 16],
        call_len: 0,
        dxcc: info.dxcc.map(|d| d as i32).unwrap_or(-1),
        not_before_y: info.not_before.y,
        not_before_m: info.not_before.m,
        not_before_d: info.not_before.d,
        not_after_y: info.not_after.y,
        not_after_m: info.not_after.m,
        not_after_d: info.not_after.d,
        serial: [0; 32],
        serial_len: 0,
    };
    if let Some(call) = info.call {
        let n = call.len().min(16);
        if let (Some(dst), Some(src)) = (o.call.get_mut(..n), call.get(..n)) {
            dst.copy_from_slice(src);
        }
        o.call_len = n as u32;
    }
    let n = info.serial.len().min(32);
    if let (Some(dst), Some(src)) = (o.serial.get_mut(..n), info.serial.get(..n)) {
        dst.copy_from_slice(src);
    }
    o.serial_len = n as u32;
    0
}

/// The sealed-file size for a `plain_len`-byte key (see `sbx_tq8_seal`).
#[no_mangle]
pub extern "C" fn sbx_tq8_sealed_len(plain_len: usize) -> usize {
    tq8::seal::sealed_len(plain_len)
}

fn read16(ptr: *const u8) -> Option<[u8; 16]> {
    let s = slice(ptr, 16)?;
    let mut out = [0u8; 16];
    out.copy_from_slice(s);
    Some(out)
}

/// Seal `plain` under `pass` into `out`. Returns the sealed length, or a
/// negative `tq8::Error` code. `salt` and `iv` are 16 fresh random bytes.
///
/// # Safety
/// `plain`, `pass`, `salt`, `iv` and `out` point to their stated lengths.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_seal(
    plain: *const u8,
    plain_len: c_int,
    pass: *const u8,
    pass_len: c_int,
    rounds: u32,
    salt: *const u8,
    iv: *const u8,
    out: *mut u8,
    out_cap: c_int,
) -> c_int {
    let (Some(pl), Some(pw)) = (slice(plain, plain_len), slice(pass, pass_len)) else {
        return -1;
    };
    let (Some(salt), Some(iv)) = (read16(salt), read16(iv)) else {
        return -1;
    };
    if out.is_null() || out_cap < 0 {
        return -1;
    }
    // SAFETY: `out` has `out_cap` writable bytes.
    let obuf = unsafe { core::slice::from_raw_parts_mut(out, out_cap as usize) };
    let (secret, _) = Secret::<128>::from_bytes(pw);
    match tq8::seal::seal(pl, &secret, rounds, &salt, &iv, obuf) {
        Ok(n) => n as c_int,
        Err(e) => e.code(),
    }
}

/// Open a sealed file under `pass` into `out`. Returns the key length, or a
/// negative `tq8::Error` code (a wrong passphrase or damage is one code).
///
/// # Safety
/// `sealed`, `pass` and `out` point to their stated lengths.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_open_seal(
    sealed: *const u8,
    sealed_len: c_int,
    pass: *const u8,
    pass_len: c_int,
    out: *mut u8,
    out_cap: c_int,
) -> c_int {
    let (Some(sl), Some(pw)) = (slice(sealed, sealed_len), slice(pass, pass_len)) else {
        return -1;
    };
    if out.is_null() || out_cap < 0 {
        return -1;
    }
    // SAFETY: `out` has `out_cap` writable bytes.
    let obuf = unsafe { core::slice::from_raw_parts_mut(out, out_cap as usize) };
    let (secret, _) = Secret::<128>::from_bytes(pw);
    match tq8::seal::open(sl, &secret, obuf) {
        Ok(n) => n as c_int,
        Err(e) => e.code(),
    }
}
