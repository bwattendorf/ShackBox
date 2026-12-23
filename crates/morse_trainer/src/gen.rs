//! The practice text generator: one item (a group, word, call sign...) at a
//! time, deterministic for a given seed.

use crate::chars::{class_mask, koch_mask, koch_new_char, sendable, CHARS};
use crate::content::{self, ABBREVS, ANTS, NAMES, RIGS, STATES, WORDS, WX};
use crate::file::FileIndex;
use crate::progress::Progress;
use crate::settings::{f, Settings};
use crate::util::{Rng, Text};

/// One item to send: a word, group or call sign.
pub type Item = Text<128>;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Kind {
    /// Random groups from the character set setting.
    Groups = 0,
    Abbrevs = 1,
    Words = 2,
    Calls = 3,
    /// Call sign prefixes with their area digit.
    Prefixes = 4,
    /// Any of groups, abbreviations, words and calls.
    Mixed = 5,
    /// Random groups from the characters learned so far.
    Koch = 6,
    /// As Koch, missed characters more often (needs progress).
    KochAdaptive = 7,
    /// Random groups from the practice set.
    Practice = 8,
    /// Two made-up stations working each other, word by word.
    Qso = 9,
    /// The operator's training file, word by word.
    File = 10,
    /// The character the current Koch lesson adds, over and over.
    KochNew = 11,
}

impl Kind {
    pub fn from_u8(v: u8) -> Option<Kind> {
        use Kind::*;
        [
            Groups,
            Abbrevs,
            Words,
            Calls,
            Prefixes,
            Mixed,
            Koch,
            KochAdaptive,
            Practice,
            Qso,
            File,
            KochNew,
        ]
        .get(v as usize)
        .copied()
    }
}

/// What the generator may read besides the settings.
#[derive(Clone, Copy, Default)]
pub struct Ctx<'a> {
    pub progress: Option<&'a Progress>,
    pub file: Option<(&'a FileIndex, &'a [u8])>,
}

pub struct Generator {
    kind: Kind,
    rng: Rng,
    /// Words, abbreviations and calls only from the Koch characters learned.
    koch_filter: bool,
    given: u16,
    twice: Option<Item>,
    last: Item,
    /// Words of the current line (QSO script or file), and where we are.
    line: Text<200>,
    line_pos: usize,
    qso: Option<QsoScript>,
    file_line: usize,
}

impl Generator {
    pub fn new(kind: Kind, seed: u32) -> Self {
        let rng = Rng::new(seed);
        Generator {
            kind,
            rng,
            koch_filter: false,
            given: 0,
            twice: None,
            last: Item::new(),
            line: Text::new(),
            line_pos: 0,
            qso: None,
            file_line: 0,
        }
    }

    pub fn kind(&self) -> Kind {
        self.kind
    }

    /// Limit words, abbreviations, calls and mixed items to the Koch
    /// characters learned (the Koch trainer's word modes).
    pub fn set_koch_filter(&mut self, on: bool) {
        self.koch_filter = on;
    }

    /// Start a file from line `line` (to resume where the operator stopped).
    pub fn seek_file_line(&mut self, line: usize) {
        self.file_line = line;
        self.line.clear();
        self.line_pos = 0;
    }

    /// The line of the training file the next word comes from.
    pub fn file_line(&self) -> usize {
        self.file_line
    }

    /// Items given so far (a word sent twice counts once).
    pub fn given(&self) -> u16 {
        self.given
    }

    /// The last item again (stop/next/repeat: "repeat").
    pub fn last(&self) -> Item {
        self.last
    }

    /// The next item, or None when the word limit is reached or there is
    /// nothing to give (an empty file).
    pub fn next(&mut self, s: &Settings, ctx: &Ctx) -> Option<Item> {
        if let Some(t) = self.twice.take() {
            return Some(t);
        }
        let max = s.get(f::MAX_WORDS);
        if max != 0 && self.given >= max {
            return None;
        }
        let item = self.make(s, ctx)?;
        self.given = self.given.saturating_add(1);
        if s.get(f::EACH_TWICE) == 1 {
            self.twice = Some(item);
        }
        self.last = item;
        Some(item)
    }

