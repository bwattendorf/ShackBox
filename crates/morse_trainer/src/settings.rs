//! Trainer settings: every value with its range and default, a fixed byte
//! layout for the settings file, and eight snapshot slots.
//!
//! Out-of-range values are refused, never clamped. A settings file that is
//! damaged, from a newer layout, or holds any value out of range loads as
//! the defaults; an older file with fewer values keeps what it has and
//! takes the defaults for the rest.

use crate::chars::{ALL, KOCH_LESSONS};
use crate::util::crc32;

/// A setting's place, name and limits.
#[derive(Clone, Copy, Debug)]
pub struct Spec {
    pub name: &'static str,
    pub min: u16,
    pub max: u16,
    /// Values go in steps of this from `min`.
    pub step: u16,
    pub default: u16,
    /// 0 is also allowed below `min` (meaning off, none or unlimited).
    pub zero: bool,
}

const fn s(name: &'static str, min: u16, max: u16, default: u16) -> Spec {
    Spec {
        name,
        min,
        max,
        step: 1,
        default,
        zero: false,
    }
}
const fn z(name: &'static str, min: u16, max: u16, default: u16) -> Spec {
    Spec {
        name,
        min,
        max,
        step: 1,
        default,
        zero: true,
    }
}
const fn st(name: &'static str, min: u16, max: u16, step: u16, default: u16, zero: bool) -> Spec {
    Spec {
        name,
        min,
        max,
        step,
        default,
        zero,
    }
}

/// Setting numbers (the index into [`SPECS`]; also the C interface's ids).
pub mod f {
    /// 0 iambic A, 1 iambic B, 2 ultimatic, 3 non-squeeze, 4 straight key.
    pub const KEYER_MODE: u8 = 0;
    pub const WPM: u8 = 1;
    /// Character speed for Farnsworth spacing; 0 = off. At least WPM.
    pub const CHAR_WPM: u8 = 2;
    pub const WEIGHT: u8 = 3;
    pub const PITCH_HZ: u8 = 4;
    pub const VOLUME: u8 = 5;
    /// Sidetone edge time, ms.
    pub const TONE_RISE_MS: u8 = 6;
    /// Iambic B latch points, percent of a dit and of a dah.
    pub const LATCH_DIT_PCT: u8 = 7;
    pub const LATCH_DAH_PCT: u8 = 8;
    /// Eighths of a dit into the gap at which the paddles are read.
    pub const LATENCY: u8 = 9;
    /// Minimum dits between characters when keying; 0 = off.
    pub const AUTOCHAR: u8 = 10;
    pub const PADDLE_REVERSE: u8 = 11;
    /// Extra dits between characters (3 + this) and words (7 + both).
    pub const EXTRA_CHAR_GAP: u8 = 12;
    pub const EXTRA_WORD_GAP: u8 = 13;
    pub const KOCH_LESSON: u8 = 14;
    /// 0 ShackBox's order, 1 the practice set ("custom").
    pub const KOCH_ORDER: u8 = 15;
    /// Classes for random groups: 1 letters, 2 digits, 4 punctuation,
    /// 8 prosigns (any sum, at least one).
    pub const CHARSET: u8 = 16;
    pub const GROUP_MIN: u8 = 17;
    pub const GROUP_MAX: u8 = 18;
    /// Longest word, call and abbreviation; 0 = no limit.
    pub const WORD_MAX: u8 = 19;
    pub const CALL_MAX: u8 = 20;
    pub const ABBREV_MAX: u8 = 21;
    /// 0 all, 1 Europe, 2 North America, 3 South America, 4 Africa,
    /// 5 Asia, 6 Oceania.
    pub const CALL_REGION: u8 = 22;
    /// Stop after this many words (steps of 5); 0 = no limit.
    pub const MAX_WORDS: u8 = 23;
    pub const EACH_TWICE: u8 = 24;
    /// Generator waits for the operator after each word (next/repeat).
    pub const STOP_NEXT_REPEAT: u8 = 25;
    /// 0 nothing shown, 1 character by character, 2 word by word.
    pub const DISPLAY: u8 = 26;
    /// 0 lower case on screen, 1 upper case.
    pub const UPPER_CASE: u8 = 27;
    /// Retries after a miss in the echo trainer; 7 = until right.
    pub const ECHO_REPEATS: u8 = 28;
    pub const ECHO_ADAPTIVE: u8 = 29;
    /// Speed change per step, WPM, and correct answers in a row per step up.
    pub const ECHO_STEP: u8 = 30;
    pub const ECHO_AFTER: u8 = 31;
    /// Highest echo speed; 0 = 60.
    pub const ECHO_MAX_WPM: u8 = 32;
    /// Pause before the answer is expected, s.
    pub const ECHO_THINK_S: u8 = 33;
    /// 0 sound, 1 screen, 2 both.
    pub const ECHO_PROMPT: u8 = 34;
    pub const CONFIRM_TONE: u8 = 35;
    /// 0 off, 1 moderate, 2 strong: how much more often practice-set
    /// characters come up.
    pub const BOOST_PRACTICE: u8 = 36;
    /// Training files: skip 0..=this lines at random after each line;
    /// 0 = in order.
    pub const RANDOMIZE_FILE: u8 = 37;
    pub const GAME_SPEED: u8 = 38;
    /// QSO bot: 0 POTA/SOTA, 1 ragchew, 2 contest.
    pub const QSO_KIND: u8 = 39;
    /// 0 beginner, 1 intermediate, 2 advanced.
    pub const QSO_LEVEL: u8 = 40;
    /// Contest exchange: 0 RST + zone, 1 RST + serial number.
    pub const CONTEST_EXCH: u8 = 41;
    /// Keep per-character statistics.
    pub const KEEP_STATS: u8 = 42;
}

