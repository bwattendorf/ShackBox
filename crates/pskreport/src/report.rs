//! The spot queue and its pacing.
//!
//! Rules (PSKReporter's developer page, see `docs/cloud/pskreporter.md`):
//! a call at most once per five minutes, and on the same band at most
//! once an hour; at most one datagram every five minutes; sends timed
//! from when reporting was turned on, with random delays, never on the
//! clock; record format descriptors in the first three datagrams and then
//! at least once an hour; informationSource 1 (automatic).
//!
//! Two clocks: `mono` is seconds from any steady clock (pacing and the
//! duplicate windows); `unix` is the radio's real time (GPS), used for the
//! header and to refuse sending while the radio does not know the time.

use crate::encode::{self, Layout, Receiver, Sender, Writer, SOURCE_AUTOMATIC, SOURCE_TEST};
use crate::grid::Grid;

/// Spots waiting to go.
pub const QUEUE: usize = 128;
/// Calls remembered for the duplicate rules.
pub const SEEN: usize = 256;
/// Shortest time between datagrams, and between reports of one call.
pub const MIN_INTERVAL_S: u32 = 300;
/// Same call on the same band: once an hour.
pub const SAME_BAND_S: u32 = 3600;
/// Random extra on top of the five minutes after each send.
pub const JITTER_S: u32 = 60;
/// First send after turning on: this much plus up to [`START_SPREAD_S`].
pub const START_DELAY_S: u32 = 60;
/// Random spread of the first send.
pub const START_SPREAD_S: u32 = 240;
/// When a send was due but nothing was waiting, look again this much
/// later plus up to [`JITTER_S`] (so a send never follows a slot edge).
pub const RETRY_S: u32 = 30;
/// Record format descriptors go again after this long (the page asks for
/// at least once an hour; this leaves room for the pacing).
pub const TEMPLATE_REFRESH_S: u32 = 3000;
/// Spots older than this (by their start time) are dropped, not sent.
pub const MAX_AGE_S: u32 = 3600;
/// Times before this (2024-01-01) mean the radio does not know the time.
pub const EARLIEST_UNIX: u32 = 1_704_067_200;
/// Longest call sign kept (prefixes and suffixes included).
pub const MAX_CALL: usize = 16;
/// Longest antenna text.
pub const MAX_ANTENNA: usize = 64;
/// Longest software name and version.
pub const MAX_SOFTWARE: usize = 32;

/// Modes our decoders report, as ADIF MODE or SUBMODE values.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(u8)]
pub enum Mode {
    /// FT8 (also Scout's band scans)
    Ft8 = 0,
    /// FT4
    Ft4 = 1,
    /// WSPR
    Wspr = 2,
    /// JT65
    Jt65 = 3,
    /// JT9
    Jt9 = 4,
    /// PSK31
    Psk31 = 5,
    /// PSK63
    Psk63 = 6,
    /// PSK125
    Psk125 = 7,
    /// CW (skimmer)
    Cw = 8,
    /// Olivia
    Olivia = 9,
    /// RTTY
    Rtty = 10,
}

impl Mode {
    /// The mode for a C code.
    pub const fn from_code(c: i32) -> Option<Mode> {
        Some(match c {
            0 => Mode::Ft8,
            1 => Mode::Ft4,
            2 => Mode::Wspr,
            3 => Mode::Jt65,
            4 => Mode::Jt9,
            5 => Mode::Psk31,
            6 => Mode::Psk63,
            7 => Mode::Psk125,
            8 => Mode::Cw,
            9 => Mode::Olivia,
            10 => Mode::Rtty,
            _ => return None,
        })
    }

    /// The ADIF value sent.
    pub const fn as_str(self) -> &'static str {
        match self {
            Mode::Ft8 => "FT8",
            Mode::Ft4 => "FT4",
            Mode::Wspr => "WSPR",
            Mode::Jt65 => "JT65",
            Mode::Jt9 => "JT9",
            Mode::Psk31 => "PSK31",
            Mode::Psk63 => "PSK63",
            Mode::Psk125 => "PSK125",
            Mode::Cw => "CW",
            Mode::Olivia => "OLIVIA",
            Mode::Rtty => "RTTY",
        }
    }
}

