//! C interface for the ARRL logbook signer (works with LoTW; see
//! `include/shackbox_tq8.h` and the `tq8` crate). Integers and pointers
//! only, no float by value. These functions let C name a file's kind, ask
//! whether a `.p12` needs a password, read a certificate's public fields,
//! and seal or open the radio's own key store. Signing a whole log is the
//! Rust `tq8::writer` driven from the host tool; the firmware screens and
//! the signing session are a later (beta.4) piece.
//!
//! Sending the signed log (cloud/b4-log-upload): `sbx_tq8_build_lotw`
//! builds a whole gzip `.tq8` for a batch of contacts that share one
//! certificate, and `sbx_tq8_multipart` / `sbx_tq8_content_type` /
//! `sbx_tq8_upload_reply` wrap the one upload POST and its HTML reply.
//! Nothing here keys or sends: the firmware does the Wi-Fi I/O.

extern crate alloc;

use alloc::boxed::Box;
use core::ffi::c_int;
use core::sync::atomic::{AtomicPtr, Ordering};
use tq8::secret::Secret;

/// Asked by the long sums (a password's rounds), some thirty times a second
/// on the radio: 0 ends them (-18). It is called with the caller's `ctx`; what
/// it is told besides is of no use here (0). May be null.
pub type SbxTq8Go = Option<extern "C" fn(ctx: *mut core::ffi::c_void, done: c_int) -> c_int>;

fn goes_on(go: SbxTq8Go, ctx: *mut core::ffi::c_void) -> bool {
    go.is_none_or(|f| f(ctx, 0) != 0)
}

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
pub unsafe extern "C" fn sbx_tq8_p12_password_state(
    ptr: *const u8,
    len: c_int,
    go: SbxTq8Go,
    ctx: *mut core::ffi::c_void,
) -> c_int {
    let Some(b) = slice(ptr, len) else {
        return -1;
    };
    match tq8::p12::classify_while(b, &|| goes_on(go, ctx)) {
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
    // the issuer common name, so C can say whether it is the ARRL's CA
    // (cert_issuer_is_arrl); a `y` of 0 in a QSO date means "open" (no end
    // or no start: the ARRL QSO-date extensions)
    pub issuer: [u8; 64],
    pub issuer_len: u32,
    pub qso_from_y: u16,
    pub qso_from_m: u8,
    pub qso_from_d: u8,
    pub qso_to_y: u16,
    pub qso_to_m: u8,
    pub qso_to_d: u8,
    // the issuer's organisation: the ARRL stands in it (its common name is
    // the authority's own name)
    pub issuer_org: [u8; 64],
    pub issuer_org_len: u32,
}

/// Where the heap has the one working memory that is in use: a decrypted key
/// is in it. For [`sbx_tq8_scratch_wipe`] alone.
static IN_USE: AtomicPtr<tq8::p12::Scratch> = AtomicPtr::new(core::ptr::null_mut());

/// The working memory for one call, known in [`IN_USE`] while it has anything.
struct Lent(Box<tq8::p12::Scratch>);

impl Lent {
    fn new() -> Self {
        let mut b = Box::new(tq8::p12::Scratch::new());
        IN_USE.store(&mut *b, Ordering::SeqCst);
        Lent(b)
    }
}

impl Drop for Lent {
    fn drop(&mut self) {
        self.0.wipe();
        IN_USE.store(core::ptr::null_mut(), Ordering::SeqCst);
    }
}

/// Overwrite with zeros the working memory of a call that never comes back:
/// its task was suspended for good in the middle, and a decrypted key may be
/// in it. It stays allocated; the heap is not touched and no lock is taken.
/// Returns its size, 0 when no call was in the middle.
///
/// # Safety
/// The task that is in one of the calls above never runs again.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_scratch_wipe() -> c_int {
    let p = IN_USE.swap(core::ptr::null_mut(), Ordering::SeqCst) as *mut u8;
    if p.is_null() {
        return 0;
    }
    let n = core::mem::size_of::<tq8::p12::Scratch>();
    for i in 0..n {
        // SAFETY: `Lent` puts the address of a live box there and takes it away
        // before the box is freed; nobody else runs in it any more, as the
        // caller promises. Zeros are a valid `Scratch`. Volatile: not left out.
        unsafe { core::ptr::write_volatile(p.add(i), 0) };
    }
    n as c_int
}