/// Every setting, in id order.
pub const SPECS: [Spec; 43] = [
    s("keyer mode", 0, 4, 1),
    s("speed wpm", 5, 60, 20),
    z("character wpm", 5, 60, 0),
    s("weight", 25, 75, 50),
    st("pitch hz", 300, 1200, 10, 600, false),
    s("volume", 0, 10, 6),
    s("tone rise ms", 1, 9, 5),
    st("latch dit %", 0, 100, 5, 0, false),
    st("latch dah %", 0, 100, 5, 0, false),
    s("latency", 0, 7, 4),
    z("auto char space", 2, 4, 0),
    s("paddle reverse", 0, 1, 0),
    s("extra char gap", 0, 42, 0),
    s("extra word gap", 0, 98, 0),
    s("koch lesson", 1, KOCH_LESSONS, 1),
    s("koch order", 0, 1, 0),
    s("character set", 1, 15, 3),
    s("group min", 1, 6, 5),
    s("group max", 1, 6, 5),
    z("word max", 2, 8, 0),
    z("call max", 3, 6, 0),
    z("abbrev max", 2, 6, 0),
    s("call region", 0, 6, 0),
    st("max words", 5, 250, 5, 0, true),
    s("each word twice", 0, 1, 0),
    s("stop next repeat", 0, 1, 0),
    s("display", 0, 2, 2),
    s("upper case", 0, 1, 0),
    s("echo repeats", 0, 7, 3),
    s("echo adaptive", 0, 1, 1),
    s("echo step wpm", 1, 5, 1),
    s("echo after", 1, 10, 1),
    z("echo max wpm", 5, 60, 0),
    s("echo think s", 0, 20, 0),
    s("echo prompt", 0, 2, 0),
    s("confirm tone", 0, 1, 1),
    s("boost practice", 0, 2, 0),
    s("randomize file", 0, 255, 0),
    s("game speed", 1, 10, 3),
    s("qso kind", 0, 2, 1),
    s("qso level", 0, 2, 0),
    s("contest exchange", 0, 1, 0),
    s("keep stats", 0, 1, 1),
];

pub const N_FIELDS: usize = SPECS.len();
/// Longest own call sign and name.
pub const CALL_LEN: usize = 10;
pub const NAME_LEN: usize = 10;

/// Why a value was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum SetError {
    NoSuchSetting,
    OutOfRange,
    /// In range alone but not with another setting (character speed below
    /// the speed, group minimum above maximum).
    Conflict,
    /// Practice set with no character, or a bad call or name.
    BadValue,
}

