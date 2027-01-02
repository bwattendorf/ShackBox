//! C interface for SSTV: Martin M1/M2/M3/M4, Scottie S1/S2/S3/S4/DX,
//! Robot 36/72, Wraase SC2-180, and PD50/90/120/160/180/240 (see
//! `include/shackbox_sstv.h`). Receive starts with Martin only, as before;
//! `sbx_sstv_rx_modes` lets the others in.
//!
//! Receive: 12 kHz audio in, callbacks out (start, line, end). Transmit:
//! audio samples out, the picture asked for line by line through a callback.
//! Integers and pointers only; one task.
//!
//! The `sbx_sstv_rxw_*` functions are the same receiver in memory the caller
//! gives (see `work`), sized for the modes wanted: a program that receives
//! only through them links none of this module's static state.

use core::cell::UnsafeCell;
use core::ffi::{c_int, c_void};
use core::mem::MaybeUninit;
use sstv::{
    Decoder, Encoder, Event, Image, Mode, SizedDecoder, SmallDecoder, ALL_MODES_MASK, FULL_BUF,
    MAX_WIDTH, SMALL_BUF, WIDTH,
};

use crate::work;

type StartCb = extern "C" fn(mode: c_int);
type LineCb = extern "C" fn(y: c_int, rgb: *const u8);
type EndCb = extern "C" fn(lost: c_int);
type PicCb = extern "C" fn(y: c_int, rgb: *mut u8);

/// The receiver and its callbacks.
struct Rx {
    dec: Decoder,
    on_start: Option<StartCb>,
    on_line: Option<LineCb>,
    on_end: Option<EndCb>,
}

/// The transmitter and its picture source. Apart from the receiver, so a
/// program that only receives does not link (and pay RAM for) it.
struct Tx {
    enc: Encoder,
    pic: Option<PicCb>,
}

// The states hold some non-zero starting values, which would put them in
// flash (.data). They are built on first use instead, so the statics are
// all zero.
struct Global<T>(UnsafeCell<MaybeUninit<T>>, UnsafeCell<bool>);
// One task only.
unsafe impl<T> Sync for Global<T> {}

static RX: Global<Rx> = Global(
    UnsafeCell::new(MaybeUninit::uninit()),
    UnsafeCell::new(false),
);
static TX: Global<Tx> = Global(
    UnsafeCell::new(MaybeUninit::uninit()),
    UnsafeCell::new(false),
);

fn rx() -> &'static mut Rx {
    // SAFETY: single task, and the callbacks must not call back in.
    unsafe {
        if !*RX.1.get() {
            // Made in place: the decoder is too big for a small task's stack.
            let p = (*RX.0.get()).as_mut_ptr();
            let dec = &mut *core::ptr::addr_of_mut!((*p).dec).cast::<MaybeUninit<Decoder>>();
            Decoder::init_in(dec).set_modes(MARTIN_ONLY);
            core::ptr::addr_of_mut!((*p).on_start).write(None);
            core::ptr::addr_of_mut!((*p).on_line).write(None);
            core::ptr::addr_of_mut!((*p).on_end).write(None);
            *RX.1.get() = true;
        }
        (*RX.0.get()).assume_init_mut()
    }
}

fn tx() -> &'static mut Tx {
    // SAFETY: single task, and the callback must not call back in.
    unsafe {
        if !*TX.1.get() {
            (*TX.0.get()).write(Tx {
                enc: Encoder::new(),
                pic: None,
            });
            *TX.1.get() = true;
        }
        (*TX.0.get()).assume_init_mut()
    }
}

/// Receive modes at start: Martin M1 and M2 (codes 1, 2), so a caller
/// written for 320 x 256 pictures only ever sees those.
const MARTIN_ONLY: u32 = 0b11;

fn mode_of(code: c_int) -> Option<Mode> {
    u8::try_from(code).ok().and_then(Mode::from_code)
}