/// Open a `.p12` with `pass` and fill `out` with the certificate's public
/// fields. 0 on success, or a negative `tq8::Error` code. The private key
/// is not exposed. A 25 kB scratch is taken from the heap for the call.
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
    go: SbxTq8Go,
    ctx: *mut core::ffi::c_void,
) -> c_int {
    let (Some(p), Some(pw)) = (slice(p12, p12_len), slice(pass, pass_len)) else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    let mut scratch = Lent::new();
    let opened = match tq8::p12::open_while(p, pw, &mut scratch.0, &|| goes_on(go, ctx)) {
        Ok(o) => o,
        Err(e) => return e.code(),
    };
    let info = match tq8::cert::parse(opened.cert_der) {
        Ok(i) => i,
        Err(e) => return e.code(),
    };
    // SAFETY: `out` is a valid, writable pointer as the caller promises.
    put_info(&info, unsafe { &mut *out });
    0
}

/// What [`SbxTq8CertInfo`] has room for, of `info`.
fn put_info(info: &tq8::cert::CertInfo, o: &mut SbxTq8CertInfo) {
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
        issuer: [0; 64],
        issuer_len: 0,
        qso_from_y: info.qso_not_before.map(|d| d.y).unwrap_or(0),
        qso_from_m: info.qso_not_before.map(|d| d.m).unwrap_or(0),
        qso_from_d: info.qso_not_before.map(|d| d.d).unwrap_or(0),
        qso_to_y: info.qso_not_after.map(|d| d.y).unwrap_or(0),
        qso_to_m: info.qso_not_after.map(|d| d.m).unwrap_or(0),
        qso_to_d: info.qso_not_after.map(|d| d.d).unwrap_or(0),
        issuer_org: [0; 64],
        issuer_org_len: 0,
    };
    // leave room for a NUL in C
    for (to, len, from) in [
        (&mut o.issuer, &mut o.issuer_len, info.issuer_cn),
        (&mut o.issuer_org, &mut o.issuer_org_len, info.issuer_o),
    ] {
        let n = from.len().min(63);
        if let (Some(dst), Some(src)) = (to.get_mut(..n), from.get(..n)) {
            dst.copy_from_slice(src);
        }
        *len = n as u32;
    }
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
}

/// Fill `out` from a certificate alone (DER, as `sbx_tq8_p12_cert_der` gave
/// it), the same way. 0, or a negative error code.
///
/// # Safety
/// `der` points to its length of readable bytes; `out` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_cert_info_der(
    der: *const u8,
    der_len: c_int,
    out: *mut SbxTq8CertInfo,
) -> c_int {
    let Some(d) = slice(der, der_len) else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    match tq8::cert::parse(d) {
        Ok(info) => {
            // SAFETY: `out` is a valid, writable pointer as the caller promises.
            put_info(&info, unsafe { &mut *out });
            0
        }
        Err(e) => e.code(),
    }
}

/// The certificate (DER) a signed `.tq8` of `sbx_tq8_build_lotw` has in it,
/// into `out`: its length, or a negative error code (also for a file with
/// two, or one that is not as that wrote it). `text` is room for the file
/// without its wrapper.
///
/// # Safety
/// `file`, `text` and `out` point to their stated lengths, apart.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_file_cert(
    file: *const u8,
    file_len: c_int,
    text: *mut u8,
    text_cap: c_int,
    out: *mut u8,
    out_cap: c_int,
) -> c_int {
    let Some(f) = slice(file, file_len) else {
        return -1;
    };
    if text.is_null() || text_cap < 0 || out.is_null() || out_cap < 0 {
        return -1;
    }
    // SAFETY: both have their `_cap` writable bytes and do not overlap, as the
    // caller promises.
    let (t, o) = unsafe {
        (
            core::slice::from_raw_parts_mut(text, text_cap as usize),
            core::slice::from_raw_parts_mut(out, out_cap as usize),
        )
    };
    let got = tq8::gzip::unstore(f, t)
        .and_then(|n| tq8::writer::file_cert(t.get(..n).ok_or(tq8::Error::BadInput)?, o));
    match got {
        Ok(n) => n as c_int,
        Err(e) => e.code(),
    }
}

