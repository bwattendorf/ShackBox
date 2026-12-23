//! QSO practice bot: a made-up station that works the operator, in Morse
//! through the speaker. It answers what the operator sends (keyed and read
//! back by the keyed-input decoder, or typed). Never on the air: the bot's
//! replies are text for the sidetone only.
//!
//! Kinds: a POTA/SOTA-style short exchange, a ragchew (report, name, QTH)
//! and a contest exchange. Either side can call CQ. Levels: beginner
//! accepts any reply and moves on; intermediate wants the report and name
//! (contest: report and exchange); advanced also wants the QTH (POTA: the
//! state) and gives up after a few repeats. "QRS" and "QRQ" change the
//! bot's speed; "AGN" or "?" alone asks for a repeat.
//!
//! Copy check: the bot remembers the facts it actually sent (its call, the
//! report it gave, its name, its QTH or state, its contest exchange) and
//! which of them were in its last over. [`QsoBot::check_copy`] takes what
//! the operator wrote down while that over played and tells which facts
//! were copied right, plus the character error rate against the whole
//! over. Wording varies a little (greetings, thanks, sign-offs), always
//! the same for a seed. Every call sign is made up from prefix blocks.

use crate::content::{self, looks_like_call, NAMES, STATES};
use crate::copy::{CopyScore, Scorer};
use crate::progress::{best, Progress};
use crate::settings::{f, Settings};
use crate::util::{Rng, Text};

pub type Reply = Text<200>;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Step {
    /// The bot called CQ; waiting for the operator's call.
    WaitCall,
    /// The bot gave its report; waiting for the operator's.
    WaitReport,
    /// The operator called CQ; waiting for it.
    WaitCq,
    /// The operator answered; the bot is waiting for the operator's report
    /// (the operator is running).
    WaitTheirReport,
    /// Waiting for the operator's 73.
    WaitEnd,
    Done,
}

/// Facts the bot can send, as bits of a mask.
pub mod fact {
    /// The bot's call sign.
    pub const CALL: u8 = 1;
    /// The signal report it gave (599, 5NN...).
    pub const RST: u8 = 2;
    /// Its name.
    pub const NAME: u8 = 4;
    /// Its QTH (ragchew: a town; POTA: a state).
    pub const QTH: u8 = 8;
    /// Its contest number (zone or serial).
    pub const EXCH: u8 = 16;
    pub const ALL: u8 = 31;
}

/// The result of [`QsoBot::check_copy`].
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct CopyCheck {
    /// Facts in the bot's last over ([`fact`] bits).
    pub sent: u8,
    /// Of those, the ones found in the copy.
    pub right: u8,
    /// The copy scored against the whole over.
    pub score: CopyScore,
}

/// The outcome so far.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Outcome {
    Going,
    /// The contact was completed.
    Complete,
    /// The bot gave up (too many repeats at advanced level).
    GaveUp,
}

pub struct QsoBot {
    kind: u8,
    level: u8,
    serial_exch: bool,
    rng: Rng,
    bot: Text<12>,
    bot_name: &'static str,
    bot_qth: Text<16>,
    bot_state: &'static str,
    user: Text<12>,
    user_name: Text<12>,
    step: Step,
    out: Reply,
    wpm: u16,
    asks: u8,
    pub score: u32,
    outcome: Outcome,
    serial: u16,
    /// Facts in the current over, and the values last sent.
    facts: u8,
    last_rst: &'static str,
    last_exch: Text<8>,
}

/// Same Morse sound, ignoring `<` `>` around prosigns and case.
fn same_sound(a: &str, b: &str) -> bool {
    use crate::chars::{tokenize, Token};
    let mut x = [0 as Token; 16];
    let mut y = [0 as Token; 16];
    let (n, m) = (tokenize(a, &mut x), tokenize(b, &mut y));
    n > 0 && n == m && x.get(..n) == y.get(..m)
}

