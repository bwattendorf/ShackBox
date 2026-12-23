//! C interface for the CW operating helpers (see
//! `include/shackbox_cwassist.h`): wanted-call alerts, the ranked station
//! list with its "next" key, the pile-up listening guess and the
//! step-by-step contact helper.
//!
//! Text only: nothing here keys the radio. The contact helper's text goes
//! to `sbx_cw_send` / the firmware's `cw_key_send`, which asks `tx_guard`.
//! The award "new one" bits come from `sbx_awards_new_one` on the C side.
//! Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use cwassist::alert::{Alerts, NewOne, Why};
use cwassist::pileup::{Pattern, PileUp};
use cwassist::qso::{Error as QErr, Kind, QsoHelper, Script};
use cwassist::spots::{Heard, Order, SpotList};
use kmem::Cut;

/// Stations kept in the list.
pub const SPOTS: usize = 32;

/// One station (C: `struct sbx_cwa_spot`).
#[repr(C)]
pub struct SbxCwaSpot {
    /// NUL-terminated.
    pub call: [c_char; 12],
    pub freq_hz: u32,
    pub snr_db: i16,
    pub wpm: u8,
    /// 1 wanted, 2 worked on this band.
    pub flags: u8,
    pub first_ms: u32,
    pub last_ms: u32,
    pub new_bits: u32,
}

/// The pile-up guess (C: `struct sbx_cwa_guess`).
#[repr(C)]
pub struct SbxCwaGuess {
    pub previous_hz: u32,
    pub last_hz: u32,
    pub next_hz: u32,
    pub step_hz: i32,
    /// 0 fixed, 1 up, 2 down, 3 back and forth.
    pub pattern: c_int,
}

struct State {
    alerts: Alerts,
    spots: SpotList<SPOTS>,
    pile: PileUp,
    qso: QsoHelper,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State {
    alerts: Alerts::new(),
    spots: SpotList::new(),
    pile: PileUp::new(),
    qso: QsoHelper::new(),
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// # Safety
/// `p` is NULL or NUL-terminated and lives as long as the result is used.
unsafe fn bytes<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        return &[];
    }
    // SAFETY: as documented.
    unsafe { CStr::from_ptr(p) }.to_bytes()
}

/// The bits the C side already worked out.
struct Bits(u32);

impl NewOne for Bits {
    fn new_bits(&self, _call: &[u8], _band: Option<usize>) -> u32 {
        self.0
    }
}

/// Forget everything (wanted list, stations, pile-up, contact).
#[no_mangle]
pub extern "C" fn sbx_cwa_reset() {
    let s = st();
    s.alerts = Alerts::new();
    s.spots = SpotList::new();
    s.pile = PileUp::new();
    s.qso = QsoHelper::new();
}

/// Add a wanted call: 0, -1 not a call, -2 the list is full.
///
/// # Safety
/// `call` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_want(call: *const c_char) -> c_int {
    // SAFETY: as documented.
    match st().alerts.want(unsafe { bytes(call) }) {
        Ok(()) => 0,
        Err(cwassist::alert::WantError::NotACall) => -1,
        Err(cwassist::alert::WantError::Full) => -2,
    }
}

/// Remove a wanted call: 1 removed, 0 it was not there.
///
/// # Safety
/// `call` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_unwant(call: *const c_char) -> c_int {
    // SAFETY: as documented.
    c_int::from(st().alerts.unwant(unsafe { bytes(call) }))
}

/// Empty the wanted list.
#[no_mangle]
pub extern "C" fn sbx_cwa_want_clear() {
    st().alerts.clear_wanted();
}

/// Is wanted call `call` being heard now? 1 or 0.
///
/// # Safety
/// `call` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_live(call: *const c_char, now_ms: u32) -> c_int {
    // SAFETY: as documented.
    c_int::from(st().alerts.live(unsafe { bytes(call) }, now_ms))
}

/// Which new-one bits raise an alert (default NEW_DXCC).
#[no_mangle]
pub extern "C" fn sbx_cwa_alert_mask(mask: u32) {
    st().alerts.new_mask = mask;
}

