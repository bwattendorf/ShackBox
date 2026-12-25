//! C interface for APRS messages (see `include/shackbox_aprsmsg.h`).
//!
//! One message box, a static used from the APRS task only. Nothing here
//! transmits: `sbx_aprs_msg_tick` hands the firmware the next info field
//! that is due; the firmware asks its transmit guard, queues it with
//! `sbx_aprs_send_info` if allowed, and reports `sbx_aprs_msg_sent` or
//! `sbx_aprs_msg_refused`. Integers and pointers only.

use aprs::msgbox::{Call, Config, MsgBox, OutKind, OutState, PostKind, Rx, SendError, Text, Token};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};

struct Global(UnsafeCell<MsgBox>);
// One task only.
unsafe impl Sync for Global {}

static MB: Global = Global(UnsafeCell::new(MsgBox::new()));

fn mb() -> &'static mut MsgBox {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *MB.0.get() }
}

/// # Safety
/// `p` is NULL or a NUL-terminated string.
unsafe fn bytes<'a>(p: *const c_char) -> Option<&'a [u8]> {
    if p.is_null() {
        return None;
    }
    Some(unsafe { CStr::from_ptr(p) }.to_bytes())
}

/// # Safety
/// `p` points to `n` bytes (or is NULL).
unsafe fn slice<'a>(p: *const u8, n: c_int) -> Option<&'a [u8]> {
    if p.is_null() || n < 0 {
        return None;
    }
    Some(unsafe { core::slice::from_raw_parts(p, n as usize) })
}

fn copy_z(dst: &mut [c_char], src: &[u8]) {
    let n = src.len().min(dst.len().saturating_sub(1));
    for (d, &s) in dst.iter_mut().zip(src.iter().take(n)) {
        *d = s as c_char;
    }
    if let Some(z) = dst.get_mut(n) {
        *z = 0;
    }
}

fn send_result(r: Result<usize, SendError>) -> c_int {
    match r {
        Ok(slot) => slot as c_int,
        Err(SendError::Build(_)) => -1,
        Err(SendError::Full) => -2,
    }
}

/// Start over (empty boxes, default timing) for station `call`. 0, or -1
/// if `call` is not 1..9 printable characters.
///
/// # Safety
/// `call` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_init(call: *const c_char) -> c_int {
    let Some(c) = (unsafe { bytes(call) }) else {
        return -1;
    };
    if Call::new(c).is_none() {
        return -1;
    }
    let b = mb();
    *b = MsgBox::new();
    if b.set_call(c) {
        0
    } else {
        -1
    }
}

/// Change our call, keeping the boxes. 0 or -1.
///
/// # Safety
/// `call` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_set_call(call: *const c_char) -> c_int {
    match unsafe { bytes(call) } {
        Some(c) if mb().set_call(c) => 0,
        _ => -1,
    }
}

/// Message timing: first retry, retry cap and dedup window in ms, sends
/// before giving up, reply-acks on (1) or off (0). 0, or -1 (refused,
/// nothing changed) outside the documented limits.
#[no_mangle]
pub extern "C" fn sbx_aprs_msg_set_timing(
    retry_first_ms: u32,
    retry_cap_ms: u32,
    max_tries: c_int,
    dedup_ms: u32,
    reply_acks: c_int,
) -> c_int {
    let Ok(tries) = u8::try_from(max_tries) else {
        return -1;
    };
    let cfg = Config {
        retry_first_ms,
        retry_cap_ms,
        max_tries: tries,
        dedup_window_ms: dedup_ms,
        reply_acks: reply_acks != 0,
        ..*mb().config()
    };
    if mb().set_config(cfg) {
        0
    } else {
        -1
    }
}

/// Where message numbers continue (1..1295), e.g. from the card after a
/// restart. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_aprs_msg_set_next_number(n: c_int) -> c_int {
    match u16::try_from(n) {
        Ok(n) if mb().set_next_number(n) => 0,
        _ => -1,
    }
}

/// The last message number given out (0 none yet), to keep on the card.
#[no_mangle]
pub extern "C" fn sbx_aprs_msg_last_number() -> c_int {
    c_int::from(mb().last_number())
}