/// The sealed-file size for a `plain_len`-byte key (see `sbx_tq8_seal`).
/// Copy the public X.509 certificate DER out of a `.p12` opened with
/// `pass`, into `out`. Returns the DER length, or a negative error code.
/// The certificate is not secret (it is the public half), so the DER may be
/// kept unsealed on the card; the sender needs it for the `.tq8` tCERT
/// record (docs/LOGGING_DESIGN.md B4.2).
///
/// # Safety
/// `p12`, `pass` and `out` point to their stated lengths.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_p12_cert_der(
    p12: *const u8,
    p12_len: c_int,
    pass: *const u8,
    pass_len: c_int,
    out: *mut u8,
    out_cap: c_int,
    go: SbxTq8Go,
    ctx: *mut core::ffi::c_void,
) -> c_int {
    let (Some(p), Some(pw)) = (slice(p12, p12_len), slice(pass, pass_len)) else {
        return -1;
    };
    if out.is_null() || out_cap < 0 {
        return -1;
    }
    let mut scratch = Lent::new();
    let opened = match tq8::p12::open_while(p, pw, &mut scratch.0, &|| goes_on(go, ctx)) {
        Ok(o) => o,
        Err(e) => return e.code(),
    };
    let der = opened.cert_der;
    if der.len() > out_cap as usize {
        return tq8::Error::OutputTooSmall.code();
    }
    // SAFETY: `out` has `out_cap` writable bytes and der fits.
    let obuf = unsafe { core::slice::from_raw_parts_mut(out, der.len()) };
    obuf.copy_from_slice(der);
    der.len() as c_int
}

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

/// [`sbx_tq8_seal`], ended by `go` (LOG SEND's logins, whose STOP is looked
/// for in the passphrase's rounds as in every other long sum).
///
/// # Safety
/// `plain`, `pass`, `salt`, `iv` and `out` point to their stated lengths.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_seal_while(
    plain: *const u8,
    plain_len: c_int,
    pass: *const u8,
    pass_len: c_int,
    rounds: u32,
    salt: *const u8,
    iv: *const u8,
    out: *mut u8,
    out_cap: c_int,
    go: SbxTq8Go,
    ctx: *mut core::ffi::c_void,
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
    match tq8::seal::seal_while(pl, &secret, rounds, &salt, &iv, obuf, &|| goes_on(go, ctx)) {
        Ok(n) => n as c_int,
        Err(e) => e.code(),
    }
}

/// Open a `.p12` with its TQSL password `file_pass` and seal the private
/// key under the radio-typed `seal_pass` into `out`, in one call so the
/// plaintext key never crosses to C (B5.4 step 6, B5.7). Returns the sealed
/// length, or a negative `tq8::Error` code. `salt` and `iv` are 16 fresh
/// random bytes. The sealed plaintext is the key's PKCS#8 DER; the signer
/// (cloud/b4-log-upload) opens the seal with `sbx_tq8_open_seal` and parses
/// it back with the `.p12` key reader.
///
/// # Safety
/// `p12`, `file_pass`, `seal_pass`, `salt`, `iv` and `out` point to their
/// stated lengths.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_p12_seal(
    p12: *const u8,
    p12_len: c_int,
    file_pass: *const u8,
    file_pass_len: c_int,
    seal_pass: *const u8,
    seal_pass_len: c_int,
    rounds: u32,
    salt: *const u8,
    iv: *const u8,
    out: *mut u8,
    out_cap: c_int,
    go: SbxTq8Go,
    ctx: *mut core::ffi::c_void,
) -> c_int {
    let (Some(p), Some(fpw), Some(spw)) = (
        slice(p12, p12_len),
        slice(file_pass, file_pass_len),
        slice(seal_pass, seal_pass_len),
    ) else {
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

    let mut scratch = Lent::new();
    let opened = match tq8::p12::open_while(p, fpw, &mut scratch.0, &|| goes_on(go, ctx)) {
        Ok(o) => o,
        Err(e) => {
            scratch.0.wipe();
            return e.code();
        }
    };
    let (secret, _) = Secret::<128>::from_bytes(spw);
    let r = match tq8::seal::seal_while(opened.key_der, &secret, rounds, &salt, &iv, obuf, &|| {
        goes_on(go, ctx)
    }) {
        Ok(n) => n as c_int,
        Err(e) => e.code(),
    };
    scratch.0.wipe(); // the plaintext key's only copy
    r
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
    go: SbxTq8Go,
    ctx: *mut core::ffi::c_void,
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
    match tq8::seal::open_while(sl, &secret, obuf, &|| goes_on(go, ctx)) {
        Ok(n) => n as c_int,
        Err(e) => e.code(),
    }
}

// --- Sending the signed log (cloud/b4-log-upload) --------------------------

/// A string field for [`sbx_tq8_build_lotw`]: `ptr`/`len` bytes, ASCII. An
/// empty field is `ptr` null or `len` 0.
#[repr(C)]
pub struct SbxStr {
    pub ptr: *const u8,
    pub len: c_int,
}

impl SbxStr {
    fn as_str(&self) -> Option<&str> {
        if self.ptr.is_null() || self.len <= 0 {
            return Some("");
        }
        // SAFETY: the caller promises `ptr` points to `len` readable bytes.
        let b = unsafe { core::slice::from_raw_parts(self.ptr, self.len as usize) };
        core::str::from_utf8(b).ok()
    }
}

/// One contact to sign and the station location it was made from, in the
/// signature field order. Mirrors [`tq8::writer::Location`] and
/// [`tq8::writer::Contact`]; empty fields are left out.
#[repr(C)]
pub struct SbxTq8Item {
    // location, in the signature order
    pub au_state: SbxStr,
    pub ca_province: SbxStr,
    pub ca_us_park: SbxStr,
    pub cn_province: SbxStr,
    pub cqz: SbxStr,
    pub dx_us_park: SbxStr,
    pub fi_kunta: SbxStr,
    pub gridsquare: SbxStr,
    pub iota: SbxStr,
    pub ituz: SbxStr,
    pub ja_city_gun_ku: SbxStr,
    pub ja_prefecture: SbxStr,
    pub ru_oblast: SbxStr,
    pub us_county: SbxStr,
    pub us_park: SbxStr,
    pub us_state: SbxStr,
    // contact
    pub call: SbxStr,
    pub band: SbxStr,
    pub band_rx: SbxStr,
    pub freq: SbxStr,
    pub freq_rx: SbxStr,
    pub mode: SbxStr,
    pub prop_mode: SbxStr,
    pub qso_date: SbxStr,
    pub qso_time: SbxStr,
    pub sat_name: SbxStr,
}

impl SbxTq8Item {
    /// The contact as the writer takes it; `None` if a field is not text.
    fn item(&self) -> Option<tq8::writer::Item<'_>> {
        Some(tq8::writer::Item {
            loc: tq8::writer::Location {
                au_state: self.au_state.as_str()?,
                ca_province: self.ca_province.as_str()?,
                ca_us_park: self.ca_us_park.as_str()?,
                cn_province: self.cn_province.as_str()?,
                cqz: self.cqz.as_str()?,
                dx_us_park: self.dx_us_park.as_str()?,
                fi_kunta: self.fi_kunta.as_str()?,
                gridsquare: self.gridsquare.as_str()?,
                iota: self.iota.as_str()?,
                ituz: self.ituz.as_str()?,
                ja_city_gun_ku: self.ja_city_gun_ku.as_str()?,
                ja_prefecture: self.ja_prefecture.as_str()?,
                ru_oblast: self.ru_oblast.as_str()?,
                us_county: self.us_county.as_str()?,
                us_park: self.us_park.as_str()?,
                us_state: self.us_state.as_str()?,
            },
            contact: tq8::writer::Contact {
                call: self.call.as_str()?,
                band: self.band.as_str()?,
                band_rx: self.band_rx.as_str()?,
                freq: self.freq.as_str()?,
                freq_rx: self.freq_rx.as_str()?,
                mode: self.mode.as_str()?,
                prop_mode: self.prop_mode.as_str()?,
                qso_date: self.qso_date.as_str()?,
                qso_time: self.qso_time.as_str()?,
                sat_name: self.sat_name.as_str()?,
            },
        })
    }
}

