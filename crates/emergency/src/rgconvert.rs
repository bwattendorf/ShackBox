//! Plain text to radiogram text: capitals, periods to `X`, decimal points
//! to `R`, other punctuation spelled out or dropped, every change counted
//! so the screen can say what was done.
//!
//! Rules from the ARRL NTS Methods and Practices Guidelines, chapter 1
//! (W3YVQ.v1.04-5/02), in our own words: a period becomes the group `X`,
//! which may not end the text (1.3.1); a decimal point inside figures
//! becomes `R` (1.3.1); a question mark is `QUERY`, other punctuation is
//! spelled out and each spelled word is a group (1.3.1); a hyphen is never
//! sent, `DASH` is (1.2.6, 1.3.1); the symbols of an e-mail address are
//! spelled (1.3.2): `@` is `AT` and a period with a letter or figure right
//! after it (as in an address) is `DOT`; `/` joins characters inside a
//! group (1.3.1).
//!
//! Choices of ours where the guidelines give none: a comma inside figures
//! (`1,000`) is dropped; other commas are dropped unless
//! [`Options::spell_commas`]; apostrophes, quotes, brackets, semicolons
//! and anything else without a spelled word are dropped and counted.

use crate::text::Out;

#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Options {
    /// Write `COMMA` for a comma between words (each one a counted group)
    /// instead of dropping it.
    pub spell_commas: bool,
}

/// What the conversion changed.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Report {
    /// Periods (or runs of them) written as `X`.
    pub periods: u16,
    /// Decimal points written as `R`.
    pub decimals: u16,
    /// Characters written as a spelled word (`QUERY`, `DASH`, ...).
    pub spelled: u16,
    /// Characters dropped.
    pub dropped: u16,
    /// An `X` that would have ended the text, left out.
    pub trailing_x: bool,
}

fn spelled(c: u8, opts: Options) -> Option<&'static [u8]> {
    Some(match c {
        b'?' => b"QUERY",
        b'!' => b"EXCLAMATION",
        b'-' => b"DASH",
        b':' => b"COLON",
        b'@' => b"AT",
        b'_' => b"UNDERSCORE",
        b'~' => b"TILDE",
        b'#' => b"POUNDSIGN",
        b'\\' => b"BACKSLASH",
        b',' if opts.spell_commas => b"COMMA",
        _ => return None,
    })
}

/// Start a group unless one is open: a space before it, and a pending `X`
/// before that.
fn open(o: &mut Out, in_group: &mut bool, pending_x: &mut bool, any: &mut bool) {
    if !*in_group {
        if *any {
            o.bytes(b" ");
        }
        if *pending_x {
            o.bytes(b"X ");
            *pending_x = false;
        }
        *in_group = true;
        *any = true;
    }
}

