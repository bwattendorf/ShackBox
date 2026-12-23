//! Tone decisions to blocks.
//!
//! The layout (Wavecom's ACARS page): pre-key (binary ones, no parity),
//! bit sync `+` `*`, character sync SYN SYN, SOH, then
//!
//! | Mode | Address | Ack | Label | Block id | STX | Text (0-220) | ETX/ETB | BCS | DEL |
//! |------|---------|-----|-------|----------|-----|--------------|---------|-----|-----|
//! | 1    | 7       | 1   | 2     | 1        | 1   | n            | 1       | 2   | 1   |
//!
//! ETX takes the place of STX when there is no text. Every character up to
//! ETX/ETB is 7-bit ASCII with an odd parity bit, sent LSB first. NRZI: a
//! 2400 Hz bit repeats the last data bit, a 1200 Hz bit flips it. The data
//! bits' polarity is not known on a live channel (the pre-key is all ones
//! whatever the start), so the sync is looked for both ways up.

use crate::crc;

pub const SOH: u8 = 0x01;
pub const STX: u8 = 0x02;
pub const ETX: u8 = 0x03;
pub const SYN: u8 = 0x16;
pub const ETB: u8 = 0x17;
pub const DEL: u8 = 0x7f;
/// Most text characters in one block.
pub const TEXT_MAX: usize = 220;
/// Mode, address (7), ack, label (2), block id.
const HEAD: usize = 12;
/// Head, STX, text, ETX/ETB.
const RAW_MAX: usize = HEAD + 1 + TEXT_MAX + 1;

/// The character with its odd parity bit set as sent.
pub const fn with_parity(c: u8) -> u8 {
    let c = c & 0x7f;
    if c.count_ones().is_multiple_of(2) {
        c | 0x80
    } else {
        c
    }
}

/// `+` `*` SYN SYN SOH as sent (with parity), LSB first: bit 0 of this
/// value is the first bit on the air.
const SYNC: u64 = (with_parity(b'+') as u64)
    | (with_parity(b'*') as u64) << 8
    | (with_parity(SYN) as u64) << 16
    | (with_parity(SYN) as u64) << 24
    | (with_parity(SOH) as u64) << 32;
const SYNC_BITS: u32 = 40;
const SYNC_MASK: u64 = (1 << SYNC_BITS) - 1;
/// Bit errors allowed in the 40 sync bits (the clock may still be pulling
/// in during `+`).
const SYNC_ERRORS: u32 = 3;

/// One block as received.
#[derive(Clone, Debug)]
pub struct Block {
    /// Mode .. ETX/ETB as received, parity bits included.
    raw: [u8; RAW_MAX],
    len: usize,
    /// Where the text starts in `raw` and how long it is.
    text_at: usize,
    text_len: usize,
    /// The BCS as received (low byte first on the air).
    pub bcs: u16,
    /// The BCS matched the characters.
    pub bcs_ok: bool,
    /// Characters (Mode .. ETX/ETB) whose parity was wrong.
    pub parity_errors: u16,
}

impl Block {
    const fn empty() -> Block {
        Block {
            raw: [0; RAW_MAX],
            len: 0,
            text_at: 0,
            text_len: 0,
            bcs: 0,
            bcs_ok: false,
            parity_errors: 0,
        }
    }

    fn ch(&self, i: usize) -> u8 {
        self.raw[i] & 0x7f
    }

    /// The mode character (`2` for category A).
    pub fn mode(&self) -> u8 {
        self.ch(0)
    }

    /// The address field as sent (7 characters: the aircraft registration,
    /// padded).
    pub fn address(&self) -> [u8; 7] {
        let mut a = [0u8; 7];
        for (k, v) in a.iter_mut().enumerate() {
            *v = self.ch(1 + k);
        }
        a
    }

    /// Technical acknowledgement (NAK is 0x15).
    pub fn ack(&self) -> u8 {
        self.ch(8)
    }