/// Build one gzip `.tq8` for a batch of contacts that share one
/// certificate, into `out` (docs/LOGGING_DESIGN.md C3). `key_der` is the
/// PKCS#8 private key (from `sbx_tq8_open_seal`); `cert_der` the public
/// certificate. `outcomes` (at least `n_items` long) gets 0 for a signed
/// contact or a negative `tq8::Error` code for one the service's refusals
/// hold (it writes nothing). `go`, if not null, is called before each
/// contact with `ctx` and the number done; 0 stops the file (-18). Returns
/// the number signed (>= 0), the `.tq8` length in `*out_len`, or a negative
/// code for a fatal problem (a key or cert that will not parse, a non-ASCII
/// field, the output too small). No heap: each contact is read as its turn
/// comes.
///
/// # Safety
/// Every pointer points to its stated length; `items` has `n_items`
/// entries; `outcomes` has at least `n_items`; `out` has `out_cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_build_lotw(
    key_der: *const u8,
    key_der_len: c_int,
    cert_der: *const u8,
    cert_der_len: c_int,
    ident: *const u8,
    ident_len: c_int,
    items: *const SbxTq8Item,
    n_items: c_int,
    outcomes: *mut i32,
    out: *mut u8,
    out_cap: c_int,
    out_len: *mut c_int,
    go: SbxTq8Go,
    ctx: *mut core::ffi::c_void,
) -> c_int {
    let (Some(key), Some(cert), Some(id)) = (
        slice(key_der, key_der_len),
        slice(cert_der, cert_der_len),
        slice(ident, ident_len),
    ) else {
        return -1;
    };
    let Ok(ident_s) = core::str::from_utf8(id) else {
        return tq8::Error::BadInput.code();
    };
    if items.is_null() || n_items < 0 || outcomes.is_null() || out.is_null() || out_cap < 0 {
        return -1;
    }
    let n = n_items as usize;
    // SAFETY: the caller promises these lengths.
    let its = unsafe { core::slice::from_raw_parts(items, n) };
    let obuf = unsafe { core::slice::from_raw_parts_mut(out, out_cap as usize) };
    // SAFETY: outcomes has at least n entries.
    let outc = unsafe { core::slice::from_raw_parts_mut(outcomes, n) };

    struct BufSink<'a> {
        buf: &'a mut [u8],
        n: usize,
    }
    impl tq8::Sink for BufSink<'_> {
        fn put(&mut self, data: &[u8]) -> tq8::Result<()> {
            let end = self
                .n
                .checked_add(data.len())
                .ok_or(tq8::Error::OutputTooSmall)?;
            self.buf
                .get_mut(self.n..end)
                .ok_or(tq8::Error::OutputTooSmall)?
                .copy_from_slice(data);
            self.n = end;
            Ok(())
        }
    }
    let mut sink = BufSink { buf: obuf, n: 0 };
    let done = tq8::writer::build_lotw_each(
        key,
        cert,
        ident_s,
        n,
        |i| its.get(i).and_then(SbxTq8Item::item),
        outc,
        &mut sink,
        |i| go.is_none_or(|f| f(ctx, i as c_int) != 0),
    );
    match done {
        Ok(signed) => {
            if !out_len.is_null() {
                // SAFETY: out_len is a writable c_int or null.
                unsafe { *out_len = sink.n as c_int };
            }
            signed as c_int
        }
        Err(e) => e.code(),
    }
}