/// Convert `src` into radiogram text in `out`: groups in capitals with one
/// space between them. Returns the length and what changed, or `None` if
/// `out` is too small.
pub fn to_radiogram_text(src: &[u8], opts: Options, out: &mut [u8]) -> Option<(usize, Report)> {
    let mut o = Out::new(out);
    let mut rep = Report::default();
    // in_group: the last byte written belongs to an open group.
    let mut in_group = false;
    let mut any = false;
    // A pending X: written only when another group follows.
    let mut pending_x = false;
    let mut i = 0usize;
    let at = |k: usize| src.get(k).copied();
    while let Some(c) = at(i) {
        let prev_digit = i > 0 && at(i - 1).is_some_and(|p| p.is_ascii_digit());
        let next_digit = at(i + 1).is_some_and(|n| n.is_ascii_digit());
        match c {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' => {
                open(&mut o, &mut in_group, &mut pending_x, &mut any);
                o.bytes(&[c.to_ascii_uppercase()]);
            }
            b'/' => {
                open(&mut o, &mut in_group, &mut pending_x, &mut any);
                o.bytes(b"/");
            }
            b'.' if prev_digit && next_digit && in_group => {
                o.bytes(b"R");
                rep.decimals = rep.decimals.saturating_add(1);
            }
            b'.' if in_group && at(i + 1).is_some_and(|n| n.is_ascii_alphanumeric()) => {
                // Inside an address or name (example.org): DOT.
                in_group = false;
                open(&mut o, &mut in_group, &mut pending_x, &mut any);
                o.bytes(b"DOT");
                in_group = false;
                rep.spelled = rep.spelled.saturating_add(1);
            }
            b',' if prev_digit && next_digit && in_group => {
                rep.dropped = rep.dropped.saturating_add(1);
            }
            b'.' => {
                in_group = false;
                // A run of periods is one X; none before the first group.
                if any && !pending_x {
                    pending_x = true;
                    rep.periods = rep.periods.saturating_add(1);
                } else if !any {
                    rep.dropped = rep.dropped.saturating_add(1);
                }
            }
            c if c.is_ascii_whitespace() => in_group = false,
            c => {
                if let Some(word) = spelled(c, opts) {
                    in_group = false;
                    open(&mut o, &mut in_group, &mut pending_x, &mut any);
                    o.bytes(word);
                    in_group = false;
                    rep.spelled = rep.spelled.saturating_add(1);
                } else {
                    // Dropped: an apostrophe or quote joins the word around
                    // it (DONT), anything else ends the group.
                    if !matches!(c, b'\'' | b'"') {
                        in_group = false;
                    }
                    rep.dropped = rep.dropped.saturating_add(1);
                }
            }
        }
        i += 1;
    }
    if pending_x {
        rep.trailing_x = true;
        rep.periods = rep.periods.saturating_sub(1);
    }
    // A typed X as the last word is left out too (MPG 1.3.1).
    while o.ends_with(b" X") || (o.len() == 1 && o.ends_with(b"X")) {
        o.truncate(o.len().saturating_sub(2));
        rep.trailing_x = true;
    }
    o.done().map(|n| (n, rep))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::radiogram::count_groups;

    fn conv(s: &str) -> (String, Report) {
        conv_with(s, Options::default())
    }

    fn conv_with(s: &str, opts: Options) -> (String, Report) {
        let mut b = [0u8; 1024];
        match to_radiogram_text(s.as_bytes(), opts, &mut b) {
            Some((n, r)) => (String::from_utf8_lossy(&b[..n]).into_owned(), r),
            None => panic!("no room"),
        }
    }

    #[test]
    fn periods_become_x_but_never_last() {
        // MPG 1.3.1: X for a period, never the last group.
        let (t, r) = conv("Thanks for message. Hope to see you at hamfest. 73.");
        assert_eq!(t, "THANKS FOR MESSAGE X HOPE TO SEE YOU AT HAMFEST X 73");
        assert_eq!(count_groups(t.as_bytes()), 12, "MPG 1.1.5 example");
        assert_eq!(r.periods, 2);
        assert!(r.trailing_x);
        let (t, _) = conv("Wait... ok");
        assert_eq!(t, "WAIT X OK");
        let (t, r) = conv("Love x. X");
        assert_eq!(t, "LOVE");
        assert!(r.trailing_x);
        let (t, r) = conv(". start");
        assert_eq!(t, "START");
        assert_eq!(r.dropped, 1);
    }

    #[test]
    fn decimals_become_r_and_figures_keep_together() {
        // MPG 1.3.1: R for a decimal point in a mixed group.
        let (t, r) = conv("CU on 7013.5 or 145.67.");
        assert_eq!(t, "CU ON 7013R5 OR 145R67");
        assert_eq!(r.decimals, 2);
        let (t, _) = conv("Need 1,000 cots, now");
        assert_eq!(t, "NEED 1000 COTS NOW");
    }

    #[test]
    fn punctuation_spelled_or_dropped() {
        // MPG 1.3.1 (QUERY, DASH, spelled punctuation), 1.3.2 (e-mail).
        let (t, r) = conv("Do you want the 304/BA equipment? The six-B type is gone!");
        assert_eq!(
            t,
            "DO YOU WANT THE 304/BA EQUIPMENT QUERY THE SIX DASH B TYPE IS GONE EXCLAMATION"
        );
        assert_eq!(r.spelled, 3);
        // A sentence ending right before a word with no space is read as
        // DOT: the one case this guesses wrong.
        let (t, _) = conv("Done.Next");
        assert_eq!(t, "DONE DOT NEXT");
        let (t, _) = conv("w1baw@example.org");
        assert_eq!(t, "W1BAW AT EXAMPLE DOT ORG");
        let (t, r) = conv("Don't (really) \"go\"; ok, fine");
        assert_eq!(t, "DONT REALLY GO OK FINE");
        assert_eq!(r.dropped, 7);
        let (t, _) = conv_with("ok, fine", Options { spell_commas: true });
        assert_eq!(t, "OK COMMA FINE");
        let (t, _) = conv("caf\u{e9} \u{2014} bar");
        assert_eq!(t, "CAF BAR");
    }

    #[test]
    fn arl_example_text_converts_to_its_check() {
        // MPG 1.3: the ARL FORTY SIX example, check ARL 25.
        let (t, _) = conv(
            "ARL forty six. Do you want the 304/BA equipment? The six-B type is no \
             longer available. CU on 7013.5 73",
        );
        assert_eq!(count_groups(t.as_bytes()), 25);
    }

    #[test]
    fn no_room_and_junk() {
        let mut b = [0u8; 5];
        assert!(to_radiogram_text(b"hello world", Options::default(), &mut b).is_none());
        let mut seed = 7u32;
        for len in 0..400 {
            let v: Vec<u8> = (0..len)
                .map(|_| {
                    seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12345);
                    (seed >> 16) as u8
                })
                .collect();
            let mut out = [0u8; 4096];
            if let Some((n, _)) = to_radiogram_text(&v, Options::default(), &mut out) {
                let t = &out[..n];
                assert!(t.iter().all(|c| c.is_ascii_uppercase()
                    || c.is_ascii_digit()
                    || *c == b'/'
                    || *c == b' '));
                assert!(!t.ends_with(b" X") && t != b"X");
                assert!(!t.windows(2).any(|w| w == b"  "));
            }
        }
    }
}