/// Queue a numbered message. Returns its outbox slot, -1 for bad input
/// (addressee, empty, over 67, '|' '~' '{'), -2 if the outbox is full.
///
/// # Safety
/// `to` and `text` are NUL-terminated strings.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_send(
    to: *const c_char,
    text: *const c_char,
    now_ms: u32,
) -> c_int {
    let (Some(to), Some(text)) = (unsafe { bytes(to) }, unsafe { bytes(text) }) else {
        return -1;
    };
    send_result(mb().send(to, text, now_ms))
}

/// Queue a bulletin: `line` '0'..'9', `group` NULL/"" or up to 5
/// letters/digits. Slot, -1 or -2.
///
/// # Safety
/// `group` is NULL or a NUL-terminated string; `text` is one.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_bulletin(
    line: c_char,
    group: *const c_char,
    text: *const c_char,
    now_ms: u32,
) -> c_int {
    let group = unsafe { bytes(group) }.unwrap_or(&[]);
    let Some(text) = (unsafe { bytes(text) }) else {
        return -1;
    };
    send_result(mb().bulletin(line as u8, group, text, now_ms))
}

/// Queue an announcement: `letter` 'A'..'Z'. Slot, -1 or -2.
///
/// # Safety
/// `text` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_announce(
    letter: c_char,
    text: *const c_char,
    now_ms: u32,
) -> c_int {
    let Some(text) = (unsafe { bytes(text) }) else {
        return -1;
    };
    send_result(mb().announce(letter as u8, text, now_ms))
}

fn rx_code(r: Rx, slot: *mut c_int) -> c_int {
    let (code, s) = match r {
        Rx::Ignored => (0, -1),
        Rx::NotForUs => (1, -1),
        Rx::New { slot } => (2, slot as c_int),
        Rx::Duplicate => (3, -1),
        Rx::Refused => (4, -1),
        Rx::Acked { slot } => (5, slot as c_int),
        Rx::Rejected { slot } => (6, slot as c_int),
        Rx::StaleAck => (7, -1),
        Rx::Post { slot } => (8, slot as c_int),
        Rx::PostRepeat => (9, -1),
        Rx::Telemetry => (10, -1),
    };
    if !slot.is_null() {
        // SAFETY: the caller gave a valid int pointer or NULL.
        unsafe { *slot = s };
    }
    code
}

/// A packet heard: sender `src` ("N0CALL-7"), APRS info field. Returns an
/// SBX_APRS_MSG_RX_* code; `slot` (may be NULL) gets the inbox, outbox or
/// board slot it concerns, or -1.
///
/// # Safety
/// `src` is a NUL-terminated string, `info` points to `len` bytes, `slot`
/// is NULL or valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_rx(
    src: *const c_char,
    info: *const u8,
    len: c_int,
    now_ms: u32,
    slot: *mut c_int,
) -> c_int {
    let r = match (unsafe { bytes(src) }, unsafe { slice(info, len) }) {
        (Some(s), Some(i)) => mb().receive(s, i, now_ms),
        _ => Rx::Ignored,
    };
    rx_code(r, slot)
}

/// The same from TNC2 text ("SRC>DST,DIGI*:info", as `sbx_aprs_on_frame`
/// gives it).
///
/// # Safety
/// `tnc2` points to `len` bytes; `slot` is NULL or valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_rx_tnc2(
    tnc2: *const c_char,
    len: c_int,
    now_ms: u32,
    slot: *mut c_int,
) -> c_int {
    let r = (|| {
        let t = unsafe { slice(tnc2.cast::<u8>(), len) }?;
        let gt = t.iter().position(|&c| c == b'>')?;
        let colon = t.iter().position(|&c| c == b':')?;
        if colon < gt {
            return None;
        }
        Some(mb().receive(t.get(..gt)?, t.get(colon + 1..)?, now_ms))
    })()
    .unwrap_or(Rx::Ignored);
    rx_code(r, slot)
}