/// Build the `multipart/form-data` body for the LoTW upload around
/// `content` (the `.tq8` bytes) into `out`. One file part named `upfile`,
/// type `application/octet-stream`, filename `filename`. Returns the body
/// length or a negative code.
///
/// # Safety
/// Every pointer points to its stated length; `out` has `out_cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_multipart(
    boundary: *const u8,
    boundary_len: c_int,
    filename: *const u8,
    filename_len: c_int,
    content: *const u8,
    content_len: c_int,
    out: *mut u8,
    out_cap: c_int,
) -> c_int {
    let (Some(b), Some(fnm), Some(c)) = (
        slice(boundary, boundary_len),
        slice(filename, filename_len),
        slice(content, content_len),
    ) else {
        return -1;
    };
    if out.is_null() || out_cap < 0 {
        return -1;
    }
    let (Ok(bs), Ok(fs)) = (core::str::from_utf8(b), core::str::from_utf8(fnm)) else {
        return tq8::Error::BadInput.code();
    };
    // SAFETY: out has out_cap writable bytes.
    let obuf = unsafe { core::slice::from_raw_parts_mut(out, out_cap as usize) };
    match tq8::http::build(bs, fs, c, obuf) {
        Ok(n) => n as c_int,
        Err(e) => e.code(),
    }
}

/// The `Content-Type` header value for that boundary, into `out`. Length or
/// a negative code.
///
/// # Safety
/// `boundary` and `out` point to their stated lengths.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_content_type(
    boundary: *const u8,
    boundary_len: c_int,
    out: *mut u8,
    out_cap: c_int,
) -> c_int {
    let Some(b) = slice(boundary, boundary_len) else {
        return -1;
    };
    if out.is_null() || out_cap < 0 {
        return -1;
    }
    let Ok(bs) = core::str::from_utf8(b) else {
        return tq8::Error::BadInput.code();
    };
    // SAFETY: out has out_cap writable bytes.
    let obuf = unsafe { core::slice::from_raw_parts_mut(out, out_cap as usize) };
    match tq8::http::content_type(bs, obuf) {
        Ok(n) => n as c_int,
        Err(e) => e.code(),
    }
}

/// Reply codes from [`sbx_tq8_upload_reply`].
pub const SBX_TQ8_UPL_NONE: c_int = 0; // neither comment found
pub const SBX_TQ8_UPL_ACCEPTED: c_int = 1;
pub const SBX_TQ8_UPL_REJECTED: c_int = 2;

