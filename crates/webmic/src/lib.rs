//! The web page's microphone for ShackBox: talking digital voice with the
//! microphone of the phone or computer that has the radio's page open
//! (docs/WEB_MIC_DV.md).
//!
//! The page resamples its microphone to 8 kHz, 16-bit, and sends it in
//! packets of up to 200 ms. Each packet is signed with the web PTT
//! session (crates/webptt: the key made from the password and the
//! session's challenge), so nobody else on the Wi-Fi can talk through the
//! radio. The radio puts the samples through a gain and a limiter into a
//! small jitter buffer and hands them, 8 kHz and steady, to whatever
//! encodes them: an RF DV mode's `tx_sample` (path A) or Network Terminal
//! mode's encoder (path B).
//!
//! This crate never keys anything. Path A keys only through the
//! firmware's transmit check (the Transmit switch, OFF by default, the
//! power cap, the SWR trip, the watchdog); path B needs the same Transmit
//! switch and Terminal mode's own rules. On top of those, an over here
//! ends at once, and stays ended until PTT is released, when:
//! - the web PTT gate drops PTT (`ptt` false);
//! - no packet has come for the gap limit (the page or the link is gone);
//! - a packet fails its signature (someone else, or a broken page);
//! - the page's stream skips ahead by more than the gap limit;
//! - the over reaches its longest time (2 minutes by default);
//! - the page says the over is done and its audio has been played.
//!
//! Packet layout (little-endian):
//! ```text
//!  0  2  magic "SM"
//!  2  1  version 1
//!  3  1  flags (bit 0: the page's last packet of this over)
//!  4  4  sequence number, rising by at least 1 each packet
//!  8  4  index of the first sample in the over's sample stream (8 kHz)
//! 12  2  n, the samples in this packet (1..=1600)
//! 14 2n  the samples, i16
//!  .  16 HMAC-SHA256(key, "SBX-MIC" | challenge | bytes 0..14+2n), first 16
//! ```
//!
//! `no_std`, no allocation, no floats. Times are milliseconds from any
//! steady clock and may wrap.
#![cfg_attr(not(test), no_std)]

use webptt::sha256::{hmac, same};

/// Sample rate of the stream.
pub const RATE: u32 = 8000;
/// Header length.
pub const HDR_LEN: usize = 14;
/// MAC length.
pub const MAC_LEN: usize = 16;
/// Most samples in one packet (200 ms).
pub const MAX_SAMPLES: usize = 1600;
/// Longest packet.
pub const MAX_PACKET: usize = HDR_LEN + 2 * MAX_SAMPLES + MAC_LEN;
/// Flag: the page's last packet of this over.
pub const FLAG_END: u8 = 1;
/// The limiter's ceiling (about -2 dBFS): no sample out goes above it.
pub const LIMIT: i32 = 26_000;

const MAGIC: [u8; 2] = *b"SM";
const VERSION: u8 = 1;

/// A packet's header.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Header {
    pub flags: u8,
    pub seq: u32,
    pub index: u32,
    pub n: u16,
}

impl Header {
    fn bytes(&self) -> [u8; HDR_LEN] {
        let mut h = [0u8; HDR_LEN];
        let mut put = |at: usize, v: &[u8]| {
            if let Some(d) = h.get_mut(at..at + v.len()) {
                d.copy_from_slice(v);
            }
        };
        put(0, &MAGIC);
        put(2, &[VERSION, self.flags]);
        put(4, &self.seq.to_le_bytes());
        put(8, &self.index.to_le_bytes());
        put(12, &self.n.to_le_bytes());
        h
    }
}

/// Why a packet was refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Refused {
    /// Shorter than a header and a MAC, or the length does not match n.
    Length,
    /// Not "SM", or an unknown version.
    Format,
    /// n is 0 or above `MAX_SAMPLES`.
    Count,
    /// No page logged in.
    NoSession,
    /// The signature is wrong. Ends the over.
    Wrong,
    /// A sequence number not above the last one (a replay).
    OldSeq,
    /// Its samples are older than what has been taken in (late or a copy).
    Late,
    /// It would not fit the buffer (the page sends faster than real time).
    Full,
    /// PTT is not on.
    NotTalking,
    /// The over has ended; release PTT first.
    Ended,
}