    fn learned(&self, s: &Settings) -> u64 {
        if s.get(f::KOCH_ORDER) == 1 {
            s.practice_set()
        } else {
            koch_mask(s.get(f::KOCH_LESSON))
        }
    }

    fn make(&mut self, s: &Settings, ctx: &Ctx) -> Option<Item> {
        match self.kind {
            Kind::Groups => self.group(s, class_mask(s.get(f::CHARSET) as u8), None),
            Kind::Practice => self.group(s, s.practice_set(), None),
            Kind::Koch => self.group(s, self.learned(s), None),
            Kind::KochAdaptive => self.group(s, self.learned(s), ctx.progress),
            Kind::KochNew => {
                let c = if s.get(f::KOCH_ORDER) == 1 {
                    // Custom order: cycle through the practice set.
                    let m = s.practice_set();
                    let k = self.given as u32 % m.count_ones().max(1);
                    (0..CHARS.len())
                        .filter(|&i| m >> i & 1 == 1)
                        .nth(k as usize)
                        .and_then(|i| CHARS.get(i).copied())
                } else {
                    koch_new_char(s.get(f::KOCH_LESSON))
                };
                Item::of(c?)
            }
            Kind::Abbrevs => self.pick_list(s, ABBREVS, s.get(f::ABBREV_MAX)),
            Kind::Words => self.pick_list(s, WORDS, s.get(f::WORD_MAX)),
            Kind::Calls => self.call(s),
            Kind::Prefixes => {
                let p = content::prefix(&mut self.rng, s.get(f::CALL_REGION) as u8);
                Item::of(p.as_str())
            }
            Kind::Mixed => match self.rng.below(4) {
                0 => {
                    let m = if self.koch_filter {
                        self.learned(s)
                    } else {
                        class_mask(s.get(f::CHARSET) as u8)
                    };
                    self.group(s, m, None)
                }
                1 => self.pick_list(s, ABBREVS, s.get(f::ABBREV_MAX)),
                2 => self.pick_list(s, WORDS, s.get(f::WORD_MAX)),
                _ => self.call(s),
            },
            Kind::Qso => self.qso_word(s),
            Kind::File => self.file_word(s, ctx),
        }
    }

    fn fits(&self, s: &Settings, w: &str) -> bool {
        if !self.koch_filter {
            return true;
        }
        let m = self.learned(s);
        w.bytes().all(|b| {
            crate::chars::index_of(core::str::from_utf8(&[b.to_ascii_uppercase()]).unwrap_or(""))
                .is_some_and(|i| m >> i & 1 == 1)
        })
    }

    fn group(&mut self, s: &Settings, mask: u64, prog: Option<&Progress>) -> Option<Item> {
        if mask == 0 {
            return None;
        }
        static EVEN: Progress = Progress::new();
        let p = prog.unwrap_or(&EVEN);
        let n = self
            .rng
            .range(s.get(f::GROUP_MIN) as u32, s.get(f::GROUP_MAX) as u32);
        let boost = s.practice_set();
        let level = s.get(f::BOOST_PRACTICE) as u8;
        let mut t = Item::new();
        for _ in 0..n {
            let i = p.pick(&mut self.rng, mask, boost, level)?;
            t.push_str(CHARS.get(i)?);
        }
        Some(t)
    }

    fn pick_list(&mut self, s: &Settings, list: &[&str], max: u16) -> Option<Item> {
        let ok = |w: &&str, g: &Self| (max == 0 || w.len() <= max as usize) && g.fits(s, w);
        let n = list.iter().filter(|w| ok(w, self)).count() as u32;
        if n == 0 {
            // Nothing in the list fits the limits: a group from what is
            // allowed instead, so practice goes on.
            let m = self.learned(s);
            return self.group(s, if self.koch_filter { m } else { class_mask(1) }, None);
        }
        let k = self.rng.below(n) as usize;
        let w = list.iter().filter(|w| ok(w, self)).nth(k)?;
        Item::of(w)
    }