/// The same number, reading cut numbers (N for 9, T or O for 0, A for 1)
/// on either side; leading zeros of a serial do not count.
fn same_number(a: &str, b: &str) -> bool {
    fn digits(s: &str, out: &mut Text<8>) -> bool {
        for c in s.bytes() {
            let d = match c.to_ascii_uppercase() {
                b'N' => b'9',
                b'T' | b'O' => b'0',
                b'A' => b'1',
                d @ b'0'..=b'9' => d,
                _ => return false,
            };
            if !out.push(d) {
                return false;
            }
        }
        let lead = out.as_bytes().iter().take_while(|&&d| d == b'0').count();
        let n = out.len();
        if lead > 0 && lead < n {
            let mut t = Text::<8>::new();
            for &d in out.as_bytes().iter().skip(lead) {
                t.push(d);
            }
            *out = t;
        }
        !out.is_empty()
    }
    let (mut x, mut y) = (Text::<8>::new(), Text::<8>::new());
    digits(a, &mut x) && digits(b, &mut y) && x == y
}

/// Is `w` a signal report (599, 579, 5NN, 449...)?
fn is_report(w: &str) -> bool {
    let b = w.as_bytes();
    b.len() == 3
        && b.first().is_some_and(|c| (b'1'..=b'5').contains(c))
        && b.iter()
            .skip(1)
            .all(|c| (b'1'..=b'9').contains(c) || *c == b'N')
}

/// Is `w` a contest number (zone or serial: 1 to 4 digits, cut numbers T
/// for 0 and N for 9 allowed)?
fn is_number(w: &str) -> bool {
    (1..=4).contains(&w.len())
        && w.bytes()
            .all(|c| c.is_ascii_digit() || c == b'T' || c == b'N')
        && w.bytes().any(|c| c.is_ascii_digit())
}

impl QsoBot {
    /// A new bot from the settings (kind, level, contest exchange) and a
    /// seed. `bot_calls`: the bot calls CQ first ([`QsoBot::reply`] then
    /// holds its CQ); otherwise it waits for the operator's CQ.
    pub fn new(s: &Settings, seed: u32, bot_calls: bool) -> Self {
        let mut rng = Rng::new(seed);
        let mut user = Text::<12>::new();
        user.push_str(s.call());
        let mut bot = content::callsign(&mut rng, 0, 0);
        while bot == user {
            bot = content::callsign(&mut rng, 0, 0);
        }
        let mut b = QsoBot {
            kind: s.get(f::QSO_KIND) as u8,
            level: s.get(f::QSO_LEVEL) as u8,
            serial_exch: s.get(f::CONTEST_EXCH) == 1,
            bot,
            bot_name: rng.pick(NAMES).copied().unwrap_or("BOB"),
            bot_qth: content::town(&mut rng),
            bot_state: rng.pick(STATES).copied().unwrap_or("RI"),
            serial: rng.range(1, 300) as u16,
            rng,
            user,
            user_name: Text::new(),
            step: Step::WaitCq,
            out: Reply::new(),
            wpm: s.get(f::WPM),
            asks: 0,
            score: 0,
            outcome: Outcome::Going,
            facts: 0,
            last_rst: "",
            last_exch: Text::new(),
        };
        if bot_calls {
            b.step = Step::WaitCall;
            let bc = b.bot;
            let bc = bc.as_str();
            match b.kind {
                0 => b.say(&["CQ", "POTA", "CQ", "POTA", "DE", bc, bc, "K"]),
                2 => b.say(&["CQ", "TEST", bc, bc]),
                _ => b.say(&["CQ", "CQ", "CQ", "DE", bc, bc, bc, "K"]),
            }
            b.facts = fact::CALL;
        }
        b
    }

    /// The bot's call sign.
    pub fn call(&self) -> &str {
        self.bot.as_str()
    }

    /// What the bot is sending now (empty when it has nothing to say).
    pub fn reply(&self) -> &str {
        self.out.as_str()
    }

    /// The bot's speed, WPM.
    pub fn wpm(&self) -> u16 {
        self.wpm
    }

