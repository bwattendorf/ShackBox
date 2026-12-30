//! CW skimmer for ShackBox: many CW signals in the receive passband
//! decoded at once, and callsign spots from them.
//!
//! 12 kHz receive audio (the SSB/CW passband) goes in; spots come out:
//! offset in the passband, callsign, speed and signal-to-noise ratio.
//!
//! 1. **Finding signals.** Every 1024 samples (85 ms) a Hann-windowed FFT
//!    (11.7 Hz bins) is added to a running average of power per bin (time
//!    constant about a second, so a keyed signal shows as its average
//!    power). The noise floor comes from the bin a tenth of the way up
//!    between 300 and 2700 Hz. A
//!    bin [`DETECT`] times over the floor and the highest within +-3 bins
//!    (+-35 Hz) is a signal; its frequency is refined between bins.
//! 2. **Channels.** Each signal gets a channel (up to [`CHANNELS`]): a
//!    mixer to 0 Hz and a 20 ms moving sum (nulls 50 Hz either side, so
//!    stations 50 Hz apart are kept apart), read every 4 ms as a tone
//!    level. A channel follows its signal's frequency (drift) and is let go
//!    after [`HOLD_S`] seconds without it. A new channel first runs over
//!    the last 1.5 s of audio, so the start of a call heard before the
//!    signal was found is decoded too.
//! 3. **Decoding.** Each channel's levels feed its own [`cw::decoder`]
//!    (the single-signal decoder's timing, squelch and character logic).
//! 4. **Spots.** Decoded words go through [`call`]: a valid callsign
//!    standing where calls stand (after DE, CQ, TEST; before K; repeated)
//!    is a sighting. A call is spotted after [`CONFIRM`] sightings on the
//!    same channel, so a call busted once is not spotted; it is not spotted
//!    again within 100 Hz for ten minutes, and a weaker channel next to a
//!    stronger one hearing the same call leaves the spot to the stronger.
//!
//! `no_std`, no allocation, fixed sizes; receive only.
#![cfg_attr(not(test), no_std)]

pub mod alert;
pub mod call;
mod fft;

use call::{Sighting, Words, CALL_MAX};
use cw::decoder::Decoder;
use fft::{Fft, N};

/// The audio rate this skimmer takes.
pub const FS: u32 = 12_000;
/// Most signals decoded at once.
pub const CHANNELS: usize = 16;
/// Sightings of the same call on one channel before it is spotted.
pub const CONFIRM: u8 = 2;
/// A signal is found when its average power is this many times the floor.
pub const DETECT: f32 = 8.0;
/// A channel is let go after this long without its signal, seconds.
pub const HOLD_S: f32 = 8.0;
/// Search range, Hz.
pub const LOW_HZ: f32 = 300.0;
pub const HIGH_HZ: f32 = 2700.0;

/// Samples a tone-level block (4 ms).
const BLOCK: usize = 48;
/// Blocks in the channel's moving sum (20 ms).
const BOX: usize = 5;
/// Averaging of the spectrum, per FFT.
const AVG: f32 = 0.08;
/// The 10th percentile of averaged noise power over its mean.
const FLOOR_Q: f32 = 0.74;
/// Peak search: the highest within this many bins either side.
const PEAK_SPAN: usize = 3;
/// A signal within this of a channel is that channel's, Hz.
const MATCH_HZ: f32 = 20.0;
/// A new channel is not opened this close to a channel, Hz.
const MIN_SEP_HZ: f32 = 35.0;
/// How fast a channel follows its signal's frequency.
const FOLLOW: f32 = 0.3;
/// Same call spotted within this, Hz: one station.
const SAME_HZ: f32 = 100.0;
/// A call is not spotted again near the same offset within this, ms.
const RESPOT_MS: u32 = 600_000;
/// Audio kept for a new channel to start on, samples (1.5 s).
const HISTORY: usize = 18_000;
/// Spots waiting to be taken.
const QUEUE: usize = 16;
/// Recent spots remembered (for not spotting twice).
const RECENT: usize = 32;
/// Sightings held per channel.
const CANDS: usize = 4;
/// Recent text kept per channel, for a screen.
pub const TEXT: usize = 48;

const BIN_HZ: f32 = FS as f32 / N as f32;
const LO_BIN: usize = (LOW_HZ / BIN_HZ) as usize;
const HI_BIN: usize = (HIGH_HZ / BIN_HZ) as usize + 1;
const MAX_PEAKS: usize = 32;
const HOLD_FRAMES: u32 = (HOLD_S * FS as f32 / N as f32) as u32;