impl Spec {
    pub fn allows(&self, v: u16) -> bool {
        (self.zero && v == 0)
            || (v >= self.min && v <= self.max && (v - self.min).is_multiple_of(self.step.max(1)))
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Settings {
    vals: [u16; N_FIELDS],
    /// The practice set: characters by [`crate::chars::CHARS`] index.
    practice: u64,
    call: [u8; CALL_LEN],
    name: [u8; NAME_LEN],
}

impl Default for Settings {
    fn default() -> Self {
        Self::new()
    }
}

impl Settings {
    pub const fn new() -> Self {
        let mut vals = [0u16; N_FIELDS];
        let mut i = 0;
        while i < N_FIELDS {
            vals[i] = SPECS[i].default;
            i += 1;
        }
        Settings {
            vals,
            // The practice set starts as the letters.
            practice: (1u64 << 26) - 1,
            call: [0; CALL_LEN],
            name: [0; NAME_LEN],
        }
    }

    /// A setting's value; 0 for an unknown id.
    pub fn get(&self, id: u8) -> u16 {
        self.vals.get(id as usize).copied().unwrap_or(0)
    }

    /// Set a value after checking its range and the rules between settings.
    pub fn set(&mut self, id: u8, v: u16) -> Result<(), SetError> {
        let spec = SPECS.get(id as usize).ok_or(SetError::NoSuchSetting)?;
        if !spec.allows(v) {
            return Err(SetError::OutOfRange);
        }
        let mut next = *self;
        if let Some(slot) = next.vals.get_mut(id as usize) {
            *slot = v;
        }
        if !next.consistent() {
            return Err(SetError::Conflict);
        }
        *self = next;
        Ok(())
    }

    fn consistent(&self) -> bool {
        let cw = self.get(f::CHAR_WPM);
        (cw == 0 || cw >= self.get(f::WPM)) && self.get(f::GROUP_MIN) <= self.get(f::GROUP_MAX)
    }

    /// Character speed actually used (the speed when Farnsworth is off).
    pub fn char_wpm(&self) -> u16 {
        self.get(f::CHAR_WPM).max(self.get(f::WPM))
    }

    pub fn practice_set(&self) -> u64 {
        self.practice
    }

    /// The practice set; at least one character.
    pub fn set_practice_set(&mut self, mask: u64) -> Result<(), SetError> {
        if mask & ALL == 0 || mask & !ALL != 0 {
            return Err(SetError::BadValue);
        }
        self.practice = mask;
        Ok(())
    }

    /// Own call sign (letters, digits and '/', up to 10; may be empty).
    pub fn call(&self) -> &str {
        field_str(&self.call)
    }

    pub fn set_call(&mut self, call: &str) -> Result<(), SetError> {
        let ok = |b: u8| b.is_ascii_uppercase() || b.is_ascii_digit() || b == b'/';
        set_field(&mut self.call, call, ok)
    }

    /// Own name for the QSO bot (letters and spaces, up to 10; may be empty).
    pub fn name(&self) -> &str {
        field_str(&self.name)
    }

    pub fn set_name(&mut self, name: &str) -> Result<(), SetError> {
        set_field(&mut self.name, name, |b| {
            b.is_ascii_uppercase() || b == b' '
        })
    }

    /// Check every value (used after loading).
    fn valid(&self) -> bool {
        self.vals
            .iter()
            .zip(SPECS.iter())
            .all(|(&v, s)| s.allows(v))
            && self.consistent()
            && self.practice & ALL != 0
            && self.practice & !ALL == 0
            && valid_field(&self.call, |b| {
                b.is_ascii_uppercase() || b.is_ascii_digit() || b == b'/'
            })
            && valid_field(&self.name, |b| b.is_ascii_uppercase() || b == b' ')
    }

    /// Bytes in the settings file.
    pub const BYTES: usize = 4 + N_FIELDS * 2 + 8 + CALL_LEN + NAME_LEN + 4;

    /// Layout: "MT", version 1, the number of values, each value as 16-bit
    /// little endian, the practice set (64-bit little endian), call and name
    /// (NUL padded), CRC-32 of everything before it (little endian).
    pub fn to_bytes(&self, out: &mut [u8; Self::BYTES]) {
        let mut w = Writer { out, at: 0 };
        w.put(&[b'M', b'T', VERSION, N_FIELDS as u8]);
        for v in self.vals {
            w.put(&v.to_le_bytes());
        }
        w.put(&self.practice.to_le_bytes());
        w.put(&self.call);
        w.put(&self.name);
        let crc = crc32(w.out.get(..w.at).unwrap_or(&[]));
        w.put(&crc.to_le_bytes());
    }

    /// Read a settings file. Damaged, newer, or holding a bad value: the
    /// defaults and [`Load::Defaults`]. An older file with fewer values
    /// keeps those it has ([`Load::Upgraded`]).
    pub fn from_bytes(b: &[u8]) -> (Settings, Load) {
        match Self::parse(b) {
            Some((s, n)) if n < N_FIELDS => (s, Load::Upgraded),
            Some((s, _)) => (s, Load::Ok),
            None => (Settings::new(), Load::Defaults),
        }
    }

    fn parse(b: &[u8]) -> Option<(Settings, usize)> {
        let head = b.get(..4)?;
        if head.get(..3)? != [b'M', b'T', VERSION] {
            return None;
        }
        let n = *head.get(3)? as usize;
        if n == 0 || n > N_FIELDS {
            return None;
        }
        let len = 4 + n * 2 + 8 + CALL_LEN + NAME_LEN + 4;
        if b.len() != len {
            return None;
        }
        let body = b.get(..len - 4)?;
        let crc = u32::from_le_bytes(b.get(len - 4..)?.try_into().ok()?);
        if crc32(body) != crc {
            return None;
        }
        let mut s = Settings::new();
        for i in 0..n {
            let at = 4 + i * 2;
            let v = u16::from_le_bytes(b.get(at..at + 2)?.try_into().ok()?);
            *s.vals.get_mut(i)? = v;
        }
        let at = 4 + n * 2;
        s.practice = u64::from_le_bytes(b.get(at..at + 8)?.try_into().ok()?);
        s.call.copy_from_slice(b.get(at + 8..at + 8 + CALL_LEN)?);
        s.name
            .copy_from_slice(b.get(at + 8 + CALL_LEN..at + 8 + CALL_LEN + NAME_LEN)?);
        s.valid().then_some((s, n))
    }
}

/// How a settings file loaded.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Load {
    Ok,
    /// An older file: the settings it lacks are at their defaults.
    Upgraded,
    /// Unreadable, damaged or out of range: every setting is at its default.
    Defaults,
}

const VERSION: u8 = 1;

struct Writer<'a> {
    out: &'a mut [u8],
    at: usize,
}