/// Why an over ended.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum EndWhy {
    /// The web PTT gate dropped PTT, or the session went.
    PttDropped,
    /// No packet for the gap limit.
    Gap,
    /// A packet failed its signature.
    AuthFailed,
    /// The stream skipped ahead by more than the gap limit.
    Lost,
    /// The longest over was reached.
    OverLimit,
    /// The page's last packet was played.
    PageEnded,
}

/// The stream's state.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum State {
    /// No over.
    Idle,
    /// An over started; the jitter buffer is filling before playing.
    Filling,
    /// Samples flowing.
    Talking,
    /// Ended; nothing more until PTT is released.
    Ended(EndWhy),
}

impl State {
    /// True while an over is going (filling or talking).
    pub fn active(self) -> bool {
        matches!(self, State::Filling | State::Talking)
    }
}

/// The stream's settings.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Config {
    /// Gain before the limiter, Q8 (256 = 1), 0..=1024.
    pub gain_q8: u16,
    /// Audio to hold before playing starts, ms (20..=1000).
    pub prefill_ms: u32,
    /// The longest time without a packet, ms (60..=2000).
    pub gap_ms: u32,
    /// The longest over, ms (1000..=120000).
    pub max_over_ms: u32,
}

impl Config {
    /// 1x gain, 100 ms prefill, 300 ms gap, 2 minutes an over.
    pub const DEFAULT: Config = Config {
        gain_q8: 256,
        prefill_ms: 100,
        gap_ms: 300,
        max_over_ms: 120_000,
    };

    const fn clamped(self) -> Config {
        Config {
            gain_q8: if self.gain_q8 > 1024 {
                1024
            } else {
                self.gain_q8
            },
            prefill_ms: clamp(self.prefill_ms, 20, 1000),
            gap_ms: clamp(self.gap_ms, 60, 2000),
            max_over_ms: clamp(self.max_over_ms, 1000, 120_000),
        }
    }
}

const fn clamp(v: u32, lo: u32, hi: u32) -> u32 {
    if v < lo {
        lo
    } else if v > hi {
        hi
    } else {
        v
    }
}

fn since(now: u32, then: u32) -> u32 {
    now.wrapping_sub(then)
}

/// The MAC of a packet's header and samples.
pub fn packet_mac(key: &[u8; 32], challenge: &[u8; 16], signed: &[u8]) -> [u8; MAC_LEN] {
    let full = hmac(key, &[b"SBX-MIC", challenge, signed]);
    let mut m = [0u8; MAC_LEN];
    m.copy_from_slice(full.get(..MAC_LEN).unwrap_or(&[0; MAC_LEN]));
    m
}

/// Build a packet (the page's side, for tests and tools). Its length, or
/// None if `samples` is empty or too long or `out` too small.
pub fn build_packet(
    key: &[u8; 32],
    challenge: &[u8; 16],
    flags: u8,
    seq: u32,
    index: u32,
    samples: &[i16],
    out: &mut [u8],
) -> Option<usize> {
    let n = samples.len();
    if n == 0 || n > MAX_SAMPLES {
        return None;
    }
    let body = HDR_LEN + 2 * n;
    let total = body + MAC_LEN;
    let out = out.get_mut(..total)?;
    let h = Header {
        flags,
        seq,
        index,
        n: n as u16,
    };
    out.get_mut(..HDR_LEN)?.copy_from_slice(&h.bytes());
    for (d, s) in out.get_mut(HDR_LEN..body)?.chunks_exact_mut(2).zip(samples) {
        d.copy_from_slice(&s.to_le_bytes());
    }
    let mac = packet_mac(key, challenge, out.get(..body)?);
    out.get_mut(body..)?.copy_from_slice(&mac);
    Some(total)
}

/// Read a packet's header and check its length. Returns the header, the
/// signed part (header and samples) and the MAC.
pub fn parse(p: &[u8]) -> Result<(Header, &[u8], &[u8]), Refused> {
    if p.len() < HDR_LEN + 2 + MAC_LEN {
        return Err(Refused::Length);
    }
    let b = |i: usize| p.get(i).copied().unwrap_or(0);
    if p.get(..2) != Some(&MAGIC[..]) || b(2) != VERSION {
        return Err(Refused::Format);
    }
    let u32_at = |i: usize| u32::from_le_bytes([b(i), b(i + 1), b(i + 2), b(i + 3)]);
    let h = Header {
        flags: b(3),
        seq: u32_at(4),
        index: u32_at(8),
        n: u16::from_le_bytes([b(12), b(13)]),
    };
    let n = usize::from(h.n);
    if n == 0 || n > MAX_SAMPLES {
        return Err(Refused::Count);
    }
    let body = HDR_LEN + 2 * n;
    if p.len() != body + MAC_LEN {
        return Err(Refused::Length);
    }
    let (signed, mac) = p.split_at(body);
    Ok((h, signed, mac))
}

