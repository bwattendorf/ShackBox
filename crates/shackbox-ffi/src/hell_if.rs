//! C interface for Feld Hell (see `include/shackbox_hell.h`).
//!
//! Receive: audio in, columns of seven grey pixels out of a ring. Transmit:
//! text in, 24 kHz audio samples out. Open705's transmit path takes
//! frequency, not audio, so there is no `dv_mode` for this one. Integers and
//! pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use hell::decoder::Decoder;
use hell::modulator::Modulator;
use hell::{Speed, ROWS};

/// Columns the receive ring holds (about 2.3 s of picture).
const RING: usize = 20;

struct Rx {
    dec: Option<Decoder>,
    ring: [[u8; ROWS]; RING],
    head: usize,
    len: usize,
    lost: u32,
}

/// Kept apart: the modulator starts with non-zero fields.
struct Tx {
    m: Modulator,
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
}));
static TX: GlobalTx = GlobalTx(UnsafeCell::new(Tx {
    m: Modulator::new(),
}));

fn rx() -> &'static mut Rx {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *RX.0.get() }
}

fn tx() -> &'static mut Tx {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *TX.0.get() }
}

/// Start (or restart) the receiver at `rate_hz` (8000, 12000, 24000 or 48000)
/// with the tone at `tone_hz` (300..3000). Returns 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_hell_rx_init(rate_hz: c_int, tone_hz: c_int) -> c_int {
    sbx_hell_rx_init_speed(rate_hz, tone_hz, 0)
}

/// As `sbx_hell_rx_init` for a sender at `speed` (0 Feld Hell, 1 Slow Hell
/// at 14 pixels a second). Returns 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_hell_rx_init_speed(rate_hz: c_int, tone_hz: c_int, speed: c_int) -> c_int {
    let Some(speed) = Speed::from_code(speed) else {
        return -1;
    };
    if !matches!(rate_hz, 8000 | 12_000 | 24_000 | 48_000)
        || !(300..=3000).contains(&tone_hz)
        || tone_hz > rate_hz / 2 - 300
    {
        return -1;
    }
    let s = rx();
    s.dec = Some(Decoder::with_pixel_rate(
        rate_hz as u32,
        tone_hz as f32,
        speed.pixel_rate(),
    ));
    s.head = 0;
    s.len = 0;
    s.lost = 0;
    0
}

/// Move the start of a column one pixel later (call until the picture reads).
#[no_mangle]
pub extern "C" fn sbx_hell_rx_slip() {
    if let Some(d) = rx().dec.as_mut() {
        d.slip_one();
    }
}

/// Audio in.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_hell_rx_push(x: *const i16, n: c_int) {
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
pub unsafe extern "C" fn sbx_hell_rx_read(out: *mut u8, max_cols: c_int) -> c_int {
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

/// 1 while a tone stands above the noise.
#[no_mangle]
pub extern "C" fn sbx_hell_rx_signal() -> c_int {
    rx().dec.as_ref().is_some_and(|d| d.signal_present()) as c_int
}

/// Columns dropped because the ring was full.
#[no_mangle]
pub extern "C" fn sbx_hell_rx_lost() -> c_int {
    rx().lost.min(i32::MAX as u32) as c_int
}

/// Transmit tone, Hz (300..3000). Returns 0, or -1 while sending.
#[no_mangle]
pub extern "C" fn sbx_hell_tx_config(tone_hz: c_int) -> c_int {
    if tx().m.busy() || !(300..=3000).contains(&tone_hz) {
        return -1;
    }
    tx().m.set_tone(tone_hz as f32);
    0
}

/// Transmit speed: 0 Feld Hell (the default), 1 Slow Hell. Returns 0, or
/// -1 (no such speed, or sending).
#[no_mangle]
pub extern "C" fn sbx_hell_tx_speed(speed: c_int) -> c_int {
    match Speed::from_code(speed) {
        Some(sp) if tx().m.set_speed(sp) => 0,
        _ => -1,
    }
}

/// Queue text (128 characters at most); returns bytes taken. Characters the
/// font lacks are dropped; lower case goes out as upper.
///
/// # Safety
/// `text` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_hell_tx_send(text: *const c_char) -> c_int {
    if text.is_null() {
        return 0;
    }
    tx().m.send(unsafe { CStr::from_ptr(text) }.to_bytes()) as c_int
}

/// Characters still waiting.
#[no_mangle]
pub extern "C" fn sbx_hell_tx_queued() -> c_int {
    tx().m.queued() as c_int
}

/// Begin sending the queue and end when it is out.
#[no_mangle]
pub extern "C" fn sbx_hell_tx_start() {
    let t = tx();
    t.m.start();
    t.m.stop();
}

/// Fill `out` with up to `n` audio samples at 24 kHz; returns how many were
/// written (less than `n` only at the end, then 0).
///
/// # Safety
/// `out` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_hell_tx_audio(out: *mut i16, n: c_int) -> c_int {
    if out.is_null() || n <= 0 {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    let m = &mut tx().m;
    let mut k = 0;
    while k < o.len() {
        match m.next_sample() {
            Some(v) => o[k] = v,
            None => break,
        }
        k += 1;
    }
    k as c_int
}

