//! C interface for the FT8 contact sequencer (see `include/shackbox_ft8q.h`),
//! with a call that puts a finished contact in the log. Integers and
//! pointers only; one task.

use crate::log_if::{sbx_log_add, Entry};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use ft8::qso::{Done, Sequencer};

struct Inner {
    seq: Option<Sequencer>,
    done: Option<Done>,
}

struct Global(UnsafeCell<Inner>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Inner {
    seq: None,
    done: None,
}));

fn st() -> &'static mut Inner {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

unsafe fn str_of<'a>(p: *const c_char) -> Option<&'a str> {
    if p.is_null() {
        return None;
    }
    unsafe { CStr::from_ptr(p) }.to_str().ok()
}

/// Set our call and four-character grid and go idle. 0, or -1 if either is
/// null or not text.
///
/// # Safety
/// Both are NUL-terminated strings.
#[no_mangle]
pub unsafe extern "C" fn sbx_ft8q_init(call: *const c_char, grid: *const c_char) -> c_int {
    let (Some(c), Some(g)) = (unsafe { str_of(call) }, unsafe { str_of(grid) }) else {
        return -1;
    };
    let s = st();
    s.seq = Some(Sequencer::new(c, g));
    s.done = None;
    0
}

/// Start calling CQ.
#[no_mangle]
pub extern "C" fn sbx_ft8q_call_cq() {
    if let Some(q) = st().seq.as_mut() {
        q.call_cq();
    }
}

/// Answer `call`, heard at `snr_db`.
///
/// # Safety
/// `call` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_ft8q_answer(call: *const c_char, snr_db: c_int) {
    if let (Some(q), Some(c)) = (st().seq.as_mut(), unsafe { str_of(call) }) {
        q.answer(c, snr_db);
    }
}

/// Stop whatever is going on.
#[no_mangle]
pub extern "C" fn sbx_ft8q_abort() {
    if let Some(q) = st().seq.as_mut() {
        q.abort();
    }
}

/// One decoded message of the slot just ended and its signal to noise.
/// Returns 1 if it moved the contact on, else 0.
///
/// # Safety
/// `text` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_ft8q_hear(text: *const c_char, snr_db: c_int) -> c_int {
    let s = st();
    let (Some(q), Some(t)) = (s.seq.as_mut(), unsafe { str_of(text) }) else {
        return 0;
    };
    let moved = q.hear(t, snr_db);
    if let Some(d) = q.take_done() {
        s.done = Some(d);
    }
    moved as c_int
}

/// What to send in our next slot, written to `out` (NUL-terminated, `cap`
/// bytes at most including the NUL). Returns its length, or 0 if there is
/// nothing to send. Pass it to `sbx_ft8_set_message`.
///
/// # Safety
/// `out` is valid for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ft8q_next_tx(out: *mut u8, cap: u32) -> c_int {
    let Some(q) = st().seq.as_mut() else {
        return 0;
    };
    if out.is_null() || cap == 0 {
        return 0;
    }
    let Some(t) = q.next_tx() else {
        return 0;
    };
    let b = t.as_str().as_bytes();
    if b.len() + 1 > cap as usize {
        return 0;
    }
    unsafe {
        core::ptr::copy_nonoverlapping(b.as_ptr(), out, b.len());
        *out.add(b.len()) = 0;
    }
    b.len() as c_int
}

/// State: 0 idle, 1 calling CQ, 2 sent our grid, 3 sending a report,
/// 4 sending R+report, 5 sending RR73, 6 sending 73.
#[no_mangle]
pub extern "C" fn sbx_ft8q_state() -> c_int {
    use ft8::qso::State::*;
    match st().seq.as_ref().map(|q| q.state()) {
        None | Some(Idle) => 0,
        Some(Cq) => 1,
        Some(SendGrid) => 2,
        Some(SendReport) => 3,
        Some(SendRReport) => 4,
        Some(SendRR73) => 5,
        Some(Send73) => 6,
    }
}

/// 1 if a finished contact waits to be logged.
#[no_mangle]
pub extern "C" fn sbx_ft8q_done_waiting() -> c_int {
    st().done.is_some() as c_int
}