/// The gain and limiter: an instant attack to `LIMIT`, a slow release
/// (about 64 ms to come most of the way back).
#[derive(Clone, Copy, Debug)]
struct Limiter {
    g: i32, // Q15, 32768 = no reduction
}

impl Limiter {
    const ONE: i32 = 32768;

    fn run(&mut self, x: i16, gain_q8: u16) -> (i16, bool) {
        let v = (i32::from(x) * i32::from(gain_q8)) >> 8; // at most 4 * 32768
        let a = v.unsigned_abs() as i32;
        let mut clipped = false;
        if (a as i64) * (self.g as i64) > (LIMIT as i64) << 15 {
            // a > 0 here
            self.g = ((LIMIT as i64) << 15).checked_div(a as i64).unwrap_or(0) as i32;
            clipped = true;
        } else {
            self.g += (Self::ONE - self.g) >> 9;
        }
        let y = ((v as i64 * self.g as i64) >> 15).clamp(-(LIMIT as i64), LIMIT as i64);
        (y as i16, clipped)
    }
}

/// The page's microphone stream, with a jitter buffer of `N` samples.
pub struct Stream<const N: usize> {
    cfg: Config,
    session: Option<([u8; 32], [u8; 16])>,
    state: State,
    buf: [i16; N],
    rd: usize,
    len: usize,
    last_seq: Option<u32>,
    next_index: u32,
    over_start: u32,
    last_push: u32,
    page_done: bool,
    lim: Limiter,
    peak: i16,
    clipped: u32,
    underruns: u32,
    refused: u32,
}

impl<const N: usize> Stream<N> {
    pub const fn new(cfg: Config) -> Self {
        Stream {
            cfg: cfg.clamped(),
            session: None,
            state: State::Idle,
            buf: [0; N],
            rd: 0,
            len: 0,
            last_seq: None,
            next_index: 0,
            over_start: 0,
            last_push: 0,
            page_done: false,
            lim: Limiter { g: Limiter::ONE },
            peak: 0,
            clipped: 0,
            underruns: 0,
            refused: 0,
        }
    }

    pub fn config(&self) -> Config {
        self.cfg
    }

    /// New settings; an over in progress ends (PTT dropped).
    pub fn set_config(&mut self, cfg: Config) {
        self.cfg = cfg.clamped();
        self.end(EndWhy::PttDropped);
    }

    /// The web PTT session the packets must be signed with (webptt's
    /// `Gate::session`), or None. A change ends an over in progress.
    pub fn set_session(&mut self, session: Option<([u8; 32], [u8; 16])>) {
        if session != self.session {
            self.session = session;
            self.end(EndWhy::PttDropped);
            self.last_seq = None;
        }
    }

    pub fn state(&self) -> State {
        self.state
    }

    /// Samples waiting in the jitter buffer.
    pub fn buffered(&self) -> usize {
        self.len
    }

    /// The buffer's size.
    pub const fn capacity(&self) -> usize {
        N
    }

    /// The highest absolute sample taken in since the last call (after the
    /// gain and limiter), for a level bar; and the samples the limiter cut
    /// since the start.
    pub fn level(&mut self) -> (i16, u32) {
        let p = self.peak;
        self.peak = 0;
        (p, self.clipped)
    }

    /// Times the buffer ran dry while talking, and packets refused.
    pub fn counters(&self) -> (u32, u32) {
        (self.underruns, self.refused)
    }

    fn end(&mut self, why: EndWhy) {
        if self.state.active() {
            self.state = State::Ended(why);
        }
        self.rd = 0;
        self.len = 0;
    }

    fn samples_ms(&self, ms: u32) -> usize {
        (ms as usize).saturating_mul(RATE as usize) / 1000
    }

    fn put(&mut self, x: i16) {
        let (y, clip) = self.lim.run(x, self.cfg.gain_q8);
        if clip {
            self.clipped = self.clipped.wrapping_add(1);
        }
        let a = y.saturating_abs();
        if a > self.peak {
            self.peak = a;
        }
        if let Some(slot) = self.buf.get_mut((self.rd + self.len) % N.max(1)) {
            *slot = y;
            self.len += 1;
        }
    }