/// End now.
#[no_mangle]
pub extern "C" fn sbx_hell_tx_stop() {
    tx().m.abort();
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    #[test]
    fn text_out_of_tx_comes_back_as_a_picture() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_hell_rx_init(11_025, 980), -1);
        assert_eq!(sbx_hell_rx_init(12_000, 6000), -1);
        assert_eq!(sbx_hell_rx_init(12_000, 980), 0);
        assert_eq!(sbx_hell_tx_config(100), -1);
        assert_eq!(sbx_hell_tx_config(980), 0);
        assert_eq!(unsafe { sbx_hell_tx_send(c"ab".as_ptr()) }, 2);
        sbx_hell_tx_start();
        let mut audio = vec![0i16; 6000];
        let mut buf = [0i16; 240];
        loop {
            let n = unsafe { sbx_hell_tx_audio(buf.as_mut_ptr(), 240) } as usize;
            audio.extend(buf[..n].iter().step_by(2));
            if n < 240 {
                break;
            }
        }
        audio.extend(vec![0i16; 6000]);
        assert_eq!(unsafe { sbx_hell_tx_audio(buf.as_mut_ptr(), 240) }, 0);
        let (mut cols, mut got) = (0, 0u32);
        let mut c = [0u8; 7 * 8];
        for chunk in audio.chunks(500) {
            unsafe { sbx_hell_rx_push(chunk.as_ptr(), chunk.len() as c_int) };
            let n = unsafe { sbx_hell_rx_read(c.as_mut_ptr(), 8) } as usize;
            cols += n;
            got += c[..n * 7].iter().filter(|&&v| v > 127).count() as u32;
        }
        // Every lit pixel of A and B in the font, less whatever the first
        // column held (it can be lost while the squelch opens).
        let lit = |c: u8| {
            hell::font::glyph(c)
                .unwrap()
                .iter()
                .map(|r| r.count_ones())
                .sum::<u32>()
        };
        let want = lit(b'A') + lit(b'B');
        let first_column = hell::font::glyph(b'A')
            .unwrap()
            .iter()
            .filter(|&&r| r & 0b10000 != 0)
            .count() as u32;
        assert!(cols >= 13, "{cols} columns");
        assert!(
            got <= want && got >= want - first_column,
            "{got} lit pixels, font has {want}"
        );
        assert_eq!(sbx_hell_rx_lost(), 0);
        assert_eq!(sbx_hell_tx_queued(), 0);
    }

    #[test]
    fn slow_hell_through_the_c_interface_and_back_to_feld() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_hell_rx_init_speed(8000, 980, 2), -1);
        assert_eq!(sbx_hell_tx_speed(-1), -1);
        assert_eq!(sbx_hell_rx_init_speed(8000, 980, 1), 0);
        assert_eq!(sbx_hell_tx_config(980), 0);
        assert_eq!(sbx_hell_tx_speed(1), 0);
        assert_eq!(unsafe { sbx_hell_tx_send(c"HI".as_ptr()) }, 2);
        sbx_hell_tx_start();
        assert_eq!(sbx_hell_tx_speed(0), -1, "refused while sending");
        let mut audio = vec![0i16; 4000];
        let mut buf = [0i16; 240];
        let mut sent = 0;
        loop {
            let n = unsafe { sbx_hell_tx_audio(buf.as_mut_ptr(), 240) } as usize;
            sent += n;
            audio.extend(buf[..n].iter().step_by(3));
            if n < 240 {
                break;
            }
        }
        // Two cells and the tail at 14 pixels a second, not 122.5.
        let want = (2 * 7 * 7 + 4) as f32 * 24_000.0 / hell::SLOW_PIXEL_RATE;
        assert!((sent as f32 - want).abs() < 0.05 * want, "{sent} samples");
        audio.extend(vec![0i16; 8000]);
        let mut cols = 0;
        let mut c = [0u8; 7 * 8];
        for chunk in audio.chunks(400) {
            unsafe { sbx_hell_rx_push(chunk.as_ptr(), chunk.len() as c_int) };
            cols += unsafe { sbx_hell_rx_read(c.as_mut_ptr(), 8) } as usize;
        }
        // 14 columns and a few blank ones; a Feld-speed receiver would
        // make about 8.75 times as many.
        assert!((13..=18).contains(&cols), "{cols} columns");
        assert_eq!(sbx_hell_tx_speed(0), 0);
        assert_eq!(tx().m.speed(), Speed::Feld);
    }

    #[test]
    fn null_pointers_and_stop_are_safe() {
        let _g = LOCK.lock().unwrap();
        sbx_hell_rx_init(8000, 980);
        unsafe {
            sbx_hell_rx_push(core::ptr::null(), 4);
            assert_eq!(sbx_hell_rx_read(core::ptr::null_mut(), 4), 0);
            assert_eq!(sbx_hell_tx_send(core::ptr::null()), 0);
            assert_eq!(sbx_hell_tx_audio(core::ptr::null_mut(), 4), 0);
        }
        sbx_hell_tx_stop();
        sbx_hell_rx_slip();
        assert_eq!(sbx_hell_rx_signal(), 0);
    }
}