/// Choose which modes may start a received picture: bit `code - 1` for each
/// (1 = M1, 2 = M2, 3 = S1, 4 = S2, 5 = SDX, 6 = Robot 36, 7 = Robot 72,
/// 8 = PD90, 9 = PD120, 10 = PD180, 11 = M3, 12 = M4, 13 = S3, 14 = S4,
/// 15 = Wraase SC2-180, 16 = PD50, 17 = PD160, 18 = PD240). At start only
/// M1 and M2 are on. Returns the mask now in force (unknown bits dropped).
#[no_mangle]
pub extern "C" fn sbx_sstv_rx_modes(mask: u32) -> u32 {
    let s = rx();
    s.dec.set_modes(mask);
    s.dec.modes()
}

/// Pixels in a line of `mode` (0 for an unknown mode).
#[no_mangle]
pub extern "C" fn sbx_sstv_width(mode: c_int) -> u32 {
    mode_of(mode).map_or(0, |m| m.width() as u32)
}

/// Lines in a picture of `mode` (0 for an unknown mode).
#[no_mangle]
pub extern "C" fn sbx_sstv_height(mode: c_int) -> u32 {
    mode_of(mode).map_or(0, |m| m.height() as u32)
}

/// Set the receive callbacks (any may be NULL). Does not reset a picture.
#[no_mangle]
pub extern "C" fn sbx_sstv_rx_set(
    start: Option<StartCb>,
    line: Option<LineCb>,
    end: Option<EndCb>,
) {
    let s = rx();
    s.on_start = start;
    s.on_line = line;
    s.on_end = end;
}

/// Give up any picture in progress and look for a new one.
#[no_mangle]
pub extern "C" fn sbx_sstv_rx_reset() {
    rx().dec.reset();
}

/// 1 while a picture is being received.
#[no_mangle]
pub extern "C" fn sbx_sstv_rx_busy() -> c_int {
    c_int::from(rx().dec.busy())
}

/// Feed `n` samples of 12 kHz audio.
///
/// # Safety
/// `x` must point to `n` readable samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_sstv_rx_push(x: *const i16, n: u32) {
    if x.is_null() {
        return;
    }
    // SAFETY: the caller promises n samples.
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    let s = rx();
    push_to(&mut s.dec, (s.on_start, s.on_line, s.on_end), x);
}