impl Writer<'_> {
    fn put(&mut self, b: &[u8]) {
        if let Some(dst) = self.out.get_mut(self.at..self.at + b.len()) {
            dst.copy_from_slice(b);
        }
        self.at += b.len();
    }
}

fn field_str(b: &[u8]) -> &str {
    let n = b.iter().position(|&c| c == 0).unwrap_or(b.len());
    core::str::from_utf8(b.get(..n).unwrap_or(&[])).unwrap_or("")
}

fn valid_field(b: &[u8], ok: impl Fn(u8) -> bool) -> bool {
    let n = b.iter().position(|&c| c == 0).unwrap_or(b.len());
    b.get(..n).is_some_and(|t| t.iter().all(|&c| ok(c)))
        && b.get(n..).is_some_and(|t| t.iter().all(|&c| c == 0))
}

fn set_field<const N: usize>(
    dst: &mut [u8; N],
    v: &str,
    ok: impl Fn(u8) -> bool,
) -> Result<(), SetError> {
    if v.len() > N || !v.bytes().all(&ok) {
        return Err(SetError::BadValue);
    }
    *dst = [0; N];
    if let Some(d) = dst.get_mut(..v.len()) {
        d.copy_from_slice(v.as_bytes());
    }
    Ok(())
}

/// Eight stored sets of settings to switch between.
#[derive(Clone, Copy, Debug, Default)]
pub struct Snapshots {
    slots: [Option<Settings>; Snapshots::SLOTS],
}

impl Snapshots {
    pub const SLOTS: usize = 8;
    pub const BYTES: usize = Self::SLOTS * (1 + Settings::BYTES) + 4;

    pub const fn new() -> Self {
        Snapshots {
            slots: [None; Self::SLOTS],
        }
    }