    pub fn label(&self) -> [u8; 2] {
        [self.ch(9), self.ch(10)]
    }

    pub fn block_id(&self) -> u8 {
        self.ch(11)
    }

    /// The text characters (7-bit; characters with bad parity are kept as
    /// received, see [`Block::parity_errors`]). Empty for a block with no
    /// text.
    pub fn text(&self) -> impl Iterator<Item = u8> + '_ {
        self.raw[self.text_at..self.text_at + self.text_len]
            .iter()
            .map(|&c| c & 0x7f)
    }

    pub fn text_len(&self) -> usize {
        self.text_len
    }

    /// ETX (the last block of a message) or ETB (more blocks follow).
    pub fn suffix(&self) -> u8 {
        self.ch(self.len.saturating_sub(1))
    }

    /// The last block of its message.
    pub fn last(&self) -> bool {
        self.suffix() == ETX
    }

    /// The characters the BCS covers, as received.
    pub fn raw(&self) -> &[u8] {
        &self.raw[..self.len]
    }
}

/// Why a sync found no block.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    /// Sync sequences found.
    pub syncs: u32,
    /// After the sync, no STX/ETX where it belongs (probably a false sync).
    pub bad_headers: u32,
    /// No ETX/ETB within 220 text characters.
    pub too_long: u32,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Stage {
    Search,
    Chars,
    Bcs,
}

/// A sync sequence found by [`Hunt`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Sync {
    /// Bits of the 40 that were wrong.
    pub errors: u32,
    /// The data bits are upside down.
    pub invert: bool,
    /// The last data bit as received (for NRZI from here on).
    pub last: bool,
}

/// Looks for `+` `*` SYN SYN SOH, either way up.
#[derive(Clone, Copy, Debug)]
pub struct Hunt {
    sreg: u64,
    last: bool,
}

impl Default for Hunt {
    fn default() -> Self {
        Self::new()
    }
}

impl Hunt {
    pub const fn new() -> Hunt {
        Hunt {
            sreg: 0,
            last: true,
        }
    }

    pub fn reset(&mut self) {
        self.sreg = 0;
    }

    /// One tone decision (`true`: 2400 Hz, the same bit again) in.
    pub fn push_tone(&mut self, high: bool) -> Option<Sync> {
        let bit = if high { self.last } else { !self.last };
        self.push_bit(bit)
    }

    /// One data bit in.
    pub fn push_bit(&mut self, bit: bool) -> Option<Sync> {
        self.last = bit;
        self.sreg = (self.sreg >> 1) | (bit as u64) << (SYNC_BITS - 1);
        let up = (self.sreg ^ SYNC).count_ones();
        let down = (self.sreg ^ !SYNC & SYNC_MASK).count_ones();
        let errors = up.min(down);
        (errors <= SYNC_ERRORS).then_some(Sync {
            errors,
            invert: down < up,
            last: bit,
        })
    }
}

/// Data bits to blocks.
pub struct Framer {
    /// The last data bit (NRZI).
    last: bool,
    hunt: Hunt,
    invert: bool,
    stage: Stage,
    byte: u8,
    nbits: u8,
    bcs: [u8; 2],
    nbcs: usize,
    blk: Block,
    stats: Stats,
}

impl Default for Framer {
    fn default() -> Self {
        Self::new()
    }
}

impl Framer {
    pub const fn new() -> Framer {
        Framer {
            last: true,
            hunt: Hunt::new(),
            invert: false,
            stage: Stage::Search,
            byte: 0,
            nbits: 0,
            bcs: [0; 2],
            nbcs: 0,
            blk: Block::empty(),
            stats: Stats {
                syncs: 0,
                bad_headers: 0,
                too_long: 0,
            },
        }
    }

    pub fn stats(&self) -> Stats {
        self.stats
    }

    /// Inside a block (sync seen, end not yet).
    pub fn inside(&self) -> bool {
        self.stage != Stage::Search
    }

