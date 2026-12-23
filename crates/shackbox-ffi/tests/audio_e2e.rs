//! The C audio feed into a real decoder: 16 kHz samples one at a time, the
//! detector registered at 12 kHz, a CW signal named at the end.
use shackbox_modes::audio_if::*;
use shackbox_modes::detect_if::*;
use shackbox_modes::rxmode_if::{sbx_rxmode_claim, SBX_RXMODE_DETECT};
use std::sync::atomic::{AtomicI32, Ordering};

static RESULT: AtomicI32 = AtomicI32::new(-1);
static FREQ: AtomicI32 = AtomicI32::new(0);

extern "C" fn to_detector(x: *const i16, n: i32) {
    // SAFETY: valid block from the feed; one task.
    unsafe {
        if sbx_detect_push(x, n) == 1 {
            let (mut c, mut f) = (0, 0);
            RESULT.store(
                sbx_detect_result(&mut c, &mut f, core::ptr::null_mut()),
                Ordering::SeqCst,
            );
            FREQ.store(f, Ordering::SeqCst);
        }
    }
}

/// Keyed 800 Hz at 16 kHz: 80 ms on, 80 ms off, with a dash now and then.
fn cw16(n: usize) -> Vec<i16> {
    (0..n)
        .map(|i| {
            let t = i as f64 / 16_000.0;
            let ms = (t * 1000.0) as usize % 480;
            let on = ms < 80 || (160..240).contains(&ms) || (320..440).contains(&ms);
            if on {
                (6000.0 * (2.0 * std::f64::consts::PI * 800.0 * t).sin()) as i16
            } else {
                0
            }
        })
        .collect()
}

#[test]
fn the_detector_reads_cw_through_the_feed_at_another_rate() {
    // The detector lives in the receivers' work area: claimed first.
    assert_eq!(sbx_rxmode_claim(SBX_RXMODE_DETECT), 0);
    sbx_audio_set_rate(16_000);
    let id = sbx_audio_add(12_000, Some(to_detector));
    assert!(id >= 0);
    assert_eq!(sbx_audio_add(12_000, None), -1, "no callback");
    for x in cw16(16_000 * 7) {
        sbx_audio_feed(x);
    }
    // Code 2 is CW (shackbox_detect.h).
    assert_eq!(RESULT.load(Ordering::SeqCst), 2);
    // At 800 Hz: unconverted 16 kHz audio read at 12 kHz would say about 1067.
    assert!(
        (FREQ.load(Ordering::SeqCst) - 800).abs() < 20,
        "{}",
        FREQ.load(Ordering::SeqCst)
    );
    sbx_audio_remove(id);
    // Setting the rate drops consumers: nothing registered, nothing breaks.
    sbx_audio_set_rate(8_000);
    for x in cw16(100) {
        sbx_audio_feed(x);
    }
    assert_eq!(sbx_audio_add(12_000, Some(to_detector)), 0);
    assert_eq!(
        sbx_audio_add(44_100, Some(to_detector)),
        -1,
        "ratio needs too many phases"
    );
}