/// The next info field due at `now_ms`, copied to `out` (not
/// NUL-terminated). Returns its length, 0 if nothing is due, -1 if `cap`
/// is too small (nothing taken). `token` names it for sent/refused.
///
/// # Safety
/// `out` points to `cap` bytes; `token` is valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_tick(
    now_ms: u32,
    out: *mut u8,
    cap: c_int,
    token: *mut u32,
) -> c_int {
    if out.is_null() || token.is_null() || cap < 0 {
        return -1;
    }
    let Some(f) = mb().tick(now_ms) else {
        return 0;
    };
    let b = f.bytes();
    if b.len() > cap as usize {
        return -1;
    }
    // SAFETY: `out` has `cap` bytes, and b.len() <= cap.
    let dst = unsafe { core::slice::from_raw_parts_mut(out, b.len()) };
    dst.copy_from_slice(b);
    // SAFETY: valid pointer (checked non-null).
    unsafe { *token = f.token.0 };
    b.len() as c_int
}

/// The frame for `token` went out. 1, or 0 for a stale token.
#[no_mangle]
pub extern "C" fn sbx_aprs_msg_sent(token: u32, now_ms: u32) -> c_int {
    c_int::from(mb().sent(Token(token), now_ms))
}

/// The transmit guard refused it: tried again later, not counted. 1 or 0.
#[no_mangle]
pub extern "C" fn sbx_aprs_msg_refused(token: u32, now_ms: u32) -> c_int {
    c_int::from(mb().refused(Token(token), now_ms))
}

/// Acks waiting to go.
#[no_mangle]
pub extern "C" fn sbx_aprs_msg_acks_pending() -> c_int {
    mb().acks_pending() as c_int
}

/// An outbox entry for the screen.
#[repr(C)]
pub struct SbxAprsMsgOut {
    pub to: [c_char; 10],
    pub text: [c_char; 68],
    pub id: [c_char; 6],
    /// SBX_APRS_MSG_OUT_*: 0 queued, 1 waiting, 2 acked, 3 rejected, 4
    /// gave up, 5 cancelled, 6 done.
    pub state: u8,
    pub tries: u8,
    /// 0 message, 1 bulletin, 2 announcement.
    pub kind: u8,
}

/// 0, or -1 for an empty or bad slot.
///
/// # Safety
/// `o` is valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_out_get(slot: c_int, o: *mut SbxAprsMsgOut) -> c_int {
    let Some(m) = usize::try_from(slot).ok().and_then(|s| mb().out_get(s)) else {
        return -1;
    };
    if o.is_null() {
        return -1;
    }
    // SAFETY: checked non-null; the caller's struct.
    let o = unsafe { &mut *o };
    copy_z(&mut o.to, m.to.as_bytes());
    copy_z(&mut o.text, m.text.as_bytes());
    copy_z(
        &mut o.id,
        if m.kind == OutKind::Message {
            m.id.as_bytes()
        } else {
            &[]
        },
    );
    o.state = match m.state {
        OutState::Queued => 0,
        OutState::Waiting => 1,
        OutState::Acked => 2,
        OutState::Rejected => 3,
        OutState::GaveUp => 4,
        OutState::Cancelled => 5,
        OutState::Done => 6,
    };
    o.tries = m.tries;
    o.kind = match m.kind {
        OutKind::Message => 0,
        OutKind::Bulletin { .. } => 1,
        OutKind::Announcement { .. } => 2,
    };
    0
}

/// Stop retrying an outbox entry. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_aprs_msg_cancel(slot: c_int) -> c_int {
    match usize::try_from(slot) {
        Ok(s) if mb().cancel(s) => 0,
        _ => -1,
    }
}

/// Forget an outbox entry. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_aprs_msg_out_delete(slot: c_int) -> c_int {
    match usize::try_from(slot) {
        Ok(s) if mb().out_delete(s) => 0,
        _ => -1,
    }
}

/// An inbox message for the screen.
#[repr(C)]
pub struct SbxAprsMsgIn {
    pub from: [c_char; 10],
    pub text: [c_char; 68],
    /// "" when unnumbered.
    pub id: [c_char; 6],
    pub unread: u8,
    /// Sent to ALL, QST or CQ.
    pub group: u8,
    pub at_ms: u32,
}

#[no_mangle]
pub extern "C" fn sbx_aprs_msg_in_count() -> c_int {
    mb().in_count() as c_int
}

#[no_mangle]
pub extern "C" fn sbx_aprs_msg_unread() -> c_int {
    mb().unread_count() as c_int
}

