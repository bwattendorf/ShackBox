//! CW operating helpers for ShackBox's CW and skimmer pages. Pure logic,
//! no audio and no radio: the skimmer (`crates/skimmer`) and the decoder
//! (`crates/cw`) find the stations; this crate helps the operator choose
//! what to do with them.
//!
//! - [`alert`]: a list of wanted calls, and an alert the first time one
//!   is decoded (again only after it has been quiet for a while); also an
//!   alert for a decoded call that would be a new one for the awards
//!   (through the [`alert::NewOne`] hook, filled by `crates/awards`).
//! - [`spots`]: the stations heard, ranked strongest first, newest first
//!   or new-ones first, aged out after a while, with a "next" key that
//!   walks the ranking one station at a time without repeating.
//! - [`pileup`]: where a DX working split is probably listening next,
//!   from the frequencies of the callers it has just given a report to.
//! - [`qso`]: a step-by-step CW contact helper. It only PREPARES the next
//!   text from fixed templates and the operator's own settings; nothing is
//!   handed out to send until the operator confirms that exact text, one
//!   step at a time. It has no timer and never moves on by itself.
//!
//! Nothing here transmits. Any text from [`qso`] goes to the keyer
//! through the firmware's `cw_key_send`, which asks `tx_guard` (Transmit
//! OFF by default, the power cap, SWR trip and watchdog) like every other
//! transmit path.
//!
//! `no_std`, no allocation, fixed sizes. Floats only where the skimmer's
//! spots are read ([`Tuning::rf_hz`]); none cross the C interface.
#![cfg_attr(not(test), no_std)]

pub mod alert;
pub mod pileup;
pub mod qso;
pub mod spots;

/// Longest callsign kept (the base call: no /P and the like).
pub const CALL_MAX: usize = skimmer::call::CALL_MAX;

/// A callsign: the base call of a decoded or typed word, upper case.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Call {
    b: [u8; CALL_MAX],
    n: u8,
}

impl Call {
    /// The call in `word` ("w1abc", "W1ABC/P", "VE3/W1ABC" give the base
    /// call), or `None` if the word holds no plausible call.
    pub fn new(word: &[u8]) -> Option<Call> {
        let mut up = [0u8; skimmer::call::TOKEN_MAX];
        let t = up.get_mut(..word.len())?;
        for (d, s) in t.iter_mut().zip(word) {
            *d = s.to_ascii_uppercase();
        }
        let r = skimmer::call::base_call(t)?;
        let part = t.get(r)?;
        let mut c = Call::default();
        c.b.get_mut(..part.len())?.copy_from_slice(part);
        c.n = u8::try_from(part.len()).ok()?;
        Some(c)
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.b.get(..self.n as usize).unwrap_or(&[])
    }

    pub fn as_str(&self) -> &str {
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }
}

/// How the radio is tuned, to turn a skimmer offset (audio Hz) into a
/// radio frequency. In CW the dial reads the frequency of a signal heard
/// at the pitch; a signal heard higher is higher in frequency (lower with
/// CW reverse).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Tuning {
    pub dial_hz: u32,
    pub pitch_hz: u16,
    /// CW reverse (the other sideband).
    pub reverse: bool,
}

impl Tuning {
    /// The radio frequency of a signal heard at `audio_hz`. A non-finite
    /// offset reads as the pitch (the dial frequency).
    pub fn rf_hz(&self, audio_hz: f32) -> u32 {
        let d = if audio_hz.is_finite() {
            audio_hz - f32::from(self.pitch_hz)
        } else {
            0.0
        };
        // Round to the nearest Hz; `as` saturates, never panics.
        let d = if d >= 0.0 { d + 0.5 } else { d - 0.5 } as i64;
        let rf = i64::from(self.dial_hz) + if self.reverse { -d } else { d };
        u32::try_from(rf.max(0)).unwrap_or(u32::MAX)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn call_takes_the_base_call_in_upper_case() {
        assert_eq!(
            Call::new(b"k1abc").map(|c| c.as_str().to_string()),
            Some("K1ABC".into())
        );
        assert_eq!(
            Call::new(b"K1ABC/P").map(|c| c.as_str().to_string()),
            Some("K1ABC".into())
        );
        assert_eq!(
            Call::new(b"VE3/N0CALL").map(|c| c.as_str().to_string()),
            Some("N0CALL".into())
        );
        for not_a_call in [
            &b"5NN"[..],
            b"599",
            b"CQ",
            b"TEST",
            b"",
            b"ABCDEFGHIJKLMNOP",
        ] {
            assert_eq!(Call::new(not_a_call), None, "{:?}", not_a_call);
        }
    }

    #[test]
    fn rf_follows_the_offset_from_the_pitch() {
        let t = Tuning {
            dial_hz: 7_025_000,
            pitch_hz: 600,
            reverse: false,
        };
        assert_eq!(t.rf_hz(600.0), 7_025_000);
        assert_eq!(t.rf_hz(850.4), 7_025_250);
        assert_eq!(t.rf_hz(349.6), 7_024_750);
        let r = Tuning { reverse: true, ..t };
        assert_eq!(r.rf_hz(850.0), 7_024_750);
        assert_eq!(t.rf_hz(f32::NAN), 7_025_000);
        let low = Tuning {
            dial_hz: 10,
            pitch_hz: 600,
            reverse: false,
        };
        assert_eq!(low.rf_hz(0.0), 0);
    }
}