    /// Start reading a block after a sync found elsewhere (the receiver
    /// hunts on every sample phase and picks the best).
    pub fn start(&mut self, s: Sync) {
        self.stats.syncs = self.stats.syncs.wrapping_add(1);
        self.last = s.last;
        self.invert = s.invert;
        self.stage = Stage::Chars;
        self.byte = 0;
        self.nbits = 0;
        self.nbcs = 0;
        self.blk.len = 0;
        self.blk.text_len = 0;
        self.blk.parity_errors = 0;
        self.hunt.reset();
    }

    /// One tone decision (`true`: 2400 Hz) in; a finished block out.
    pub fn push_tone(&mut self, high: bool) -> Option<&Block> {
        let bit = if high { self.last } else { !self.last };
        self.push_bit(bit)
    }

    /// One data bit (after NRZI) in, either polarity; a finished block out.
    pub fn push_bit(&mut self, bit: bool) -> Option<&Block> {
        self.last = bit;
        if self.stage == Stage::Search {
            if let Some(s) = self.hunt.push_bit(bit) {
                self.start(s);
            }
            return None;
        }
        let bit = bit != self.invert;
        self.byte = (self.byte >> 1) | (bit as u8) << 7;
        self.nbits += 1;
        if self.nbits < 8 {
            return None;
        }
        self.nbits = 0;
        let c = self.byte;
        if self.stage == Stage::Bcs {
            self.bcs[self.nbcs] = c;
            self.nbcs += 1;
            if self.nbcs < 2 {
                return None;
            }
            self.stage = Stage::Search;
            let b = &mut self.blk;
            b.bcs = u16::from_le_bytes(self.bcs);
            b.bcs_ok = crc::bcs(&b.raw[..b.len]) == b.bcs;
            return Some(&self.blk);
        }
        self.char_in(c);
        None
    }