/// A call was decoded (spotted) at `freq_hz`, `snr_db`, `wpm`, time
/// `t_ms`; `new_bits` from `sbx_awards_new_one` (0 if none), `worked` 1
/// if it is a dupe on this band. Updates the station list. Returns 0 no
/// alert, 1 alert: wanted call, 2 alert: new one, -1 not a call.
///
/// # Safety
/// `call` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_heard(
    call: *const c_char,
    freq_hz: u32,
    snr_db: c_int,
    wpm: c_int,
    t_ms: u32,
    new_bits: u32,
    worked: c_int,
) -> c_int {
    // SAFETY: as documented.
    let w = unsafe { bytes(call) };
    let s = st();
    let wanted = cwassist::Call::new(w).is_some_and(|c| s.alerts.is_wanted(&c));
    let h = Heard {
        freq_hz,
        snr_db: snr_db.clamp(-99, 99) as i16,
        wpm: wpm.clamp(0, 99) as u8,
        new_bits,
        wanted,
        worked: worked != 0,
    };
    if !s.spots.heard(w, &h, t_ms) {
        return -1;
    }
    match s.alerts.heard(w, freq_hz, t_ms, None, &Bits(new_bits)) {
        Some(a) if a.why == Why::Wanted => 1,
        Some(_) => 2,
        None => 0,
    }
}

/// Mark a call worked (1) or not (0) in the station list.
///
/// # Safety
/// `call` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_set_worked(call: *const c_char, worked: c_int) {
    // SAFETY: as documented.
    st().spots.set_worked(unsafe { bytes(call) }, worked != 0);
}

/// Stations not heard for this long drop out (default 600000 ms).
#[no_mangle]
pub extern "C" fn sbx_cwa_max_age(ms: u32) {
    st().spots.max_age_ms = ms;
}

/// Stations in the list.
#[no_mangle]
pub extern "C" fn sbx_cwa_count() -> c_int {
    st().spots.len() as c_int
}

/// The "next station" key: `order` 0 strongest, 1 newest, 2 unworked
/// first. 1 and `*out` filled, 0 the list is empty, -1 bad argument.
///
/// # Safety
/// `out` points to one `struct sbx_cwa_spot`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_next(order: c_int, now_ms: u32, out: *mut SbxCwaSpot) -> c_int {
    // SAFETY: as documented.
    let (Some(o), Some(out)) = (u8::try_from(order).ok().and_then(Order::from_u8), unsafe {
        out.as_mut()
    }) else {
        return -1;
    };
    let Some(e) = st().spots.next(o, now_ms) else {
        return 0;
    };
    out.call = [0; 12];
    for (d, &c) in out.call.iter_mut().zip(e.call.as_bytes()) {
        *d = c as c_char;
    }
    out.freq_hz = e.freq_hz;
    out.snr_db = e.snr_db;
    out.wpm = e.wpm;
    out.flags = u8::from(e.wanted) | u8::from(e.worked) << 1;
    out.first_ms = e.first_ms;
    out.last_ms = e.last_ms;
    out.new_bits = e.new_bits;
    1
}

/// Start the "next" walk from the top again.
#[no_mangle]
pub extern "C" fn sbx_cwa_restart() {
    st().spots.restart();
}

/// Forget the pile-up marks.
#[no_mangle]
pub extern "C" fn sbx_cwa_pile_clear() {
    st().pile.clear();
}

/// The DX's own frequency (0 = not known).
#[no_mangle]
pub extern "C" fn sbx_cwa_pile_dx(hz: u32) {
    st().pile.set_dx((hz != 0).then_some(hz));
}

/// A report (599/5NN) was decoded at `hz`: 1 counted as a mark, 0 not.
#[no_mangle]
pub extern "C" fn sbx_cwa_pile_report(hz: u32, t_ms: u32) -> c_int {
    c_int::from(st().pile.report(hz, t_ms))
}

/// Does decoded text hold a report word? 1 or 0.
///
/// # Safety
/// `text` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_has_report(text: *const c_char) -> c_int {
    // SAFETY: as documented.
    c_int::from(cwassist::pileup::has_report(unsafe { bytes(text) }))
}

