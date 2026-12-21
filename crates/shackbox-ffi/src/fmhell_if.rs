//! C interface for FM Hell (see `include/shackbox_fmhell.h`).
//!
//! Both directions fit Open705's mode paths: receive takes the FM
//! discriminator (24 kHz, 5 units a Hz), transmit gives 3 frequency samples
//! a call. Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use hell::fm::{FmDecoder, FmModulator, DEFAULT_SHIFT_HZ};
use hell::{Speed, ROWS};

/// Columns the receive ring holds (about 2.3 s of picture).
const RING: usize = 20;
/// Frequency samples a transmit call gives (Open705's LINK_TX_PER).
const LINK_TX_PER: usize = 3;

struct Rx {
    dec: Option<FmDecoder>,
    ring: [[u8; ROWS]; RING],
    head: usize,
    len: usize,
    lost: u32,
    shift_hz: i32,
    reverse: bool,
    set: bool,
    speed: Speed,
}

/// Kept apart: the modulator starts with non-zero fields.
struct Tx {
    m: FmModulator,
}

struct GlobalRx(UnsafeCell<Rx>);
struct GlobalTx(UnsafeCell<Tx>);
// One task only.
unsafe impl Sync for GlobalRx {}
unsafe impl Sync for GlobalTx {}

static RX: GlobalRx = GlobalRx(UnsafeCell::new(Rx {
    dec: None,
    ring: [[0; ROWS]; RING],
    head: 0,
    len: 0,
    lost: 0,
    shift_hz: 0,
    reverse: false,
    set: false,
    speed: Speed::Feld,
}));
static TX: GlobalTx = GlobalTx(UnsafeCell::new(Tx {
    m: FmModulator::new(),
}));

fn rx() -> &'static mut Rx {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *RX.0.get() }
}

fn tx() -> &'static mut Tx {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *TX.0.get() }
}

fn restart(s: &mut Rx) {
    let shift = if s.set {
        s.shift_hz as f32
    } else {
        DEFAULT_SHIFT_HZ
    };
    s.dec = Some(FmDecoder::with_speed(shift, s.reverse, s.speed));
    s.head = 0;
    s.len = 0;
    s.lost = 0;
}

/// Set the receiver's shift (Hz between ink and blank, 20..=1000) and
/// polarity (`reverse` nonzero: ink is the lower frequency), and restart it.
/// Returns 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_fmhell_rx_init(shift_hz: c_int, reverse: c_int) -> c_int {
    if !(20..=1000).contains(&shift_hz) {
        return -1;
    }
    let s = rx();
    s.shift_hz = shift_hz;
    s.reverse = reverse != 0;
    s.set = true;
    restart(s);
    0
}

/// Receive speed: 0 Feld Hell (the default), 1 Slow Hell at 14 pixels a
/// second; restarts the receiver with the other settings kept. Returns 0,
/// or -1.
#[no_mangle]
pub extern "C" fn sbx_fmhell_rx_speed(speed: c_int) -> c_int {
    let Some(sp) = Speed::from_code(speed) else {
        return -1;
    };
    let s = rx();
    s.speed = sp;
    restart(s);
    0
}

/// Restart the receiver with the settings so far (245 Hz, ink up, if none):
/// the mode's `rx_start`.
#[no_mangle]
pub extern "C" fn sbx_fmhell_rx_start() {
    restart(rx());
}

/// Move the start of a column one pixel later (call until the picture reads).
#[no_mangle]
pub extern "C" fn sbx_fmhell_rx_slip() {
    if let Some(d) = rx().dec.as_mut() {
        d.slip_one();
    }
}

/// The radio's squelch: 0 holds the receiver closed (1 lets it judge).
#[no_mangle]
pub extern "C" fn sbx_fmhell_rx_allow(open: c_int) {
    if let Some(d) = rx().dec.as_mut() {
        d.allow(open != 0);
    }
}

/// Discriminator samples in (the mode's `rx_samples`).
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_fmhell_rx_samples(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let s = rx();
    let Some(d) = s.dec.as_mut() else { return };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    let (ring, head, len, lost) = (&mut s.ring, &mut s.head, &mut s.len, &mut s.lost);
    d.push(x, &mut |col| {
        if *len < RING {
            ring[(*head + *len) % RING] = *col;
            *len += 1;
        } else {
            *lost += 1;
        }
    });
}

