//! The shared half of the FX.25 and IL2P transmit calls
//! (`sbx_fx25_tx_*`, `sbx_il2p_tx_*`): an `aprs::afsk_line::LineModulator`
//! in the caller's memory (`crate::lent`). Library only: these make
//! frequency samples and key nothing.

use aprs::afsk_line::{Framing, LineModulator};
use core::ffi::{c_int, c_void};

fn tag(f: Framing) -> u32 {
    match f {
        Framing::Fx25 => 0x4658_5458, // "FXTX"
        Framing::Il2p => 0x494C_5458, // "ILTX"
    }
}

pub fn bytes() -> u32 {
    crate::lent::bytes::<LineModulator>()
}

/// # Safety
/// As `crate::lent::place`.
pub unsafe fn init(
    f: Framing,
    mem: *mut c_void,
    size: u32,
    dev_hz: c_int,
    pre: c_int,
    post: c_int,
) -> c_int {
    let make = || {
        let mut m = LineModulator::new(f);
        m.configure(
            u16::try_from(pre).ok()?,
            u16::try_from(post).ok()?,
            u16::try_from(dev_hz).ok()?,
        )
        .ok()?;
        Some(m)
    };
    // SAFETY: the caller's buffer, per the header.
    c_int::from(unsafe { crate::lent::place(mem, size, tag(f), make) }.is_some())
}

pub fn get<'a>(f: Framing, h: *mut c_void) -> Option<&'a mut LineModulator> {
    // SAFETY: a handle from `init`, checked by its tag (one per framing,
    // so an FX.25 handle is refused by the IL2P calls).
    unsafe { crate::lent::get(h, tag(f)) }
}

/// # Safety
/// `out` has room for `n` samples.
pub unsafe fn read(f: Framing, h: *mut c_void, out: *mut i16, n: c_int) -> c_int {
    let Some(m) = get(f, h) else { return 0 };
    let Ok(n) = usize::try_from(n) else { return 0 };
    if out.is_null() || n == 0 {
        return 0;
    }
    // SAFETY: the caller's buffer, `n` samples.
    let o = unsafe { core::slice::from_raw_parts_mut(out, n) };
    c_int::try_from(m.fill(o)).unwrap_or(0)
}

pub fn busy(f: Framing, h: *mut c_void) -> c_int {
    get(f, h).map_or(0, |m| c_int::from(m.busy()))
}

pub fn abort(f: Framing, h: *mut c_void) {
    if let Some(m) = get(f, h) {
        m.abort();
    }
}