/// The guess: 1 and `*out` filled, 0 not enough marks yet, -1 bad
/// argument.
///
/// # Safety
/// `out` points to one `struct sbx_cwa_guess`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_pile_guess(now_ms: u32, out: *mut SbxCwaGuess) -> c_int {
    // SAFETY: as documented.
    let Some(out) = (unsafe { out.as_mut() }) else {
        return -1;
    };
    let Some(g) = st().pile.guess(now_ms) else {
        return 0;
    };
    out.previous_hz = g.previous_hz;
    out.last_hz = g.last_hz;
    out.next_hz = g.next_hz;
    out.step_hz = g.step_hz;
    out.pattern = match g.pattern {
        Pattern::Fixed => 0,
        Pattern::Up => 1,
        Pattern::Down => 2,
        Pattern::BackAndForth => 3,
    };
    1
}

fn qerr(e: QErr) -> c_int {
    match e {
        QErr::NotStarted => -1,
        QErr::Finished => -2,
        QErr::Stale => -3,
        QErr::Macro(_) => -4,
        QErr::BadCall => -5,
        QErr::BadSetting => -6,
        QErr::ScriptFull => -7,
    }
}

/// The operator's settings for the contact helper (`cut` 0 none, 1 0 as
/// T and 9 as N, 2 all): 0 or -6 unusable (nothing changed).
///
/// # Safety
/// The strings are NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_qso_station(
    mycall: *const c_char,
    rst: *const c_char,
    name: *const c_char,
    serial: u32,
    cut: c_int,
) -> c_int {
    let how = match cut {
        1 => Cut::ZeroNine,
        2 => Cut::All,
        _ => Cut::None,
    };
    // SAFETY: as documented.
    let r = unsafe {
        st().qso
            .set_station(bytes(mycall), bytes(rst), bytes(name), serial, how)
    };
    r.map_or_else(qerr, |()| 0)
}

/// Start a contact with a default script (`kind` 0 run, 1 answer, 2
/// contest): 0, or -7 unknown kind.
#[no_mangle]
pub extern "C" fn sbx_cwa_qso_start(kind: c_int) -> c_int {
    let Some(k) = u8::try_from(kind).ok().and_then(Kind::from_u8) else {
        return -7;
    };
    st().qso.start(Script::defaults(k));
    0
}

/// The other station's call, as the operator chose it: 0 or -5.
///
/// # Safety
/// `call` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_qso_call(call: *const c_char) -> c_int {
    // SAFETY: as documented.
    st().qso
        .set_call(unsafe { bytes(call) })
        .map_or_else(qerr, |()| 0)
}

/// Next contact with the same script (first step, no call).
#[no_mangle]
pub extern "C" fn sbx_cwa_qso_again() {
    st().qso.again();
}

/// Stop the contact helper.
#[no_mangle]
pub extern "C" fn sbx_cwa_qso_cancel() {
    st().qso.cancel();
}

/// One step back (to send it again).
#[no_mangle]
pub extern "C" fn sbx_cwa_qso_back() {
    st().qso.back();
}

/// One step on without sending.
#[no_mangle]
pub extern "C" fn sbx_cwa_qso_skip() {
    st().qso.skip();
}

/// Current step (from 0).
#[no_mangle]
pub extern "C" fn sbx_cwa_qso_step() -> c_int {
    st().qso.step() as c_int
}

/// Hints from decoded text: 1 my call, 2 their call, 4 a report, 8 an
/// ending. For the screen only.
///
/// # Safety
/// `text` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_qso_heard(text: *const c_char) -> c_int {
    // SAFETY: as documented.
    c_int::from(st().qso.heard(unsafe { bytes(text) }))
}