    /// Store `s` in slot 0..8; false for a bad slot.
    pub fn store(&mut self, slot: usize, s: &Settings) -> bool {
        match self.slots.get_mut(slot) {
            Some(x) => {
                *x = Some(*s);
                true
            }
            None => false,
        }
    }

    pub fn recall(&self, slot: usize) -> Option<Settings> {
        self.slots.get(slot).copied().flatten()
    }

    pub fn delete(&mut self, slot: usize) -> bool {
        match self.slots.get_mut(slot) {
            Some(x) => x.take().is_some(),
            None => false,
        }
    }

    /// Each slot: a used flag then a settings block; CRC-32 at the end.
    pub fn to_bytes(&self, out: &mut [u8; Self::BYTES]) {
        let mut at = 0;
        for slot in &self.slots {
            let mut block = [0u8; Settings::BYTES];
            if let Some(s) = slot {
                s.to_bytes(&mut block);
            }
            if let Some(o) = out.get_mut(at) {
                *o = u8::from(slot.is_some());
            }
            if let Some(o) = out.get_mut(at + 1..at + 1 + Settings::BYTES) {
                o.copy_from_slice(&block);
            }
            at += 1 + Settings::BYTES;
        }
        let crc = crc32(out.get(..at).unwrap_or(&[]));
        if let Some(o) = out.get_mut(at..at + 4) {
            o.copy_from_slice(&crc.to_le_bytes());
        }
    }