/// Read the LoTW HTML reply (B4.2). Returns `SBX_TQ8_UPL_*`, and copies the
/// `.UPLMESSAGE.` text (if any) into `msg` (NUL-ended, truncated to fit),
/// with its byte length in `*msg_len`. -1 for bad args.
///
/// # Safety
/// `html` points to `html_len` bytes; `msg` has `msg_cap` writable bytes;
/// `msg_len` is a writable c_int or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_tq8_upload_reply(
    html: *const u8,
    html_len: c_int,
    msg: *mut u8,
    msg_cap: c_int,
    msg_len: *mut c_int,
) -> c_int {
    let Some(h) = slice(html, html_len) else {
        return -1;
    };
    if msg.is_null() || msg_cap < 1 {
        return -1;
    }
    let reply = tq8::http::parse_reply(h);
    // SAFETY: msg has msg_cap writable bytes (>= 1).
    let mbuf = unsafe { core::slice::from_raw_parts_mut(msg, msg_cap as usize) };
    let mut wrote = 0usize;
    if let Some(m) = reply.message {
        let take = m.len().min(mbuf.len().saturating_sub(1));
        if let (Some(dst), Some(src)) = (mbuf.get_mut(..take), m.get(..take)) {
            dst.copy_from_slice(src);
            wrote = take;
        }
    }
    if let Some(slot) = mbuf.get_mut(wrote) {
        *slot = 0;
    }
    if !msg_len.is_null() {
        // SAFETY: msg_len is a writable c_int.
        unsafe { *msg_len = wrote as c_int };
    }
    match reply.accepted {
        Some(true) => SBX_TQ8_UPL_ACCEPTED,
        Some(false) => SBX_TQ8_UPL_REJECTED,
        None => SBX_TQ8_UPL_NONE,
    }
}

#[cfg(test)]
mod send_tests {
    use super::*;

    const P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_sha256.p12");
    const PASS: &[u8] = b"rhodeisland73";

    fn empty() -> SbxStr {
        SbxStr {
            ptr: core::ptr::null(),
            len: 0,
        }
    }
    fn s(b: &[u8]) -> SbxStr {
        SbxStr {
            ptr: b.as_ptr(),
            len: b.len() as c_int,
        }
    }

    #[test]
    fn build_lotw_ffi_round_trip() {
        // Open the .p12 to the plaintext key DER and the cert DER.
        let mut scratch = tq8::p12::Scratch::new();
        let opened = tq8::p12::open(P12, PASS, &mut scratch).unwrap();
        let key_der = opened.key_der.to_vec();
        let cert_der = opened.cert_der.to_vec();

        let item = SbxTq8Item {
            au_state: empty(),
            ca_province: empty(),
            ca_us_park: empty(),
            cn_province: empty(),
            cqz: s(b"5"),
            dx_us_park: empty(),
            fi_kunta: empty(),
            gridsquare: s(b"FN42"),
            iota: empty(),
            ituz: s(b"8"),
            ja_city_gun_ku: empty(),
            ja_prefecture: empty(),
            ru_oblast: empty(),
            us_county: s(b"Middlesex"),
            us_park: empty(),
            us_state: s(b"MA"),
            call: s(b"Q1XYZ"),
            band: s(b"20M"),
            band_rx: empty(),
            freq: s(b"14.074"),
            freq_rx: empty(),
            mode: s(b"FT8"),
            prop_mode: empty(),
            qso_date: s(b"2026-12-25"),
            qso_time: s(b"18:05:00Z"),
            sat_name: empty(),
        };
        let items = [item];
        let mut outcomes = [1i32; 1];
        let mut out = vec![0u8; 8192];
        let mut out_len: c_int = 0;
        let ident = b"ShackBox ffi test";
        let signed = unsafe {
            sbx_tq8_build_lotw(
                key_der.as_ptr(),
                key_der.len() as c_int,
                cert_der.as_ptr(),
                cert_der.len() as c_int,
                ident.as_ptr(),
                ident.len() as c_int,
                items.as_ptr(),
                1,
                outcomes.as_mut_ptr(),
                out.as_mut_ptr(),
                out.len() as c_int,
                &mut out_len,
                None,
                core::ptr::null_mut(),
            )
        };
        assert_eq!(signed, 1);
        assert_eq!(outcomes[0], 0);
        assert!(out_len > 0);
        // gzip magic 1f 8b.
        assert_eq!(&out[..2], &[0x1f, 0x8b]);

        // the certificate in it, and what it says of itself, as the .p12 did
        let file = &out[..out_len as usize];
        let mut text = vec![0u8; file.len()];
        let mut der = vec![0u8; 2048];
        let cert = |f: &[u8], text: &mut [u8], der: &mut [u8]| unsafe {
            sbx_tq8_file_cert(
                f.as_ptr(),
                f.len() as c_int,
                text.as_mut_ptr(),
                text.len() as c_int,
                der.as_mut_ptr(),
                der.len() as c_int,
            )
        };
        assert_eq!(cert(file, &mut text, &mut der), cert_der.len() as c_int);
        assert_eq!(der[..cert_der.len()], cert_der[..]);
        assert!(cert(&file[..file.len() - 1], &mut text, &mut der) < 0);
        assert!(cert(file, &mut text[..100], &mut der) < 0);
        assert!(cert(file, &mut text, &mut der[..100]) < 0);
        let mut a = std::mem::MaybeUninit::<SbxTq8CertInfo>::zeroed();
        let mut b = std::mem::MaybeUninit::<SbxTq8CertInfo>::zeroed();
        let (a, b) = unsafe {
            assert_eq!(
                sbx_tq8_cert_info_der(cert_der.as_ptr(), cert_der.len() as c_int, a.as_mut_ptr()),
                0
            );
            assert_eq!(
                sbx_tq8_p12_info(
                    P12.as_ptr(),
                    P12.len() as c_int,
                    PASS.as_ptr(),
                    PASS.len() as c_int,
                    b.as_mut_ptr(),
                    None,
                    core::ptr::null_mut(),
                ),
                0
            );
            (a.assume_init(), b.assume_init())
        };
        assert_eq!((a.call, a.call_len, a.dxcc), (b.call, b.call_len, b.dxcc));
        assert_eq!((a.issuer, a.issuer_len), (b.issuer, b.issuer_len));
        assert_eq!(
            (a.issuer_org, a.issuer_org_len),
            (b.issuer_org, b.issuer_org_len)
        );
        assert_eq!(
            (a.serial, a.not_after_y, a.qso_from_y),
            (b.serial, b.not_after_y, b.qso_from_y)
        );
        assert!(a.call_len > 0 && a.issuer_len > 0);
        let mut c = std::mem::MaybeUninit::<SbxTq8CertInfo>::zeroed();
        assert!(unsafe { sbx_tq8_cert_info_der(cert_der.as_ptr(), 40, c.as_mut_ptr()) } < 0);
    }

