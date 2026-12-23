//! C interface for WEFAX (HF weather fax, see `include/shackbox_wefax.h`).
//!
//! Receive: 12 kHz audio in, callbacks out (start, line, end). Transmit:
//! audio samples (for an SSB audio transmit path), or the transmitter's
//! frequency samples (Open705's digital path; radiofax is FM), out, the
//! chart asked for line by line through a callback. Integers and pointers
//! only; one task.

use core::ffi::{c_int, c_void};
use core::sync::atomic::{AtomicPtr, Ordering};
use wefax::{ioc_width, Decoder, Encoder, Event, Picture, TxConfig};

use crate::work;

type StartCb = extern "C" fn(ioc: c_int);
type LineCb = extern "C" fn(y: c_int, grey: *const u8, width: c_int);
type EndCb = extern "C" fn(lost: c_int);
type PicCb = extern "C" fn(y: c_int, grey: *mut u8);

struct St {
    dec: Decoder,
    enc: Encoder,
    on_start: Option<StartCb>,
    on_line: Option<LineCb>,
    on_end: Option<EndCb>,
    pic: Option<PicCb>,
}
// The decoder and encoder start with non-zero values (filter taps, the ring
// at the carrier), so the state is not all zero. Rather than a static (about
// 62 kB, held whether the WEFAX page is open or not), it lives in memory the
// caller lends (`work`): `sbx_wefax_work_init` makes it while the page is
// open, `sbx_wefax_work_done` takes it back. With no area lent every call
// does nothing and gives its "none" value (0, or nothing).
const TAG: u32 = 0x5746_4158; // "WFAX"

/// The lent work area holding the state (`sbx_wefax_work_init`), or null.
static WORK: AtomicPtr<c_void> = AtomicPtr::new(core::ptr::null_mut());

/// Bytes of RAM the state takes: the work area's size (lent while in use,
/// not static).
pub const RAM_BYTES: usize = work::size::<St>() as usize;

/// The state, if a work area is lent. Not inlined: the many callers each
/// asking for it inline would cost code on the ARM.
#[inline(never)]
fn st() -> Option<&'static mut St> {
    // SAFETY: WORK is null or the area given to sbx_wefax_work_init, the
    // caller's until sbx_wefax_work_done (which clears WORK first); one
    // task, no re-entry, and no call keeps the reference past its return.
    unsafe { work::get::<St>(WORK.load(Ordering::Acquire), TAG) }
}

/// Bytes `sbx_wefax_work_init` needs for the state (any alignment: the state
/// starts at the first aligned address, which the size allows for).
#[no_mangle]
pub extern "C" fn sbx_wefax_work_size() -> u32 {
    work::size::<St>()
}

/// Lend `mem` (`len` bytes, the caller's until `sbx_wefax_work_done`) for
/// the WEFAX state: no chart, no callbacks. Returns 0; -1 `mem` NULL, -2
/// `len` under `sbx_wefax_work_size()`, -3 an area is lent already (done it
/// first); on refusal nothing is written and nothing changes.
///
/// # Safety
/// `mem` is NULL or `len` writable bytes nothing else uses until
/// `sbx_wefax_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wefax_work_init(mem: *mut c_void, len: u32) -> c_int {
    if st().is_some() {
        return -3;
    }
    // SAFETY: the caller's memory, as promised. Each field is written in
    // place through the pointer (the decoder is too big for the calling
    // task's stack to hold a copy), as the old first-use build did.
    let r = unsafe {
        work::place::<St>(mem, len, TAG, |p| {
            use core::ptr::addr_of_mut;
            addr_of_mut!((*p).dec).write(Decoder::new());
            addr_of_mut!((*p).enc).write(Encoder::new());
            addr_of_mut!((*p).on_start).write(None);
            addr_of_mut!((*p).on_line).write(None);
            addr_of_mut!((*p).on_end).write(None);
            addr_of_mut!((*p).pic).write(None);
        })
    };
    if r == 0 {
        WORK.store(mem, Ordering::Release);
    }
    r
}

/// Take the WEFAX work area back: every call after this does nothing (as
/// with none lent) until the next `sbx_wefax_work_init`; the caller may then
/// free it. Nothing lent: nothing.
#[no_mangle]
pub extern "C" fn sbx_wefax_work_done() {
    let mem = WORK.swap(core::ptr::null_mut(), Ordering::AcqRel);
    // SAFETY: mem is null or the area given to sbx_wefax_work_init, still
    // the caller's (they free it only after this call).
    unsafe { work::done::<St>(mem, TAG) };
}

