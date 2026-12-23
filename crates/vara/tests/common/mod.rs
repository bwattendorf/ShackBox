//! Test-only synthesiser of VARA-like tone-shift frames, written from the
//! same format assumptions the receiver makes (crates/vara/src/format.rs).
//! It checks that the receiver is consistent with those assumptions; it
//! says nothing about real VARA, which only real recordings can.

use vara::format::{GRAY, ROWS_500};
use vara::frame::pack_callsign;
use vara::rng::Rnd;
use vara::tables::{generate, whitening, FskLevel, Seen};
use vara::turbo;

pub const RATE: f32 = 12_000.0;

/// A frame of `level` (500 Hz table row) carrying `field_and_control`
/// (all the frame's bytes but the checksum), as 12 kHz audio.
pub fn frame_audio(
    table: u32,
    white: u32,
    level: usize,
    field_and_control: &[u8],
    offset_hz: f32,
    amp: f32,
) -> Vec<i16> {
    let mut seen = Seen::new();
    let mut lv = FskLevel::new();
    assert!(generate(&ROWS_500, level, table, &mut seen, &mut lv));
    let len = lv.frame_bytes();
    assert_eq!(
        field_and_control.len(),
        len - 2,
        "level {level} takes {} bytes before the checksum",
        len - 2
    );
    let mut frame = field_and_control.to_vec();
    let c = vara::crc::crc16(&frame);
    frame.extend_from_slice(&c.to_be_bytes());
    let (n, k) = (lv.n as usize, lv.k as usize);
    let mut w = vec![0u8; k];
    whitening(white, &mut w);
    let mut info = vec![0u8; k];
    for i in 0..len * 8 {
        info[i] = ((frame[i / 8] >> (7 - i % 8)) & 1) ^ w[i];
    }
    let mut coded = vec![0u8; n];
    assert!(turbo::encode(&info, &lv.turbo[..k], lv.period as usize, &mut coded).is_some());
    let onair: Vec<u8> = (0..n).map(|i| coded[lv.channel[i] as usize]).collect();
    let bps = lv.bps as usize;
    let mut bins = vec![(lv.first as usize + lv.last as usize) / 2];
    let mut d = 0;
    for s in 0..lv.used_symbols() {
        if let Some(p) = lv.pilot_at.iter().position(|&p| p as usize == s) {
            bins.push(lv.tone(s, lv.pilot_value[p] as usize));
            continue;
        }
        let mut v = 0usize;
        for b in 0..bps {
            v = (v << 1) | onair.get(d * bps + b).copied().unwrap_or(0) as usize;
        }
        bins.push(lv.tone(s, GRAY[v] as usize));
        d += 1;
    }
    tones(&bins, lv.sps, offset_hz, amp)
}

/// Phase-continuous tones, one per symbol of a row with `sps`.
pub fn tones(bins: &[usize], sps: u16, offset_hz: f32, amp: f32) -> Vec<i16> {
    let per = sps as usize * 4;
    let mut out = Vec::with_capacity(bins.len() * per);
    let mut phase = 0.0f64;
    for &b in bins {
        let f = b as f64 * 3000.0 / sps as f64 + offset_hz as f64;
        for _ in 0..per {
            out.push((amp as f64 * phase.sin()) as i16);
            phase += 2.0 * std::f64::consts::PI * f / RATE as f64;
        }
    }
    out
}

/// A level-1 frame's field and control byte: `text`, then 0x14, a counter
/// byte and zeros (the padding the seed search checks).
pub fn short_field(lv_bytes: usize, text: &[u8]) -> Vec<u8> {
    let mut f = text.to_vec();
    f.push(0x14);
    f.push(0x81);
    f.resize(lv_bytes - 3, 0);
    f.push(0x00); // control: not full, no next level, not compressed
    f
}

/// The callsign frame's six bytes and checksum.
pub fn callsign_field(call: &[u8], ssid: u8) -> Vec<u8> {
    pack_callsign(call, ssid, 1).expect("callsign").to_vec()
}

pub fn silence(seconds: f32) -> Vec<i16> {
    vec![0; (seconds * RATE) as usize]
}

/// Add white Gaussian noise of standard deviation `sigma` (fixed seed).
pub fn add_noise(x: &mut [i16], sigma: f32, seed: u32) {
    let mut r = Rnd::at(seed);
    let mut u = || (r.draw(65535) as f64 + 0.5) / 65535.0;
    for v in x.iter_mut() {
        let g = (-2.0 * u().ln()).sqrt() * (2.0 * std::f64::consts::PI * u()).cos();
        *v = (*v as f64 + sigma as f64 * g).clamp(-32768.0, 32767.0) as i16;
    }
}

/// Noise sigma for a tone of amplitude `amp` at `snr_db` in 2500 Hz.
pub fn sigma_for(amp: f32, snr_db: f32) -> f32 {
    // Tone power amp^2/2; noise power in 2500 Hz of 6000 Hz is sigma^2 * 2500/6000.
    let p = amp * amp / 2.0;
    (p / 10f32.powf(snr_db / 10.0) * 6000.0 / 2500.0).sqrt()
}

/// Run a receiver over audio and collect every event, doing all the work.
pub fn run(rx: &mut vara::Receiver, audio: &[i16]) -> Vec<vara::Event> {
    let mut ev = Vec::new();
    for c in audio.chunks(977) {
        rx.push(c);
        // As on the radio: a little work after each block of audio.
        rx.work(64);
        while let Some(e) = rx.next_event() {
            ev.push(e);
        }
    }
    // The audio stops: keep what is under way.
    rx.flush();
    let mut guard = 0;
    while rx.work(4096) {
        while let Some(e) = rx.next_event() {
            ev.push(e);
        }
        guard += 1;
        assert!(guard < 100_000, "work never ends");
    }
    while let Some(e) = rx.next_event() {
        ev.push(e);
    }
    ev
}

pub fn frames(ev: &[vara::Event]) -> Vec<vara::Decoded> {
    ev.iter()
        .filter_map(|e| match e {
            vara::Event::Frame(d) => Some(*d),
            _ => None,
        })
        .collect()
}

pub fn bursts(ev: &[vara::Event]) -> Vec<vara::Burst> {
    ev.iter()
        .filter_map(|e| match e {
            vara::Event::Burst(b) => Some(*b),
            _ => None,
        })
        .collect()
}