    #[test]
    fn build_lotw_ffi_holds_bad_call() {
        let mut scratch = tq8::p12::Scratch::new();
        let opened = tq8::p12::open(P12, PASS, &mut scratch).unwrap();
        let item = SbxTq8Item {
            au_state: empty(),
            ca_province: empty(),
            ca_us_park: empty(),
            cn_province: empty(),
            cqz: empty(),
            dx_us_park: empty(),
            fi_kunta: empty(),
            gridsquare: s(b"FN42"),
            iota: empty(),
            ituz: empty(),
            ja_city_gun_ku: empty(),
            ja_prefecture: empty(),
            ru_oblast: empty(),
            us_county: empty(),
            us_park: empty(),
            us_state: empty(),
            call: empty(),
            band: s(b"20M"),
            band_rx: empty(),
            freq: empty(),
            freq_rx: empty(),
            mode: s(b"FT8"),
            prop_mode: empty(),
            qso_date: s(b"2026-12-25"),
            qso_time: s(b"18:05:00Z"),
            sat_name: empty(),
        };
        let items = [item];
        let mut outcomes = [1i32; 1];
        let mut out = vec![0u8; 8192];
        let mut out_len: c_int = 0;
        let signed = unsafe {
            sbx_tq8_build_lotw(
                opened.key_der.as_ptr(),
                opened.key_der.len() as c_int,
                opened.cert_der.as_ptr(),
                opened.cert_der.len() as c_int,
                b"x".as_ptr(),
                1,
                items.as_ptr(),
                1,
                outcomes.as_mut_ptr(),
                out.as_mut_ptr(),
                out.len() as c_int,
                &mut out_len,
                None,
                core::ptr::null_mut(),
            )
        };
        assert_eq!(signed, 0);
        assert!(outcomes[0] < 0);
    }

    #[test]
    fn cert_der_ffi_matches_opened() {
        let mut scratch = tq8::p12::Scratch::new();
        let opened = tq8::p12::open(P12, PASS, &mut scratch).unwrap();
        let want = opened.cert_der.to_vec();
        let mut out = vec![0u8; 4096];
        let n = unsafe {
            sbx_tq8_p12_cert_der(
                P12.as_ptr(),
                P12.len() as c_int,
                PASS.as_ptr(),
                PASS.len() as c_int,
                out.as_mut_ptr(),
                out.len() as c_int,
                None,
                core::ptr::null_mut(),
            )
        };
        assert!(n > 0);
        assert_eq!(&out[..n as usize], &want[..]);
        // a wrong password is an error, nothing copied
        let bad = unsafe {
            sbx_tq8_p12_cert_der(
                P12.as_ptr(),
                P12.len() as c_int,
                b"wrong".as_ptr(),
                5,
                out.as_mut_ptr(),
                out.len() as c_int,
                None,
                core::ptr::null_mut(),
            )
        };
        assert!(bad < 0);
    }

