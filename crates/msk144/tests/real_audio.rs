//! Real recordings, used in place and never copied here: the WSJT project's
//! sample files MSK144/181211_120500.wav and 181211_120800.wav (SourceForge,
//! wsjt/files/samples). Run with
//! `MSK144_SAMPLES=a.wav:b.wav cargo test -p msk144 --release --test real_audio -- --ignored --nocapture`.

use msk144::rx::{Decode, Decoder, MAX_DECODES};

/// A mono 16-bit 12 kHz WAV's samples.
fn wav(path: &str) -> Vec<i16> {
    let b = std::fs::read(path).expect("read");
    let at = b.windows(4).position(|w| w == b"data").expect("data") + 8;
    b[at..]
        .chunks_exact(2)
        .map(|c| i16::from_le_bytes([c[0], c[1]]))
        .collect()
}

#[test]
#[ignore = "needs MSK144_SAMPLES"]
fn real_recordings_decode() {
    let list = std::env::var("MSK144_SAMPLES").expect("MSK144_SAMPLES");
    for path in list.split(':') {
        let x = wav(path);
        let mut out = [Decode::default(); MAX_DECODES];
        let n = Decoder::new().decode(&x, &mut out);
        for d in &out[..n] {
            println!(
                "{path}: {:.2} s, {} Hz, {} frame(s), {} dB: {}",
                d.start_sample as f32 / 12_000.0,
                1500 + d.freq_off_hz,
                d.frames,
                d.snr_db,
                d.text()
            );
        }
        assert!(n > 0, "{path}: nothing decoded");
    }
}