    /// A packet from the page. `ptt` is the web PTT gate's answer now.
    /// Ok(samples taken in).
    pub fn push(&mut self, now: u32, ptt: bool, p: &[u8]) -> Result<usize, Refused> {
        let r = self.take(now, ptt, p);
        if r.is_err() {
            self.refused = self.refused.wrapping_add(1);
        }
        r
    }

    fn take(&mut self, now: u32, ptt: bool, p: &[u8]) -> Result<usize, Refused> {
        let (h, signed, mac) = parse(p)?;
        let (key, ch) = self.session.ok_or(Refused::NoSession)?;
        if !same(&packet_mac(&key, &ch, signed), mac) {
            self.end(EndWhy::AuthFailed);
            return Err(Refused::Wrong);
        }
        if let Some(last) = self.last_seq {
            if h.seq <= last {
                return Err(Refused::OldSeq);
            }
        }
        if !ptt {
            self.end(EndWhy::PttDropped);
            return Err(Refused::NotTalking);
        }
        match self.state {
            State::Ended(_) => return Err(Refused::Ended),
            State::Idle => {
                self.state = State::Filling;
                self.over_start = now;
                self.next_index = h.index;
                self.page_done = false;
                self.rd = 0;
                self.len = 0;
            }
            State::Filling | State::Talking => {
                if self.page_done {
                    return Err(Refused::Ended);
                }
            }
        }
        let n = usize::from(h.n);
        // Where it sits against what has been taken in.
        let ahead = h.index.wrapping_sub(self.next_index) as i32;
        if ahead < 0 {
            return Err(Refused::Late);
        }
        let gap = ahead as usize;
        if gap > self.samples_ms(self.cfg.gap_ms) {
            self.end(EndWhy::Lost);
            return Err(Refused::Ended);
        }
        if self.len + gap + n > N {
            return Err(Refused::Full);
        }
        self.last_seq = Some(h.seq);
        self.last_push = now;
        for _ in 0..gap {
            self.put(0);
        }
        let samples = signed.get(HDR_LEN..).unwrap_or(&[]);
        for c in samples.chunks_exact(2) {
            self.put(i16::from_le_bytes([
                c.first().copied().unwrap_or(0),
                c.get(1).copied().unwrap_or(0),
            ]));
        }
        self.next_index = h.index.wrapping_add(h.n as u32);
        if h.flags & FLAG_END != 0 {
            self.page_done = true;
        }
        Ok(n)
    }

    /// Take up to `out.len()` samples to encode. `ptt` is the web PTT
    /// gate's answer now. Returns how many were written (0 while filling
    /// or when there is nothing; feed silence then, or stop if the state
    /// is not active) and the state after the call.
    pub fn pull(&mut self, now: u32, ptt: bool, out: &mut [i16]) -> (usize, State) {
        if !ptt {
            match self.state {
                State::Ended(_) => self.state = State::Idle,
                s if s.active() => {
                    self.end(EndWhy::PttDropped);
                }
                _ => {}
            }
            return (0, self.state);
        }
        if !self.state.active() {
            return (0, self.state);
        }
        if since(now, self.over_start) >= self.cfg.max_over_ms {
            self.end(EndWhy::OverLimit);
            return (0, self.state);
        }
        if !self.page_done && since(now, self.last_push) >= self.cfg.gap_ms {
            self.end(EndWhy::Gap);
            return (0, self.state);
        }
        if self.state == State::Filling {
            let want = self.samples_ms(self.cfg.prefill_ms).min(N);
            if self.len >= want || self.page_done {
                self.state = State::Talking;
            } else {
                return (0, self.state);
            }
        }
        let k = out.len().min(self.len);
        for o in out.iter_mut().take(k) {
            *o = self.buf.get(self.rd).copied().unwrap_or(0);
            self.rd = (self.rd + 1) % N.max(1);
        }
        self.len -= k;
        if self.len == 0 {
            if self.page_done {
                self.end(EndWhy::PageEnded);
            } else if k < out.len() {
                self.underruns = self.underruns.wrapping_add(1);
            }
        }
        (k, self.state)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn limiter_never_exceeds_the_ceiling() {
        let mut l = Limiter { g: Limiter::ONE };
        for g in [256u16, 512, 1024] {
            for x in [i16::MIN, -30000, -1, 0, 1, 20000, i16::MAX] {
                let (y, _) = l.run(x, g);
                assert!(i32::from(y).abs() <= LIMIT);
            }
        }
    }
}