/// Shared by prepare and confirm: run `f` into `out` (NUL-terminated).
///
/// # Safety
/// `out` points to `cap` bytes.
unsafe fn into(
    out: *mut c_char,
    cap: c_int,
    f: impl FnOnce(&mut [u8]) -> Result<cwassist::qso::Prepared, QErr>,
) -> Result<cwassist::qso::Prepared, c_int> {
    let (false, Ok(cap)) = (out.is_null(), usize::try_from(cap)) else {
        return Err(-8);
    };
    if cap < 2 {
        return Err(-8);
    }
    // SAFETY: `out` points to `cap` bytes.
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap) };
    let Some((last, body)) = o.split_last_mut() else {
        return Err(-8);
    };
    *last = 0;
    match f(body) {
        Ok(p) => {
            if let Some(e) = o.get_mut(p.len) {
                *e = 0;
            }
            Ok(p)
        }
        Err(e) => {
            if let Some(b) = o.first_mut() {
                *b = 0;
            }
            Err(qerr(e))
        }
    }
}

/// The next text, for the screen (changes nothing): its length and
/// `*ticket`, or -1 not started, -2 finished, -4 a field is empty, cannot
/// be sent or does not fit, -8 bad buffer.
///
/// # Safety
/// `out` points to `cap` bytes; `ticket` to one `uint32_t`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_qso_prepare(
    out: *mut c_char,
    cap: c_int,
    ticket: *mut u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(t) = (unsafe { ticket.as_mut() }) else {
        return -8;
    };
    let q = &st().qso;
    // SAFETY: as documented.
    match unsafe { into(out, cap, |b| q.prepare(b)) } {
        Ok(p) => {
            *t = p.ticket;
            p.len as c_int
        }
        Err(e) => e,
    }
}

