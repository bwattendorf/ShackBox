//! C interface for the web page PTT gate (see `include/shackbox_webptt.h`).
//!
//! The web server passes the page's challenge requests, login responses
//! and commands through; `sbx_webptt_ptt` says whether the page asks for
//! transmit now. The transmit code must still check the transmit switch,
//! power cap, SWR trip and watchdog. Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use webptt::{command_mac, key_from_password, login_response, Gate, Op, Refused};

struct Global(UnsafeCell<Gate>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(Gate::new(None, 1000, 180_000, 60_000)));

pub(crate) fn st() -> &'static mut Gate {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn code(r: Refused) -> c_int {
    match r {
        Refused::NoPassword => -1,
        Refused::LockedOut => -2,
        Refused::NoChallenge => -3,
        Refused::Wrong => -4,
        Refused::NotLoggedIn => -5,
        Refused::OldCounter => -6,
        Refused::BadOp => -7,
    }
}

/// # Safety
/// `p` is NULL or points to `N` bytes.
unsafe fn arr<const N: usize>(p: *const u8) -> Option<[u8; N]> {
    if p.is_null() {
        return None;
    }
    let mut a = [0u8; N];
    // SAFETY: `p` points to `N` bytes.
    a.copy_from_slice(unsafe { core::slice::from_raw_parts(p, N) });
    Some(a)
}

/// # Safety
/// `p` is NULL or points to `N` writable bytes.
unsafe fn put<const N: usize>(p: *mut u8, v: &[u8; N]) -> bool {
    if p.is_null() {
        return false;
    }
    // SAFETY: `p` points to `N` bytes.
    unsafe { core::slice::from_raw_parts_mut(p, N) }.copy_from_slice(v);
    true
}

/// Start the gate with the password key (32 bytes, or NULL: no password,
/// the page can never transmit), the heartbeat (200..10000 ms), the
/// longest key-down (1000..600000 ms) and the lockout after five wrong
/// logins (ms). Everyone is logged out.
///
/// # Safety
/// `key` is NULL or points to 32 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_webptt_init(
    key: *const u8,
    heartbeat_ms: u32,
    max_key_ms: u32,
    lockout_ms: u32,
) {
    // SAFETY: as documented.
    let k = unsafe { arr::<32>(key) };
    *st() = Gate::new(k, heartbeat_ms, max_key_ms, lockout_ms);
}

/// The key to keep in the settings for a password and a 16-byte random
/// salt (keep the salt too; never store the password). 0, or -8.
///
/// # Safety
/// `salt` points to 16 bytes, `password` is NUL-terminated, `key_out`
/// points to 32 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_webptt_key_from_password(
    salt: *const u8,
    password: *const c_char,
    key_out: *mut u8,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { arr::<16>(salt) }) else {
        return -8;
    };
    if password.is_null() {
        return -8;
    }
    // SAFETY: NUL-terminated.
    let p = unsafe { CStr::from_ptr(password) }.to_bytes();
    // SAFETY: `key_out` points to 32 bytes.
    if unsafe { put(key_out, &key_from_password(&s, p)) } {
        0
    } else {
        -8
    }
}

/// Start a login: `random` is 16 bytes from the radio's random source;
/// the challenge for the page goes to `out` (16 bytes). 0, or -1 no
/// password, -2 locked out, -8.
///
/// # Safety
/// `random` and `out` point to 16 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_webptt_challenge(
    now_ms: u32,
    random: *const u8,
    out: *mut u8,
) -> c_int {
    // SAFETY: as documented.
    let Some(r) = (unsafe { arr::<16>(random) }) else {
        return -8;
    };
    match st().challenge(now_ms, r) {
        // SAFETY: `out` points to 16 bytes.
        Ok(c) => {
            if unsafe { put(out, &c) } {
                0
            } else {
                -8
            }
        }
        Err(e) => code(e),
    }
}

/// The page's login response (32 bytes). 0, or -1, -2, -3 no challenge,
/// -4 wrong, -8.
///
/// # Safety
/// `response` points to 32 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_webptt_login(now_ms: u32, response: *const u8) -> c_int {
    // SAFETY: as documented.
    let Some(r) = (unsafe { arr::<32>(response) }) else {
        return -8;
    };
    st().login(now_ms, &r).map_or_else(code, |()| 0)
}

/// A command from the page: counter, op (0 keep-alive, 1 PTT on, 2 PTT
/// off, 3 log out) and its 16-byte MAC. 0, or -4 wrong MAC, -5 not
/// logged in, -6 old counter, -7 bad op, -8.
///
/// # Safety
/// `mac` points to 16 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_webptt_command(
    now_ms: u32,
    counter: u32,
    op: c_int,
    mac: *const u8,
) -> c_int {
    // SAFETY: as documented.
    let Some(m) = (unsafe { arr::<16>(mac) }) else {
        return -8;
    };
    let Ok(op) = u8::try_from(op) else { return -7 };
    st().command(now_ms, counter, op, &m)
        .map_or_else(code, |()| 0)
}

/// 1 while the page asks for transmit (call every few ms); 0 otherwise.
#[no_mangle]
pub extern "C" fn sbx_webptt_ptt(now_ms: u32) -> c_int {
    st().ptt(now_ms) as c_int
}

/// 1 while a page is logged in.
#[no_mangle]
pub extern "C" fn sbx_webptt_logged_in() -> c_int {
    st().logged_in() as c_int
}

/// The page side's arithmetic, for tests and tools: the login response
/// for a key and challenge (32 bytes out). 0, or -8.
///
/// # Safety
/// `key` 32 bytes, `challenge` 16, `out` 32.
#[no_mangle]
pub unsafe extern "C" fn sbx_webptt_login_response(
    key: *const u8,
    challenge: *const u8,
    out: *mut u8,
) -> c_int {
    // SAFETY: as documented.
    let (Some(k), Some(c)) = (unsafe { arr::<32>(key) }, unsafe { arr::<16>(challenge) }) else {
        return -8;
    };
    // SAFETY: `out` points to 32 bytes.
    if unsafe { put(out, &login_response(&k, &c)) } {
        0
    } else {
        -8
    }
}

/// The page side's arithmetic: a command's MAC (16 bytes out). 0, -7, -8.
///
/// # Safety
/// `key` 32 bytes, `challenge` 16, `out` 16.
#[no_mangle]
pub unsafe extern "C" fn sbx_webptt_command_mac(
    key: *const u8,
    challenge: *const u8,
    counter: u32,
    op: c_int,
    out: *mut u8,
) -> c_int {
    // SAFETY: as documented.
    let (Some(k), Some(c)) = (unsafe { arr::<32>(key) }, unsafe { arr::<16>(challenge) }) else {
        return -8;
    };
    let Some(op) = u8::try_from(op).ok().and_then(Op::from_code) else {
        return -7;
    };
    // SAFETY: `out` points to 16 bytes.
    if unsafe { put(out, &command_mac(&k, &c, counter, op)) } {
        0
    } else {
        -8
    }
}