/// Set the receive callbacks (any may be NULL). Does not reset a chart.
#[no_mangle]
pub extern "C" fn sbx_wefax_rx_set(
    start: Option<StartCb>,
    line: Option<LineCb>,
    end: Option<EndCb>,
) {
    if let Some(s) = st() {
        s.on_start = start;
        s.on_line = line;
        s.on_end = end;
    }
}

/// Give up any chart in progress and listen for a start tone.
#[no_mangle]
pub extern "C" fn sbx_wefax_rx_reset() {
    if let Some(s) = st() {
        s.dec.reset();
    }
}

/// 1 from the start tone to the end of the chart.
#[no_mangle]
pub extern "C" fn sbx_wefax_rx_busy() -> c_int {
    st().map_or(0, |s| c_int::from(s.dec.busy()))
}

/// Lines a minute to receive (60..240, 120 at start). 1 if taken.
#[no_mangle]
pub extern "C" fn sbx_wefax_rx_set_lpm(lpm: c_int) -> c_int {
    let ok = st().is_some_and(|s| u16::try_from(lpm).is_ok_and(|l| s.dec.set_lpm(l)));
    c_int::from(ok)
}

/// Pixels a line handed over: 0 for pi x IOC (1810 or 905), else at most
/// 1810.
#[no_mangle]
pub extern "C" fn sbx_wefax_rx_set_width(width: u32) {
    if let Some(s) = st() {
        s.dec.set_width(u16::try_from(width).unwrap_or(u16::MAX));
    }
}

/// A known sample-clock error in ppm (-3000..3000). 1 if taken.
#[no_mangle]
pub extern "C" fn sbx_wefax_rx_set_clock_ppm(ppm: i32) -> c_int {
    st().map_or(0, |s| c_int::from(s.dec.set_clock_ppm(ppm)))
}

/// 1 (at start): measure the line length on the phasing lines; 0: use the
/// nominal length and the clock error set.
#[no_mangle]
pub extern "C" fn sbx_wefax_rx_auto_slant(on: c_int) {
    if let Some(s) = st() {
        s.dec.set_auto_slant(on != 0);
    }
}

/// Black-to-white shift in Hz (800 at start; 100..1200). 1 if taken.
#[no_mangle]
pub extern "C" fn sbx_wefax_rx_set_shift(hz: c_int) -> c_int {
    let ok = st().is_some_and(|s| u16::try_from(hz).is_ok_and(|h| s.dec.set_shift(h)));
    c_int::from(ok)
}

/// Tuning error measured on the start tone, Hz.
#[no_mangle]
pub extern "C" fn sbx_wefax_rx_tuning_hz() -> i32 {
    st().map_or(0, |s| s.dec.tuning_hz())
}

/// The sample-clock error the lines are cut with, ppm.
#[no_mangle]
pub extern "C" fn sbx_wefax_rx_slant_ppm() -> i32 {
    st().map_or(0, |s| s.dec.slant_ppm())
}

/// Feed `n` samples of 12 kHz audio.
///
/// # Safety
/// `x` must point to `n` readable samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_wefax_rx_push(x: *const i16, n: u32) {
    if x.is_null() {
        return;
    }
    // SAFETY: the caller promises n samples.
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    let Some(s) = st() else { return };
    let (a, b, c) = (s.on_start, s.on_line, s.on_end);
    s.dec.push(x, |e| match e {
        Event::Start { ioc } => {
            if let Some(f) = a {
                f(c_int::from(ioc));
            }
        }
        Event::Line { y, grey } => {
            if let Some(f) = b {
                f(y as c_int, grey.as_ptr(), grey.len() as c_int);
            }
        }
        Event::End => {
            if let Some(f) = c {
                f(0);
            }
        }
        Event::Lost => {
            if let Some(f) = c {
                f(1);
            }
        }
    });
}

/// Pixels in a line of a chart with this IOC (pi x IOC; 0 for an IOC
/// outside 1..=576).
#[no_mangle]
pub extern "C" fn sbx_wefax_width(ioc: c_int) -> u32 {
    match u16::try_from(ioc) {
        Ok(i) if (1..=576).contains(&i) => ioc_width(i) as u32,
        _ => 0,
    }
}

struct Pic(Option<PicCb>);
impl Picture for Pic {
    fn line(&mut self, y: usize, grey: &mut [u8]) {
        match self.0 {
            Some(f) => f(y as c_int, grey.as_mut_ptr()),
            None => grey.fill(255),
        }
    }
}