/// Feed a decoder of any size, its events to the callbacks.
fn push_to<const B: usize, const W: usize>(
    dec: &mut SizedDecoder<B, W>,
    (a, b, c): (Option<StartCb>, Option<LineCb>, Option<EndCb>),
    x: &[i16],
) {
    dec.push(x, |e| match e {
        Event::Start(m) => {
            if let Some(f) = a {
                f(c_int::from(m.code()));
            }
        }
        Event::Line { y, rgb } => {
            if let Some(f) = b {
                f(c_int::from(y), rgb.as_ptr());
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

struct Pic(Option<PicCb>);
impl Image for Pic {
    fn line(&mut self, y: usize, rgb: &mut [u8]) {
        match self.0 {
            Some(f) => f(y as c_int, rgb.as_mut_ptr()),
            None => rgb.fill(0),
        }
    }
}

/// Start sending a picture: `mode` a code as in `sbx_sstv_rx_modes`; `rate`
/// the sample rate wanted (8000..48000); `picture(y, rgb)` fills line y with
/// `sbx_sstv_width(mode)` pixels of R, G, B (3 bytes each) when asked. 1 if
/// started, 0 if not.
#[no_mangle]
pub extern "C" fn sbx_sstv_tx_start(mode: c_int, rate: u32, picture: Option<PicCb>) -> c_int {
    let (Some(m), Some(p)) = (mode_of(mode), picture) else {
        return 0;
    };
    let s = tx();
    s.pic = Some(p);
    c_int::from(s.enc.start(m, rate))
}

/// Fill `out` with up to `n` samples; returns how many (0 when the picture is
/// finished or none was started).
///
/// # Safety
/// `out` must point to `n` writable samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_sstv_tx_read(out: *mut i16, n: u32) -> u32 {
    if out.is_null() {
        return 0;
    }
    // SAFETY: the caller promises n samples.
    let out = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    let s = tx();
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

/// As `sbx_sstv_tx_read`, but frequency samples for Open705's transmit
/// path: Q15 of 4000 Hz, each the tone the audio would have there (1100
/// to 2300 Hz). Start the picture at 24000 for that path. Use this or
/// `sbx_sstv_tx_read` for a picture, not both. Samples only: nothing here
/// keys; the firmware's transmit check decides whether they go out.
///
/// # Safety
/// `out` must point to `n` writable samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_sstv_tx_read_freq(out: *mut i16, n: u32) -> u32 {
    if out.is_null() {
        return 0;
    }
    // SAFETY: the caller promises n samples.
    let out = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    let s = tx();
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

/// Seconds of a whole picture in `mode` (0 for an unknown mode).
#[no_mangle]
pub extern "C" fn sbx_sstv_seconds(mode: c_int) -> u32 {
    mode_of(mode).map_or(0, Mode::picture_seconds)
}

// ------------------------------------------------- receive in caller memory

/// A receiver in the caller's memory: the decoder (sized for the modes
/// asked for) and its callbacks.
struct RxIn<const B: usize, const W: usize> {
    dec: SizedDecoder<B, W>,
    on_start: Option<StartCb>,
    on_line: Option<LineCb>,
    on_end: Option<EndCb>,
}

type SmallRx = RxIn<SMALL_BUF, WIDTH>;
type FullRx = RxIn<FULL_BUF, MAX_WIDTH>;

/// Tags of the two receivers in a work area.
const TAG_SMALL: u32 = 0x5353_5631; // "SSV1"
const TAG_FULL: u32 = 0x5353_5632; // "SSV2"

/// True if the small receiver takes every mode of `modes`.
fn small_takes(modes: u32) -> bool {
    let want = modes & ALL_MODES_MASK;
    want & !SmallDecoder::fitting() == 0
}

/// Bytes of work area a receiver for `modes` (bits as in
/// `sbx_sstv_rx_modes`) needs: about 14 kB when they are all among Martin,
/// Scottie S1/S2 and Robot 36/72, about 31 kB with Scottie DX or a PD mode.
#[no_mangle]
pub extern "C" fn sbx_sstv_rxw_size(modes: u32) -> u32 {
    if small_takes(modes) {
        work::size::<SmallRx>()
    } else {
        work::size::<FullRx>()
    }
}

/// Make a receiver in `mem` (`len` bytes, any alignment; the caller's until
/// `sbx_sstv_rxw_done`), taking `modes`, no callbacks set. 0, -1 `mem` is
/// null, -2 `len` is under `sbx_sstv_rxw_size(modes)` (nothing written).
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_sstv_rxw_init(mem: *mut c_void, len: u32, modes: u32) -> c_int {
    let mask = modes;
    // SAFETY: the caller's memory; each closure writes every field in place.
    unsafe {
        if small_takes(modes) {
            work::place::<SmallRx>(mem, len, TAG_SMALL, |p| init_in(p, mask))
        } else {
            work::place::<FullRx>(mem, len, TAG_FULL, |p| init_in(p, mask))
        }
    }
}

/// Fill a receiver in place, field by field (the decoder is too big for the
/// stack of the firmware's tasks).
///
/// # Safety
/// `p` points at memory for an `RxIn<B, W>`.
unsafe fn init_in<const B: usize, const W: usize>(p: *mut RxIn<B, W>, mask: u32) {
    // SAFETY: every field written through the caller's pointer.
    unsafe {
        let dec = &mut *core::ptr::addr_of_mut!((*p).dec).cast::<MaybeUninit<SizedDecoder<B, W>>>();
        SizedDecoder::init_in(dec).set_modes(mask);
        core::ptr::addr_of_mut!((*p).on_start).write(None);
        core::ptr::addr_of_mut!((*p).on_line).write(None);
        core::ptr::addr_of_mut!((*p).on_end).write(None);
    }
}

/// The receiver in a work area, of either size.
enum RxRef<'a> {
    Small(&'a mut SmallRx),
    Full(&'a mut FullRx),
}

/// # Safety
/// `mem` is null or a work area given to `sbx_sstv_rxw_init`.
unsafe fn rxw<'a>(mem: *mut c_void) -> Option<RxRef<'a>> {
    // SAFETY: as the caller promises; one task.
    unsafe {
        if let Some(r) = work::get::<SmallRx>(mem, TAG_SMALL) {
            return Some(RxRef::Small(r));
        }
        work::get::<FullRx>(mem, TAG_FULL).map(RxRef::Full)
    }
}

/// Run `$body` with `$r` the work area's receiver (of either size), or give
/// `$none` for a bad area.
macro_rules! with_rxw {
    ($mem:expr, $r:ident => $body:expr, $none:expr) => {
        // SAFETY: the C caller's promise on `mem`.
        match unsafe { rxw($mem) } {
            Some(RxRef::Small($r)) => $body,
            Some(RxRef::Full($r)) => $body,
            None => $none,
        }
    };
}

/// As `sbx_sstv_rx_modes`, for the receiver in `mem`: the mask now in force,
/// which leaves out modes its size does not take (0 for a bad `mem`).
///
/// # Safety
/// `mem` is null or a work area given to `sbx_sstv_rxw_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sstv_rxw_modes(mem: *mut c_void, mask: u32) -> u32 {
    with_rxw!(mem, r => {
        r.dec.set_modes(mask);
        r.dec.modes()
    }, 0)
}

/// As `sbx_sstv_rx_set`, for the receiver in `mem`.
///
/// # Safety
/// `mem` is null or a work area given to `sbx_sstv_rxw_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sstv_rxw_set(
    mem: *mut c_void,
    start: Option<StartCb>,
    line: Option<LineCb>,
    end: Option<EndCb>,
) {
    with_rxw!(mem, r => {
        r.on_start = start;
        r.on_line = line;
        r.on_end = end;
    }, ())
}

/// As `sbx_sstv_rx_reset`, for the receiver in `mem`.
///
/// # Safety
/// `mem` is null or a work area given to `sbx_sstv_rxw_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sstv_rxw_reset(mem: *mut c_void) {
    with_rxw!(mem, r => r.dec.reset(), ())
}

/// As `sbx_sstv_rx_busy`, for the receiver in `mem` (0 for a bad `mem`).
///
/// # Safety
/// `mem` is null or a work area given to `sbx_sstv_rxw_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sstv_rxw_busy(mem: *mut c_void) -> c_int {
    with_rxw!(mem, r => c_int::from(r.dec.busy()), 0)
}

/// How the signal of the picture in `mem`'s receiver is, or was (the last
/// one, if none is on): 1 gone now, 2 it went and came back, 4 the picture
/// was joined late (started by its syncs, its VIS not heard), 8 a picture is
/// on and its last two syncs or more were not found. 0 for a bad `mem`. Not
/// from inside a callback.
///
/// # Safety
/// `mem` is null or a work area given to `sbx_sstv_rxw_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sstv_rxw_signal(mem: *mut c_void) -> u32 {
    with_rxw!(mem, r => {
        u32::from(r.dec.gone())
            | u32::from(r.dec.resumed()) << 1
            | u32::from(r.dec.joined()) << 2
            | u32::from(r.dec.missing()) << 3
    }, 0)
}

/// As `sbx_sstv_rx_push`, for the receiver in `mem`.
///
/// # Safety
/// `mem` is null or a work area given to `sbx_sstv_rxw_init`; `x` points to
/// `n` readable samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_sstv_rxw_push(mem: *mut c_void, x: *const i16, n: u32) {
    if x.is_null() {
        return;
    }
    // SAFETY: the caller promises n samples.
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    with_rxw!(mem, r => push_to(&mut r.dec, (r.on_start, r.on_line, r.on_end), x), ())
}