/// A spot.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Spot {
    /// Audio offset of the signal, Hz.
    pub offset_hz: f32,
    call: [u8; CALL_MAX],
    call_len: u8,
    /// The sender's speed as the decoder judged it, WPM.
    pub wpm: f32,
    /// Signal (key down) to noise in 500 Hz, dB (estimate).
    pub snr_db: f32,
    /// When it was spotted: ms of audio since the start.
    pub t_ms: u32,
}

impl Spot {
    const EMPTY: Spot = Spot {
        offset_hz: 0.0,
        call: [0; CALL_MAX],
        call_len: 0,
        wpm: 0.0,
        snr_db: 0.0,
        t_ms: 0,
    };

    /// The callsign.
    pub fn call(&self) -> &str {
        core::str::from_utf8(self.call_bytes()).unwrap_or("")
    }

    pub fn call_bytes(&self) -> &[u8] {
        &self.call[..(self.call_len as usize).min(CALL_MAX)]
    }
}

/// The decoder's speed, corrected for the channel filter: the 20 ms
/// moving sum, read with the decoder's thresholds (50% power to go down,
/// 40% to come up), shortens every mark by about 0.34 of its length and
/// lengthens every gap by as much, so dot + dah (four dits) reads short by
/// two of those.
fn wpm_of(d: &Decoder) -> f32 {
    const STRETCH: f32 = 0.34 * (BOX * BLOCK) as f32 / FS as f32 / 2.0;
    let w = d.wpm();
    if w > 0.0 && w.is_finite() {
        1.2 / (1.2 / w + STRETCH)
    } else {
        0.0
    }
}

/// What a channel is doing, for a screen.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct ChannelInfo {
    pub offset_hz: f32,
    pub wpm: f32,
    /// The decoder hears keying (its squelch is open).
    pub keying: bool,
    pub snr_db: f32,
}

#[derive(Clone, Copy)]
struct Cand {
    s: Sighting,
    count: u8,
    spotted: bool,
}

#[derive(Clone, Copy)]
struct Recent {
    call: [u8; CALL_MAX],
    len: u8,
    hz: f32,
    t_ms: u32,
    used: bool,
}

struct Channel {
    active: bool,
    hz: f32,
    // Mixer: e^{-j phase}, and its step.
    osc: (f32, f32),
    rot: (f32, f32),
    acc: (f32, f32),
    ring: [(f32, f32); BOX],
    i_ring: usize,
    dec: Option<Decoder>,
    last_seen: u32,
    seen_now: bool,
    power: f32,
    /// The tone level when keyed: a 90th percentile of the channel's level.
    mark: f32,
    blocks: u32,
    words: Words,
    cands: [Option<Cand>; CANDS],
    text: [u8; TEXT],
    i_text: usize,
}

impl Channel {
    const EMPTY: Channel = Channel {
        active: false,
        hz: 0.0,
        osc: (1.0, 0.0),
        rot: (1.0, 0.0),
        acc: (0.0, 0.0),
        ring: [(0.0, 0.0); BOX],
        i_ring: 0,
        dec: None,
        last_seen: 0,
        seen_now: false,
        power: 0.0,
        mark: 0.0,
        blocks: 0,
        words: Words::new(),
        cands: [None; CANDS],
        text: [b' '; TEXT],
        i_text: 0,
    };

    fn tune(&mut self, hz: f32) {
        self.hz = hz;
        let w = 2.0 * core::f32::consts::PI * hz / FS as f32;
        self.rot = (libm::cosf(w), -libm::sinf(w));
    }

    fn open(&mut self, hz: f32, frame: u32, power: f32) {
        *self = Channel::EMPTY;
        self.active = true;
        self.tune(hz);
        self.dec = Some(Decoder::from_levels(BLOCK as f32 / FS as f32));
        self.last_seen = frame;
        self.power = power;
    }

    fn mix(&mut self, v: f32) {
        self.acc.0 += v * self.osc.0;
        self.acc.1 += v * self.osc.1;
        let (a, b) = self.osc;
        self.osc = (
            a * self.rot.0 - b * self.rot.1,
            a * self.rot.1 + b * self.rot.0,
        );
    }