fn tx_cfg(ioc: c_int, lpm: c_int, lines: u32, rate: u32) -> Option<TxConfig> {
    let mut c = TxConfig::new(u16::try_from(ioc).ok()?, u16::try_from(lpm).ok()?, lines);
    c.rate = f64::from(rate);
    Some(c)
}

/// Start sending a chart: `ioc` 576 or 288, `lpm` 60..240, `lines` lines,
/// audio at `rate` (8000..48000). `picture(y, grey)` fills line y with
/// `sbx_wefax_width(ioc)` grey bytes (0 black) when asked. 1 if started.
#[no_mangle]
pub extern "C" fn sbx_wefax_tx_start(
    ioc: c_int,
    lpm: c_int,
    lines: u32,
    rate: u32,
    picture: Option<PicCb>,
) -> c_int {
    let (Some(cfg), Some(p)) = (tx_cfg(ioc, lpm, lines, rate), picture) else {
        return 0;
    };
    let Some(s) = st() else { return 0 };
    s.pic = Some(p);
    c_int::from(s.enc.start(cfg))
}

/// As `sbx_wefax_tx_read`, but frequency samples for Open705's transmit
/// path: Q15 of 4000 Hz, each the tone the audio would have there (1500
/// black to 2300 Hz white; the start and stop signals as black and white
/// alternating). Start the chart at 24000 for that path. Use this or
/// `sbx_wefax_tx_read` for a chart, not both. Samples only: nothing here
/// keys; the firmware's transmit check decides whether they go out.
///
/// # Safety
/// `out` must point to `n` writable samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_wefax_tx_read_freq(out: *mut i16, n: u32) -> u32 {
    if out.is_null() {
        return 0;
    }
    // SAFETY: the caller promises n samples.
    let out = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    let Some(s) = st() else { return 0 };
    let mut img = Pic(s.pic);
    let mut k = 0;
    for o in out.iter_mut() {
        match s.enc.next_freq_q15(&mut img) {
            Some(v) => {
                *o = v;
                k += 1;
            }
            None => break,
        }
    }
    k
}

/// Fill `out` with up to `n` samples; returns how many (0 when the chart is
/// finished or none was started).
///
/// # Safety
/// `out` must point to `n` writable samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_wefax_tx_read(out: *mut i16, n: u32) -> u32 {
    if out.is_null() {
        return 0;
    }
    // SAFETY: the caller promises n samples.
    let out = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    let Some(s) = st() else { return 0 };
    let mut img = Pic(s.pic);
    let mut k = 0;
    for o in out.iter_mut() {
        match s.enc.next_sample(&mut img) {
            Some(v) => {
                *o = v;
                k += 1;
            }
            None => break,
        }
    }
    k
}