    fn call(&mut self, s: &Settings) -> Option<Item> {
        let region = s.get(f::CALL_REGION) as u8;
        let max = s.get(f::CALL_MAX) as u8;
        for _ in 0..64 {
            let c = content::callsign(&mut self.rng, region, max);
            if self.fits(s, c.as_str()) {
                return Item::of(c.as_str());
            }
        }
        let m = self.learned(s);
        self.group(s, m, None)
    }

    /// The next word of the current line, filling the line with `fill`
    /// when it is used up.
    fn word_of_line(&mut self) -> Option<Item> {
        let b = self.line.as_bytes();
        let rest = b.get(self.line_pos..)?;
        let skip = rest.iter().take_while(|&&c| c == b' ').count();
        let rest = rest.get(skip..)?;
        let n = rest.iter().take_while(|&&c| c != b' ').count();
        if n == 0 {
            return None;
        }
        let w = core::str::from_utf8(rest.get(..n)?).ok()?;
        self.line_pos += skip + n;
        Item::of(w)
    }

    fn qso_word(&mut self, s: &Settings) -> Option<Item> {
        for _ in 0..3 {
            if let Some(w) = self.word_of_line() {
                return Some(w);
            }
            let mut q = match self.qso {
                Some(q) if !q.done() => q,
                _ => QsoScript::new(
                    &mut self.rng,
                    s.get(f::QSO_KIND) as u8,
                    s.get(f::CONTEST_EXCH) as u8,
                ),
            };
            self.line = q.next_line(&mut self.rng);
            self.qso = Some(q);
            self.line_pos = 0;
        }
        None
    }

    fn file_word(&mut self, s: &Settings, ctx: &Ctx) -> Option<Item> {
        let (ix, data) = ctx.file?;
        let lines = ix.lines();
        if lines == 0 {
            return None;
        }
        for _ in 0..3 {
            if let Some(w) = self.word_of_line() {
                return Some(w);
            }
            let line = ix.item(data, self.file_line % lines)?;
            self.line.clear();
            // Lines are at most 120 bytes, the buffer holds 200.
            self.line.push_str(line);
            // Tabs count as spaces.
            self.line_pos = 0;
            let skip = s.get(f::RANDOMIZE_FILE) as u32;
            let extra = if skip == 0 {
                0
            } else {
                self.rng.range(0, skip) as usize
            };
            self.file_line = (self.file_line + 1 + extra) % lines;
        }
        None
    }
}

/// A made-up contact between two stations, one line (one over) at a time.
#[derive(Clone, Copy)]
struct QsoScript {
    kind: u8,
    exch: u8,
    step: u8,
    /// Ask for a repeat after the first report.
    agn: bool,
    a: Text<12>,
    b: Text<12>,
    name_a: &'static str,
    name_b: &'static str,
    qth_a: Text<16>,
    qth_b: Text<16>,
    serial: u16,
}

fn rst(rng: &mut Rng) -> &'static str {
    rng.pick(&["599", "579", "589", "559", "449", "5NN", "569"])
        .copied()
        .unwrap_or("599")
}

impl QsoScript {
    fn new(rng: &mut Rng, kind: u8, exch: u8) -> Self {
        QsoScript {
            kind,
            exch,
            step: 0,
            agn: rng.below(5) == 0,
            a: content::callsign(rng, 0, 0),
            b: content::callsign(rng, 0, 0),
            name_a: rng.pick(NAMES).copied().unwrap_or("BOB"),
            name_b: rng.pick(NAMES).copied().unwrap_or("ANN"),
            qth_a: content::town(rng),
            qth_b: content::town(rng),
            serial: rng.range(1, 400) as u16,
        }
    }

    fn done(&self) -> bool {
        let last = match self.kind {
            0 | 2 => 5,
            _ => 6,
        };
        self.step >= last
    }

