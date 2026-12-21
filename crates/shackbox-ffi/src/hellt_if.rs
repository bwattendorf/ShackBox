//! C interface for the Hell picture receiver (see `include/shackbox_hellt.h`):
//! Feld Hell and FSK Hell at full resolution, 14 slots a column at 245 slots
//! a second, from a clock of the receiver's own (`hell::picture`). Receive
//! only; audio in, columns of 14 grey slots out of a ring. Integers and
//! pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use hell::picture::{Keying, PictureRx, TRIM_MAX_PPM};
use hell::tall::TALL_ROWS;

/// Columns the ring holds (about 1.1 s of picture).
const RING: usize = 20;

struct Rx {
    dec: Option<PictureRx>,
    ring: [[u8; TALL_ROWS]; RING],
    head: usize,
    len: usize,
    lost: u32,
    /// Kept across a new start.
    auto: bool,
    trim_ppm: i32,
}

struct Global(UnsafeCell<Rx>);
// One task only.
unsafe impl Sync for Global {}

static RX: Global = Global(UnsafeCell::new(Rx {
    dec: None,
    ring: [[0; TALL_ROWS]; RING],
    head: 0,
    len: 0,
    lost: 0,
    auto: false,
    trim_ppm: 0,
}));

fn rx() -> &'static mut Rx {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *RX.0.get() }
}

fn tone_ok(rate_hz: c_int, hz: c_int) -> bool {
    (300..=3000).contains(&hz) && hz <= rate_hz / 2 - 300
}

fn start(rate_hz: c_int, ink_hz: c_int, keying: Keying) {
    let s = rx();
    let mut d = PictureRx::new(rate_hz as u32, ink_hz as f32, keying);
    d.set_trim_ppm(s.trim_ppm);
    d.set_auto(s.auto);
    s.dec = Some(d);
    s.head = 0;
    s.len = 0;
    s.lost = 0;
}

/// Start (or restart) the receiver for Feld Hell at `rate_hz` (8000, 12000,
/// 24000 or 48000) with the tone at `tone_hz` (300..3000). Returns 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_hellt_rx_init(rate_hz: c_int, tone_hz: c_int) -> c_int {
    if !matches!(rate_hz, 8000 | 12_000 | 24_000 | 48_000) || !tone_ok(rate_hz, tone_hz) {
        return -1;
    }
    start(rate_hz, tone_hz, Keying::Tone);
    0
}

/// Start (or restart) the receiver for FSK Hell: ink on `ink_hz`, blank on
/// `blank_hz` (both 300..3000, 20..1000 Hz apart, either way round).
/// Returns 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_hellt_rx_fsk(rate_hz: c_int, ink_hz: c_int, blank_hz: c_int) -> c_int {
    let apart = (ink_hz - blank_hz).abs();
    if !matches!(rate_hz, 8000 | 12_000 | 24_000 | 48_000)
        || !tone_ok(rate_hz, ink_hz)
        || !tone_ok(rate_hz, blank_hz)
        || !(20..=1000).contains(&apart)
    {
        return -1;
    }
    start(
        rate_hz,
        ink_hz,
        Keying::Fsk {
            blank_hz: blank_hz as f32,
        },
    );
    0
}

/// Follow the blank band between the lines (column start and clock): 1 on,
/// 0 off (the trim set by `sbx_hellt_rx_trim` again).
#[no_mangle]
pub extern "C" fn sbx_hellt_rx_auto(on: c_int) {
    let s = rx();
    s.auto = on != 0;
    if let Some(d) = s.dec.as_mut() {
        d.set_auto(s.auto);
    }
}

/// The clock against 245 slots a second, ppm (+: faster), within +-20000.
#[no_mangle]
pub extern "C" fn sbx_hellt_rx_trim(ppm: c_int) {
    let s = rx();
    s.trim_ppm = ppm.clamp(-TRIM_MAX_PPM, TRIM_MAX_PPM);
    if let Some(d) = s.dec.as_mut() {
        d.set_trim_ppm(s.trim_ppm);
    }
}

/// The clock trim in use, ppm (auto's own while auto is on).
#[no_mangle]
pub extern "C" fn sbx_hellt_rx_clock() -> c_int {
    let s = rx();
    s.dec.as_ref().map_or(s.trim_ppm, |d| d.trim_ppm())
}

/// 1 while auto is following text (it has seen the blank band).
#[no_mangle]
pub extern "C" fn sbx_hellt_rx_locked() -> c_int {
    rx().dec.as_ref().is_some_and(|d| d.auto_locked()) as c_int
}

/// Move the start of a column one slot later (14 slips come back round).
#[no_mangle]
pub extern "C" fn sbx_hellt_rx_slip() {
    if let Some(d) = rx().dec.as_mut() {
        d.slip_one();
    }
}

/// Audio in.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_hellt_rx_push(x: *const i16, n: c_int) {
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

/// Copy up to `max_cols` finished columns into `out` (14 bytes each, top
/// slot first, 0 off to 255 on); returns how many.
///
/// # Safety
/// `out` points to `14 * max_cols` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_hellt_rx_read(out: *mut u8, max_cols: c_int) -> c_int {
    if out.is_null() || max_cols <= 0 {
        return 0;
    }
    let s = rx();
    let n = s.len.min(max_cols as usize);
    let o = unsafe { core::slice::from_raw_parts_mut(out, n * TALL_ROWS) };
    for k in 0..n {
        o[k * TALL_ROWS..(k + 1) * TALL_ROWS].copy_from_slice(&s.ring[s.head]);
        s.head = (s.head + 1) % RING;
    }
    s.len -= n;
    n as c_int
}

