//! Whom to answer, in which slot, and on which audio frequency.
//!
//! After a slot's decodes, [`choose`] picks one message to act on:
//!
//! 1. Stations calling us (`ME HIM grid/report`) come first, the strongest
//!    of them; a message naming us that is a reply to someone else's
//!    exchange (`RR73`, `73`) is not a call.
//! 2. Otherwise a CQ (`CQ HIM grid`, or a directed `CQ xx HIM grid`):
//!    never ourselves, never a hashed call (`<...>`), never a call we
//!    cannot pack, never below the SNR floor, never one already worked on
//!    this band and mode (the caller's logbook says); directed CQs only if
//!    allowed (`CQ DX` only when we count as DX for him, which only the
//!    caller knows). Among the rest the score is the SNR, plus a bonus for
//!    a call never worked and a larger one for a grid never worked.
//!
//! We answer in the slot parity opposite to the one he sent in. The pick
//! only suggests: transmitting stays behind the firmware's transmit
//! switch, power cap and watchdog.

use crate::message::pack_standard;
use crate::qso::Text;
use core::fmt::Write;

/// One decoded message of the slot.
#[derive(Clone, Copy, Debug)]
pub struct Heard<'a> {
    pub text: &'a str,
    pub snr_db: i32,
    /// Audio frequency, Hz.
    pub freq_hz: u16,
    /// True if it was sent in an odd slot (15-30 s and 45-60 s).
    pub odd: bool,
}

/// What the caller's logbook knows about a station on this band and mode.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Worked {
    /// This call worked on this band and mode (a dupe).
    pub call_on_band: bool,
    /// This call worked at all, any band.
    pub call_ever: bool,
    /// This grid worked on this band.
    pub grid_on_band: bool,
}

/// Choices.
#[derive(Clone, Copy, Debug)]
pub struct Prefs<'a> {
    pub me: &'a str,
    /// Weakest SNR answered.
    pub min_snr_db: i32,
    /// Answer `CQ DX` (only if we are DX for the caller).
    pub dx_ok: bool,
    /// Answer other directed CQs (`CQ POTA`, `CQ NA`, `CQ 123` ...).
    pub directed_ok: bool,
    /// Answer CQs at all (false: only stations calling us).
    pub cq_ok: bool,
}

/// Why this message was picked.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    /// He is calling us (or answering our CQ).
    CallingMe,
    /// He is calling CQ.
    Cq,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Choice {
    /// Index into the slice given to [`choose`].
    pub index: usize,
    pub kind: Kind,
    pub call: Text,
    /// His grid if the message had one (empty otherwise).
    pub grid: Text,
    pub snr_db: i32,
    /// Transmit in an odd slot (the parity opposite to his).
    pub tx_odd: bool,
    pub score: i32,
}

/// Score bonus for a call never worked (any band).
pub const NEW_CALL: i32 = 10;
/// Score bonus for a grid not yet worked on this band.
pub const NEW_GRID: i32 = 20;

/// A 4-character locator; "RR73" has that shape but is the sign-off.
fn is_grid(s: &str) -> bool {
    let b = s.as_bytes();
    s != "RR73"
        && b.len() == 4
        && (b'A'..=b'R').contains(&b[0])
        && (b'A'..=b'R').contains(&b[1])
        && b[2].is_ascii_digit()
        && b[3].is_ascii_digit()
}

fn text(s: &str) -> Text {
    let mut t = Text::new();
    let _ = t.write_str(s);
    t
}

/// A directed CQ modifier: `DX`, 1-4 letters, or 3 digits.
fn is_modifier(s: &str) -> bool {
    let b = s.as_bytes();
    ((1..=4).contains(&b.len()) && b.iter().all(u8::is_ascii_uppercase))
        || (b.len() == 3 && b.iter().all(u8::is_ascii_digit))
}

/// A call we could answer: not hashed, packs into a standard message.
fn answerable(call: &str, me: &str) -> bool {
    !call.starts_with('<') && call != me && pack_standard(call, me, "").is_ok()
}

