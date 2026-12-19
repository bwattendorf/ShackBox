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

use crate::content::{self, looks_like_call, NAMES, STATES};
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
}

/// Is `w` a signal report (599, 579, 5NN, 449...)?
fn is_report(w: &str) -> bool {
    let b = w.as_bytes();
    b.len() == 3
        && b.first().is_some_and(|c| (b'1'..=b'5').contains(c))
        && b.iter().skip(1).all(|c| (b'1'..=b'9').contains(c) || *c == b'N')
}

/// Is `w` a contest number (zone or serial: 1 to 4 digits, cut numbers T
/// for 0 and N for 9 allowed)?
fn is_number(w: &str) -> bool {
    (1..=4).contains(&w.len())
        && w.bytes().all(|c| c.is_ascii_digit() || c == b'T' || c == b'N')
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

    fn say(&mut self, words: &[&str]) {
        self.out.clear();
        for w in words {
            if !self.out.push_word(w) {
                break;
            }
        }
    }

    fn rst(&mut self) -> &'static str {
        self.rng.pick(&["599", "579", "589", "559", "449", "569"]).copied().unwrap_or("599")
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
                match self.kind {
                    0 => self.say(&[uc, "GM", "UR", r, r, st, st, "BK"]),
                    2 => self.say(&[uc, "5NN", x.as_str()]),
                    _ => self.say(&[
                        uc, "DE", bc, "GM", "TNX", "FER", "CALL", "UR", "RST", r, r, "NAME", n, n,
                        "QTH", q.as_str(), q.as_str(), "HW?", uc, "DE", bc, "KN",
                    ]),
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
                        self.say(&["TU", uc, "73", "E", "E"]);
                        self.finish(progress);
                    }
                    (0, true) => {
                        let r = self.rst();
                        let st = self.bot_state;
                        self.say(&["TU", "UR", r, st, st, "73", "E", "E"]);
                        self.finish(progress);
                    }
                    (2, false) => {
                        self.say(&["TU", bc, "TEST"]);
                        self.finish(progress);
                    }
                    (2, true) => {
                        let mut x = Text::<8>::new();
                        self.exch_text(&mut x);
                        self.say(&["TU", "5NN", x.as_str()]);
                        self.finish(progress);
                    }
                    (_, false) => {
                        self.step = Step::WaitEnd;
                        self.say(&[
                            "R", "R", un, "TNX", "FER", "RPT", "ES", "QSO", "73", "ES", "GL", uc,
                            "DE", bc, "<SK>",
                        ]);
                    }
                    (_, true) => {
                        self.step = Step::WaitEnd;
                        let r = self.rst();
                        let n = self.bot_name;
                        let q = self.bot_qth;
                        self.say(&[
                            uc, "DE", bc, "R", "TNX", un, "UR", "RST", r, r, "NAME", n, "QTH",
                            q.as_str(), "HW?", uc, "DE", bc, "KN",
                        ]);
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
    }

    /// What an over still lacks at this level, as the word to ask for.
    fn missing(&self, report: bool, name: bool, qth: bool, state: bool, number: bool) -> Option<&'static str> {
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
        let r = b.hear("UR RST 579 NAME JIM QTH OAKTON HW?", None).to_string();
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
                0 => b.hear(&format!("{} UR 5NN RI RI BK", b.call()), None).to_string(),
                2 => b.hear(&format!("{} 5NN 5", b.call()), None).to_string(),
                _ => b.hear("R TNX UR RST 599 NAME ANN QTH ELMTON", None).to_string(),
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
        let r = b.hear(&format!("{} DE N0CALL K", b.call()), None).to_string();
        assert!(r.starts_with("N0CALL DE"), "{r}");
        assert!(is_report("5NN") && is_report("579") && !is_report("609") && !is_report("TNX"));
        assert!(is_number("14") && is_number("0T1") && !is_number("NN"));
    }
}