/// The inbox slot of the `n`-th newest message (0 newest), or -1.
#[no_mangle]
pub extern "C" fn sbx_aprs_msg_in_newest(n: c_int) -> c_int {
    usize::try_from(n)
        .ok()
        .and_then(|n| mb().in_newest(n))
        .map_or(-1, |s| s as c_int)
}

/// 0, or -1 for an empty or bad slot.
///
/// # Safety
/// `o` is valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_in_get(slot: c_int, o: *mut SbxAprsMsgIn) -> c_int {
    let Some(m) = usize::try_from(slot).ok().and_then(|s| mb().in_get(s)) else {
        return -1;
    };
    if o.is_null() {
        return -1;
    }
    // SAFETY: checked non-null.
    let o = unsafe { &mut *o };
    copy_z(&mut o.from, m.from.as_bytes());
    copy_z(&mut o.text, m.text.as_bytes());
    copy_z(&mut o.id, m.id.as_ref().map_or(&[][..], |i| i.as_bytes()));
    o.unread = u8::from(m.unread);
    o.group = u8::from(m.group);
    o.at_ms = m.at;
    0
}

#[no_mangle]
pub extern "C" fn sbx_aprs_msg_in_read(slot: c_int) -> c_int {
    match usize::try_from(slot) {
        Ok(s) if mb().mark_read(s) => 0,
        _ => -1,
    }
}

#[no_mangle]
pub extern "C" fn sbx_aprs_msg_in_delete(slot: c_int) -> c_int {
    match usize::try_from(slot) {
        Ok(s) if mb().in_delete(s) => 0,
        _ => -1,
    }
}

/// A bulletin, announcement or NWS bulletin heard.
#[repr(C)]
pub struct SbxAprsMsgPost {
    pub from: [c_char; 10],
    /// "BLN3", "BLN4WX", "BLNQ", "NWS-WARN".
    pub tag: [c_char; 10],
    pub text: [c_char; 68],
    /// 0 bulletin, 1 group bulletin, 2 announcement, 3 NWS.
    pub kind: u8,
    pub unread: u8,
    pub at_ms: u32,
}

/// 0, or -1 for an empty or bad slot (0..SBX_APRS_MSG_BOARD-1).
///
/// # Safety
/// `o` is valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_post_get(slot: c_int, o: *mut SbxAprsMsgPost) -> c_int {
    let Some(p) = usize::try_from(slot).ok().and_then(|s| mb().post_get(s)) else {
        return -1;
    };
    if o.is_null() {
        return -1;
    }
    // SAFETY: checked non-null.
    let o = unsafe { &mut *o };
    copy_z(&mut o.from, p.from.as_bytes());
    copy_z(&mut o.tag, p.tag.as_bytes());
    copy_z(&mut o.text, Text::as_bytes(&p.text));
    o.kind = match p.kind {
        PostKind::Bulletin => 0,
        PostKind::GroupBulletin => 1,
        PostKind::Announcement => 2,
        PostKind::Nws => 3,
    };
    o.unread = u8::from(p.unread);
    o.at_ms = p.at;
    0
}

#[no_mangle]
pub extern "C" fn sbx_aprs_msg_post_read(slot: c_int) -> c_int {
    match usize::try_from(slot) {
        Ok(s) if mb().post_read(s) => 0,
        _ => -1,
    }
}

#[no_mangle]
pub extern "C" fn sbx_aprs_msg_post_delete(slot: c_int) -> c_int {
    match usize::try_from(slot) {
        Ok(s) if mb().post_delete(s) => 0,
        _ => -1,
    }
}

// ---- conversation threads ------------------------------------------------

/// How many correspondents have a direct-message thread.
#[no_mangle]
pub extern "C" fn sbx_aprs_msg_thread_count() -> c_int {
    mb().thread_count() as c_int
}

/// Write the `n`-th correspondent's callsign (0 = most recent activity)
/// into `buf` (`cap` bytes, NUL-terminated). 0, or -1 if there is no such
/// thread or `buf` is NULL / too small.
///
/// # Safety
/// `buf` points to `cap` writable bytes (or is NULL).
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_thread_call(n: c_int, buf: *mut c_char, cap: c_int) -> c_int {
    let Some(who) = usize::try_from(n).ok().and_then(|n| mb().thread_call(n)) else {
        return -1;
    };
    if buf.is_null() || cap <= 0 {
        return -1;
    }
    if who.as_bytes().len() + 1 > cap as usize {
        return -1;
    }
    // SAFETY: checked non-null and cap > 0.
    let dst = unsafe { core::slice::from_raw_parts_mut(buf, cap as usize) };
    copy_z(dst, who.as_bytes());
    0
}