/// 1 while a signal stands above the noise.
#[no_mangle]
pub extern "C" fn sbx_hellt_rx_signal() -> c_int {
    rx().dec.as_ref().is_some_and(|d| d.signal_present()) as c_int
}

/// Columns dropped because the ring was full.
#[no_mangle]
pub extern "C" fn sbx_hellt_rx_lost() -> c_int {
    rx().lost.min(i32::MAX as u32) as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    /// Slots (bit 0 first) of `cols` columns keyed on a 1 kHz tone at 8 kHz.
    fn audio(cols: &[u16]) -> Vec<i16> {
        let slot = 8000.0 / 245.0;
        let slots: Vec<bool> = cols
            .iter()
            .flat_map(|&c| (0..14).map(move |k| c >> k & 1 == 1))
            .collect();
        let lead = 120usize;
        let n = ((slots.len() + 2 * lead) as f64 * slot) as usize;
        let mut env = 0.0f64;
        let mut v = vec![0i16; 4000];
        v.extend((0..n).map(|i| {
            let k = (i as f64 / slot) as usize;
            let on = k >= lead && slots.get(k - lead).copied().unwrap_or(false);
            env += ((on as u8 as f64) - env) * 0.35;
            (8000.0 * env * (2.0 * std::f64::consts::PI * 1000.0 * i as f64 / 8000.0).sin()) as i16
        }));
        v.extend(vec![0i16; 4000]);
        v
    }

    #[test]
    fn settings_are_checked_and_a_picture_comes_through_the_ring() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_hellt_rx_init(11_025, 1000), -1);
        assert_eq!(sbx_hellt_rx_init(8000, 100), -1);
        assert_eq!(sbx_hellt_rx_init(8000, 1000), 0);
        // A tall stroke in every column from slot 2 to slot 11.
        let cols = vec![0b0000_1111_1111_1100u16; 16];
        let a = audio(&cols);
        let mut best = 0;
        for slip in 0..14 {
            assert_eq!(sbx_hellt_rx_init(8000, 1000), 0);
            for _ in 0..slip {
                sbx_hellt_rx_slip();
            }
            let mut got = Vec::new();
            let mut c = [0u8; 14 * 8];
            for chunk in a.chunks(500) {
                unsafe { sbx_hellt_rx_push(chunk.as_ptr(), chunk.len() as c_int) };
                let n = unsafe { sbx_hellt_rx_read(c.as_mut_ptr(), 8) } as usize;
                got.extend(c[..n * 14].chunks(14).map(|x| x.to_vec()));
            }
            // Columns that read the stroke in its place: lit from slot 2
            // to 11 (bottom first, so the top-first index is 13 - slot).
            let ok = got
                .iter()
                .filter(|c| (0..14).all(|r| (c[r] > 127) == (2..=11).contains(&(13 - r))))
                .count();
            best = best.max(ok);
        }
        assert!(
            best >= 12,
            "{best} of 16 columns read right at the best slip"
        );
        assert_eq!(sbx_hellt_rx_lost(), 0);
    }

    #[test]
    fn fsk_settings_are_checked_and_auto_and_trim_are_kept_across_a_start() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_hellt_rx_fsk(8000, 980, 1225), 0);
        assert_eq!(sbx_hellt_rx_fsk(8000, 1225, 980), 0);
        assert_eq!(sbx_hellt_rx_fsk(8000, 980, 990), -1);
        assert_eq!(sbx_hellt_rx_fsk(8000, 500, 2000), -1);
        assert_eq!(sbx_hellt_rx_fsk(8000, 980, 3900), -1);
        assert_eq!(sbx_hellt_rx_fsk(11_025, 980, 1225), -1);
        sbx_hellt_rx_trim(99_999);
        assert_eq!(sbx_hellt_rx_clock(), 20_000);
        sbx_hellt_rx_trim(-3000);
        assert_eq!(sbx_hellt_rx_init(8000, 1000), 0);
        assert_eq!(sbx_hellt_rx_clock(), -3000);
        sbx_hellt_rx_auto(1);
        assert_eq!(sbx_hellt_rx_fsk(8000, 980, 1225), 0);
        assert!(rx().dec.as_ref().unwrap().auto());
        assert_eq!(sbx_hellt_rx_locked(), 0);
        sbx_hellt_rx_auto(0);
        sbx_hellt_rx_trim(0);
        assert!(!rx().dec.as_ref().unwrap().auto());
    }

    #[test]
    fn null_pointers_and_no_receiver_are_safe() {
        let _g = LOCK.lock().unwrap();
        sbx_hellt_rx_init(8000, 1000);
        unsafe {
            sbx_hellt_rx_push(core::ptr::null(), 4);
            assert_eq!(sbx_hellt_rx_read(core::ptr::null_mut(), 4), 0);
        }
        sbx_hellt_rx_slip();
        assert_eq!(sbx_hellt_rx_signal(), 0);
    }
}
