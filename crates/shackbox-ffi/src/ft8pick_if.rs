//! C interface for choosing whom to answer in FT8 (see
//! `include/shackbox_ft8pick.h` and `ft8::pick`): add a slot's decodes,
//! then ask for the message to act on and a clear transmit frequency. It
//! only suggests; transmitting stays behind the firmware's transmit switch,
//! power cap and watchdog. Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, c_void, CStr};
use ft8::pick::{self, Heard, Kind, Prefs, Worked};

pub const SBX_FT8PICK_MAX: usize = 64;
const TEXT: usize = 40;

/// Worked check: bit 0 call worked on this band and mode, bit 1 call
/// worked ever, bit 2 grid worked on this band. `grid` is "" when none.
pub type WorkedFn = Option<
    unsafe extern "C" fn(ctx: *mut c_void, call: *const c_char, grid: *const c_char) -> c_int,
>;

/// C: `struct sbx_ft8pick_choice`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxFt8PickChoice {
    /// Index of the message, in the order added.
    pub index: i32,
    /// 1 calling us, 2 a CQ.
    pub kind: i32,
    pub snr_db: i32,
    /// 1: transmit in odd slots.
    pub tx_odd: i32,
    pub score: i32,
    /// NUL-terminated.
    pub call: [u8; 16],
    pub grid: [u8; 8],
}

#[derive(Clone, Copy)]
struct Entry {
    text: [u8; TEXT],
    len: u8,
    snr: i16,
    freq: u16,
    odd: bool,
}

const EMPTY: Entry = Entry {
    text: [0; TEXT],
    len: 0,
    snr: 0,
    freq: 0,
    odd: false,
};

struct State {
    e: [Entry; SBX_FT8PICK_MAX],
    n: usize,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(State {
    e: [EMPTY; SBX_FT8PICK_MAX],
    n: 0,
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Forget the slot's decodes.
#[no_mangle]
pub extern "C" fn sbx_ft8pick_clear() {
    st().n = 0;
}

/// Add one decode: its text, SNR, audio frequency and slot parity (1
/// odd). 0, or -1 (64 already, NULL, or text over 39 bytes).
///
/// # Safety
/// `text` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_ft8pick_add(
    text: *const c_char,
    snr_db: c_int,
    freq_hz: c_int,
    odd: c_int,
) -> c_int {
    if text.is_null() {
        return -1;
    }
    let t = unsafe { CStr::from_ptr(text) }.to_bytes();
    let s = st();
    let Some(e) = s.e.get_mut(s.n) else { return -1 };
    if t.len() >= TEXT || core::str::from_utf8(t).is_err() {
        return -1;
    }
    e.text = [0; TEXT];
    if let Some(d) = e.text.get_mut(..t.len()) {
        d.copy_from_slice(t);
    }
    e.len = t.len() as u8;
    e.snr = snr_db.clamp(-99, 99) as i16;
    e.freq = freq_hz.clamp(0, 5000) as u16;
    e.odd = odd != 0;
    s.n += 1;
    0
}

/// The decodes added, as `Heard`s borrowing the table.
fn heard_list(s: &State) -> ([Heard<'_>; SBX_FT8PICK_MAX], usize) {
    let mut hs = [Heard {
        text: "",
        snr_db: 0,
        freq_hz: 0,
        odd: false,
    }; SBX_FT8PICK_MAX];
    for (e, d) in s.e.iter().take(s.n).zip(hs.iter_mut()) {
        let text = e
            .text
            .get(..usize::from(e.len))
            .and_then(|b| core::str::from_utf8(b).ok())
            .unwrap_or("");
        *d = Heard {
            text,
            snr_db: i32::from(e.snr),
            freq_hz: e.freq,
            odd: e.odd,
        };
    }
    (hs, s.n)
}

fn cstr16<const N: usize>(s: &str) -> [u8; N] {
    let mut o = [0u8; N];
    for (d, b) in o.iter_mut().take(N - 1).zip(s.bytes()) {
        *d = b;
    }
    o
}

/// Choose the message to act on. `flags`: 1 answer CQs, 2 answer CQ DX,
/// 4 answer other directed CQs. `worked` may be NULL (nothing worked).
/// 1 with `out` filled, or 0 when nothing qualifies.
///
/// # Safety
/// `me` is NUL-terminated; `out` points to a `struct
/// sbx_ft8pick_choice`; `worked`, if not NULL, is safe to call with `ctx`.
#[no_mangle]
pub unsafe extern "C" fn sbx_ft8pick_choose(
    me: *const c_char,
    min_snr_db: c_int,
    flags: c_int,
    worked: WorkedFn,
    ctx: *mut c_void,
    out: *mut SbxFt8PickChoice,
) -> c_int {
    if me.is_null() || out.is_null() {
        return 0;
    }
    let Ok(me) = unsafe { CStr::from_ptr(me) }.to_str() else {
        return 0;
    };
    let (hs, n) = heard_list(st());
    let prefs = Prefs {
        me,
        min_snr_db,
        cq_ok: flags & 1 != 0,
        dx_ok: flags & 2 != 0,
        directed_ok: flags & 4 != 0,
    };
    let check = |call: &str, grid: Option<&str>| -> Worked {
        let Some(f) = worked else {
            return Worked::default();
        };
        let c: [u8; 16] = cstr16(call);
        let g: [u8; 8] = cstr16(grid.unwrap_or(""));
        // SAFETY: the firmware's callback with its own context; both
        // strings are NUL-terminated locals.
        let bits = unsafe {
            f(
                ctx,
                c.as_ptr() as *const c_char,
                g.as_ptr() as *const c_char,
            )
        };
        Worked {
            call_on_band: bits & 1 != 0,
            call_ever: bits & 2 != 0,
            grid_on_band: bits & 4 != 0,
        }
    };
    let Some(c) = pick::choose(hs.get(..n).unwrap_or(&[]), &prefs, check) else {
        return 0;
    };
    let o = SbxFt8PickChoice {
        index: c.index as i32,
        kind: match c.kind {
            Kind::CallingMe => 1,
            Kind::Cq => 2,
        },
        snr_db: c.snr_db,
        tx_odd: i32::from(c.tx_odd),
        score: c.score,
        call: cstr16(c.call.as_str()),
        grid: cstr16(c.grid.as_str()),
    };
    unsafe { *out = o };
    1
}

/// A clear audio frequency between `lo` and `hi` Hz among the decodes
/// added, keeping `guard` Hz from each; -1 if none.
#[no_mangle]
pub extern "C" fn sbx_ft8pick_clear_freq(lo: c_int, hi: c_int, guard: c_int) -> c_int {
    let (Ok(lo), Ok(hi), Ok(guard)) = (u16::try_from(lo), u16::try_from(hi), u16::try_from(guard))
    else {
        return -1;
    };
    let (hs, n) = heard_list(st());
    pick::clear_freq(hs.get(..n).unwrap_or(&[]), lo, hi, guard).map_or(-1, c_int::from)
}