/// Whole seconds a transmission takes (start tone to the end of the black
/// after the stop tone), rounded up; 0 if those settings are refused.
#[no_mangle]
pub extern "C" fn sbx_wefax_tx_seconds(ioc: c_int, lpm: c_int, lines: u32) -> u32 {
    match tx_cfg(ioc, lpm, lines, 12_000) {
        Some(c)
            if wefax::start_tone(c.ioc).is_some()
                && (wefax::LPM_MIN..=wefax::LPM_MAX).contains(&c.lpm) =>
        {
            libm::ceil(c.seconds()) as u32
        }
        _ => 0,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::sync::atomic::{AtomicU32, Ordering::Relaxed};
    use std::sync::Mutex;

    // WORK is a shared static, so the tests run one at a time.
    static LOCK: Mutex<()> = Mutex::new(());

    /// A work area big enough for the state, lent for the test (the `Vec`
    /// must outlive every call, so the caller keeps it).
    fn lend() -> Vec<u8> {
        let mut mem = vec![0u8; sbx_wefax_work_size() as usize];
        assert_eq!(
            unsafe { sbx_wefax_work_init(mem.as_mut_ptr().cast(), mem.len() as u32) },
            0
        );
        mem
    }

    #[test]
    fn with_no_work_area_every_call_does_nothing() {
        let _g = LOCK.lock().unwrap();
        sbx_wefax_work_done(); // clear any area a previous test left
                               // Pure functions (no state) still work.
        assert_eq!(sbx_wefax_width(288), 905);
        // State calls give their "none" value and touch no memory.
        assert_eq!(sbx_wefax_rx_busy(), 0);
        assert_eq!(sbx_wefax_rx_set_lpm(120), 0);
        assert_eq!(sbx_wefax_rx_set_shift(800), 0);
        assert_eq!(sbx_wefax_rx_set_clock_ppm(0), 0);
        assert_eq!(sbx_wefax_rx_tuning_hz(), 0);
        assert_eq!(sbx_wefax_tx_start(288, 120, 10, 12_000, Some(picture)), 0);
        let mut buf = [0i16; 8];
        assert_eq!(unsafe { sbx_wefax_tx_read(buf.as_mut_ptr(), 8) }, 0);
        assert_eq!(unsafe { sbx_wefax_tx_read_freq(buf.as_mut_ptr(), 8) }, 0);
        sbx_wefax_rx_reset();
        sbx_wefax_rx_set(Some(on_start), Some(on_line), Some(on_end));
        unsafe { sbx_wefax_rx_push(buf.as_ptr(), 8) };
    }

    #[test]
    fn work_init_refuses_a_second_area_and_small_or_null_memory() {
        let _g = LOCK.lock().unwrap();
        sbx_wefax_work_done();
        assert_eq!(
            unsafe { sbx_wefax_work_init(core::ptr::null_mut(), 1 << 20) },
            -1
        );
        let need = sbx_wefax_work_size();
        let mut small = vec![0u8; (need - 1) as usize];
        assert_eq!(
            unsafe { sbx_wefax_work_init(small.as_mut_ptr().cast(), small.len() as u32) },
            -2
        );
        let mut mem = vec![0u8; need as usize];
        assert_eq!(
            unsafe { sbx_wefax_work_init(mem.as_mut_ptr().cast(), mem.len() as u32) },
            0
        );
        let mut mem2 = vec![0u8; need as usize];
        assert_eq!(
            unsafe { sbx_wefax_work_init(mem2.as_mut_ptr().cast(), mem2.len() as u32) },
            -3
        );
        sbx_wefax_work_done();
    }

    static STARTS: AtomicU32 = AtomicU32::new(0);
    static LINES: AtomicU32 = AtomicU32::new(0);
    static ENDS: AtomicU32 = AtomicU32::new(0);
    static BAD: AtomicU32 = AtomicU32::new(0);

    extern "C" fn on_start(ioc: c_int) {
        if ioc != 288 {
            BAD.fetch_add(1, Relaxed);
        }
        STARTS.fetch_add(1, Relaxed);
    }
    extern "C" fn on_line(y: c_int, grey: *const u8, width: c_int) {
        if width != 905 || y != LINES.load(Relaxed) as c_int {
            BAD.fetch_add(1, Relaxed);
        }
        // SAFETY: the decoder passes `width` bytes.
        let px = unsafe { core::slice::from_raw_parts(grey, width as usize) };
        // Grey follows the line number in the middle of the line. (Not
        // black at the top: black lines after phasing read as phasing.)
        if (i32::from(px[450]) - (50 + y)).abs() > 6 {
            BAD.fetch_add(1, Relaxed);
        }
        LINES.fetch_add(1, Relaxed);
    }
    extern "C" fn on_end(lost: c_int) {
        if lost != 0 {
            BAD.fetch_add(1, Relaxed);
        }
        ENDS.fetch_add(1, Relaxed);
    }
    extern "C" fn picture(y: c_int, grey: *mut u8) {
        // SAFETY: the encoder passes 905 bytes for IOC 288.
        let px = unsafe { core::slice::from_raw_parts_mut(grey, 905) };
        px.fill((50 + y) as u8);
    }

    #[test]
    fn a_chart_goes_out_and_comes_back_through_the_c_interface() {
        let _g = LOCK.lock().unwrap();
        sbx_wefax_work_done();
        // The state lives in lent memory: hold it for the whole test.
        let mut _mem = lend();
        // Settings first (one test: the state is shared).
        assert_eq!((sbx_wefax_width(576), sbx_wefax_width(288)), (1810, 905));
        assert_eq!(
            (
                sbx_wefax_width(0),
                sbx_wefax_width(-1),
                sbx_wefax_width(1000)
            ),
            (0, 0, 0)
        );
        assert_eq!(sbx_wefax_tx_seconds(576, 300, 10), 0);
        assert_eq!(sbx_wefax_rx_set_shift(850), 1);
        assert_eq!(sbx_wefax_rx_set_shift(-5), 0);
        assert_eq!(sbx_wefax_rx_set_shift(800), 1);
        assert_eq!(sbx_wefax_rx_set_clock_ppm(4000), 0);
        assert_eq!(sbx_wefax_rx_set_clock_ppm(0), 1);
        sbx_wefax_rx_auto_slant(1);
        sbx_wefax_rx_set_width(0);
        assert_eq!(
            sbx_wefax_tx_start(352, 120, 10, 12_000, Some(picture)),
            0,
            "no start tone for IOC 352"
        );
        assert_eq!(
            sbx_wefax_tx_start(576, 30, 10, 12_000, Some(picture)),
            0,
            "too slow"
        );
        assert_eq!(
            sbx_wefax_tx_start(576, 120, 10, 12_000, None),
            0,
            "no picture callback"
        );
        assert_eq!(sbx_wefax_tx_start(288, 120, 100, 12_000, Some(picture)), 1);
        assert_eq!(sbx_wefax_tx_seconds(288, 120, 100), 5 + 30 + 50 + 5 + 10);
        assert_eq!(sbx_wefax_rx_set_lpm(30), 0);
        assert_eq!(sbx_wefax_rx_set_lpm(120), 1);
        sbx_wefax_rx_set(Some(on_start), Some(on_line), Some(on_end));
        sbx_wefax_rx_reset();
        let mut buf = [0i16; 512];
        let mut total = 0u32;
        loop {
            // SAFETY: buf is 512 samples.
            let n = unsafe { sbx_wefax_tx_read(buf.as_mut_ptr(), 512) };
            if n == 0 {
                break;
            }
            total += n;
            // SAFETY: n samples are valid.
            unsafe { sbx_wefax_rx_push(buf.as_ptr(), n) };
        }
        assert_eq!(total, 100 * 12_000);
        assert_eq!(STARTS.load(Relaxed), 1);
        assert_eq!(LINES.load(Relaxed), 100);
        assert_eq!(ENDS.load(Relaxed), 1);
        assert_eq!(BAD.load(Relaxed), 0);
        assert_eq!(sbx_wefax_rx_busy(), 0);
        assert_eq!(sbx_wefax_rx_tuning_hz(), 0);
        assert!(sbx_wefax_rx_slant_ppm().abs() < 10);
        // SAFETY: null is refused.
        assert_eq!(unsafe { sbx_wefax_tx_read(core::ptr::null_mut(), 4) }, 0);
        // SAFETY: null is refused.
        unsafe { sbx_wefax_rx_push(core::ptr::null(), 4) };

        // The same chart as the transmitter's frequency (started at 24 kHz),
        // FM-modulated here as the radio would, every other sample to 12 kHz.
        assert_eq!(sbx_wefax_tx_start(288, 120, 100, 24_000, Some(picture)), 1);
        for c in [&STARTS, &LINES, &ENDS] {
            c.store(0, Relaxed);
        }
        sbx_wefax_rx_reset();
        let mut f = [0i16; 999];
        let (mut phase, mut n, mut k) = (0.0f64, 0u32, 0usize);
        let (mut lo, mut hi) = (i16::MAX, i16::MIN);
        loop {
            // SAFETY: f is 999 samples.
            let got = unsafe { sbx_wefax_tx_read_freq(f.as_mut_ptr(), 999) } as usize;
            if got == 0 {
                break;
            }
            for &q in &f[..got] {
                lo = lo.min(q);
                hi = hi.max(q);
                phase += core::f64::consts::TAU * (f64::from(q) * 4000.0 / 32768.0) / 24_000.0;
                if n % 2 == 0 {
                    buf[k] = (16_000.0 * phase.sin()) as i16;
                    k += 1;
                    if k == buf.len() {
                        // SAFETY: k samples are valid.
                        unsafe { sbx_wefax_rx_push(buf.as_ptr(), k as u32) };
                        k = 0;
                    }
                }
                n += 1;
            }
        }
        // SAFETY: k samples are valid.
        unsafe { sbx_wefax_rx_push(buf.as_ptr(), k as u32) };
        assert_eq!(n, 100 * 24_000);
        // Black 1500 Hz (12288) to white 2300 Hz (18842).
        assert_eq!((lo, hi), (12_288, 18_842));
        // SAFETY: null is refused.
        assert_eq!(
            unsafe { sbx_wefax_tx_read_freq(core::ptr::null_mut(), 4) },
            0
        );
        assert_eq!(STARTS.load(Relaxed), 1);
        assert_eq!(LINES.load(Relaxed), 100);
        assert_eq!(ENDS.load(Relaxed), 1);
        assert_eq!(BAD.load(Relaxed), 0);
        // Release before `_mem` drops, so WORK never dangles.
        sbx_wefax_work_done();
    }
}