    pub fn outcome(&self) -> Outcome {
        self.outcome
    }

    /// Facts in the bot's current over ([`fact`] bits).
    pub fn facts(&self) -> u8 {
        self.facts
    }

    /// The value the bot last sent for one fact (a single [`fact`] bit),
    /// or "" when it has not sent it.
    pub fn fact_text(&self, which: u8) -> &str {
        match which {
            fact::CALL => self.bot.as_str(),
            fact::RST => self.last_rst,
            fact::NAME if self.kind == 1 => self.bot_name,
            fact::QTH if self.kind == 0 => self.bot_state,
            fact::QTH if self.kind == 1 => self.bot_qth.as_str(),
            fact::EXCH => self.last_exch.as_str(),
            _ => "",
        }
    }

    /// Check the operator's copy of the bot's current over: which of its
    /// facts were written down (by sound, so `+` and `<AR>` match; cut
    /// numbers count, so "5NN" matches "599" and "T" a zero), and the
    /// character error rate against the whole over. With `progress`, each
    /// character of the over is counted right or missed. Call it while the
    /// over is current, before [`QsoBot::hear`] moves on.
    pub fn check_copy(
        &self,
        copied: &str,
        scorer: &mut Scorer,
        progress: Option<&mut Progress>,
    ) -> CopyCheck {
        let mut up = Text::<256>::new();
        for b in copied.bytes().take(256) {
            up.push(b.to_ascii_uppercase());
        }
        let mut right = 0u8;
        for bit in [fact::CALL, fact::RST, fact::NAME, fact::QTH, fact::EXCH] {
            if self.facts & bit == 0 {
                continue;
            }
            let want = self.fact_text(bit);
            let numeric = bit == fact::RST || bit == fact::EXCH;
            let found = !want.is_empty()
                && up.as_str().split_ascii_whitespace().any(|w| {
                    if numeric {
                        same_number(w, want)
                    } else {
                        same_sound(w, want)
                    }
                });
            if found {
                right |= bit;
            }
        }
        CopyCheck {
            sent: self.facts,
            right,
            score: scorer.score_long(self.out.as_str(), copied, progress),
        }
    }

    fn say(&mut self, words: &[&str]) {
        self.facts = 0;
        self.out.clear();
        for w in words {
            if !self.out.push_word(w) {
                break;
            }
        }
    }