/// Put the finished contact in the log (`shackbox_log.h`) as mode FT8 with
/// the reports exchanged, and clear it. `date` (YYYYMMDD), `time` (HHMMSS)
/// and `freq_hz` (the dial plus the audio frequency) come from the radio.
/// Returns 0, 1 if there was none, or the log's negative error code (the
/// contact is kept so it can be tried again).
#[no_mangle]
pub extern "C" fn sbx_ft8q_log_done(date: u32, time: u32, freq_hz: u32) -> c_int {
    let s = st();
    let Some(d) = s.done else {
        return 1;
    };
    let mut call = [0u8; 41];
    let mut grid = [0u8; 41];
    let mut sent = [0u8; 8];
    let mut rcvd = [0u8; 8];
    call[..d.call.as_str().len()].copy_from_slice(d.call.as_str().as_bytes());
    grid[..d.grid.as_str().len()].copy_from_slice(d.grid.as_str().as_bytes());
    fmt_db(d.sent_db, &mut sent);
    fmt_db(d.rcvd_db, &mut rcvd);
    let e = Entry {
        call: call.as_ptr().cast(),
        date,
        time,
        freq_hz,
        mode: c"FT8".as_ptr(),
        rst_sent: sent.as_ptr().cast(),
        rst_rcvd: rcvd.as_ptr().cast(),
        name: core::ptr::null(),
        grid: grid.as_ptr().cast(),
        my_park: core::ptr::null(),
        their_park: core::ptr::null(),
    };
    // SAFETY: every string is NUL-terminated and outlives the call.
    let r = unsafe { sbx_log_add(&e) };
    if r == 0 {
        s.done = None;
    }
    r
}

/// "-09", "+05" and so on, NUL-terminated.
fn fmt_db(db: i8, out: &mut [u8; 8]) {
    let n = db.unsigned_abs();
    out[0] = if db < 0 { b'-' } else { b'+' };
    out[1] = b'0' + n / 10;
    out[2] = b'0' + n % 10;
    out[3] = 0;
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::log_if::tests::LOG_LOCK;
    use crate::log_if::{sbx_log_clear, sbx_log_count, sbx_log_record, sbx_log_set_call};

    fn next() -> String {
        let mut b = [0u8; 48];
        let n = unsafe { sbx_ft8q_next_tx(b.as_mut_ptr(), 48) };
        String::from_utf8(b[..n as usize].to_vec()).unwrap()
    }

    #[test]
    fn a_contact_runs_and_lands_in_the_log() {
        let _g = LOG_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        sbx_log_clear();
        unsafe { sbx_log_set_call(c"W1BAW".as_ptr()) };
        assert_eq!(
            unsafe { sbx_ft8q_init(c"W1BAW".as_ptr(), c"FN42".as_ptr()) },
            0
        );
        assert_eq!(sbx_ft8q_state(), 0);
        assert_eq!(next(), "");
        sbx_ft8q_call_cq();
        assert_eq!(next(), "CQ W1BAW FN42");
        assert_eq!(
            unsafe { sbx_ft8q_hear(c"W1BAW K1ABC FN31".as_ptr(), -6) },
            1
        );
        assert_eq!(next(), "K1ABC W1BAW -06");
        assert_eq!(sbx_ft8q_done_waiting(), 0);
        assert_eq!(sbx_ft8q_log_done(20261215, 120000, 14_074_000), 1);
        assert_eq!(
            unsafe { sbx_ft8q_hear(c"W1BAW K1ABC R+02".as_ptr(), -6) },
            1
        );
        assert_eq!(sbx_ft8q_done_waiting(), 1);
        assert_eq!(next(), "K1ABC W1BAW RR73");
        // A bad date is refused and the contact kept.
        assert_eq!(sbx_ft8q_log_done(0, 120000, 14_074_000), -2);
        assert_eq!(sbx_ft8q_done_waiting(), 1);
        assert_eq!(sbx_ft8q_log_done(20261215, 120000, 14_074_000), 0);
        assert_eq!(sbx_ft8q_done_waiting(), 0);
        assert_eq!(sbx_log_count(), 1);
        let mut rec = [0u8; 500];
        let n = unsafe { sbx_log_record(0, rec.as_mut_ptr(), 500) } as usize;
        let r = core::str::from_utf8(&rec[..n]).unwrap();
        for want in [
            "<CALL:5>K1ABC",
            "<MODE:3>FT8",
            "<RST_SENT:3>-06",
            "<RST_RCVD:3>+02",
            "<GRIDSQUARE:4>FN31",
        ] {
            assert!(r.contains(want), "{want} not in {r}");
        }
        assert_eq!(unsafe { sbx_ft8q_hear(c"W1BAW K1ABC 73".as_ptr(), -6) }, 1);
        assert_eq!(sbx_ft8q_state(), 0);
        // Too small a buffer gives nothing, not a cut-off message.
        sbx_ft8q_call_cq();
        let mut b = [0u8; 5];
        assert_eq!(unsafe { sbx_ft8q_next_tx(b.as_mut_ptr(), 5) }, 0);
        assert_eq!(
            unsafe { sbx_ft8q_init(core::ptr::null(), c"FN42".as_ptr()) },
            -1
        );
    }
}