/// One decode to report.
#[derive(Clone, Copy, Debug)]
pub struct Heard<'a> {
    /// The call sign heard (whole, with prefixes and suffixes).
    pub call: &'a str,
    /// The sender's locator, when the decode carried one.
    pub grid: Option<&'a str>,
    /// Frequency of the signal in Hz (dial plus audio offset).
    pub freq_hz: u32,
    /// The mode the decoder actually decoded.
    pub mode: Mode,
    /// SNR in dB, if the decoder measured one.
    pub snr: Option<i16>,
    /// Unix time the transmission started (the slot start for
    /// FT8/FT4/WSPR/JT65/JT9, not the time the decode finished).
    pub start: u32,
}

/// Why a spot or a setting was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Refused {
    /// Reporting is off.
    Off,
    /// The operator's call and locator are not set.
    NoStation,
    /// Not a call sign (hashed `<...>`, junk, too long).
    BadCall,
    /// Not a 4- or 6-character locator.
    BadGrid,
    /// Frequency 0.
    BadFreq,
    /// The time is before 2024: the radio does not know the time.
    BadTime,
    /// Reported too recently (5 minutes, or an hour on the same band).
    Duplicate,
    /// The queue (or the call memory) is full; the spot is dropped.
    Full,
    /// Antenna or software text too long or not printable ASCII.
    BadText,
}

/// Counters for the screen and the log.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Stats {
    /// Spots waiting now.
    pub queued: u32,
    /// Spots taken.
    pub accepted: u32,
    /// Spots refused as duplicates.
    pub duplicates: u32,
    /// Spots dropped because the queue was full.
    pub dropped_full: u32,
    /// Spots dropped as too old to send.
    pub dropped_old: u32,
    /// Sender records put in datagrams.
    pub sent_records: u32,
    /// Datagrams given to the firmware.
    pub datagrams: u32,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
struct Call {
    b: [u8; MAX_CALL],
    n: u8,
}

impl Call {
    const NONE: Call = Call {
        b: [0; MAX_CALL],
        n: 0,
    };

    /// A call sign: letters, digits and '/', with at least one letter and
    /// one digit, 3..16 characters; upper-cased.
    fn parse(s: &str) -> Option<Call> {
        let s = s.trim().as_bytes();
        if s.len() < 3 || s.len() > MAX_CALL {
            return None;
        }
        let mut b = [0u8; MAX_CALL];
        let (mut letter, mut digit) = (false, false);
        for (i, c) in s.iter().enumerate() {
            let u = c.to_ascii_uppercase();
            letter |= u.is_ascii_uppercase();
            digit |= u.is_ascii_digit();
            if !(u.is_ascii_uppercase() || u.is_ascii_digit() || u == b'/') {
                return None;
            }
            *b.get_mut(i)? = u;
        }
        if !letter || !digit || s.first() == Some(&b'/') || s.last() == Some(&b'/') {
            return None;
        }
        Some(Call {
            b,
            n: s.len() as u8,
        })
    }

    fn as_str(&self) -> &str {
        let n = usize::from(self.n).min(MAX_CALL);
        self.b
            .get(..n)
            .and_then(|b| core::str::from_utf8(b).ok())
            .unwrap_or("")
    }
}

#[derive(Clone, Copy, Debug)]
struct Text<const N: usize> {
    b: [u8; N],
    n: u8,
}

impl<const N: usize> Text<N> {
    fn parse(s: &str) -> Option<Self> {
        let s = s.as_bytes();
        if s.len() > N || s.len() > 255 || !s.iter().all(|c| (0x20..0x7F).contains(c)) {
            return None;
        }
        let mut b = [0u8; N];
        b.get_mut(..s.len())?.copy_from_slice(s);
        Some(Self {
            b,
            n: s.len() as u8,
        })
    }