    fn rst(&mut self) -> &'static str {
        let r = self
            .rng
            .pick(&["599", "579", "589", "559", "449", "569"])
            .copied()
            .unwrap_or("599");
        self.last_rst = r;
        r
    }

    /// One of a few ways to say the same thing (the same for a seed).
    fn one(&mut self, ways: &[&'static str]) -> &'static str {
        self.rng.pick(ways).copied().unwrap_or("")
    }

    fn give_up_after(&self) -> u8 {
        match self.level {
            0 => u8::MAX,
            1 => 4,
            _ => 2,
        }
    }

    /// The operator sent `msg` (one over). Returns the bot's answer (also in
    /// [`QsoBot::reply`]); empty when it has nothing to say.
    pub fn hear(&mut self, msg: &str, progress: Option<&mut Progress>) -> &str {
        let mut up = Text::<200>::new();
        for b in msg.bytes().take(200) {
            up.push(b.to_ascii_uppercase());
        }
        let words = || up.as_str().split_ascii_whitespace();
        let has = |w: &str| words().any(|x| x == w);
        // Speed requests and repeats.
        let mut only_requests = true;
        for w in words() {
            match w {
                "QRS" => self.wpm = self.wpm.saturating_sub(3).max(5),
                "QRQ" => self.wpm = (self.wpm + 3).min(60),
                "AGN" | "?" | "AGN?" | "PSE" | "RPT" => {}
                _ => only_requests = false,
            }
        }
        if self.step == Step::Done {
            self.out.clear();
            return self.out.as_str();
        }
        if only_requests {
            // Send the last over again (at the new speed).
            return self.out.as_str();
        }
        let bc = self.bot;
        let bc = bc.as_str();
        // The operator's call: their own setting if they sent it, else the
        // first call-like word that is not the bot's.
        let theirs = words().find(|w| looks_like_call(w) && *w != bc);
        if self.user.is_empty() {
            if let Some(c) = theirs {
                self.user = Text::of(c).unwrap_or_default();
            }
        }
        let uc = self.user;
        let uc = if uc.is_empty() { "OM" } else { uc.as_str() };
        let report = words().any(is_report);
        let name = words()
            .skip_while(|w| *w != "NAME" && *w != "OP")
            .nth(1)
            .filter(|w| w.bytes().all(|c| c.is_ascii_uppercase()));
        if let Some(n) = name {
            self.user_name = Text::of(n).unwrap_or_default();
        }
        let qth = words().skip_while(|w| *w != "QTH").nth(1).is_some();
        let state = words().any(|w| STATES.contains(&w));
        let number = words().any(|w| is_number(w) && !is_report(w));
        let bye = has("73") || has("<SK>") || has("SK") || has("TU") || has("GL");

        match self.step {
            Step::WaitCall => {
                if theirs.is_none() && self.user.is_empty() {
                    return self.ask(&["QRZ?", "DE", bc, "K"]);
                }
                if theirs.is_none() && !words().any(|w| w == uc) {
                    return self.ask(&["QRZ?", "DE", bc, "K"]);
                }
                self.score += 1;
                self.asks = 0;
                self.step = Step::WaitReport;
                let r = self.rst();
                let (n, st) = (self.bot_name, self.bot_state);
                let q = self.bot_qth;
                let mut x = Text::<8>::new();
                self.exch_text(&mut x);
                let gm = self.one(&["GM", "GA", "GE"]);
                match self.kind {
                    0 => {
                        let tu = self.one(&["GM", "TU", "TNX"]);
                        self.say(&[uc, tu, "UR", r, r, st, st, "BK"]);
                        self.facts = fact::RST | fact::QTH;
                    }
                    2 => {
                        self.last_rst = "5NN";
                        self.say(&[uc, "5NN", x.as_str()]);
                        self.facts = fact::RST | fact::EXCH;
                    }
                    _ => {
                        let tnx =
                            self.one(&["TNX FER CALL", "TNX FER THE CALL", "FB TNX FER CALL"]);
                        let hw = self.one(&["HW?", "HW CPY?", "SO HW?"]);
                        let mut w = [""; 32];
                        let mut k = 0;
                        for x in [uc, "DE", bc, gm]
                            .into_iter()
                            .chain(tnx.split(' '))
                            .chain([
                                "UR",
                                "RST",
                                r,
                                r,
                                "NAME",
                                n,
                                n,
                                "QTH",
                                q.as_str(),
                                q.as_str(),
                            ])
                            .chain(hw.split(' '))
                            .chain([uc, "DE", bc, "KN"])
                        {
                            if let Some(s) = w.get_mut(k) {
                                *s = x;
                                k += 1;
                            }
                        }
                        self.say(w.get(..k).unwrap_or(&[]));
                        self.facts = fact::CALL | fact::RST | fact::NAME | fact::QTH;
                    }
                }
            }
            Step::WaitReport | Step::WaitTheirReport => {
                let running = self.step == Step::WaitTheirReport;
                let missing = self.missing(report, name.is_some(), qth, state, number);
                if let Some(what) = missing {
                    return if self.level == 2 {
                        self.ask(&[what, "KN"])
                    } else {
                        self.ask(&[uc, "DE", bc, "PSE", "RPT", what, "KN"])
                    };
                }
                self.score += 2 + u32::from(name.is_some()) + u32::from(qth);
                self.asks = 0;
                let un = self.user_name;
                let un = if un.is_empty() { "OM" } else { un.as_str() };
                match (self.kind, running) {
                    (0, false) => {
                        let gl = self.one(&["73", "GL 73", "72 73"]);
                        let mut w = [""; 6];
                        let mut k = 0;
                        for x in ["TU", uc]
                            .into_iter()
                            .chain(gl.split(' '))
                            .chain(["E", "E"])
                        {
                            if let Some(s) = w.get_mut(k) {
                                *s = x;
                                k += 1;
                            }
                        }
                        self.say(w.get(..k).unwrap_or(&[]));
                        self.finish(progress);
                    }
                    (0, true) => {
                        let r = self.rst();
                        let st = self.bot_state;
                        self.say(&["TU", "UR", r, st, st, "73", "E", "E"]);
                        self.facts = fact::RST | fact::QTH;
                        self.finish(progress);
                    }
                    (2, false) => {
                        self.say(&["TU", bc, "TEST"]);
                        self.finish(progress);
                    }
                    (2, true) => {
                        let mut x = Text::<8>::new();
                        self.exch_text(&mut x);
                        self.last_rst = "5NN";
                        self.say(&["TU", "5NN", x.as_str()]);
                        self.facts = fact::RST | fact::EXCH;
                        self.finish(progress);
                    }
                    (_, false) => {
                        self.step = Step::WaitEnd;
                        let gl = self.one(&["GL", "CUL", "GUD DX"]);
                        let mut w = [""; 20];
                        let mut k = 0;
                        for x in ["R", "R", un, "TNX", "FER", "RPT", "ES", "QSO", "73", "ES"]
                            .into_iter()
                            .chain(gl.split(' '))
                            .chain([uc, "DE", bc, "<SK>"])
                        {
                            if let Some(s) = w.get_mut(k) {
                                *s = x;
                                k += 1;
                            }
                        }
                        self.say(w.get(..k).unwrap_or(&[]));
                        self.facts = fact::CALL;
                    }
                    (_, true) => {
                        self.step = Step::WaitEnd;
                        let r = self.rst();
                        let n = self.bot_name;
                        let q = self.bot_qth;
                        let hw = self.one(&["HW?", "HW CPY?", "BK"]);
                        let mut w = [""; 24];
                        let mut k = 0;
                        for x in [
                            uc,
                            "DE",
                            bc,
                            "R",
                            "TNX",
                            un,
                            "UR",
                            "RST",
                            r,
                            r,
                            "NAME",
                            n,
                            "QTH",
                            q.as_str(),
                        ]
                        .into_iter()
                        .chain(hw.split(' '))
                        .chain([uc, "DE", bc, "KN"])
                        {
                            if let Some(s) = w.get_mut(k) {
                                *s = x;
                                k += 1;
                            }
                        }
                        self.say(w.get(..k).unwrap_or(&[]));
                        self.facts = fact::CALL | fact::RST | fact::NAME | fact::QTH;
                    }
                }
            }
            Step::WaitCq => {
                if !has("CQ") || self.user.is_empty() {
                    self.out.clear();
                    return self.out.as_str();
                }
                self.score += 1;
                self.step = Step::WaitTheirReport;
                match self.kind {
                    0 | 2 => self.say(&[bc]),
                    _ => self.say(&[uc, "DE", bc, bc, "K"]),
                }
                self.facts = fact::CALL;
            }
            Step::WaitEnd => {
                if bye || self.level == 0 {
                    self.score += 1;
                    self.say(&["E", "E"]);
                    self.finish(progress);
                } else {
                    return self.ask(&["73?", "KN"]);
                }
            }
            Step::Done => {}
        }
        self.out.as_str()
    }

    fn exch_text(&mut self, x: &mut Text<8>) {
        if self.serial_exch {
            x.push_num(self.serial as u32, 3);
            self.serial = self.serial.saturating_add(1);
        } else {
            x.push_num(self.rng.range(1, 40), 0);
        }
        self.last_exch = *x;
    }

    /// What an over still lacks at this level, as the word to ask for.
    fn missing(
        &self,
        report: bool,
        name: bool,
        qth: bool,
        state: bool,
        number: bool,
    ) -> Option<&'static str> {
        if self.level == 0 {
            return None;
        }
        if !report {
            return Some("RST?");
        }
        match self.kind {
            0 if self.level == 2 && !state => Some("QTH?"),
            0 => None,
            2 if !number => Some("NR?"),
            2 => None,
            _ if !name => Some("NAME?"),
            _ if self.level == 2 && !qth => Some("QTH?"),
            _ => None,
        }
    }

    fn ask(&mut self, words: &[&str]) -> &str {
        self.asks = self.asks.saturating_add(1);
        if self.asks > self.give_up_after() {
            self.say(&["QRT", "73"]);
            self.step = Step::Done;
            self.outcome = Outcome::GaveUp;
        } else {
            self.say(words);
        }
        self.out.as_str()
    }

    fn finish(&mut self, progress: Option<&mut Progress>) {
        self.step = Step::Done;
        self.outcome = Outcome::Complete;
        if let Some(p) = progress {
            p.offer(best::QSO, self.score);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn settings(kind: u16, level: u16) -> Settings {
        let mut s = Settings::new();
        s.set(f::QSO_KIND, kind).unwrap();
        s.set(f::QSO_LEVEL, level).unwrap();
        s.set_call("K1ABC").unwrap();
        s
    }

    #[test]
    fn ragchew_where_the_bot_calls_cq() {
        let s = settings(1, 1);
        let mut b = QsoBot::new(&s, 3, true);
        let bc = b.call().to_string();
        assert!(b.reply().starts_with("CQ CQ CQ DE"), "{}", b.reply());
        assert!(b.reply().contains(&bc));
        let r = b.hear(&format!("{bc} DE K1ABC K1ABC K"), None).to_string();
        assert!(r.starts_with("K1ABC DE "), "{r}");
        assert!(r.contains("NAME") && r.contains("RST"));
        // No name: asked for it.
        let r = b.hear("R TNX UR RST 579 579 HW?", None).to_string();
        assert!(r.contains("NAME?"), "{r}");
        let r = b
            .hear("UR RST 579 NAME JIM QTH OAKTON HW?", None)
            .to_string();
        assert!(r.contains("JIM") && r.contains("<SK>"), "{r}");
        assert_eq!(b.outcome(), Outcome::Going);
        let r = b.hear("TNX 73 <SK>", None).to_string();
        assert_eq!(r, "E E");
        assert_eq!(b.outcome(), Outcome::Complete);
        assert!(b.score >= 5);
        assert_eq!(b.hear("CQ", None), "", "silent once done");
    }

    #[test]
    fn operator_calls_cq_and_runs() {
        for kind in 0..=2 {
            let s = settings(kind, 1);
            let mut b = QsoBot::new(&s, 8, false);
            assert_eq!(b.reply(), "");
            assert_eq!(b.hear("hello", None), "", "waits for a CQ");
            let r = b.hear("CQ CQ DE K1ABC K", None).to_string();
            assert!(r.contains(b.call()), "kind {kind}: {r}");
            let r = match kind {
                0 => b
                    .hear(&format!("{} UR 5NN RI RI BK", b.call()), None)
                    .to_string(),
                2 => b.hear(&format!("{} 5NN 5", b.call()), None).to_string(),
                _ => b
                    .hear("R TNX UR RST 599 NAME ANN QTH ELMTON", None)
                    .to_string(),
            };
            assert!(!r.is_empty(), "kind {kind}");
            if kind == 1 {
                assert_eq!(b.outcome(), Outcome::Going);
                b.hear("TNX FER QSO 73", None);
            }
            assert_eq!(b.outcome(), Outcome::Complete, "kind {kind}: {r}");
        }
    }

    #[test]
    fn contest_and_pota_exchanges() {
        let s = settings(2, 2);
        let mut b = QsoBot::new(&s, 1, true);
        assert!(b.reply().starts_with("CQ TEST"));
        let r = b.hear("K1ABC", None).to_string();
        assert!(r.starts_with("K1ABC 5NN"), "{r}");
        assert!(b.hear("TU 5NN", None).contains("NR?"));
        let mut p = Progress::new();
        assert!(b.hear("TU 5NN 5", Some(&mut p)).starts_with("TU"));
        assert_eq!(b.outcome(), Outcome::Complete);
        assert_eq!(p.best(best::QSO), b.score);

        let s = settings(0, 2);
        let mut b = QsoBot::new(&s, 2, true);
        assert!(b.reply().starts_with("CQ POTA"));
        b.hear("K1ABC", None);
        assert!(b.hear("TU UR 5NN", None).contains("QTH?"));
        assert!(b.hear("TU UR 5NN MA MA", None).contains("73"));
        assert_eq!(b.outcome(), Outcome::Complete);
    }

    #[test]
    fn speed_requests_repeats_and_giving_up() {
        let mut s = settings(1, 2);
        s.set(f::WPM, 20).unwrap();
        let mut b = QsoBot::new(&s, 4, true);
        let cq = b.reply().to_string();
        assert_eq!(b.hear("QRS", None), cq, "repeat at the new speed");
        assert!(b.wpm() < 20);
        b.hear("QRQ QRQ", None);
        assert!(b.wpm() > 20);
        assert_eq!(b.hear("AGN?", None), cq);
        // Nothing call-like: QRZ?, then advanced gives up after two.
        assert!(b.hear("HELLO THERE", None).starts_with("QRZ?"));
        b.hear("HELLO", None);
        let r = b.hear("HELLO", None).to_string();
        assert_eq!(r, "QRT 73");
        assert_eq!(b.outcome(), Outcome::GaveUp);
        // Beginner never gives up and takes anything.
        let s = settings(1, 0);
        let mut b = QsoBot::new(&s, 4, true);
        for _ in 0..20 {
            b.hear("HELLO", None);
        }
        assert_eq!(b.outcome(), Outcome::Going);
        b.hear("K1ABC", None);
        b.hear("FB", None);
        b.hear("OK", None);
        assert_eq!(b.outcome(), Outcome::Complete);
    }

    #[test]
    fn operator_without_a_call_setting() {
        let mut s = Settings::new();
        s.set(f::QSO_KIND, 1).unwrap();
        let mut b = QsoBot::new(&s, 6, true);
        let r = b
            .hear(&format!("{} DE N0CALL K", b.call()), None)
            .to_string();
        assert!(r.starts_with("N0CALL DE"), "{r}");
        assert!(is_report("5NN") && is_report("579") && !is_report("609") && !is_report("TNX"));
        assert!(is_number("14") && is_number("0T1") && !is_number("NN"));
    }

    /// Bots from several seeds, for wording checks.
    fn replies(kind: u16, seeds: core::ops::Range<u32>) -> Vec<String> {
        seeds
            .map(|seed| {
                let mut b = QsoBot::new(&settings(kind, 0), seed, true);
                b.hear("K1ABC", None).to_string()
            })
            .collect()
    }

    #[test]
    fn copy_check_finds_the_facts_sent() {
        let mut sc = Scorer::new();
        let mut b = QsoBot::new(&settings(1, 1), 3, true);
        let cq = b.check_copy(&format!("CQ DE {}", b.call()), &mut sc, None);
        assert_eq!((cq.sent, cq.right), (fact::CALL, fact::CALL));
        b.hear(&format!("{} DE K1ABC K", b.call()), None);
        let over = b.reply().to_string();
        assert_eq!(b.facts(), fact::CALL | fact::RST | fact::NAME | fact::QTH);
        for bit in [fact::CALL, fact::RST, fact::NAME, fact::QTH] {
            assert!(
                over.split(' ').any(|w| w == b.fact_text(bit)),
                "{bit} in {over}"
            );
        }
        // A perfect copy: every fact, no errors.
        let mut p = Progress::new();
        let c = b.check_copy(&over.to_lowercase(), &mut sc, Some(&mut p));
        assert_eq!(c.right, c.sent);
        assert_eq!((c.score.errors, c.score.cer_permille), (0, 0));
        assert!(
            p.stats(crate::chars::index_of("K").unwrap()).0 > 0,
            "stats counted"
        );
        // Only the facts, as a log entry: all right, but a high error rate.
        let log = format!(
            "{} {} {} {}",
            b.fact_text(fact::CALL),
            b.fact_text(fact::RST),
            b.fact_text(fact::NAME),
            b.fact_text(fact::QTH)
        );
        let c2 = b.check_copy(&log, &mut sc, None);
        assert_eq!(c2.right, c2.sent);
        assert!(c2.score.cer_permille > 300);
        // The name copied wrong: that fact alone is missed, and the error
        // rate is higher than the perfect copy's.
        let name = b.fact_text(fact::NAME).to_string();
        let wrong: Vec<&str> = over
            .split(' ')
            .map(|w| if w == name { "ZZZ" } else { w })
            .collect();
        let wrong = wrong.join(" ");
        let c3 = b.check_copy(&wrong, &mut sc, None);
        assert_eq!(c3.right, c3.sent & !fact::NAME);
        assert!(c3.score.cer_permille > c.score.cer_permille);
        // Nothing copied.
        let c4 = b.check_copy("", &mut sc, None);
        assert_eq!(c4.right, 0);
        assert_eq!(c4.score.right, 0);
    }

    #[test]
    fn copy_check_in_a_contest_reads_cut_numbers() {
        let mut sc = Scorer::new();
        let mut s = settings(2, 1);
        s.set(f::CONTEST_EXCH, 1).unwrap();
        let mut b = QsoBot::new(&s, 5, true);
        b.hear("K1ABC", None);
        assert_eq!(b.facts(), fact::RST | fact::EXCH);
        let nr = b.fact_text(fact::EXCH).to_string();
        assert_eq!(nr.len(), 3, "serial sent with leading zeros: {nr}");
        // "599" for 5NN, the serial with cut zeros or without them.
        let cut: String = nr.chars().map(|c| if c == '0' { 'T' } else { c }).collect();
        let plain = nr.trim_start_matches('0');
        for copy in [
            format!("599 {cut}"),
            format!("5nn {plain}"),
            format!("5NN {nr}"),
        ] {
            let c = b.check_copy(&copy, &mut sc, None);
            assert_eq!(c.right, fact::RST | fact::EXCH, "{copy}");
        }
        let c = b.check_copy("579 999", &mut sc, None);
        assert_eq!(c.right, 0);
        assert!(same_number("5NN", "599") && same_number("T07", "7") && !same_number("57", "75"));
        assert!(!same_number("ABC", "1BC"));
    }

    #[test]
    fn wording_varies_but_a_seed_repeats() {
        assert_eq!(replies(1, 0..20), replies(1, 0..20));
        let r = replies(1, 0..40);
        let greet: std::collections::HashSet<&str> =
            r.iter().map(|x| x.split(' ').nth(3).unwrap()).collect();
        assert!(greet.len() >= 2, "{greet:?}");
        let distinct: std::collections::HashSet<String> = r
            .iter()
            .map(|x| {
                x.split(' ')
                    .filter(|w| {
                        ["TNX", "FER", "THE", "CALL", "FB", "HW?", "HW", "CPY?", "SO"].contains(w)
                    })
                    .collect::<Vec<_>>()
                    .join(" ")
            })
            .collect();
        assert!(distinct.len() >= 3, "{distinct:?}");
        for x in &r {
            assert!(x.starts_with("K1ABC DE "), "{x}");
        }
        // POTA sign-offs vary but always say 73.
        let mut ends = std::collections::HashSet::new();
        for seed in 0..30 {
            let mut b = QsoBot::new(&settings(0, 0), seed, true);
            b.hear("K1ABC", None);
            let r = b.hear("TU 5NN MA", None).to_string();
            assert!(
                r.starts_with("TU K1ABC") && r.contains("73") && r.ends_with("E E"),
                "{r}"
            );
            ends.insert(r);
        }
        assert!(ends.len() >= 2);
    }
}