/// Direct messages in the thread with `who`, or -1 for a bad call.
///
/// # Safety
/// `who` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_thread_len(who: *const c_char) -> c_int {
    // SAFETY: the caller's string.
    match unsafe { bytes(who) }.and_then(Call::new) {
        Some(c) => mb().thread_len(&c) as c_int,
        None => -1,
    }
}

/// Unread incoming messages in the thread with `who`, or -1 for a bad call.
///
/// # Safety
/// `who` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_thread_unread(who: *const c_char) -> c_int {
    // SAFETY: the caller's string.
    match unsafe { bytes(who) }.and_then(Call::new) {
        Some(c) => mb().thread_unread(&c) as c_int,
        None => -1,
    }
}

/// One line of a conversation thread.
#[repr(C)]
pub struct SbxAprsMsgThread {
    pub text: [c_char; 68],
    /// The message number, or "" when unnumbered.
    pub id: [c_char; 6],
    /// 1 our message, 0 theirs.
    pub outgoing: u8,
    /// Incoming only: still unread.
    pub unread: u8,
    /// Outgoing: SBX_APRS_MSG_OUT_*; incoming: 0xFF.
    pub state: u8,
    /// Outgoing: sends so far; incoming: 0.
    pub tries: u8,
    /// Its inbox slot (incoming) or outbox slot (outgoing).
    pub slot: u16,
    /// Incoming: arrival time; outgoing: 0.
    pub at_ms: u32,
}

/// The `i`-th message of the thread with `who`, oldest first. 0, or -1 for
/// a bad call, an out-of-range index, or a NULL `o`.
///
/// # Safety
/// `who` is a NUL-terminated string and `o` is valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_thread_get(
    who: *const c_char,
    i: c_int,
    o: *mut SbxAprsMsgThread,
) -> c_int {
    // SAFETY: the caller's string.
    let Some(c) = (unsafe { bytes(who) }).and_then(Call::new) else {
        return -1;
    };
    let Some(it) = usize::try_from(i)
        .ok()
        .and_then(|i| mb().thread_item(&c, i))
    else {
        return -1;
    };
    if o.is_null() {
        return -1;
    }
    // SAFETY: checked non-null.
    let o = unsafe { &mut *o };
    copy_z(&mut o.text, it.text.as_bytes());
    copy_z(
        &mut o.id,
        it.id.as_ref().map_or(&[][..], |id| id.as_bytes()),
    );
    o.outgoing = u8::from(it.outgoing);
    o.unread = u8::from(it.unread);
    o.state = match it.state {
        Some(OutState::Queued) => 0,
        Some(OutState::Waiting) => 1,
        Some(OutState::Acked) => 2,
        Some(OutState::Rejected) => 3,
        Some(OutState::GaveUp) => 4,
        Some(OutState::Cancelled) => 5,
        Some(OutState::Done) => 6,
        None => 0xFF,
    };
    o.tries = it.tries;
    o.slot = it.slot as u16;
    o.at_ms = it.at;
    0
}

/// Mark every unread incoming message of the thread with `who` read.
/// Returns how many it changed, or -1 for a bad call.
///
/// # Safety
/// `who` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_msg_thread_mark_read(who: *const c_char) -> c_int {
    // SAFETY: the caller's string.
    match unsafe { bytes(who) }.and_then(Call::new) {
        Some(c) => mb().thread_mark_read(&c) as c_int,
        None => -1,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn struct_sizes_match_the_header() {
        // The header's layouts: chars then u8s, then a u32 at a 4-byte
        // boundary.
        assert_eq!(core::mem::size_of::<SbxAprsMsgOut>(), 87);
        assert_eq!(core::mem::size_of::<SbxAprsMsgIn>(), 92);
        assert_eq!(core::mem::size_of::<SbxAprsMsgPost>(), 96);
        assert_eq!(core::mem::size_of::<SbxAprsMsgThread>(), 84);
    }
}