    fn as_str(&self) -> &str {
        let n = usize::from(self.n).min(N);
        self.b
            .get(..n)
            .and_then(|b| core::str::from_utf8(b).ok())
            .unwrap_or("")
    }
}

/// A spot waiting to go (opaque: for a caller that lends the queue, see
/// [`Parts`]).
#[derive(Clone, Copy, Debug)]
pub struct Spot {
    call: Call,
    grid: Grid,
    freq: u32,
    snr: Option<i8>,
    mode: Mode,
    start: u32,
}

impl Spot {
    /// An unused place in the queue.
    pub const NONE: Spot = Spot {
        call: Call::NONE,
        grid: Grid::NONE,
        freq: 0,
        snr: None,
        mode: Mode::Ft8,
        start: 0,
    };
}

/// A call remembered for the duplicate rules (opaque: for a caller that
/// lends the call memory, see [`Parts`]).
#[derive(Clone, Copy, Debug)]
pub struct Seen {
    call: Call,
    band: u16,
    at: u32,
    used: bool,
}

impl Seen {
    /// An unused place in the call memory.
    pub const NONE: Seen = Seen {
        call: Call::NONE,
        band: 0,
        at: 0,
        used: false,
    };
}

#[derive(Clone, Copy, Debug)]
struct Station {
    call: Call,
    grid: Grid,
    antenna: Text<MAX_ANTENNA>,
    software: Text<MAX_SOFTWARE>,
}

/// Amateur bands for the "same band" rule (Hz, wide enough for every
/// region); anything else falls in a 1 MHz bucket.
const BANDS: [(u32, u32); 16] = [
    (135_000, 138_000),
    (472_000, 479_000),
    (1_800_000, 2_000_000),
    (3_500_000, 4_000_000),
    (5_250_000, 5_450_000),
    (7_000_000, 7_300_000),
    (10_100_000, 10_150_000),
    (14_000_000, 14_350_000),
    (18_068_000, 18_168_000),
    (21_000_000, 21_450_000),
    (24_890_000, 24_990_000),
    (28_000_000, 29_700_000),
    (50_000_000, 54_000_000),
    (144_000_000, 148_000_000),
    (219_000_000, 225_000_000),
    (420_000_000, 450_000_000),
];

/// The band a frequency is on (for the duplicate rule).
pub fn band_of(hz: u32) -> u16 {
    for (i, (lo, hi)) in BANDS.iter().enumerate() {
        if (*lo..=*hi).contains(&hz) {
            return i as u16;
        }
    }
    // outside the bands: 1000 + MHz (at most 1000 + 4294)
    1000 + (hz / 1_000_000) as u16
}

/// Is `a` at or after `b` on a wrapping seconds clock?
fn reached(a: u32, b: u32) -> bool {
    (a.wrapping_sub(b) as i32) >= 0
}

/// The reporter's state apart from its spot queue and call memory: the
/// settings, the station, the pacing, the counters. Its own methods are
/// those that need neither the queue nor the call memory.
#[derive(Clone, Copy, Debug)]
pub struct Core {
    enabled: bool,
    test: bool,
    snr_template: bool,
    station: Option<Station>,
    qn: usize,
    next_due: u32,
    templates_left: u8,
    last_templates: Option<u32>,
    seq: u32,
    ident: u32,
    rng: u32,
    stats: Stats,
}

impl Core {
    /// OFF, with no station. `seed` from the radio's random source (makes
    /// the session identifier and the random delays). With seed 0 the whole
    /// state is zero bytes (a static of it costs no space in the program
    /// image); a fixed seed is used for the delays then.
    pub const fn new(seed: u32) -> Core {
        let mut rng = seed;
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        Core {
            enabled: false,
            test: false,
            snr_template: false,
            station: None,
            qn: 0,
            next_due: 0,
            templates_left: 0,
            last_templates: None,
            seq: 0,
            ident: rng,
            rng,
            stats: Stats {
                queued: 0,
                accepted: 0,
                duplicates: 0,
                dropped_full: 0,
                dropped_old: 0,
                sent_records: 0,
                datagrams: 0,
            },
        }
    }