    fn next_line(&mut self, rng: &mut Rng) -> Text<200> {
        let mut t = Text::<200>::new();
        let (a, b) = (self.a, self.b);
        let (a, b) = (a.as_str(), b.as_str());
        let mut w = |x: &str| {
            t.push_word(x);
        };
        match (self.kind, self.step) {
            // POTA / SOTA: short park-style exchange.
            (0, 0) => ["CQ", "POTA", "CQ", "POTA", "DE", a, a, "K"]
                .iter()
                .for_each(|x| w(x)),
            (0, 1) => w(b),
            (0, 2) => {
                let r = rst(rng);
                let st = rng.pick(STATES).copied().unwrap_or("RI");
                [b, "GM", "UR", r, r, st, st, "BK"]
                    .iter()
                    .for_each(|x| w(x));
            }
            (0, 3) => {
                let r = rst(rng);
                let st = rng.pick(STATES).copied().unwrap_or("FL");
                ["BK", "TU", "UR", r, st, st, "73", "BK"]
                    .iter()
                    .for_each(|x| w(x));
            }
            (0, _) => ["BK", "TU", "73", b, "E", "E"].iter().for_each(|x| w(x)),
            // Contest.
            (2, 0) => ["CQ", "TEST", a, a].iter().for_each(|x| w(x)),
            (2, 1) => w(b),
            (2, 2) | (2, 3) => {
                let mut n = Text::<8>::new();
                if self.exch == 1 {
                    n.push_num(self.serial as u32, 3);
                    self.serial += 1;
                } else {
                    n.push_num(rng.range(1, 40), 0);
                }
                if self.step == 2 {
                    [b, "5NN", n.as_str()].iter().for_each(|x| w(x));
                } else {
                    ["TU", "5NN", n.as_str()].iter().for_each(|x| w(x));
                }
            }
            (2, _) => ["TU", a, "TEST"].iter().for_each(|x| w(x)),
            // Ragchew.
            (_, 0) => ["CQ", "CQ", "CQ", "DE", a, a, a, "K"]
                .iter()
                .for_each(|x| w(x)),
            (_, 1) => [a, "DE", b, b, "K"].iter().for_each(|x| w(x)),
            (_, 2) => {
                let r = rst(rng);
                let q = self.qth_a;
                [
                    b,
                    "DE",
                    a,
                    "GM",
                    "TNX",
                    "FER",
                    "CALL",
                    "UR",
                    "RST",
                    r,
                    r,
                    "NAME",
                    self.name_a,
                    self.name_a,
                    "QTH",
                    q.as_str(),
                    q.as_str(),
                    "HW?",
                    b,
                    "DE",
                    a,
                    "KN",
                ]
                .iter()
                .for_each(|x| w(x));
            }
            (_, 3) if self.agn => {
                self.agn = false;
                self.step = 2; // the next line repeats the name
                [a, "DE", b, "QSB", "PSE", "AGN", "NAME?", "KN"]
                    .iter()
                    .for_each(|x| w(x));
                return t;
            }
            (_, 3) => {
                let r = rst(rng);
                let q = self.qth_b;
                let rig = rng.pick(RIGS).copied().unwrap_or("QRP RIG");
                let ant = rng.pick(ANTS).copied().unwrap_or("DIPOLE");
                let wx = rng.pick(WX).copied().unwrap_or("SUNNY");
                [
                    a,
                    "DE",
                    b,
                    "R",
                    "TNX",
                    self.name_a,
                    "UR",
                    "RST",
                    r,
                    r,
                    "NAME",
                    self.name_b,
                    "QTH",
                    q.as_str(),
                    "RIG",
                    rig,
                    "ANT",
                    ant,
                    "WX",
                    wx,
                    "HW?",
                    a,
                    "DE",
                    b,
                    "KN",
                ]
                .iter()
                .for_each(|x| w(x));
            }
            (_, 4) => [
                b,
                "DE",
                a,
                "R",
                "FB",
                self.name_b,
                "TNX",
                "FER",
                "QSO",
                "73",
                "ES",
                "GL",
                b,
                "DE",
                a,
                "<SK>",
            ]
            .iter()
            .for_each(|x| w(x)),
            (_, 5) => [a, "DE", b, "TU", self.name_a, "73", "<SK>", "E", "E"]
                .iter()
                .for_each(|x| w(x)),
            (_, _) => w("73"),
        }
        self.step = self.step.saturating_add(1);
        t
    }
}