    /// End of a 4 ms block: the tone level to the decoder; any calls seen.
    fn block(&mut self) -> [Option<Sighting>; 3] {
        let mut found = [None; 3];
        self.ring[self.i_ring] = self.acc;
        self.i_ring = (self.i_ring + 1) % BOX;
        self.acc = (0.0, 0.0);
        // Keep the mixer's amplitude at 1.
        let m = libm::sqrtf(self.osc.0 * self.osc.0 + self.osc.1 * self.osc.1);
        if m > 0.0 {
            self.osc = (self.osc.0 / m, self.osc.1 / m);
        }
        let (mut sr, mut si) = (0.0, 0.0);
        for z in self.ring.iter() {
            sr += z.0;
            si += z.1;
        }
        let level = libm::sqrtf(sr * sr + si * si) / (BLOCK * BOX) as f32;
        // The mark level, for the signal-to-noise estimate: a 90th
        // percentile tracker (fast at first), since keying is on only
        // part of the time.
        self.blocks = self.blocks.saturating_add(1);
        let u = 0.01 + 0.3 / (1.0 + self.blocks as f32 / 8.0);
        if self.blocks == 1 {
            self.mark = level;
        } else if level > self.mark {
            self.mark += (level - self.mark) * 0.9 * u;
        } else {
            self.mark -= (self.mark - level) * 0.1 * u;
        }
        let mut txt = [0u8; 16];
        let mut n_txt = 0usize;
        let mut parts = [(0usize, 0usize); 4];
        let mut n_parts = 0usize;
        if let Some(d) = self.dec.as_mut() {
            d.push_level(level, &mut |t: &str| {
                let b = t.as_bytes();
                if n_parts < parts.len() && n_txt + b.len() <= txt.len() {
                    txt[n_txt..n_txt + b.len()].copy_from_slice(b);
                    parts[n_parts] = (n_txt, n_txt + b.len());
                    n_parts += 1;
                    n_txt += b.len();
                }
            });
        }
        let mut n_found = 0;
        for &(a, b) in parts.iter().take(n_parts) {
            let t = core::str::from_utf8(&txt[a..b]).unwrap_or("*");
            self.note_text(t);
            if let Some(s) = self.words.feed(t) {
                if n_found < found.len() {
                    found[n_found] = Some(s);
                    n_found += 1;
                }
            }
        }
        found
    }

    fn note_text(&mut self, t: &str) {
        for &c in t.as_bytes() {
            self.text[self.i_text] = c;
            self.i_text = (self.i_text + 1) % TEXT;
        }
    }
}

/// The skimmer. Large (about 65 kB, 36 kB of it the audio history): keep it in static memory, made with
/// the `const fn new` and started with [`Skimmer::reset`].
pub struct Skimmer {
    ready: bool,
    fft: Fft,
    buf: [f32; N],
    n_buf: usize,
    hist: [i16; HISTORY],
    i_hist: usize,
    re: [f32; N],
    im: [f32; N],
    avg: [f32; N / 2],
    scratch: [f32; N / 2],
    frames: u32,
    floor: f32,
    in_block: usize,
    samples: u64,
    ch: [Channel; CHANNELS],
    recent: [Recent; RECENT],
    i_recent: usize,
    queue: [Spot; QUEUE],
    q_head: usize,
    q_len: usize,
    lost: u32,
}

impl Default for Skimmer {
    fn default() -> Self {
        Self::new()
    }
}

/// One spot found on a channel this block, waiting for the spot rules.
type Found = Option<(usize, Sighting)>;

impl Skimmer {
    pub const fn new() -> Self {
        Skimmer {
            ready: false,
            fft: Fft::new(),
            buf: [0.0; N],
            n_buf: 0,
            hist: [0; HISTORY],
            i_hist: 0,
            re: [0.0; N],
            im: [0.0; N],
            avg: [0.0; N / 2],
            scratch: [0.0; N / 2],
            frames: 0,
            floor: 0.0,
            in_block: 0,
            samples: 0,
            ch: [Channel::EMPTY; CHANNELS],
            recent: [Recent {
                call: [0; CALL_MAX],
                len: 0,
                hz: 0.0,
                t_ms: 0,
                used: false,
            }; RECENT],
            i_recent: 0,
            queue: [Spot::EMPTY; QUEUE],
            q_head: 0,
            q_len: 0,
            lost: 0,
        }
    }