    fn rand(&mut self, below: u32) -> u32 {
        let mut x = if self.rng == 0 { 0x9E37_79B9 } else { self.rng };
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        self.rng = x;
        if below == 0 {
            0
        } else {
            x % below
        }
    }

    /// Set the operator's call, locator (4 or 6, the operator's choice),
    /// antenna text ("" for none) and software name/version.
    pub fn set_station(
        &mut self,
        call: &str,
        grid: &str,
        antenna: &str,
        software: &str,
    ) -> Result<(), Refused> {
        let call = Call::parse(call).ok_or(Refused::BadCall)?;
        let grid = Grid::parse(grid).ok_or(Refused::BadGrid)?;
        let antenna = Text::parse(antenna.trim()).ok_or(Refused::BadText)?;
        let software = Text::parse(software.trim()).ok_or(Refused::BadText)?;
        if software.n == 0 {
            return Err(Refused::BadText);
        }
        self.station = Some(Station {
            call,
            grid,
            antenna,
            software,
        });
        Ok(())
    }

    /// Forget the station (nothing is sent until it is set again).
    pub fn clear_station(&mut self) {
        self.station = None;
    }

    /// Is reporting on?
    pub fn enabled(&self) -> bool {
        self.enabled
    }

    /// Mark records as test transmissions (informationSource 0x81).
    pub fn set_test(&mut self, on: bool) {
        self.test = on;
    }

    /// Send SNRs with the SNR-without-IMD descriptor (the page's SNR
    /// template with the IMD attribute left out, which PSKReporter's author
    /// confirmed is the right form, email 2026-12-24). OFF by default: the
    /// feature ships off until the operator turns it on.
    pub fn set_snr_template(&mut self, on: bool) {
        if on != self.snr_template {
            self.snr_template = on;
            self.templates_left = 3;
        }
    }

    /// Send the descriptors again in the next three datagrams (call after
    /// a new socket, a new Wi-Fi network or address).
    pub fn force_templates(&mut self) {
        self.templates_left = 3;
    }

    /// Counters.
    pub fn stats(&self) -> Stats {
        Stats {
            queued: self.qn as u32,
            ..self.stats
        }
    }

    /// Seconds until the next send may happen (0 when due), or `None`
    /// while off.
    pub fn due_in(&self, mono: u32) -> Option<u32> {
        if !self.enabled {
            return None;
        }
        Some(if reached(mono, self.next_due) {
            0
        } else {
            self.next_due.wrapping_sub(mono)
        })
    }

    fn layout(&self, s: &Spot) -> Layout {
        Layout::pick(s.grid.is_some(), self.snr_template && s.snr.is_some())
    }

    fn templates(&self) -> &'static [Layout] {
        if self.snr_template {
            &Layout::ALL
        } else {
            &[Layout::Basic, Layout::Loc]
        }
    }
}

/// PSKReporter reporting with its own queue of [`QUEUE`] spots and memory
/// of [`SEEN`] calls (about 11 kB): OFF until turned on. A caller short of
/// memory lends smaller ones through [`Parts`] instead.
pub struct Reporter {
    core: Core,
    queue: [Spot; QUEUE],
    seen: [Seen; SEEN],
}

impl Reporter {
    /// A reporter, OFF, with no station (see [`Core::new`] for `seed`).
    pub const fn new(seed: u32) -> Reporter {
        Reporter {
            core: Core::new(seed),
            queue: [Spot::NONE; QUEUE],
            seen: [Seen::NONE; SEEN],
        }
    }