/// Is every character of `item` one Morse can send (letters any case,
/// spaces, prosigns)?
pub fn all_sendable(item: &str) -> bool {
    let mut toks = [0u16; 128];
    let n = crate::chars::tokenize(item, &mut toks);
    let plain = item
        .bytes()
        .filter(|&b| b != b' ' && b != b'<' && b != b'>')
        .all(sendable);
    n > 0 && plain
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::chars::index_of;

    fn take(g: &mut Generator, s: &Settings, n: usize) -> Vec<String> {
        let ctx = Ctx::default();
        (0..n)
            .map_while(|_| g.next(s, &ctx))
            .map(|t| t.as_str().to_string())
            .collect()
    }

    #[test]
    fn same_seed_same_items_every_kind() {
        let s = Settings::new();
        for k in 0..=11u8 {
            let kind = Kind::from_u8(k).unwrap();
            if kind == Kind::File {
                continue;
            }
            let a = take(&mut Generator::new(kind, 77), &s, 40);
            let b = take(&mut Generator::new(kind, 77), &s, 40);
            assert_eq!(a, b, "{kind:?}");
            assert_eq!(a.len(), 40, "{kind:?}");
            for w in &a {
                assert!(all_sendable(w), "{kind:?}: {w}");
            }
            if !matches!(kind, Kind::KochNew) {
                let c = take(&mut Generator::new(kind, 78), &s, 40);
                assert_ne!(a, c, "{kind:?} ignores the seed");
            }
        }
        assert_eq!(Kind::from_u8(12), None);
    }

    #[test]
    fn groups_follow_length_and_character_set() {
        let mut s = Settings::new();
        s.set(f::GROUP_MIN, 2).unwrap();
        s.set(f::GROUP_MAX, 4).unwrap();
        s.set(f::CHARSET, 2).unwrap(); // digits
        let items = take(&mut Generator::new(Kind::Groups, 1), &s, 300);
        let mut lens = [0; 7];
        for w in &items {
            assert!(w.bytes().all(|b| b.is_ascii_digit()), "{w}");
            lens[w.len()] += 1;
        }
        assert!(lens[2] > 50 && lens[3] > 50 && lens[4] > 50, "{lens:?}");
        assert_eq!(lens[1] + lens[5] + lens[6], 0);
    }

    #[test]
    fn koch_uses_only_learned_characters() {
        let mut s = Settings::new();
        s.set(f::KOCH_LESSON, 5).unwrap(); // K T O E S M
        let m = koch_mask(5);
        for kind in [Kind::Koch, Kind::KochAdaptive] {
            for w in take(&mut Generator::new(kind, 3), &s, 200) {
                for c in w.chars() {
                    let i = index_of(&c.to_string()).unwrap();
                    assert!(m >> i & 1 == 1, "{c} not learned");
                }
            }
        }
        // The word modes with the Koch filter keep to them as well.
        let mut g = Generator::new(Kind::Mixed, 9);
        g.set_koch_filter(true);
        for w in take(&mut g, &s, 200) {
            for c in w.chars() {
                let i = index_of(&c.to_string()).unwrap();
                assert!(m >> i & 1 == 1, "{c} in {w}");
            }
        }
        // Learn-new-character mode gives lesson 5's new character.
        assert_eq!(
            take(&mut Generator::new(Kind::KochNew, 1), &s, 3),
            ["M", "M", "M"]
        );
        // Custom order: the practice set.
        s.set(f::KOCH_ORDER, 1).unwrap();
        s.set_practice_set(1 << index_of("Q").unwrap() | 1 << index_of("Z").unwrap())
            .unwrap();
        for w in take(&mut Generator::new(Kind::Koch, 3), &s, 50) {
            assert!(w.bytes().all(|b| b == b'Q' || b == b'Z'), "{w}");
        }
        assert_eq!(
            take(&mut Generator::new(Kind::KochNew, 1), &s, 3),
            ["Q", "Z", "Q"]
        );
    }

    #[test]
    fn word_limits_twice_and_max_words() {
        let mut s = Settings::new();
        s.set(f::WORD_MAX, 3).unwrap();
        s.set(f::ABBREV_MAX, 2).unwrap();
        s.set(f::CALL_MAX, 4).unwrap();
        for w in take(&mut Generator::new(Kind::Words, 2), &s, 200) {
            assert!(w.len() <= 3, "{w}");
        }
        for w in take(&mut Generator::new(Kind::Abbrevs, 2), &s, 200) {
            assert!(w.len() <= 2, "{w}");
        }
        for w in take(&mut Generator::new(Kind::Calls, 2), &s, 200) {
            assert!(w.len() <= 4 && content::looks_like_call(&w), "{w}");
        }
        s.set(f::EACH_TWICE, 1).unwrap();
        s.set(f::MAX_WORDS, 5).unwrap();
        let v = take(&mut Generator::new(Kind::Words, 2), &s, 100);
        assert_eq!(v.len(), 10, "5 words, each twice");
        for p in v.chunks(2) {
            assert_eq!(p[0], p[1]);
        }
    }

    #[test]
    fn qso_text_reads_as_contacts() {
        let mut s = Settings::new();
        for kind in 0..=2u16 {
            s.set(f::QSO_KIND, kind).unwrap();
            let text = take(&mut Generator::new(Kind::Qso, 4), &s, 400).join(" ");
            let first = match kind {
                0 => "CQ POTA",
                1 => "CQ CQ CQ DE",
                _ => "CQ TEST",
            };
            assert!(text.starts_with(first), "{text}");
            // Several contacts follow each other.
            assert!(text.matches(first).count() >= 3, "kind {kind}: {text}");
            if kind == 1 {
                assert!(text.contains("<SK>") && text.contains("NAME"));
            }
            if kind == 2 {
                assert!(text.contains("5NN"));
            }
        }
        s.set(f::QSO_KIND, 2).unwrap();
        s.set(f::CONTEST_EXCH, 1).unwrap();
        let text = take(&mut Generator::new(Kind::Qso, 4), &s, 60).join(" ");
        // Serial numbers are three digits at least.
        assert!(
            text.split(' ')
                .any(|w| w.len() == 3 && w.bytes().all(|b| b.is_ascii_digit())),
            "{text}"
        );
    }

    #[test]
    fn file_words_in_order_skips_and_resume() {
        let data = b"ALPHA BRAVO\nCHARLIE\n# x\nDELTA ECHO\n";
        let mut ix = FileIndex::new();
        ix.build(data).unwrap();
        let s = Settings::new();
        let ctx = Ctx {
            progress: None,
            file: Some((&ix, data)),
        };
        let mut g = Generator::new(Kind::File, 1);
        let v: Vec<String> = (0..7)
            .filter_map(|_| g.next(&s, &ctx))
            .map(|t| t.as_str().into())
            .collect();
        assert_eq!(
            v,
            ["ALPHA", "BRAVO", "CHARLIE", "DELTA", "ECHO", "ALPHA", "BRAVO"]
        );
        let mut g = Generator::new(Kind::File, 1);
        g.seek_file_line(2);
        assert_eq!(g.next(&s, &ctx).unwrap().as_str(), "DELTA");
        // No file: nothing.
        let mut g = Generator::new(Kind::File, 1);
        assert!(g.next(&s, &Ctx::default()).is_none());
        // Randomized: every line still comes up.
        let mut s2 = Settings::new();
        s2.set(f::RANDOMIZE_FILE, 2).unwrap();
        let mut g = Generator::new(Kind::File, 5);
        let mut seen = std::collections::HashSet::new();
        for _ in 0..100 {
            seen.insert(g.next(&s2, &ctx).unwrap().as_str().to_string());
        }
        assert_eq!(seen.len(), 5);
    }
}