/// Pick a message to act on; `None` when nothing qualifies.
pub fn choose(
    heard: &[Heard],
    prefs: &Prefs,
    worked: impl Fn(&str, Option<&str>) -> Worked,
) -> Option<Choice> {
    let mut best_me: Option<Choice> = None;
    let mut best_cq: Option<Choice> = None;
    for (index, h) in heard.iter().enumerate() {
        let w: [&str; 5] = {
            let mut a = [""; 5];
            let mut it = h.text.split_ascii_whitespace();
            for slot in a.iter_mut() {
                *slot = it.next().unwrap_or("");
            }
            if it.next().is_some() {
                continue;
            }
            a
        };
        let [first, second, third, fourth, _] = w;
        if first == prefs.me {
            // A call to us: second is him, third the grid or report.
            if !answerable(second, prefs.me) || !fourth.is_empty() {
                continue;
            }
            let starts_contact = third.is_empty()
                || is_grid(third)
                || third.starts_with('+')
                || third.starts_with('-')
                || (third.starts_with("R+") || third.starts_with("R-"));
            if !starts_contact {
                continue;
            }
            let c = Choice {
                index,
                kind: Kind::CallingMe,
                call: text(second),
                grid: text(if is_grid(third) { third } else { "" }),
                snr_db: h.snr_db,
                tx_odd: !h.odd,
                score: h.snr_db,
            };
            if best_me.is_none_or(|b| c.score > b.score) {
                best_me = Some(c);
            }
            continue;
        }
        if first != "CQ" || !prefs.cq_ok {
            continue;
        }
        // CQ CALL [GRID] or CQ MOD CALL [GRID].
        let (call, grid, modifier) = if is_modifier(second) && !third.is_empty() && !is_grid(third)
        {
            (third, fourth, Some(second))
        } else {
            if !fourth.is_empty() {
                continue;
            }
            (second, third, None)
        };
        if !(grid.is_empty() || is_grid(grid)) {
            continue;
        }
        match modifier {
            Some("DX") if !prefs.dx_ok => continue,
            Some(m) if m != "DX" && !prefs.directed_ok => continue,
            _ => {}
        }
        if !answerable(call, prefs.me) || h.snr_db < prefs.min_snr_db {
            continue;
        }
        let g = (!grid.is_empty()).then_some(grid);
        let wk = worked(call, g);
        if wk.call_on_band {
            continue;
        }
        let mut score = h.snr_db;
        if !wk.call_ever {
            score += NEW_CALL;
        }
        if g.is_some() && !wk.grid_on_band {
            score += NEW_GRID;
        }
        let c = Choice {
            index,
            kind: Kind::Cq,
            call: text(call),
            grid: text(grid),
            snr_db: h.snr_db,
            tx_odd: !h.odd,
            score,
        };
        if best_cq.is_none_or(|b| c.score > b.score) {
            best_cq = Some(c);
        }
    }
    best_me.or(best_cq)
}

/// A clear audio frequency to transmit on, between `lo` and `hi` Hz:
/// each signal heard at `f` takes `f .. f + 50` Hz plus `guard` Hz either
/// side; ours (50 Hz wide) goes in the middle of the widest free gap.
/// `None` if no gap of 50 Hz is left.
pub fn clear_freq(heard: &[Heard], lo: u16, hi: u16, guard: u16) -> Option<u16> {
    if hi < lo.saturating_add(50) {
        return None;
    }
    // Busy intervals, kept sorted by start.
    let mut busy = [(0u16, 0u16); 64];
    let mut n = 0;
    for h in heard.iter().take(busy.len()) {
        let iv = (
            h.freq_hz.saturating_sub(guard),
            h.freq_hz.saturating_add(50).saturating_add(guard),
        );
        let at = busy.iter().take(n).position(|p| p.0 > iv.0).unwrap_or(n);
        if let Some(tail) = busy.get_mut(at..=n) {
            tail.rotate_right(1);
            if let Some(first) = tail.first_mut() {
                *first = iv;
            }
        }
        n += 1;
    }
    let mut best: Option<(u16, u16)> = None; // (gap length, our frequency)
    let mut take = |start: u16, end: u16| {
        let (s, e) = (start.max(lo), end.min(hi));
        if e >= s.saturating_add(50) {
            let len = e - s;
            if best.is_none_or(|b| len > b.0) {
                best = Some((len, s + (len - 50) / 2));
            }
        }
    };
    let mut cur = lo;
    for &(a, b) in busy.iter().take(n) {
        if a > cur {
            take(cur, a);
        }
        cur = cur.max(b);
    }
    take(cur, hi);
    best.map(|b| b.1)
}