    /// Start (again): no signals, no spots.
    pub fn reset(&mut self) {
        self.fft.init();
        self.ready = true;
        self.n_buf = 0;
        self.hist = [0; HISTORY];
        self.i_hist = 0;
        self.avg = [0.0; N / 2];
        self.frames = 0;
        self.floor = 0.0;
        self.in_block = 0;
        self.samples = 0;
        for c in self.ch.iter_mut() {
            *c = Channel::EMPTY;
        }
        for r in self.recent.iter_mut() {
            r.used = false;
        }
        self.i_recent = 0;
        self.q_head = 0;
        self.q_len = 0;
        self.lost = 0;
    }

    /// Feed 12 kHz audio.
    pub fn push(&mut self, x: &[i16]) {
        if !self.ready {
            self.reset();
        }
        for &s in x {
            let v = s as f32;
            for c in self.ch.iter_mut().filter(|c| c.active) {
                c.mix(v);
            }
            self.hist[self.i_hist] = s;
            self.i_hist = (self.i_hist + 1) % HISTORY;
            self.samples += 1;
            self.in_block += 1;
            if self.in_block == BLOCK {
                self.in_block = 0;
                self.block();
            }
            // Last: a channel opened here replays the history, this sample
            // included.
            self.buf[self.n_buf] = v;
            self.n_buf += 1;
            if self.n_buf == N {
                self.n_buf = 0;
                self.spectrum();
            }
        }
    }

    /// The next spot, oldest first.
    pub fn spot(&mut self) -> Option<Spot> {
        if self.q_len == 0 {
            return None;
        }
        let s = self.queue[self.q_head];
        self.q_head = (self.q_head + 1) % QUEUE;
        self.q_len -= 1;
        Some(s)
    }

    /// Spots dropped because nobody took them in time.
    pub fn spots_lost(&self) -> u32 {
        self.lost
    }

    /// Channel `i` (0..CHANNELS), if it is following a signal.
    pub fn channel(&self, i: usize) -> Option<ChannelInfo> {
        let c = self.ch.get(i).filter(|c| c.active)?;
        let d = c.dec.as_ref()?;
        let (_, _, open) = d.levels();
        Some(ChannelInfo {
            offset_hz: c.hz,
            wpm: wpm_of(d),
            keying: open,
            snr_db: self.snr_db(c.mark),
        })
    }

    /// Channel `i`'s recent text, oldest first, into `out`; the length.
    pub fn channel_text(&self, i: usize, out: &mut [u8]) -> usize {
        let Some(c) = self.ch.get(i).filter(|c| c.active) else {
            return 0;
        };
        let n = out.len().min(TEXT);
        for (k, o) in out.iter_mut().take(n).enumerate() {
            *o = c.text[(c.i_text + TEXT - n + k) % TEXT];
        }
        n
    }

    /// The noise floor's power per Hz-ish unit, from the spectrum: what a
    /// noise of variance s^2 gives per bin is s^2 * HANN_POWER.
    fn snr_db(&self, hi: f32) -> f32 {
        // hi is the channel's level when keyed, half the tone's amplitude:
        // tone power (2 hi)^2 / 2.
        let tone = 2.0 * hi * hi;
        let var = self.floor / Fft::HANN_POWER;
        let noise = var * 500.0 / (FS as f32 / 2.0);
        if noise <= 0.0 || tone <= 0.0 {
            return if tone > 0.0 { 99.0 } else { -99.0 };
        }
        (10.0 * libm::log10f(tone / noise)).clamp(-99.0, 99.0)
    }

    fn t_ms(&self) -> u32 {
        (self.samples * 1000 / FS as u64).min(u32::MAX as u64) as u32
    }

    /// Every 4 ms: each channel's tone level to its decoder.
    fn block(&mut self) {
        let mut found: [Found; CHANNELS * 3] = [None; CHANNELS * 3];
        let mut n_found = 0;
        for (i, c) in self.ch.iter_mut().enumerate().filter(|(_, c)| c.active) {
            for s in c.block().into_iter().flatten() {
                if n_found < found.len() {
                    found[n_found] = Some((i, s));
                    n_found += 1;
                }
            }
        }
        for f in found.iter().take(n_found).flatten() {
            self.sighting(f.0, f.1);
        }
    }