    /// The issuer's organisation and name, and the caller's STOP, through
    /// the C interface.
    #[test]
    fn issuer_and_stop_ffi() {
        const FORM: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_form.p12");
        extern "C" fn stop(ctx: *mut core::ffi::c_void, _: c_int) -> c_int {
            let asked = unsafe { &mut *(ctx as *mut c_int) };
            *asked += 1;
            0
        }
        let mut info = core::mem::MaybeUninit::<SbxTq8CertInfo>::uninit();
        let mut asked: c_int = 0;
        let r = unsafe {
            sbx_tq8_p12_info(
                FORM.as_ptr(),
                FORM.len() as c_int,
                PASS.as_ptr(),
                PASS.len() as c_int,
                info.as_mut_ptr(),
                None,
                core::ptr::null_mut(),
            )
        };
        assert_eq!(r, 0);
        let i = unsafe { info.assume_init() };
        assert_eq!(
            &i.issuer_org[..i.issuer_org_len as usize],
            b"American Radio Relay League"
        );
        assert_eq!(
            &i.issuer[..i.issuer_len as usize],
            b"Made up by ShackBox, of no authority"
        );
        let ctx = &mut asked as *mut c_int as *mut core::ffi::c_void;
        let mut out = vec![0u8; 4096];
        let mut info = core::mem::MaybeUninit::<SbxTq8CertInfo>::uninit();
        let (salt, iv) = ([1u8; 16], [2u8; 16]);
        let (p, pl, w, wl) = (
            FORM.as_ptr(),
            FORM.len() as c_int,
            PASS.as_ptr(),
            PASS.len() as c_int,
        );
        let (o, ol) = (out.as_mut_ptr(), out.len() as c_int);
        let mut sealed = vec![0u8; 4096];
        let n = unsafe {
            sbx_tq8_p12_seal(
                p,
                pl,
                w,
                wl,
                w,
                wl,
                50_000,
                salt.as_ptr(),
                iv.as_ptr(),
                sealed.as_mut_ptr(),
                4096,
                None,
                core::ptr::null_mut(),
            )
        };
        assert!(n > 0);
        for r in unsafe {
            [
                sbx_tq8_p12_password_state(p, pl, Some(stop), ctx),
                sbx_tq8_p12_info(p, pl, w, wl, info.as_mut_ptr(), Some(stop), ctx),
                sbx_tq8_p12_cert_der(p, pl, w, wl, o, ol, Some(stop), ctx),
                sbx_tq8_p12_seal(
                    p,
                    pl,
                    w,
                    wl,
                    w,
                    wl,
                    50_000,
                    salt.as_ptr(),
                    iv.as_ptr(),
                    o,
                    ol,
                    Some(stop),
                    ctx,
                ),
                sbx_tq8_open_seal(sealed.as_ptr(), n, w, wl, o, ol, Some(stop), ctx),
            ]
        } {
            assert_eq!(r, -18);
        }
        assert_eq!(asked, 5);
        assert!(out.iter().all(|&b| b == 0));
    }

    #[test]
    fn multipart_and_reply_ffi() {
        let content = b"TQ8BYTES";
        let mut out = vec![0u8; 256];
        let n = unsafe {
            sbx_tq8_multipart(
                b"abc123".as_ptr(),
                6,
                b"T261226A.TQ8".as_ptr(),
                12,
                content.as_ptr(),
                content.len() as c_int,
                out.as_mut_ptr(),
                out.len() as c_int,
            )
        };
        assert!(n > 0);
        let body = &out[..n as usize];
        assert!(body.windows(6).any(|w| w == b"upfile"));
        assert!(body.windows(content.len()).any(|w| w == content));

        let html = b"<html><!-- .UPL. accepted --><!-- .UPLMESSAGE. 3 QSOs added --></html>";
        let mut msg = vec![0u8; 64];
        let mut mlen: c_int = 0;
        let r = unsafe {
            sbx_tq8_upload_reply(
                html.as_ptr(),
                html.len() as c_int,
                msg.as_mut_ptr(),
                msg.len() as c_int,
                &mut mlen,
            )
        };
        assert_eq!(r, SBX_TQ8_UPL_ACCEPTED);
        assert_eq!(&msg[..mlen as usize], b"3 QSOs added");

        let html2 = b"<!-- .UPL. rejected -->";
        let r2 = unsafe {
            sbx_tq8_upload_reply(
                html2.as_ptr(),
                html2.len() as c_int,
                msg.as_mut_ptr(),
                msg.len() as c_int,
                core::ptr::null_mut(),
            )
        };
        assert_eq!(r2, SBX_TQ8_UPL_REJECTED);
    }
}