    fn char_in(&mut self, c: u8) {
        let b = &mut self.blk;
        let Some(slot) = b.raw.get_mut(b.len) else {
            self.stage = Stage::Search;
            return;
        };
        *slot = c;
        b.len += 1;
        if c.count_ones().is_multiple_of(2) {
            b.parity_errors = b.parity_errors.saturating_add(1);
        }
        let n = b.len;
        let v = c & 0x7f;
        if n <= HEAD {
            return;
        }
        if n == HEAD + 1 {
            match v {
                STX => b.text_at = n,
                ETX => {
                    b.text_at = n - 1;
                    self.stage = Stage::Bcs;
                }
                _ => {
                    self.stats.bad_headers = self.stats.bad_headers.wrapping_add(1);
                    self.stage = Stage::Search;
                }
            }
            return;
        }
        if v == ETX || v == ETB {
            b.text_len = n - 1 - b.text_at;
            self.stage = Stage::Bcs;
        } else if n >= RAW_MAX {
            // 221 text characters and still no ETX/ETB.
            self.stats.too_long = self.stats.too_long.wrapping_add(1);
            self.stage = Stage::Search;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A block's bits as sent from the sync on (no pre-key), with the BCS
    /// and DEL.
    fn bits(body: &[u8], bcs: Option<u16>) -> Vec<bool> {
        let mut chars: Vec<u8> = [b'+', b'*', SYN, SYN, SOH]
            .iter()
            .map(|&c| with_parity(c))
            .collect();
        let raw: Vec<u8> = body.iter().map(|&c| with_parity(c)).collect();
        let crc = bcs.unwrap_or_else(|| crc::bcs(&raw));
        chars.extend(&raw);
        chars.extend(crc.to_le_bytes());
        chars.push(with_parity(DEL));
        chars
            .iter()
            .flat_map(|&c| (0..8).map(move |k| c >> k & 1 == 1))
            .collect()
    }

    fn run(f: &mut Framer, bits: &[bool], invert: bool) -> Vec<(Vec<u8>, bool, u16)> {
        let mut out = Vec::new();
        for &b in bits {
            if let Some(k) = f.push_bit(b != invert) {
                out.push((k.raw().to_vec(), k.bcs_ok, k.parity_errors));
            }
        }
        out
    }

    #[test]
    fn parity_is_odd() {
        assert_eq!(with_parity(b'+'), 0xab);
        assert_eq!(with_parity(b'*'), 0x2a);
        assert_eq!(with_parity(SYN), 0x16);
        assert_eq!(with_parity(SOH), 0x01);
        assert_eq!(with_parity(ETX), 0x83);
        assert_eq!(with_parity(DEL), 0x7f);
    }

    #[test]
    fn a_block_either_way_up() {
        let body = b"2.N123AB\x15H11\x02POSN43312W123174\x03";
        for inv in [false, true] {
            let mut f = Framer::new();
            let mut b = vec![true; 32];
            b.extend(bits(body, None));
            let got = run(&mut f, &b, inv);
            assert_eq!(got.len(), 1);
            assert!(got[0].1, "BCS");
            assert_eq!(got[0].2, 0);
            assert_eq!(got[0].0.iter().map(|c| c & 0x7f).collect::<Vec<_>>(), body);
        }
    }

    #[test]
    fn fields() {
        let mut f = Framer::new();
        let mut got = None;
        for b in bits(b"2.N123AB5_\x7f0\x03", None) {
            if let Some(k) = f.push_bit(b) {
                got = Some(k.clone());
            }
        }
        let k = got.unwrap();
        assert_eq!(k.mode(), b'2');
        assert_eq!(&k.address(), b".N123AB");
        assert_eq!(k.ack(), b'5');
        assert_eq!(k.label(), [b'_', 0x7f]);
        assert_eq!(k.block_id(), b'0');
        assert_eq!(k.text_len(), 0);
        assert_eq!(k.text().count(), 0);
        assert!(k.last() && k.bcs_ok);
    }

    #[test]
    fn a_wrong_bcs_is_failed() {
        let body = b"2.N123AB\x15H11\x02HELLO\x03";
        let raw: Vec<u8> = body.iter().map(|&c| with_parity(c)).collect();
        let good = crc::bcs(&raw);
        let mut f = Framer::new();
        let got = run(&mut f, &bits(body, Some(good ^ 0x0100)), false);
        assert_eq!(got.len(), 1);
        assert!(!got[0].1);
    }

    #[test]
    fn no_stx_where_it_belongs_is_dropped() {
        let mut f = Framer::new();
        let got = run(&mut f, &bits(b"2.N123AB\x15H11XHELLO\x03", None), false);
        assert!(got.is_empty());
        assert_eq!(f.stats().bad_headers, 1);
    }

    #[test]
    fn text_longer_than_220_is_dropped_and_the_next_block_is_found() {
        let mut long = b"2.N123AB\x15H11\x02".to_vec();
        long.extend(vec![b'A'; 230]);
        long.push(ETX);
        let mut f = Framer::new();
        let mut b = bits(&long, None);
        b.extend(bits(b"2.N123AB\x15H12\x02OK\x03", None));
        let got = run(&mut f, &b, false);
        assert_eq!(f.stats().too_long, 1);
        assert_eq!(got.len(), 1);
        assert!(got[0].1);
    }

    #[test]
    fn exactly_220_text_characters_fit() {
        let mut body = b"2.N123AB\x15H11\x02".to_vec();
        body.extend(vec![b'Z'; TEXT_MAX]);
        body.push(ETB);
        let mut f = Framer::new();
        let mut got = None;
        for b in bits(&body, None) {
            if let Some(k) = f.push_bit(b) {
                got = Some(k.clone());
            }
        }
        let k = got.unwrap();
        assert!(k.bcs_ok && !k.last());
        assert_eq!(k.text_len(), TEXT_MAX);
    }
}