    /// Read stored snapshots; anything damaged gives none at all (a slot
    /// whose settings no longer load is left empty).
    pub fn from_bytes(b: &[u8]) -> Snapshots {
        let mut sn = Snapshots::new();
        if b.len() != Self::BYTES {
            return sn;
        }
        let body = b.get(..Self::BYTES - 4).unwrap_or(&[]);
        let crc = b
            .get(Self::BYTES - 4..)
            .and_then(|x| x.try_into().ok())
            .map(u32::from_le_bytes);
        if crc != Some(crc32(body)) {
            return sn;
        }
        for (i, slot) in sn.slots.iter_mut().enumerate() {
            let at = i * (1 + Settings::BYTES);
            if body.get(at) == Some(&1) {
                if let Some(block) = body.get(at + 1..at + 1 + Settings::BYTES) {
                    if let (s, Load::Ok | Load::Upgraded) = Settings::from_bytes(block) {
                        *slot = Some(s);
                    }
                }
            }
        }
        sn
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn defaults_are_in_range() {
        let s = Settings::new();
        assert!(s.valid());
        for (i, sp) in SPECS.iter().enumerate() {
            assert!(sp.allows(sp.default), "{}", sp.name);
            assert_eq!(s.get(i as u8), sp.default);
        }
    }

    #[test]
    fn out_of_range_is_refused_not_clamped() {
        let mut s = Settings::new();
        assert_eq!(s.set(f::WPM, 61), Err(SetError::OutOfRange));
        assert_eq!(s.set(f::WPM, 4), Err(SetError::OutOfRange));
        assert_eq!(s.get(f::WPM), 20);
        assert_eq!(
            s.set(f::PITCH_HZ, 605),
            Err(SetError::OutOfRange),
            "step 10"
        );
        assert_eq!(s.set(f::PITCH_HZ, 610), Ok(()));
        assert_eq!(s.set(f::MAX_WORDS, 7), Err(SetError::OutOfRange));
        assert_eq!(s.set(f::MAX_WORDS, 0), Ok(()));
        assert_eq!(s.set(f::MAX_WORDS, 250), Ok(()));
        assert_eq!(s.set(f::AUTOCHAR, 1), Err(SetError::OutOfRange));
        assert_eq!(s.set(200, 1), Err(SetError::NoSuchSetting));
        // Farnsworth: character speed may not be below the speed.
        assert_eq!(s.set(f::CHAR_WPM, 15), Err(SetError::Conflict));
        assert_eq!(s.set(f::CHAR_WPM, 25), Ok(()));
        assert_eq!(s.set(f::WPM, 30), Err(SetError::Conflict));
        assert_eq!(s.char_wpm(), 25);
        assert_eq!(s.set(f::GROUP_MIN, 6), Err(SetError::Conflict));
        assert_eq!(s.set(f::GROUP_MAX, 6), Ok(()));
        assert_eq!(s.set(f::GROUP_MIN, 6), Ok(()));
        assert_eq!(s.set_practice_set(0), Err(SetError::BadValue));
        assert_eq!(s.set_practice_set(1 << 60), Err(SetError::BadValue));
        assert_eq!(s.set_call("K1ABC/P"), Ok(()));
        assert_eq!(s.set_call("k1abc"), Err(SetError::BadValue));
        assert_eq!(s.set_call("K1ABCDEFGHI"), Err(SetError::BadValue));
        assert_eq!(s.set_name("JO ANN"), Ok(()));
        assert_eq!(s.call(), "K1ABC/P");
        assert_eq!(s.name(), "JO ANN");
    }

    #[test]
    fn bytes_round_trip_and_corruption_gives_defaults() {
        let mut s = Settings::new();
        s.set(f::WPM, 28).unwrap();
        s.set(f::KOCH_LESSON, 17).unwrap();
        s.set_practice_set(0b1011_0000).unwrap();
        s.set_call("N0CALL").unwrap();
        let mut b = [0u8; Settings::BYTES];
        s.to_bytes(&mut b);
        assert_eq!(Settings::from_bytes(&b), (s, Load::Ok));
        // Every single flipped bit is caught.
        for i in 0..b.len() {
            for bit in 0..8 {
                let mut c = b;
                c[i] ^= 1 << bit;
                assert_eq!(
                    Settings::from_bytes(&c).1,
                    Load::Defaults,
                    "byte {i} bit {bit}"
                );
            }
        }
        // Every truncation, and an empty file.
        for n in 0..b.len() {
            assert_eq!(
                Settings::from_bytes(&b[..n]),
                (Settings::new(), Load::Defaults)
            );
        }
        // A good CRC over an out-of-range value still loads as defaults.
        let mut c = b;
        c[4 + f::WPM as usize * 2] = 99;
        let crc = crc32(&c[..b.len() - 4]);
        c[b.len() - 4..].copy_from_slice(&crc.to_le_bytes());
        assert_eq!(Settings::from_bytes(&c).1, Load::Defaults);
    }

    #[test]
    fn older_file_with_fewer_values_upgrades() {
        // Write a version-1 file that only had the first 10 settings.
        let n = 10usize;
        let mut v = vec![b'M', b'T', 1, n as u8];
        for (i, sp) in SPECS.iter().enumerate().take(n) {
            let val = if i == f::WPM as usize {
                33u16
            } else {
                sp.default
            };
            v.extend_from_slice(&val.to_le_bytes());
        }
        v.extend_from_slice(&0xFFu64.to_le_bytes());
        v.extend_from_slice(&[0; CALL_LEN + NAME_LEN]);
        let crc = crc32(&v);
        v.extend_from_slice(&crc.to_le_bytes());
        let (s, how) = Settings::from_bytes(&v);
        assert_eq!(how, Load::Upgraded);
        assert_eq!(s.get(f::WPM), 33);
        assert_eq!(s.get(f::GAME_SPEED), SPECS[f::GAME_SPEED as usize].default);
        assert_eq!(s.practice_set(), 0xFF);
        // A newer version byte is refused.
        let mut w = v.clone();
        w[2] = 2;
        assert_eq!(Settings::from_bytes(&w).1, Load::Defaults);
    }

    #[test]
    fn snapshots_round_trip() {
        let mut sn = Snapshots::new();
        let mut a = Settings::new();
        a.set(f::WPM, 12).unwrap();
        assert!(sn.store(0, &a));
        assert!(sn.store(7, &Settings::new()));
        assert!(!sn.store(8, &a));
        let mut b = [0u8; Snapshots::BYTES];
        sn.to_bytes(&mut b);
        let back = Snapshots::from_bytes(&b);
        assert_eq!(back.recall(0), Some(a));
        assert_eq!(back.recall(1), None);
        assert_eq!(back.recall(7), Some(Settings::new()));
        let mut c = b;
        c[10] ^= 4;
        assert_eq!(Snapshots::from_bytes(&c).recall(0), None);
        let mut sn2 = back;
        assert!(sn2.delete(0));
        assert!(!sn2.delete(0));
    }
}
