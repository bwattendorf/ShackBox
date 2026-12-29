//! C interface for EchoLink (see `include/shackbox_echolink.h`). One contact
//! and one reading of the station list at a time, in static memory; one task
//! calls everything here. The firmware owns the sockets, the clock, the
//! microphone and the loudspeaker. Nothing here keys a radio. Integers and
//! pointers only.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};

use echolink::dir::{self, Entry, Fault, List, Progress, Shown};
use echolink::link::{Link, Phase, Talk, PACKET_SAMPLES};

struct One<T>(UnsafeCell<T>);
// SAFETY: one task calls everything here, never from an interrupt.
unsafe impl<T> Sync for One<T> {}

static LINK: One<Link> = One(UnsafeCell::new(Link::new()));
static LIST: One<List> = One(UnsafeCell::new(List::new()));

/// `f` with the contact.
fn link<R>(f: impl FnOnce(&mut Link) -> R) -> R {
    // SAFETY: one task; `f` never comes back in here.
    f(unsafe { &mut *LINK.0.get() })
}

unsafe fn text<'a>(s: *const c_char) -> &'a [u8] {
    if s.is_null() {
        &[]
    } else {
        unsafe { CStr::from_ptr(s) }.to_bytes()
    }
}

unsafe fn bytes<'a>(p: *const u8, n: u32) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(p, n as usize) }
    }
}

/// The directory's sign-in record; its length, or -1.
///
/// # Safety
/// The texts are NUL-ended; `out` has `size` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_el_login(
    out: *mut u8,
    size: u32,
    call: *const c_char,
    password: *const c_char,
    shown: c_int,
    hh: c_int,
    mm: c_int,
    place: *const c_char,
) -> c_int {
    let shown = match shown {
        0 => Shown::Online,
        1 => Shown::Busy,
        _ => Shown::Off,
    };
    let (Ok(hh), Ok(mm)) = (u8::try_from(hh), u8::try_from(mm)) else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, size as usize) };
    let (call, password, place) = unsafe { (text(call), text(password), text(place)) };
    dir::login(o, call, password, shown, hh, mm, place).map_or(-1, |n| n as c_int)
}

/// The list from its start, looking for `what`.
///
/// # Safety
/// `what` is NUL-ended.
#[no_mangle]
pub unsafe extern "C" fn sbx_el_list_start(what: *const c_char, exact: c_int) {
    let what = unsafe { text(what) };
    // SAFETY: one task.
    unsafe { &mut *LIST.0.get() }.start(what, exact != 0);
}

/// The next bytes of the list: 0 more to come, 1 its end, -1 not a list.
///
/// # Safety
/// `p` points to `n` bytes, `out` to `cap` entries of which `*have` are set.
#[no_mangle]
pub unsafe extern "C" fn sbx_el_list_feed(
    p: *const u8,
    n: u32,
    out: *mut Entry,
    cap: u32,
    have: *mut u32,
) -> c_int {
    if out.is_null() || have.is_null() {
        return -1;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    let mut k = unsafe { *have } as usize;
    // SAFETY: one task.
    let r = unsafe { &mut *LIST.0.get() }.feed(unsafe { bytes(p, n) }, o, &mut k);
    unsafe { *have = k as u32 };
    match r {
        Progress::More => 0,
        Progress::Done => 1,
        Progress::Bad => -1,
    }
}

/// What the list said is wrong: 0 nothing, 1 not signed in, 2 the password.
#[no_mangle]
pub extern "C" fn sbx_el_list_fault() -> c_int {
    // SAFETY: one task.
    match unsafe { &*LIST.0.get() }.fault {
        Fault::None => 0,
        Fault::NotLoggedIn => 1,
        Fault::Password => 2,
    }
}

/// Stations read.
#[no_mangle]
pub extern "C" fn sbx_el_list_stations() -> u32 {
    // SAFETY: one task.
    unsafe { &*LIST.0.get() }.stations
}

/// Call the station the socket goes to.
///
/// # Safety
/// The texts are NUL-ended.
#[no_mangle]
pub unsafe extern "C" fn sbx_el_start(call: *const c_char, name: *const c_char, now_ms: u32) {
    let (call, name) = unsafe { (text(call), text(name)) };
    link(|l| l.start(call, name, now_ms));
}

/// End it.
#[no_mangle]
pub extern "C" fn sbx_el_stop() {
    link(|l| l.stop());
}

/// A datagram from the control port.
///
/// # Safety
/// `p` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_el_control(p: *const u8, n: u32, now_ms: u32) {
    let p = unsafe { bytes(p, n) };
    link(|l| l.control(p, now_ms));
}