/// Mark the work area unused (later calls with it are refused); the caller
/// may then free it. Nothing else to undo.
///
/// # Safety
/// `mem` is null or a work area given to `sbx_sstv_rxw_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sstv_rxw_done(mem: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe {
        work::done::<SmallRx>(mem, TAG_SMALL);
        work::done::<FullRx>(mem, TAG_FULL);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::sync::atomic::{AtomicU32, Ordering::Relaxed};

    static STARTS: AtomicU32 = AtomicU32::new(0);
    static LINES: AtomicU32 = AtomicU32::new(0);
    static ENDS: AtomicU32 = AtomicU32::new(0);
    static BAD: AtomicU32 = AtomicU32::new(0);

    extern "C" fn on_start(mode: c_int) {
        assert_eq!(mode, 2);
        STARTS.fetch_add(1, Relaxed);
    }
    extern "C" fn on_line(y: c_int, rgb: *const u8) {
        // SAFETY: the decoder passes 960 bytes.
        let px = unsafe { core::slice::from_raw_parts(rgb, 960) };
        // The picture is a green ramp down the picture; allow the receiver's
        // small error but not a wrong line number.
        let want = y;
        let g = i32::from(px[3 * 160 + 1]);
        if (g - want).abs() > 12 && y > 2 {
            BAD.fetch_add(1, Relaxed);
        }
        LINES.fetch_add(1, Relaxed);
    }
    extern "C" fn on_end(lost: c_int) {
        assert_eq!(lost, 0);
        ENDS.fetch_add(1, Relaxed);
    }
    extern "C" fn picture(y: c_int, rgb: *mut u8) {
        // SAFETY: the encoder passes 960 bytes.
        let px = unsafe { core::slice::from_raw_parts_mut(rgb, 960) };
        for x in 0..320 {
            px[x * 3] = (x * 255 / 319) as u8;
            px[x * 3 + 1] = y as u8;
            px[x * 3 + 2] = 128;
        }
    }

    #[test]
    fn a_picture_goes_out_and_comes_back_through_the_c_interface() {
        assert_eq!(
            sbx_sstv_tx_start(19, 12_000, Some(picture)),
            0,
            "unknown mode"
        );
        assert_eq!(
            sbx_sstv_tx_start(0, 12_000, Some(picture)),
            0,
            "unknown mode"
        );
        assert_eq!(sbx_sstv_tx_start(2, 12_000, None), 0, "no picture callback");
        assert_eq!(sbx_sstv_seconds(2), Mode::M2.picture_seconds());
        assert_eq!(sbx_sstv_tx_start(2, 12_000, Some(picture)), 1);
        sbx_sstv_rx_set(Some(on_start), Some(on_line), Some(on_end));
        sbx_sstv_rx_reset();
        let mut buf = [0i16; 512];
        loop {
            // SAFETY: buf is 512 samples.
            let n = unsafe { sbx_sstv_tx_read(buf.as_mut_ptr(), 512) };
            if n == 0 {
                break;
            }
            // SAFETY: n samples are valid.
            unsafe { sbx_sstv_rx_push(buf.as_ptr(), n) };
        }
        // The tail a real transmission has.
        let tail = [0i16; 600];
        // SAFETY: 600 samples.
        unsafe { sbx_sstv_rx_push(tail.as_ptr(), 600) };
        assert_eq!(STARTS.load(Relaxed), 1);
        assert_eq!(LINES.load(Relaxed), 256);
        assert_eq!(ENDS.load(Relaxed), 1);
        assert_eq!(BAD.load(Relaxed), 0);
        assert_eq!(sbx_sstv_rx_busy(), 0);
        // SAFETY: null is refused.
        assert_eq!(unsafe { sbx_sstv_tx_read(core::ptr::null_mut(), 4) }, 0);

        // Robot 36 (code 6) is not received until it is enabled: a caller
        // written for Martin's 320 x 256 never sees it.
        let send = |mode: c_int| {
            assert_eq!(sbx_sstv_tx_start(mode, 12_000, Some(picture)), 1);
            let mut buf = [0i16; 512];
            loop {
                // SAFETY: buf is 512 samples.
                let n = unsafe { sbx_sstv_tx_read(buf.as_mut_ptr(), 512) };
                if n == 0 {
                    break;
                }
                // SAFETY: n samples are valid.
                unsafe { sbx_sstv_rx_push(buf.as_ptr(), n) };
            }
            // SAFETY: 600 samples.
            unsafe { sbx_sstv_rx_push(tail.as_ptr(), 600) };
        };
        send(6);
        assert_eq!(
            STARTS.load(Relaxed),
            1,
            "Robot 36 must not start while only Martin is on"
        );
        assert_eq!(
            sbx_sstv_rx_modes(0xffff_ffff),
            0x3_ffff,
            "unknown bits dropped"
        );
        sbx_sstv_rx_set(Some(r36_start), Some(r36_line), Some(r36_end));
        send(6);
        assert_eq!(
            R36.load(Relaxed),
            1 + 240 * 2 + 4,
            "start, 240 good lines, end"
        );
        assert_eq!(sbx_sstv_rx_modes(0b11), 0b11);

        // The frequency output for the radio's path: the library's own
        // samples, the whole picture, as many as the audio's.
        assert_eq!(sbx_sstv_tx_start(1, 24_000, Some(picture)), 1);
        let mut enc = Encoder::new();
        assert!(enc.start(Mode::M1, 24_000));
        let mut img = Pic(Some(picture));
        let (mut n_freq, mut same) = (0usize, true);
        loop {
            // SAFETY: buf is 512 samples.
            let n = unsafe { sbx_sstv_tx_read_freq(buf.as_mut_ptr(), 512) } as usize;
            if n == 0 {
                break;
            }
            for &v in &buf[..n] {
                same &= enc.next_freq_q15(&mut img) == Some(v);
                // 1100..2300 Hz at 8.192 units a hertz.
                same &= (9_011..=18_842).contains(&v);
            }
            n_freq += n;
        }
        assert!(
            same,
            "the C output differs from the library's, or is out of range"
        );
        assert!(enc.next_freq_q15(&mut img).is_none());
        assert_eq!(sbx_sstv_tx_start(1, 24_000, Some(picture)), 1);
        let mut n_audio = 0usize;
        loop {
            // SAFETY: buf is 512 samples.
            let n = unsafe { sbx_sstv_tx_read(buf.as_mut_ptr(), 512) } as usize;
            if n == 0 {
                break;
            }
            n_audio += n;
        }
        assert_eq!(n_freq, n_audio);
        // SAFETY: null is refused.
        assert_eq!(
            unsafe { sbx_sstv_tx_read_freq(core::ptr::null_mut(), 4) },
            0
        );
    }

    static R36: AtomicU32 = AtomicU32::new(0);
    extern "C" fn r36_start(mode: c_int) {
        if mode == 6 {
            R36.fetch_add(1, Relaxed);
        }
    }
    extern "C" fn r36_line(y: c_int, rgb: *const u8) {
        // SAFETY: the decoder passes 960 bytes for Robot 36.
        let px = unsafe { core::slice::from_raw_parts(rgb, 960) };
        // Green follows the line number (it went through Y, R-Y, B-Y).
        if (0..240).contains(&y) && (i32::from(px[3 * 160 + 1]) - y).abs() <= 12 {
            R36.fetch_add(2, Relaxed);
        }
    }
    extern "C" fn r36_end(lost: c_int) {
        if lost == 0 {
            R36.fetch_add(4, Relaxed);
        }
    }

    #[test]
    fn sizes_and_times_of_every_mode() {
        for code in 1..=10 {
            assert!(sbx_sstv_seconds(code) > 30, "code {code}");
            assert!(matches!(sbx_sstv_width(code), 320 | 640));
            assert!((240..=496).contains(&sbx_sstv_height(code)));
        }
        // The modes added 2026-12-22 (codes 11..=18).
        for code in 11..=18 {
            assert!(sbx_sstv_seconds(code) > 20, "code {code}");
            assert!(
                matches!(sbx_sstv_width(code), 320 | 512 | 640),
                "code {code}"
            );
            assert!(
                matches!(sbx_sstv_height(code), 128 | 256 | 400 | 496),
                "code {code}"
            );
        }
        assert_eq!((sbx_sstv_width(9), sbx_sstv_height(9)), (640, 496));
        assert_eq!((sbx_sstv_width(6), sbx_sstv_height(6)), (320, 240));
        assert_eq!((sbx_sstv_width(11), sbx_sstv_height(11)), (320, 128), "M3");
        assert_eq!(
            (sbx_sstv_width(17), sbx_sstv_height(17)),
            (512, 400),
            "PD160"
        );
        assert_eq!(
            (sbx_sstv_width(18), sbx_sstv_height(18)),
            (640, 496),
            "PD240"
        );
        assert_eq!(
            (sbx_sstv_width(19), sbx_sstv_height(0), sbx_sstv_seconds(-1)),
            (0, 0, 0)
        );
    }

    // ------------------------------------------- receive in caller memory

    static W_STARTS: AtomicU32 = AtomicU32::new(0);
    static W_MODE: AtomicU32 = AtomicU32::new(0);
    static W_LINES: AtomicU32 = AtomicU32::new(0);
    static W_BAD: AtomicU32 = AtomicU32::new(0);
    static W_ENDS: AtomicU32 = AtomicU32::new(0);

    extern "C" fn w_start(mode: c_int) {
        W_STARTS.fetch_add(1, Relaxed);
        W_MODE.store(mode as u32, Relaxed);
    }
    extern "C" fn w_line(y: c_int, rgb: *const u8) {
        // SAFETY: at least 960 bytes (every mode is 320 or 640 wide).
        let px = unsafe { core::slice::from_raw_parts(rgb, 960) };
        if (i32::from(px[3 * 160 + 1]) - (y & 0xff)).abs() > 12 && y > 2 {
            W_BAD.fetch_add(1, Relaxed);
        }
        W_LINES.fetch_add(1, Relaxed);
    }
    extern "C" fn w_end(lost: c_int) {
        if lost == 0 {
            W_ENDS.fetch_add(1, Relaxed);
        }
    }

    /// Green follows the line, as `picture` above, at any width.
    struct Ramp(usize);
    impl Image for Ramp {
        fn line(&mut self, y: usize, rgb: &mut [u8]) {
            for x in 0..self.0 {
                rgb[x * 3] = (x * 255 / (self.0 - 1)) as u8;
                rgb[x * 3 + 1] = y as u8;
                rgb[x * 3 + 2] = 128;
            }
        }
    }

    /// A picture in `mode` from our own encoder (not the static one the other
    /// test uses), and a tail.
    fn audio(mode: Mode) -> Vec<i16> {
        let mut e = Encoder::new();
        assert!(e.start(mode, 12_000));
        let mut img = Ramp(mode.width());
        let mut v = Vec::new();
        while let Some(s) = e.next_sample(&mut img) {
            v.push(s);
        }
        v.extend([0i16; 600]);
        v
    }

    fn feed(mem: *mut c_void, x: &[i16]) {
        for c in x.chunks(512) {
            // SAFETY: c.len() samples; mem is the test's area (or refused).
            unsafe { sbx_sstv_rxw_push(mem, c.as_ptr(), c.len() as u32) };
        }
    }

    fn counts() -> [u32; 5] {
        [
            W_STARTS.load(Relaxed),
            W_MODE.load(Relaxed),
            W_LINES.load(Relaxed),
            W_BAD.load(Relaxed),
            W_ENDS.load(Relaxed),
        ]
    }

    fn zero() {
        for c in [&W_STARTS, &W_MODE, &W_LINES, &W_BAD, &W_ENDS] {
            c.store(0, Relaxed);
        }
    }

    #[test]
    fn a_receiver_in_caller_memory() {
        let small = sbx_sstv_rxw_size(MARTIN_ONLY);
        let full = sbx_sstv_rxw_size(0x3ff);
        assert!(small * 2 < full, "{small} against {full}");
        assert_eq!(
            sbx_sstv_rxw_size(1 << 5 | 1 << 2),
            small,
            "Robot 36 and Scottie S1 fit the small one"
        );
        assert_eq!(
            sbx_sstv_rxw_size(1 << 4),
            full,
            "Scottie DX needs the full one"
        );
        assert_eq!(sbx_sstv_rxw_size(1 << 7), full, "PD90 needs the full one");

        // Odd addresses too: the area need not be aligned.
        let mut mem = vec![0u8; full as usize + 3];
        let m = mem[3..].as_mut_ptr().cast::<c_void>();
        // SAFETY (all calls below): m is the test's own memory of the length given.
        unsafe {
            assert_eq!(sbx_sstv_rxw_init(core::ptr::null_mut(), full, 3), -1);
            assert_eq!(sbx_sstv_rxw_init(m, small - 1, 3), -2, "one byte short");
            // Nothing was made: every call refuses it.
            assert_eq!(sbx_sstv_rxw_modes(m, 3), 0);
            assert_eq!(sbx_sstv_rxw_busy(m), 0);
            sbx_sstv_rxw_set(m, Some(w_start), Some(w_line), Some(w_end));
            zero();
            feed(m, &audio(Mode::M1));
            assert_eq!(counts(), [0; 5], "a refused area receives nothing");
            assert_eq!(
                sbx_sstv_rxw_init(m, small, 0x3ff),
                -2,
                "every mode needs the full size"
            );

            // The small one: Martin M1, all its lines.
            assert_eq!(sbx_sstv_rxw_init(m, small, 3), 0);
            assert_eq!(
                sbx_sstv_rxw_modes(m, 0x3ff),
                0b110_1111,
                "only the modes the small one takes"
            );
            assert_eq!(sbx_sstv_rxw_modes(m, 3), 3);
            sbx_sstv_rxw_set(m, Some(w_start), Some(w_line), Some(w_end));
            sbx_sstv_rxw_reset(m);
            zero();
            let x = audio(Mode::M1);
            feed(m, &x[..x.len() / 2]);
            assert_eq!(sbx_sstv_rxw_busy(m), 1, "half way through");
            feed(m, &x[x.len() / 2..]);
            assert_eq!(counts(), [1, 1, 256, 0, 1]);
            assert_eq!(sbx_sstv_rxw_busy(m), 0);
            // Robot 36 is not on: nothing starts.
            zero();
            feed(m, &audio(Mode::R36));
            assert_eq!(counts(), [0; 5]);

            // The full one: PD90 asked for and received.
            sbx_sstv_rxw_done(m);
            assert_eq!(sbx_sstv_rxw_modes(m, 3), 0, "done: refused");
            assert_eq!(sbx_sstv_rxw_init(m, full + 3, 1 << 7), 0);
            assert_eq!(sbx_sstv_rxw_modes(m, 0xffff_ffff), 0x3_ffff);
            assert_eq!(sbx_sstv_rxw_modes(m, 1 << 7), 1 << 7);
            sbx_sstv_rxw_set(m, Some(w_start), Some(w_line), Some(w_end));
            zero();
            feed(m, &audio(Mode::PD90));
            assert_eq!(counts(), [1, 8, 256, 0, 1]);
            sbx_sstv_rxw_done(m);
            assert_eq!(sbx_sstv_rxw_busy(m), 0);
            // A null sample pointer is ignored.
            sbx_sstv_rxw_push(m, core::ptr::null(), 10);
        }
    }

    #[test]
    fn the_signal_of_a_work_area_is_told() {
        // Martin M2 from its middle on: joined late, then gone.
        // SAFETY: the buffer is as big as asked for and outlives its use.
        unsafe {
            assert_eq!(sbx_sstv_rxw_signal(core::ptr::null_mut()), 0);
            let n = sbx_sstv_rxw_size(3);
            let mut buf = vec![0u64; n as usize / 8 + 1];
            let m = buf.as_mut_ptr().cast();
            assert_eq!(sbx_sstv_rxw_init(m, n, 3), 0);
            assert_eq!(sbx_sstv_rxw_signal(m), 0);
            let x = audio(Mode::M2);
            feed(m, &x[x.len() / 2..x.len() * 3 / 4]);
            assert_eq!(sbx_sstv_rxw_signal(m), 4);
            feed(m, &[0; 12_000 * 3]);
            assert_eq!(sbx_sstv_rxw_signal(m), 1 | 4 | 8);
            sbx_sstv_rxw_done(m);
            assert_eq!(sbx_sstv_rxw_signal(m), 0);
        }
    }
}