/// Copy up to `max_cols` finished columns into `out` (7 bytes each, top
/// pixel first, 0 off to 255 on); returns how many.
///
/// # Safety
/// `out` points to `7 * max_cols` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fmhell_rx_read(out: *mut u8, max_cols: c_int) -> c_int {
    if out.is_null() || max_cols <= 0 {
        return 0;
    }
    let s = rx();
    let n = s.len.min(max_cols as usize);
    let o = unsafe { core::slice::from_raw_parts_mut(out, n * ROWS) };
    for k in 0..n {
        o[k * ROWS..(k + 1) * ROWS].copy_from_slice(&s.ring[s.head]);
        s.head = (s.head + 1) % RING;
    }
    s.len -= n;
    n as c_int
}

/// 1 while two levels about a shift apart are there.
#[no_mangle]
pub extern "C" fn sbx_fmhell_rx_signal() -> c_int {
    rx().dec.as_ref().is_some_and(|d| d.signal_present()) as c_int
}

/// Columns dropped because the ring was full.
#[no_mangle]
pub extern "C" fn sbx_fmhell_rx_lost() -> c_int {
    rx().lost.min(i32::MAX as u32) as c_int
}

/// Transmit shift and centre offset in Hz (see `FmModulator::configure`).
/// Returns 0, or -1 (out of range, or sending).
#[no_mangle]
pub extern "C" fn sbx_fmhell_tx_config(shift_hz: c_int, centre_hz: c_int) -> c_int {
    if tx().m.configure(shift_hz as f32, centre_hz as f32) {
        0
    } else {
        -1
    }
}

/// Transmit polarity: nonzero sends ink as the LOWER frequency (IZ8BLY's
/// FSK-Hell does). Returns 0, or -1 while sending.
#[no_mangle]
pub extern "C" fn sbx_fmhell_tx_polarity(ink_low: c_int) -> c_int {
    if tx().m.set_ink_low(ink_low != 0) {
        0
    } else {
        -1
    }
}

/// Transmit speed: 0 Feld Hell (the default), 1 Slow Hell. Returns 0, or
/// -1 (no such speed, or sending).
#[no_mangle]
pub extern "C" fn sbx_fmhell_tx_speed(speed: c_int) -> c_int {
    match Speed::from_code(speed) {
        Some(sp) if tx().m.set_speed(sp) => 0,
        _ => -1,
    }
}

/// Queue text (128 characters at most); returns bytes taken.
///
/// # Safety
/// `text` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_fmhell_tx_send(text: *const c_char) -> c_int {
    if text.is_null() {
        return 0;
    }
    tx().m.send(unsafe { CStr::from_ptr(text) }.to_bytes()) as c_int
}

/// Characters still waiting.
#[no_mangle]
pub extern "C" fn sbx_fmhell_tx_queued() -> c_int {
    tx().m.queued() as c_int
}

/// Begin sending the queue and end when it is out.
#[no_mangle]
pub extern "C" fn sbx_fmhell_tx_start() {
    tx().m.start();
}

/// The mode's `tx_sample`: writes `LINK_TX_PER` frequency samples (Q15 of
/// 4000 Hz); returns 1 while sending, 0 once finished.
///
/// # Safety
/// `out` points to `LINK_TX_PER` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_fmhell_tx_sample(_mic: i16, out: *mut i16) -> c_int {
    if out.is_null() {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, LINK_TX_PER) };
    let m = &mut tx().m;
    if !m.busy() {
        o.fill(0);
        return 0;
    }
    for v in o.iter_mut() {
        *v = m.next_sample().unwrap_or(0);
    }
    1
}