    /// The reporter as [`Parts`] (what every call below goes through).
    pub fn parts(&mut self) -> Parts<'_> {
        Parts::new(&mut self.core, &mut self.queue, &mut self.seen)
    }

    /// See [`Core::set_station`].
    pub fn set_station(
        &mut self,
        call: &str,
        grid: &str,
        antenna: &str,
        software: &str,
    ) -> Result<(), Refused> {
        self.core.set_station(call, grid, antenna, software)
    }

    /// See [`Core::clear_station`].
    pub fn clear_station(&mut self) {
        self.core.clear_station();
    }

    /// See [`Parts::enable`].
    pub fn enable(&mut self, on: bool, mono: u32) {
        self.parts().enable(on, mono);
    }

    /// See [`Core::enabled`].
    pub fn enabled(&self) -> bool {
        self.core.enabled()
    }

    /// See [`Core::set_test`].
    pub fn set_test(&mut self, on: bool) {
        self.core.set_test(on);
    }

    /// See [`Core::set_snr_template`].
    pub fn set_snr_template(&mut self, on: bool) {
        self.core.set_snr_template(on);
    }

    /// See [`Core::force_templates`].
    pub fn force_templates(&mut self) {
        self.core.force_templates();
    }

    /// See [`Core::stats`].
    pub fn stats(&self) -> Stats {
        self.core.stats()
    }

    /// See [`Core::due_in`].
    pub fn due_in(&self, mono: u32) -> Option<u32> {
        self.core.due_in(mono)
    }

    /// See [`Parts::add`].
    pub fn add(&mut self, mono: u32, h: &Heard<'_>) -> Result<(), Refused> {
        self.parts().add(mono, h)
    }

    /// See [`Parts::poll`].
    pub fn poll(&mut self, mono: u32, unix: u32, out: &mut [u8]) -> Result<usize, encode::Error> {
        self.parts().poll(mono, unix, out)
    }
}

/// A reporter made of a [`Core`] and a queue and call memory of any
/// length, wherever they live (a caller's lent memory, say). At most
/// [`QUEUE`] places of the queue are used; a shorter queue drops spots as
/// full sooner, a smaller call memory forgets calls sooner (a call is then
/// reported again after five minutes even on the same band).
pub struct Parts<'a> {
    core: &'a mut Core,
    queue: &'a mut [Spot],
    seen: &'a mut [Seen],
}