    /// A channel just opened: run it over the audio history first, so the
    /// start of the signal (heard before it was found) is decoded too, and
    /// the decoder has settled on the noise before the signal begins.
    fn replay(&mut self, i: usize) {
        // End on the same block phase as the live audio.
        let len = HISTORY - (HISTORY - self.in_block) % BLOCK;
        let start = (self.i_hist + HISTORY - len) % HISTORY;
        let mut found: [Option<Sighting>; 24] = [None; 24];
        let mut n_found = 0;
        let c = &mut self.ch[i];
        for k in 0..len {
            c.mix(self.hist[(start + k) % HISTORY] as f32);
            if k + self.in_block < len && (k + 1) % BLOCK == 0 {
                for s in c.block().into_iter().flatten() {
                    if n_found < found.len() {
                        found[n_found] = Some(s);
                        n_found += 1;
                    }
                }
            }
        }
        for s in found.iter().take(n_found).flatten() {
            self.sighting(i, *s);
        }
    }

    /// A call seen on channel `i`: count it, and spot it when it is sure.
    fn sighting(&mut self, i: usize, s: Sighting) {
        let c = &mut self.ch[i];
        let slot = match c.cands.iter().position(|k| k.is_some_and(|k| k.s == s)) {
            Some(p) => p,
            None => {
                // A free slot, or the least seen.
                let p = c.cands.iter().position(|k| k.is_none()).unwrap_or_else(|| {
                    let mut best = 0;
                    for (j, k) in c.cands.iter().enumerate() {
                        let n = k.map_or(0, |k| k.count);
                        if n < c.cands[best].map_or(0, |k| k.count) {
                            best = j;
                        }
                    }
                    best
                });
                c.cands[p] = Some(Cand {
                    s,
                    count: 0,
                    spotted: false,
                });
                p
            }
        };
        let Some(k) = c.cands[slot].as_mut() else {
            return;
        };
        k.count = k.count.saturating_add(1);
        if k.count < CONFIRM || k.spotted {
            return;
        }
        let (hz, power) = (c.hz, c.power);
        // A stronger channel close by hearing the same call: the call is its.
        let stronger = self.ch.iter().enumerate().any(|(j, o)| {
            j != i
                && o.active
                && (o.hz - hz).abs() < SAME_HZ
                && o.power > power
                && o.cands.iter().flatten().any(|k| k.s == s)
        });
        if stronger {
            return;
        }
        if let Some(k) = self.ch[i].cands[slot].as_mut() {
            k.spotted = true;
        }
        let now = self.t_ms();
        let again = self.recent.iter().any(|r| {
            r.used
                && &r.call[..r.len as usize] == s.bytes()
                && (r.hz - hz).abs() < SAME_HZ
                && now.wrapping_sub(r.t_ms) < RESPOT_MS
        });
        if again {
            return;
        }
        self.recent[self.i_recent] = Recent {
            call: s.call,
            len: s.len,
            hz,
            t_ms: now,
            used: true,
        };
        self.i_recent = (self.i_recent + 1) % RECENT;
        let wpm = self.ch[i].dec.as_ref().map_or(0.0, wpm_of);
        let hi = self.ch[i].mark;
        let spot = Spot {
            offset_hz: hz,
            call: s.call,
            call_len: s.len,
            wpm,
            snr_db: self.snr_db(hi),
            t_ms: now,
        };
        if self.q_len == QUEUE {
            self.q_head = (self.q_head + 1) % QUEUE;
            self.q_len -= 1;
            self.lost = self.lost.saturating_add(1);
        }
        self.queue[(self.q_head + self.q_len) % QUEUE] = spot;
        self.q_len += 1;
    }