/// The operator pressed SEND on the text shown with `ticket`: the text for
/// the keyer (its length) and one step on; -3 stale ticket (nothing to
/// send), other codes as prepare.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_cwa_qso_confirm(ticket: u32, out: *mut c_char, cap: c_int) -> c_int {
    let q = &mut st().qso;
    // SAFETY: as documented.
    match unsafe { into(out, cap, |b| q.confirm(ticket, b)) } {
        Ok(p) => p.len as c_int,
        Err(e) => e,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::ffi::CStr;

    fn c(s: &str) -> std::ffi::CString {
        std::ffi::CString::new(s).unwrap()
    }

    fn text(b: &[c_char]) -> String {
        // SAFETY: NUL-terminated by the functions under test.
        unsafe { CStr::from_ptr(b.as_ptr()) }
            .to_str()
            .unwrap()
            .to_string()
    }

    // One test: the state is a single global.
    #[test]
    fn the_c_interface_end_to_end() {
        sbx_cwa_reset();
        unsafe {
            // Wanted calls and alerts.
            assert_eq!(sbx_cwa_want(c("k1abc").as_ptr()), 0);
            assert_eq!(sbx_cwa_want(c("5NN").as_ptr()), -1);
            assert_eq!(sbx_cwa_want(core::ptr::null()), -1);
            assert_eq!(
                sbx_cwa_heard(c("K1ABC").as_ptr(), 7_025_000, 12, 22, 1_000, 0, 0),
                1
            );
            assert_eq!(
                sbx_cwa_heard(c("K1ABC").as_ptr(), 7_025_000, 12, 22, 2_000, 0, 0),
                0
            );
            assert_eq!(sbx_cwa_live(c("K1ABC").as_ptr(), 3_000), 1);
            assert_eq!(
                sbx_cwa_heard(c("N0CALL").as_ptr(), 7_026_000, 30, 25, 2_500, 1, 0),
                2
            );
            assert_eq!(
                sbx_cwa_heard(c("W1BAW").as_ptr(), 7_027_000, 3, 18, 2_600, 0, 1),
                0
            );
            assert_eq!(
                sbx_cwa_heard(c("TEST").as_ptr(), 7_028_000, 3, 18, 2_700, 0, 0),
                -1
            );
            assert_eq!(sbx_cwa_count(), 3);

            // The next key, unworked first: wanted, new one, then the rest.
            let mut s: SbxCwaSpot = core::mem::zeroed();
            assert_eq!(sbx_cwa_next(9, 3_000, &mut s), -1);
            assert_eq!(sbx_cwa_next(2, 3_000, core::ptr::null_mut()), -1);
            let mut got = Vec::new();
            for _ in 0..3 {
                assert_eq!(sbx_cwa_next(2, 3_000, &mut s), 1);
                got.push((text(&s.call), s.flags, s.new_bits));
            }
            assert_eq!(
                got,
                [
                    ("K1ABC".into(), 1, 0),
                    ("N0CALL".into(), 0, 1),
                    ("W1BAW".into(), 2, 0)
                ]
            );
            sbx_cwa_max_age(1_000);
            assert_eq!(sbx_cwa_next(0, 100_000, &mut s), 0);

            // Pile-up guess.
            sbx_cwa_pile_dx(7_025_000);
            assert_eq!(sbx_cwa_has_report(c("K1ABC 5NN TU").as_ptr()), 1);
            assert_eq!(sbx_cwa_pile_report(7_025_010, 0), 0);
            assert_eq!(sbx_cwa_pile_report(7_027_400, 0), 1);
            let mut g: SbxCwaGuess = core::mem::zeroed();
            assert_eq!(sbx_cwa_pile_guess(1, &mut g), 0);
            assert_eq!(sbx_cwa_pile_report(7_028_500, 20_000), 1);
            assert_eq!(sbx_cwa_pile_guess(20_000, &mut g), 1);
            assert_eq!((g.next_hz, g.step_hz, g.pattern), (7_029_600, 1_100, 1));

            // The contact helper: prepare shows, confirm sends once.
            let mut out = [0 as c_char; 96];
            let mut ticket = 0u32;
            assert_eq!(sbx_cwa_qso_prepare(out.as_mut_ptr(), 96, &mut ticket), -1);
            assert_eq!(
                sbx_cwa_qso_station(
                    c("W1BAW").as_ptr(),
                    c("599").as_ptr(),
                    core::ptr::null(),
                    1,
                    1
                ),
                0
            );
            assert_eq!(
                sbx_cwa_qso_station(c("").as_ptr(), c("599").as_ptr(), core::ptr::null(), 1, 1),
                -6
            );
            assert_eq!(sbx_cwa_qso_start(7), -7);
            assert_eq!(sbx_cwa_qso_start(1), 0);
            assert_eq!(
                sbx_cwa_qso_prepare(out.as_mut_ptr(), 96, &mut ticket),
                -4,
                "no call yet"
            );
            assert_eq!(sbx_cwa_qso_call(c("CQ").as_ptr()), -5);
            assert_eq!(sbx_cwa_qso_call(c("K1ABC").as_ptr()), 0);
            let n = sbx_cwa_qso_prepare(out.as_mut_ptr(), 96, &mut ticket);
            assert_eq!(text(&out), "K1ABC DE W1BAW W1BAW K");
            assert_eq!(n as usize, text(&out).len());
            assert_eq!(sbx_cwa_qso_step(), 0);
            assert_eq!(
                sbx_cwa_qso_confirm(ticket.wrapping_add(1), out.as_mut_ptr(), 96),
                -3
            );
            assert_eq!(text(&out), "", "a refused press leaves no text to send");
            assert_eq!(sbx_cwa_qso_step(), 0);
            assert_eq!(sbx_cwa_qso_confirm(ticket, out.as_mut_ptr(), 96), n);
            assert_eq!(text(&out), "K1ABC DE W1BAW W1BAW K");
            assert_eq!(sbx_cwa_qso_step(), 1);
            assert_eq!(sbx_cwa_qso_confirm(ticket, out.as_mut_ptr(), 96), -3);
            assert_eq!(sbx_cwa_qso_heard(c("W1BAW DE K1ABC 5NN").as_ptr()), 7);
            assert_eq!(sbx_cwa_qso_prepare(out.as_mut_ptr(), 1, &mut ticket), -8);
            assert_eq!(
                sbx_cwa_qso_prepare(out.as_mut_ptr(), 96, core::ptr::null_mut()),
                -8
            );
            // A buffer too small for the text: an error, not a cut message.
            assert_eq!(sbx_cwa_qso_prepare(out.as_mut_ptr(), 8, &mut ticket), -4);
            sbx_cwa_qso_cancel();
            assert_eq!(sbx_cwa_qso_prepare(out.as_mut_ptr(), 96, &mut ticket), -1);
        }
        sbx_cwa_reset();
    }
}
