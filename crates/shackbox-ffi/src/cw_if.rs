//! C interface for the CW keyer and decoder (see `include/shackbox_cw.h`).
//!
//! Integers and pointers only, like the APRS interface (soft-float caller,
//! hard-float library). The keyer is ticked at 1 kHz from the one task
//! that runs the modes; the decoder is fed 8 kHz audio from the SSB/CW
//! audio tap. Nothing here is called from an interrupt.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use cw::{decoder::Decoder, keyer::Keyer, matched::MatchedDecoder};

/// Keyer tick rate, Hz.
pub const TICK_HZ: u32 = 1000;

/// Called with decoded text (NUL-terminated), usually one character.
pub type TextCallback = Option<unsafe extern "C" fn(text: *const c_char)>;

struct State {
    keyer: Keyer,
    // The running receive decoder: at most one is `Some`. The default is the
    // adaptive Goertzel decoder; the matched-filter one runs when the caller
    // has turned it on. Separate fields rather than an enum so the small
    // Goertzel state is not padded out to the matched decoder's size.
    goertzel: Option<Decoder>,
    matched: Option<MatchedDecoder>,
    use_matched: bool,
    on_text: TextCallback,
}

struct Global(UnsafeCell<State>);
// One task only (module comment).
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(State {
    keyer: Keyer::new(TICK_HZ),
    goertzel: None,
    matched: None,
    use_matched: false,
    on_text: None,
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Speed: overall `wpm` (5..=60), `char_wpm` for Farnsworth (same as `wpm`
/// for none), weight 25..=75 (50 standard).
#[no_mangle]
pub extern "C" fn sbx_cw_set_speed(wpm: c_int, char_wpm: c_int, weight: c_int) {
    st().keyer.set_speed(
        wpm.clamp(5, 60) as f32,
        char_wpm.clamp(5, 60) as f32,
        weight.clamp(25, 75) as u8,
    );
}

/// Queue text ("<AR>" style prosigns allowed). Returns the bytes accepted
/// (fewer than the length when the queue is full), or -1 for NULL or text
/// that is not UTF-8.
///
/// # Safety
/// `text` is NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_cw_send(text: *const c_char) -> c_int {
    if text.is_null() {
        return -1;
    }
    match unsafe { CStr::from_ptr(text) }.to_str() {
        Ok(s) => st().keyer.send(s) as c_int,
        Err(_) => -1,
    }
}

/// 1 while text is queued or going out.
#[no_mangle]
pub extern "C" fn sbx_cw_busy() -> c_int {
    st().keyer.busy() as c_int
}

/// Key up at once and drop the queue.
#[no_mangle]
pub extern "C" fn sbx_cw_abort() {
    st().keyer.abort();
}

/// Advance 1 ms. Returns 1 for key down, 0 for key up: drive the key line
/// with it. Call once per millisecond.
#[no_mangle]
pub extern "C" fn sbx_cw_tick() -> c_int {
    st().keyer.tick() as c_int
}

/// Hang time of the transmit/receive switching after the last mark, ms
/// (default 200).
#[no_mangle]
pub extern "C" fn sbx_cw_set_hang_ms(ms: c_int) {
    st().keyer.set_hang_ms(ms.clamp(0, 2000) as u32);
}

/// 1 while the transmitter should be held in transmit: the key is down,
/// text is being sent (so it does not drop between words), or the hang
/// time has not run out. Use it for the T/R switching; use `sbx_cw_tick`'s
/// result for the key line.
#[no_mangle]
pub extern "C" fn sbx_cw_ptt() -> c_int {
    st().keyer.ptt() as c_int
}

/// Pick the receive decoder for the next `sbx_cw_rx_start`: 0 (default) the
/// adaptive Goertzel decoder, non-zero the matched-filter decoder, which
/// copies several dB deeper into the noise (see `cw::matched`) at the cost
/// of the opening character while it locks at high speed. Takes effect at
/// the next `sbx_cw_rx_start`.
#[no_mangle]
pub extern "C" fn sbx_cw_rx_use_matched(on: c_int) {
    st().use_matched = on != 0;
}

/// Start the decoder on audio at `sample_rate` Hz with the tone at
/// `pitch_hz` (e.g. 8000 and 700).
#[no_mangle]
pub extern "C" fn sbx_cw_rx_start(sample_rate: c_int, pitch_hz: c_int) {
    let rate = sample_rate.clamp(4000, 48000) as u32;
    let pitch = pitch_hz.clamp(200, 1500) as f32;
    let s = st();
    if s.use_matched {
        s.goertzel = None;
        s.matched = Some(MatchedDecoder::new(rate, pitch));
    } else {
        s.matched = None;
        s.goertzel = Some(Decoder::new(rate, pitch));
    }
}

/// Feed audio. Decoded characters go to the `sbx_cw_on_text` callback.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_cw_rx_samples(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let s = st();
    let cb = s.on_text;
    let samples = unsafe { core::slice::from_raw_parts(x, n as usize) };
    let mut emit = |t: &str| {
        if let Some(cb) = cb {
            let mut buf = [0u8; 16];
            let b = t.as_bytes();
            let k = b.len().min(buf.len() - 1);
            buf[..k].copy_from_slice(&b[..k]);
            unsafe { cb(buf.as_ptr() as *const c_char) };
        }
    };
    if let Some(d) = s.goertzel.as_mut() {
        d.push(samples, &mut emit);
    } else if let Some(d) = s.matched.as_mut() {
        d.push(samples, &mut emit);
    }
}

/// Called with decoded text. NULL to stop.
#[no_mangle]
pub extern "C" fn sbx_cw_on_text(cb: TextCallback) {
    st().on_text = cb;
}

/// The sender's speed as the decoder judges it, WPM (0 before `rx_start`).
#[no_mangle]
pub extern "C" fn sbx_cw_rx_wpm() -> c_int {
    let s = st();
    if let Some(d) = s.goertzel.as_ref() {
        (d.wpm() + 0.5) as c_int
    } else if let Some(d) = s.matched.as_ref() {
        (d.wpm() + 0.5) as c_int
    } else {
        0
    }
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    use std::sync::Mutex;

    // The state is a single global: run these one at a time.
    pub(crate) static LOCK: Mutex<()> = Mutex::new(());
    static HEARD: Mutex<String> = Mutex::new(String::new());

    unsafe extern "C" fn collect(t: *const c_char) {
        let s = unsafe { CStr::from_ptr(t) }.to_str().unwrap();
        HEARD.lock().unwrap().push_str(s);
    }

    /// Keyed audio at `rate` from the keyer's own key states.
    fn audio_for(text: &str, rate: u32) -> Vec<i16> {
        sbx_cw_abort();
        sbx_cw_set_speed(20, 20, 50);
        let c = std::ffi::CString::new(text).unwrap();
        assert_eq!(unsafe { sbx_cw_send(c.as_ptr()) }, text.len() as c_int);
        let per = (rate / TICK_HZ) as usize;
        // Half a second of quiet first, as on air: the decoder learns the noise.
        let (mut out, mut ph) = (vec![0i16; rate as usize / 2], 0.0f32);
        let mut quiet = 0;
        while quiet < 300 {
            let key = sbx_cw_tick();
            quiet = if sbx_cw_busy() == 0 { quiet + 1 } else { 0 };
            for _ in 0..per {
                ph += 2.0 * core::f32::consts::PI * 700.0 / rate as f32;
                out.push(if key == 1 {
                    (8000.0 * ph.sin()) as i16
                } else {
                    0
                });
            }
        }
        out
    }

    #[test]
    fn keyer_then_decoder_round_trip() {
        let _g = LOCK.lock().unwrap();
        sbx_cw_rx_use_matched(0);
        let audio = audio_for("CQ DE W1BAW", 8000);
        HEARD.lock().unwrap().clear();
        sbx_cw_on_text(Some(collect));
        sbx_cw_rx_start(8000, 700);
        unsafe { sbx_cw_rx_samples(audio.as_ptr(), audio.len() as c_int) };
        assert_eq!(HEARD.lock().unwrap().trim(), "CQ DE W1BAW");
        assert!((18..=22).contains(&sbx_cw_rx_wpm()));
        sbx_cw_on_text(None);
    }

    #[test]
    fn matched_decoder_round_trip() {
        let _g = LOCK.lock().unwrap();
        sbx_cw_rx_use_matched(1);
        let audio = audio_for("CQ DE W1BAW", 8000);
        HEARD.lock().unwrap().clear();
        sbx_cw_on_text(Some(collect));
        sbx_cw_rx_start(8000, 700);
        unsafe { sbx_cw_rx_samples(audio.as_ptr(), audio.len() as c_int) };
        assert_eq!(HEARD.lock().unwrap().trim(), "CQ DE W1BAW");
        assert!((18..=22).contains(&sbx_cw_rx_wpm()));
        sbx_cw_on_text(None);
        sbx_cw_rx_use_matched(0); // leave the default as the next test expects
    }

    #[test]
    fn busy_abort_and_bad_input() {
        let _g = LOCK.lock().unwrap();
        sbx_cw_abort();
        assert_eq!(sbx_cw_busy(), 0);
        assert_eq!(unsafe { sbx_cw_send(core::ptr::null()) }, -1);
        unsafe { sbx_cw_send(c"E".as_ptr()) };
        assert_eq!(sbx_cw_busy(), 1);
        sbx_cw_abort();
        assert_eq!(sbx_cw_busy(), 0);
        assert_eq!(sbx_cw_tick(), 0);
    }
}