    /// Every N samples: the spectrum, the signals in it, the channels.
    fn spectrum(&mut self) {
        for k in 0..N {
            self.re[k] = self.buf[k] * self.fft.hann(k);
        }
        self.im = [0.0; N];
        self.fft.forward(&mut self.re, &mut self.im);
        let first = self.frames == 0;
        for (b, a) in self.avg.iter_mut().enumerate() {
            let p = self.re[b] * self.re[b] + self.im[b] * self.im[b];
            *a = if first { p } else { *a + AVG * (p - *a) };
        }
        self.frames = self.frames.wrapping_add(1);

        // Noise floor: the bin a tenth of the way up the search range,
        // scaled to the mean. Not the median: keyed signals spread
        // sidebands over many bins, and with a busy band they lift the
        // median (by about 10 dB with eight strong stations in the tests;
        // the tenth leaves about 3 dB). The averaged noise power is close
        // to a gamma variable of shape 24 (AVG = 0.08), whose 10th
        // percentile is about 0.74 of its mean.
        let n = HI_BIN - LO_BIN;
        self.scratch[..n].copy_from_slice(&self.avg[LO_BIN..HI_BIN]);
        // The smallest first, up to the one wanted. Not the library's
        // select: it calls itself, and an app for another radio must have a
        // stack that can be counted.
        let v = &mut self.scratch[..n];
        let k = n / 10;
        for i in 0..=k {
            let mut low = i;
            for j in i + 1..n {
                if v[j] < v[low] {
                    low = j;
                }
            }
            v.swap(i, low);
        }
        self.floor = v[k] / FLOOR_Q;
        // Let the average settle before trusting it.
        if self.frames < 6 {
            return;
        }

        let mut peaks = [(0.0f32, 0.0f32); MAX_PEAKS];
        let mut n_peaks = 0;
        let th = DETECT * self.floor.max(1e-3);
        for b in LO_BIN.max(PEAK_SPAN + 1)..HI_BIN.min(N / 2 - PEAK_SPAN - 1) {
            let p = self.avg[b];
            if p <= th {
                continue;
            }
            let left = (b - PEAK_SPAN..b).all(|j| self.avg[j] < p);
            let right = (b + 1..=b + PEAK_SPAN).all(|j| self.avg[j] <= p);
            if !(left && right) {
                continue;
            }
            // Between bins: a parabola through the log powers.
            let (l, c, r) = (
                libm::logf(self.avg[b - 1].max(1e-9)),
                libm::logf(p),
                libm::logf(self.avg[b + 1].max(1e-9)),
            );
            let den = l - 2.0 * c + r;
            let d = if den < 0.0 {
                (0.5 * (l - r) / den).clamp(-0.5, 0.5)
            } else {
                0.0
            };
            let hz = (b as f32 + d) * BIN_HZ;
            // Keep the strongest MAX_PEAKS, strongest first.
            let mut at = n_peaks;
            while at > 0 && peaks[at - 1].1 < p {
                at -= 1;
            }
            if at < MAX_PEAKS {
                let end = n_peaks.min(MAX_PEAKS - 1);
                let mut j = end;
                while j > at {
                    peaks[j] = peaks[j - 1];
                    j -= 1;
                }
                peaks[at] = (hz, p);
                n_peaks = (n_peaks + 1).min(MAX_PEAKS);
            }
        }

        let frame = self.frames;
        for c in self.ch.iter_mut() {
            c.seen_now = false;
        }
        for &(hz, p) in peaks.iter().take(n_peaks) {
            let mut best: Option<usize> = None;
            for (i, c) in self.ch.iter().enumerate() {
                if c.active && !c.seen_now && (c.hz - hz).abs() < MATCH_HZ {
                    let closer =
                        best.is_none_or(|b| (c.hz - hz).abs() < (self.ch[b].hz - hz).abs());
                    if closer {
                        best = Some(i);
                    }
                }
            }
            if let Some(i) = best {
                let c = &mut self.ch[i];
                let to = c.hz + FOLLOW * (hz - c.hz);
                c.tune(to);
                c.last_seen = frame;
                c.seen_now = true;
                c.power = p;
                continue;
            }
            let crowded = self
                .ch
                .iter()
                .any(|c| c.active && (c.hz - hz).abs() < MIN_SEP_HZ);
            if crowded {
                continue;
            }
            if let Some(i) = self.ch.iter().position(|c| !c.active) {
                self.ch[i].open(hz, frame, p);
                self.ch[i].seen_now = true;
                self.replay(i);
            }
        }

        // Let go of channels whose signal has gone.
        let mut gone: [Found; CHANNELS * 2] = [None; CHANNELS * 2];
        let mut n_gone = 0;
        for (i, c) in self.ch.iter_mut().enumerate() {
            if c.active && frame.wrapping_sub(c.last_seen) > HOLD_FRAMES {
                for s in c.words.flush().into_iter().flatten() {
                    if n_gone < gone.len() {
                        gone[n_gone] = Some((i, s));
                        n_gone += 1;
                    }
                }
            }
        }
        for g in gone.iter().take(n_gone).flatten() {
            self.sighting(g.0, g.1);
        }
        for c in self.ch.iter_mut() {
            if c.active && frame.wrapping_sub(c.last_seen) > HOLD_FRAMES {
                c.active = false;
                c.dec = None;
            }
        }
    }
}