/// A datagram from the sound port; its samples (640) or 0.
///
/// # Safety
/// `p` points to `n` bytes, `pcm` to 640 writable samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_el_sound(p: *const u8, n: u32, now_ms: u32, pcm: *mut i16) -> c_int {
    if pcm.is_null() {
        return 0;
    }
    let (p, pcm) = unsafe { (bytes(p, n), &mut *(pcm as *mut [i16; PACKET_SAMPLES])) };
    link(|l| l.sound(p, now_ms, pcm)) as c_int
}

/// The time passing.
#[no_mangle]
pub extern "C" fn sbx_el_tick(now_ms: u32) {
    link(|l| l.tick(now_ms));
}

/// The PTT: 1 if a talk is on.
#[no_mangle]
pub extern "C" fn sbx_el_ptt(down: c_int, now_ms: u32) -> c_int {
    link(|l| {
        if down == 0 {
            l.let_go(Talk::Ok);
            return 0;
        }
        l.press(now_ms) as c_int
    })
}

/// 20 ms of the operator's voice.
///
/// # Safety
/// `pcm` points to 160 samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_el_voice(pcm: *const i16, now_ms: u32) {
    if !pcm.is_null() {
        let pcm = unsafe { &*(pcm as *const [i16; 160]) };
        link(|l| l.voice(pcm, now_ms));
    }
}

/// A line of chat: 1 if it goes.
///
/// # Safety
/// `line` is NUL-ended.
#[no_mangle]
pub unsafe extern "C" fn sbx_el_chat(line: *const c_char) -> c_int {
    let line = unsafe { text(line) };
    link(|l| l.chat(line)) as c_int
}

/// The next datagram to send: its length and `*port`, or 0.
///
/// # Safety
/// `out` has `size` writable bytes; `port` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_el_take(out: *mut u8, size: u32, port: *mut u16) -> c_int {
    if out.is_null() || port.is_null() {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, size as usize) };
    match link(|l| l.take(o)) {
        Some((p, n)) => {
            unsafe { *port = p };
            n as c_int
        }
        None => 0,
    }
}

/// What the page shows of the contact.
#[repr(C)]
pub struct SbxElStatus {
    phase: u8,
    end: u8,
    talking: u8,
    why: u8,
    hearing: u8,
    other_codec: u8,
    zero: [u8; 2],
    heard: u32,
    sent: u32,
    texts: u32,
    who: [u8; 16],
    name: [u8; 32],
    text: [u8; 256],
}

/// The contact as it is now.
///
/// # Safety
/// `s` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_el_status(s: *mut SbxElStatus) {
    if s.is_null() {
        return;
    }
    let s = unsafe { &mut *s };
    link(|l| {
        s.phase = l.phase as u8;
        s.end = l.end as u8;
        s.talking = l.talking as u8;
        s.why = l.why as u8;
        s.hearing = l.hearing() as u8;
        s.other_codec = (l.phase == Phase::Up && l.other_codec != 0) as u8;
        s.zero = [0; 2];
        s.heard = l.heard;
        s.sent = l.sent;
        s.texts = l.texts;
        s.who = l.who;
        s.name = l.name;
        s.text = l.text;
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sizes_as_the_header_says() {
        assert_eq!(core::mem::size_of::<Entry>(), 56);
        assert_eq!(core::mem::size_of::<SbxElStatus>(), 324);
    }
}
