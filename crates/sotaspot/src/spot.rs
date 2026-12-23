//! A spot to post, and its JSON request body.
//!
//! The body's fields, as SOTA's public reflector shows them for a new spot
//! (see `docs/PROVENANCE.md`): `id` (0 for a new spot; another number edits
//! an existing one, which this crate never does), `activatorCallsign`,
//! `associationCode`, `summitCode`, `frequency` (text, MHz, e.g.
//! "14.313"), `mode`, `comments`, `posterCallsign`. Nothing else is sent.
//! The list of mode words SOTA accepts is not documented, so the mode is
//! the operator's word, checked only for form.

use crate::reference::{RefError, SummitRef};
use crate::text::{Out, Text};

/// Longest call sign kept.
pub const CALL_MAX: usize = 15;
/// Longest mode word kept.
pub const MODE_MAX: usize = 7;
/// Longest comment kept (SOTA's own limit is not documented; longer text
/// is refused, not cut).
pub const COMMENT_MAX: usize = 63;
/// Room that always holds a body (the longest fields, every comment
/// byte escaped).
pub const BODY_MAX: usize = 320;
/// Lowest frequency taken, Hz (100 kHz).
pub const FREQ_MIN_HZ: u64 = 100_000;
/// Highest frequency taken, Hz (300 GHz).
pub const FREQ_MAX_HZ: u64 = 300_000_000_000;

/// A spot waiting to be posted.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct SpotRequest {
    /// The activator's call ("W1BAW", "W1BAW/P").
    pub activator: Text<CALL_MAX>,
    /// The summit.
    pub summit: SummitRef,
    /// Frequency, Hz.
    pub freq_hz: u64,
    /// Mode word ("CW", "SSB", "FM", "FT8"...), capitals.
    pub mode: Text<MODE_MAX>,
    /// Comment (printable ASCII).
    pub comments: Text<COMMENT_MAX>,
    /// Who posts it (often the activator).
    pub poster: Text<CALL_MAX>,
}

/// Why a spot was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum SpotError {
    /// The activator's call is not a call sign.
    BadActivator,
    /// The poster's call is not a call sign.
    BadPoster,
    /// The summit reference (why inside).
    BadSummit(RefError),
    /// Frequency outside 100 kHz..300 GHz.
    BadFrequency,
    /// Mode empty, too long or not letters/digits/`-`.
    BadMode,
    /// Comment longer than [`COMMENT_MAX`] or not printable ASCII.
    BadComment,
    /// The output buffer is too small.
    TooSmall,
}

impl SpotError {
    /// A negative code for the C interface (-10..-16; a summit error is
    /// its own -1..-6).
    pub fn code(self) -> i32 {
        match self {
            SpotError::BadSummit(e) => e.code(),
            SpotError::BadActivator => -10,
            SpotError::BadPoster => -11,
            SpotError::BadFrequency => -12,
            SpotError::BadMode => -13,
            SpotError::BadComment => -14,
            SpotError::TooSmall => -15,
        }
    }
}

/// Check a call sign: 3 to 15 letters, digits and `/`, with at least one
/// letter and one digit, not starting or ending with `/`. Capitals out.
pub fn check_call(c: &[u8]) -> Option<Text<CALL_MAX>> {
    let ok = (3..=CALL_MAX).contains(&c.len())
        && c.iter().all(|b| b.is_ascii_alphanumeric() || *b == b'/')
        && c.iter().any(u8::is_ascii_alphabetic)
        && c.iter().any(u8::is_ascii_digit)
        && c.first() != Some(&b'/')
        && c.last() != Some(&b'/');
    if !ok {
        return None;
    }
    let mut t = Text::new();
    for &b in c {
        t.push(b.to_ascii_uppercase());
    }
    Some(t)
}

impl SpotRequest {
    /// Check every field and build the spot.
    pub fn new(
        activator: &[u8],
        summit: &[u8],
        freq_hz: u64,
        mode: &[u8],
        comments: &[u8],
        poster: &[u8],
    ) -> Result<Self, SpotError> {
        let activator = check_call(activator).ok_or(SpotError::BadActivator)?;
        let poster = check_call(poster).ok_or(SpotError::BadPoster)?;
        let summit = SummitRef::parse(summit).map_err(SpotError::BadSummit)?;
        if !(FREQ_MIN_HZ..=FREQ_MAX_HZ).contains(&freq_hz) {
            return Err(SpotError::BadFrequency);
        }
        if mode.is_empty()
            || mode.len() > MODE_MAX
            || !mode.iter().all(|b| b.is_ascii_alphanumeric() || *b == b'-')
        {
            return Err(SpotError::BadMode);
        }
        if comments.len() > COMMENT_MAX || !comments.iter().all(|b| (0x20..=0x7E).contains(b)) {
            return Err(SpotError::BadComment);
        }
        let mut m = Text::new();
        for &b in mode {
            m.push(b.to_ascii_uppercase());
        }
        Ok(Self {
            activator,
            summit,
            freq_hz,
            mode: m,
            comments: Text::from_bytes(comments),
            poster,
        })
    }

    /// The JSON request body into `buf`; its length. Refused (nothing
    /// promised about `buf`) if it does not fit; [`BODY_MAX`] bytes always do.
    pub fn write_body(&self, buf: &mut [u8]) -> Result<usize, SpotError> {
        let mut o = Out::new(buf);
        o.put(b"{\"id\":0,\"activatorCallsign\":");
        json_str(&mut o, self.activator.as_bytes());
        o.put(b",\"associationCode\":");
        json_str(&mut o, self.summit.association().as_bytes());
        o.put(b",\"summitCode\":");
        json_str(&mut o, self.summit.code().as_bytes());
        o.put(b",\"frequency\":\"");
        write_mhz(&mut o, self.freq_hz);
        o.put(b"\",\"mode\":");
        json_str(&mut o, self.mode.as_bytes());
        o.put(b",\"comments\":");
        json_str(&mut o, self.comments.as_bytes());
        o.put(b",\"posterCallsign\":");
        json_str(&mut o, self.poster.as_bytes());
        o.byte(b'}');
        o.done().ok_or(SpotError::TooSmall)
    }
}

/// A JSON string of printable ASCII (quotes and backslashes escaped).
fn json_str(o: &mut Out<'_>, s: &[u8]) {
    o.byte(b'"');
    for &b in s {
        if b == b'"' || b == b'\\' {
            o.byte(b'\\');
        }
        o.byte(b);
    }
    o.byte(b'"');
}

/// Hz as MHz text: at least three decimals ("14.313", "145.500"), more
/// only when needed ("7.0325"), at most six.
pub fn write_mhz(o: &mut Out<'_>, hz: u64) {
    o.num(hz / 1_000_000);
    o.byte(b'.');
    let mut frac = hz % 1_000_000;
    let mut digits = 6;
    while digits > 3 && frac.is_multiple_of(10) {
        frac /= 10;
        digits -= 1;
    }
    let mut div = 1u64;
    for _ in 1..digits {
        div *= 10;
    }
    while div > 0 {
        o.byte(b'0' + (frac / div % 10) as u8);
        div /= 10;
    }
}