impl<'a> Parts<'a> {
    /// The reporter made of these. The queue's spots past `core`'s count
    /// and the call memory may hold anything a reporter left there (or
    /// [`Spot::NONE`] / [`Seen::NONE`] for a new one).
    pub fn new(core: &'a mut Core, queue: &'a mut [Spot], seen: &'a mut [Seen]) -> Parts<'a> {
        let n = queue.len().min(QUEUE);
        let queue = match queue.get_mut(..n) {
            Some(q) => q,
            None => &mut [],
        };
        core.qn = core.qn.min(queue.len());
        Parts { core, queue, seen }
    }

    /// The settings, the station and the counters.
    pub fn core(&mut self) -> &mut Core {
        self.core
    }

    /// Turn reporting on or off. Off drops everything waiting. On starts
    /// the session: descriptors in the next three datagrams, the first
    /// send a random 1..5 minutes from now.
    pub fn enable(&mut self, on: bool, mono: u32) {
        let c = &mut *self.core;
        if on == c.enabled {
            return;
        }
        c.enabled = on;
        c.qn = 0;
        self.seen.fill(Seen::NONE);
        c.stats.queued = 0;
        if on {
            c.templates_left = 3;
            c.last_templates = None;
            let d = START_DELAY_S + c.rand(START_SPREAD_S);
            c.next_due = mono.wrapping_add(d);
        }
    }

    /// A station heard (see [`Heard`]), at `mono` seconds.
    pub fn add(&mut self, mono: u32, h: &Heard<'_>) -> Result<(), Refused> {
        let Heard {
            call,
            grid,
            freq_hz,
            mode,
            snr,
            start,
        } = *h;
        let c = &mut *self.core;
        if !c.enabled {
            return Err(Refused::Off);
        }
        if c.station.is_none() {
            return Err(Refused::NoStation);
        }
        let call = Call::parse(call).ok_or(Refused::BadCall)?;
        let grid = match grid {
            Some(g) if !g.trim().is_empty() => Grid::parse(g.trim()).ok_or(Refused::BadGrid)?,
            _ => Grid::NONE,
        };
        if freq_hz == 0 {
            return Err(Refused::BadFreq);
        }
        if start < EARLIEST_UNIX {
            return Err(Refused::BadTime);
        }
        let band = band_of(freq_hz);
        // duplicate rules
        let mut slot = None;
        for (i, s) in self.seen.iter().enumerate() {
            if !s.used {
                continue;
            }
            let age = mono.wrapping_sub(s.at);
            if s.call == call && age < SAME_BAND_S {
                if age < MIN_INTERVAL_S || s.band == band {
                    c.stats.duplicates = c.stats.duplicates.saturating_add(1);
                    return Err(Refused::Duplicate);
                }
                slot = Some(i);
            }
        }
        if c.qn >= self.queue.len() {
            c.stats.dropped_full = c.stats.dropped_full.saturating_add(1);
            return Err(Refused::Full);
        }
        // a place in the call memory: this call's entry, a free or expired
        // one, else the oldest if it is past the five minutes
        let slot = match slot {
            Some(i) => i,
            None => {
                let mut best: Option<(usize, u32)> = None;
                for (i, s) in self.seen.iter().enumerate() {
                    let age = if s.used {
                        mono.wrapping_sub(s.at)
                    } else {
                        u32::MAX
                    };
                    if best.is_none_or(|(_, a)| age > a) {
                        best = Some((i, age));
                    }
                }
                match best {
                    Some((i, age)) if age >= MIN_INTERVAL_S => i,
                    _ => {
                        c.stats.dropped_full = c.stats.dropped_full.saturating_add(1);
                        return Err(Refused::Full);
                    }
                }
            }
        };
        let Some(s) = self.seen.get_mut(slot) else {
            return Err(Refused::Full);
        };
        *s = Seen {
            call,
            band,
            at: mono,
            used: true,
        };
        let snr = snr.map(|v| v.clamp(i16::from(i8::MIN), i16::from(i8::MAX)) as i8);
        let Some(q) = self.queue.get_mut(c.qn) else {
            return Err(Refused::Full);
        };
        *q = Spot {
            call,
            grid,
            freq: freq_hz,
            snr,
            mode,
            start,
        };
        c.qn += 1;
        c.stats.accepted = c.stats.accepted.saturating_add(1);
        Ok(())
    }

    /// When a datagram is due, build it into `out` and return its length
    /// (send it as is, from the same UDP source port every time). `Ok(0)`:
    /// nothing to send now. `Err(TooSmall)`: `out` cannot hold even one
    /// record. Holds everything while the radio's time is unknown.
    pub fn poll(&mut self, mono: u32, unix: u32, out: &mut [u8]) -> Result<usize, encode::Error> {
        let c = &mut *self.core;
        let queue = &mut *self.queue;
        if !c.enabled || !reached(mono, c.next_due) || unix < EARLIEST_UNIX {
            return Ok(0);
        }
        let Some(st) = c.station else { return Ok(0) };
        // drop spots too old to report
        let mut k = 0;
        for i in 0..c.qn {
            let Some(s) = queue.get(i).copied() else {
                break;
            };
            if s.start.saturating_add(MAX_AGE_S) < unix {
                c.stats.dropped_old = c.stats.dropped_old.saturating_add(1);
                continue;
            }
            if let Some(d) = queue.get_mut(k) {
                *d = s;
            }
            k += 1;
        }
        c.qn = k;
        if c.qn == 0 {
            let d = RETRY_S + c.rand(JITTER_S);
            c.next_due = mono.wrapping_add(d);
            return Ok(0);
        }
        let with_templates = c.templates_left > 0
            || c.last_templates
                .is_none_or(|t| mono.wrapping_sub(t) >= TEMPLATE_REFRESH_S);
        let source = SOURCE_AUTOMATIC | if c.test { SOURCE_TEST } else { 0 };
        let rx = Receiver {
            call: st.call.as_str(),
            locator: st.grid.as_str(),
            software: st.software.as_str(),
            antenna: if st.antenna.n > 0 {
                Some(st.antenna.as_str())
            } else {
                None
            },
        };
        // choose the spots that fit, in queue order
        let cap = out.len().min(encode::MAX_DATAGRAM);
        let mut fixed = encode::HEADER_LEN + encode::receiver_set_len(&rx);
        if with_templates {
            fixed += encode::receiver_template_len(rx.antenna.is_some());
            fixed += c
                .templates()
                .iter()
                .map(|l| l.template_len())
                .sum::<usize>();
        }
        let mut per = [0usize; 4];
        let mut take = [false; QUEUE];
        let mut n = 0u32;
        for i in 0..c.qn {
            let Some(s) = queue.get(i) else { break };
            let l = c.layout(s);
            let li = Layout::ALL.iter().position(|x| *x == l).unwrap_or(0);
            let len = encode::sender_len(l, &sender(s, source));
            let mut trial = per;
            if let Some(t) = trial.get_mut(li) {
                *t += len;
            }
            let total = fixed
                + trial
                    .iter()
                    .filter(|b| **b > 0)
                    .map(|b| encode::round4(4 + b))
                    .sum::<usize>();
            if total <= cap {
                per = trial;
                if let Some(t) = take.get_mut(i) {
                    *t = true;
                }
                n += 1;
            }
        }
        if n == 0 {
            return Err(encode::Error::TooSmall);
        }
        let mut w = Writer::new(out);
        w.header(unix, c.seq, c.ident)?;
        if with_templates {
            w.receiver_template(rx.antenna.is_some())?;
            for l in c.templates() {
                w.sender_template(*l)?;
            }
        }
        w.receiver(&rx)?;
        for l in Layout::ALL {
            let mut at = None;
            for i in 0..c.qn {
                let (Some(s), Some(true)) = (queue.get(i), take.get(i).copied()) else {
                    continue;
                };
                if c.layout(s) != l {
                    continue;
                }
                if at.is_none() {
                    at = Some(w.senders_start(l)?);
                }
                w.sender(l, &sender(s, source))?;
            }
            if let Some(a) = at {
                w.senders_end(a)?;
            }
        }
        let len = w.finish()?;
        // remove what went, keep the rest in order
        let mut k = 0;
        for i in 0..c.qn {
            if take.get(i).copied().unwrap_or(false) {
                continue;
            }
            if let Some(s) = queue.get(i).copied() {
                if let Some(d) = queue.get_mut(k) {
                    *d = s;
                }
                k += 1;
            }
        }
        c.qn = k;
        // sequence: data records sent before this message (RFC 5101)
        c.seq = c.seq.wrapping_add(1 + n);
        if with_templates {
            c.templates_left = c.templates_left.saturating_sub(1);
            c.last_templates = Some(mono);
        }
        let d = MIN_INTERVAL_S + c.rand(JITTER_S);
        c.next_due = mono.wrapping_add(d);
        c.stats.sent_records = c.stats.sent_records.saturating_add(n);
        c.stats.datagrams = c.stats.datagrams.saturating_add(1);
        Ok(len)
    }
}

fn sender(s: &Spot, source: u8) -> Sender<'_> {
    Sender {
        call: s.call.as_str(),
        freq_hz: s.freq,
        snr: s.snr.unwrap_or(0),
        mode: s.mode.as_str(),
        source,
        locator: s.grid.as_str(),
        start: s.start,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn calls() {
        assert_eq!(Call::parse("k1abc").unwrap().as_str(), "K1ABC");
        assert_eq!(Call::parse("VE3/K1ABC/P").unwrap().as_str(), "VE3/K1ABC/P");
        for bad in [
            "<...>",
            "",
            "AB",
            "ABCDEF",
            "123",
            "K1 ABC",
            "/K1ABC",
            "K1ABC/",
            "K1ABCDEFGHIJKLMNO",
        ] {
            assert!(Call::parse(bad).is_none(), "{bad}");
        }
    }

    #[test]
    fn bands() {
        assert_eq!(band_of(14_074_000), band_of(14_075_500));
        assert_ne!(band_of(14_074_000), band_of(7_074_000));
        assert_ne!(band_of(160_000_000), band_of(161_000_000));
        assert_eq!(band_of(u32::MAX), 1000 + 4294);
    }
}