/// End now.
#[no_mangle]
pub extern "C" fn sbx_fmhell_tx_stop() {
    tx().m.abort();
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    fn send_and_read(shift: c_int, reverse: c_int, text: &core::ffi::CStr) -> (usize, u32) {
        assert_eq!(sbx_fmhell_rx_init(shift, reverse), 0);
        assert_eq!(sbx_fmhell_tx_config(shift, 0), 0);
        assert_eq!(
            unsafe { sbx_fmhell_tx_send(text.as_ptr()) },
            text.to_bytes().len() as c_int
        );
        sbx_fmhell_tx_start();
        let mut disc = vec![-750i16; 12_000];
        let mut out = [0i16; 3];
        while unsafe { sbx_fmhell_tx_sample(0, out.as_mut_ptr()) } == 1 {
            // Frequency (Q15 of 4000 Hz) to discriminator units (5 a Hz).
            disc.extend(
                out.iter()
                    .map(|&q| (q as f32 * 4000.0 / 32768.0 * 5.0) as i16),
            );
        }
        disc.extend(vec![-750i16; 12_000]);
        let (mut cols, mut lit) = (0, 0u32);
        let mut c = [0u8; 7 * 8];
        for chunk in disc.chunks(500) {
            unsafe { sbx_fmhell_rx_samples(chunk.as_ptr(), chunk.len() as c_int) };
            let n = unsafe { sbx_fmhell_rx_read(c.as_mut_ptr(), 8) } as usize;
            cols += n;
            lit += c[..n * 7].iter().filter(|&&v| v > 127).count() as u32;
        }
        (cols, lit)
    }

    #[test]
    fn text_out_of_tx_comes_back_as_a_picture_and_the_settings_are_checked() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_fmhell_rx_init(10, 0), -1);
        assert_eq!(sbx_fmhell_rx_init(2000, 0), -1);
        assert_eq!(sbx_fmhell_tx_config(3000, 0), -1);
        let (cols, lit) = send_and_read(300, 0, c"AB");
        let n = |c: u8| {
            hell::font::glyph(c)
                .unwrap()
                .iter()
                .map(|r| r.count_ones())
                .sum::<u32>()
        };
        let want = n(b'A') + n(b'B');
        let first = hell::font::glyph(b'A')
            .unwrap()
            .iter()
            .filter(|&&r| r & 0b10000 != 0)
            .count() as u32;
        assert!(cols >= 13, "{cols} columns");
        assert!(
            lit <= want && lit >= want - first,
            "{lit} lit pixels, font has {want}"
        );
        assert_eq!(sbx_fmhell_rx_lost(), 0);
        assert_eq!(sbx_fmhell_tx_queued(), 0);
        // Finished: no more samples.
        let mut out = [7i16; 3];
        assert_eq!(unsafe { sbx_fmhell_tx_sample(0, out.as_mut_ptr()) }, 0);
        assert_eq!(out, [0; 3]);
    }

    #[test]
    fn a_closed_radio_squelch_draws_nothing_and_start_keeps_the_settings() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_fmhell_rx_init(400, 1), 0);
        sbx_fmhell_rx_start();
        assert_eq!(rx().shift_hz, 400);
        assert!(rx().reverse);
        sbx_fmhell_rx_allow(0);
        let disc: Vec<i16> = (0..24_000)
            .map(|i| if (i / 196) % 2 == 0 { 1000 } else { -1000 })
            .collect();
        unsafe { sbx_fmhell_rx_samples(disc.as_ptr(), disc.len() as c_int) };
        assert_eq!(sbx_fmhell_rx_signal(), 0);
        let mut c = [0u8; 7];
        assert_eq!(unsafe { sbx_fmhell_rx_read(c.as_mut_ptr(), 1) }, 0);
    }

    #[test]
    fn slow_hell_needs_the_speed_on_both_ends_and_init_keeps_it() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_fmhell_rx_speed(5), -1);
        assert_eq!(sbx_fmhell_tx_speed(5), -1);
        assert_eq!(sbx_fmhell_rx_init(245, 0), 0);
        assert_eq!(sbx_fmhell_rx_speed(1), 0);
        assert_eq!(sbx_fmhell_tx_speed(1), 0);
        // A new shift keeps the speed.
        let (cols, lit) = send_and_read(300, 0, c"HI");
        assert_eq!(rx().speed, Speed::Slow);
        let n = |c: u8| {
            hell::font::glyph(c)
                .unwrap()
                .iter()
                .map(|r| r.count_ones())
                .sum::<u32>()
        };
        let want = n(b'H') + n(b'I');
        // H's first column (7 pixels) can be lost while the receiver opens.
        assert!((13..=18).contains(&cols), "{cols} columns");
        assert!(lit <= want && lit + 7 >= want, "{lit} lit pixels of {want}");
        // Back to Feld for the other tests.
        assert_eq!(sbx_fmhell_tx_speed(0), 0);
        assert_eq!(sbx_fmhell_rx_speed(0), 0);
    }

    #[test]
    fn null_pointers_and_stop_are_safe() {
        let _g = LOCK.lock().unwrap();
        sbx_fmhell_rx_init(300, 0);
        unsafe {
            sbx_fmhell_rx_samples(core::ptr::null(), 4);
            assert_eq!(sbx_fmhell_rx_read(core::ptr::null_mut(), 4), 0);
            assert_eq!(sbx_fmhell_tx_send(core::ptr::null()), 0);
            assert_eq!(sbx_fmhell_tx_sample(0, core::ptr::null_mut()), 0);
        }
        sbx_fmhell_tx_stop();
        sbx_fmhell_rx_slip();
    }
}
