//! From demodulated elements to a decoded call: symbol framing, phasing
//! synchronisation, the DX/RX time-diversity combine and the error check
//! (ITU-R M.493-8 Annex 1 §§ 8.1, error-detecting/time-diversity format).
//!
//! The transmitted characters alternate DX and RX slots. The DX slots carry
//! six phasing characters (125) then the information; each RX slot four
//! characters later repeats its DX character, the RX slots before the
//! information carrying the phasing count-down 111..104. So in interleaved
//! position terms (DX at even positions, RX at odd): DX phasing at 0..10,
//! the first information character's DX at position 12, and its RX repeat
//! at position 17 (i.e. the RX copy of information character k is at
//! position 17 + 2k, its DX copy at 12 + 2k).
//!
//! The receiver finds the grid by matching two consecutive count-down RX
//! characters with a DX 125 between them, then reads a character every ten
//! elements. For each information character it prefers the DX copy if its
//! check passes, else the RX copy. The character sequence is the format
//! specifier (twice), the body, the end-of-sequence character and the
//! error-check character; the error check is the even vertical parity of
//! the format specifier, body and end-of-sequence characters.

use crate::code::{decode, SYMBOL_BITS};
use crate::message::{ecc, format_name, is_eos, Call, PHASE_DX};

/// Characters of content kept (DX or RX); the longest real call is well
/// under this.
pub const MAX_CONTENT: usize = 48;

const WINDOW: usize = 3 * SYMBOL_BITS; // 30 bits: three characters.

/// Interleaved position of the first information character's DX copy.
const FIRST_DX_POS: i32 = 12;
/// Interleaved position of the first information character's RX copy.
const FIRST_RX_POS: i32 = 17;

#[derive(Clone, Copy, PartialEq, Eq)]
enum State {
    Search,
    Data,
}

pub struct Framer {
    state: State,
    hist: [u8; WINDOW],
    seen: usize,
    /// Interleaved position of the next character to complete.
    pos: i32,
    bits_since: usize,
    dx: [Option<u8>; MAX_CONTENT],
    rx: [Option<u8>; MAX_CONTENT],
    eos_k: Option<usize>,
    syncs: u32,
    calls: u32,
}

impl Default for Framer {
    fn default() -> Self {
        Self::new()
    }
}

impl Framer {
    pub const fn new() -> Self {
        Framer {
            state: State::Search,
            hist: [0; WINDOW],
            seen: 0,
            pos: 0,
            bits_since: 0,
            dx: [None; MAX_CONTENT],
            rx: [None; MAX_CONTENT],
            eos_k: None,
            syncs: 0,
            calls: 0,
        }
    }

    pub fn reset(&mut self) {
        let keep_syncs = self.syncs;
        let keep_calls = self.calls;
        *self = Framer::new();
        self.syncs = keep_syncs;
        self.calls = keep_calls;
    }

    /// In step with a phasing/data grid.
    pub fn phased(&self) -> bool {
        self.state == State::Data
    }

    /// Phasing locks since start.
    pub fn syncs(&self) -> u32 {
        self.syncs
    }

    /// Calls decoded (error check passed) since start.
    pub fn calls(&self) -> u32 {
        self.calls
    }

    fn sym_at(&self, lo: usize) -> Option<u8> {
        let mut b = [0u8; SYMBOL_BITS];
        b.copy_from_slice(&self.hist[lo..lo + SYMBOL_BITS]);
        decode(&b)
    }

    fn push_bit(&mut self, bit: u8) {
        self.hist.copy_within(1..WINDOW, 0);
        self.hist[WINDOW - 1] = bit & 1;
        if self.seen < WINDOW {
            self.seen += 1;
        }
    }

    /// One demodulated element's binary value (0/1). Returns a decoded call
    /// when one finishes with a good error check.
    pub fn bit(&mut self, value: u8) -> Option<Call> {
        self.push_bit(value);
        match self.state {
            State::Search => {
                self.try_lock();
                None
            }
            State::Data => {
                self.bits_since += 1;
                if self.bits_since < SYMBOL_BITS {
                    return None;
                }
                self.bits_since = 0;
                let sym = self.sym_at(WINDOW - SYMBOL_BITS);
                let pos = self.pos;
                self.pos += 1;
                self.store(pos, sym);
                self.finished()
            }
        }
    }

    /// Look for two consecutive count-down RX characters with a DX 125
    /// between: a @ p, 125 @ p+1, (a-1) @ p+2, with a in 105..=111. The DX
    /// 125 is at an even phasing position; from `a` we know the grid.
    fn try_lock(&mut self) {
        if self.seen < WINDOW {
            return;
        }
        let a = self.sym_at(0);
        let b = self.sym_at(SYMBOL_BITS);
        let c = self.sym_at(2 * SYMBOL_BITS);
        let (Some(a), Some(b), Some(c)) = (a, b, c) else {
            return;
        };
        if b != PHASE_DX || !(105..=111).contains(&a) || c + 1 != a {
            return;
        }
        // a (RX) is at interleaved position 2*(111 - a) + 1; c is a+2.
        let cpos = 2 * (111 - a as i32) + 3;
        self.state = State::Data;
        self.syncs = self.syncs.wrapping_add(1);
        self.dx = [None; MAX_CONTENT];
        self.rx = [None; MAX_CONTENT];
        self.eos_k = None;
        self.pos = cpos + 1; // the next character to complete
        self.bits_since = 0;
    }

    fn store(&mut self, pos: i32, sym: Option<u8>) {
        if pos >= FIRST_DX_POS && (pos - FIRST_DX_POS) % 2 == 0 {
            let k = ((pos - FIRST_DX_POS) / 2) as usize;
            if k < MAX_CONTENT {
                self.dx[k] = sym;
                if self.eos_k.is_none() {
                    if let Some(v) = self.combined(k) {
                        if k >= 2 && is_eos(v) {
                            self.eos_k = Some(k);
                        }
                    }
                }
            }
        } else if pos >= FIRST_RX_POS && (pos - FIRST_RX_POS) % 2 == 0 {
            let k = ((pos - FIRST_RX_POS) / 2) as usize;
            if k < MAX_CONTENT {
                self.rx[k] = sym;
                if self.eos_k.is_none() {
                    if let Some(v) = self.combined(k) {
                        if k >= 2 && is_eos(v) {
                            self.eos_k = Some(k);
                        }
                    }
                }
            }
        }
        // Overflow with no end in sight: give up and search again.
        if self.pos - FIRST_RX_POS >= (2 * MAX_CONTENT) as i32 && self.eos_k.is_none() {
            self.state = State::Search;
        }
    }

    /// The best copy of information character `k`: the DX copy if its check
    /// passed, else the RX copy.
    fn combined(&self, k: usize) -> Option<u8> {
        self.dx
            .get(k)
            .copied()
            .flatten()
            .or_else(|| self.rx.get(k).copied().flatten())
    }

    /// Once the end-of-sequence character and the error-check character
    /// have both arrived, assemble the call.
    fn finished(&mut self) -> Option<Call> {
        let k = self.eos_k?;
        // ECC is information character k + 1; its RX copy is at position
        // 17 + 2(k+1). Wait until that position has completed.
        let ecc_rx_pos = FIRST_RX_POS + 2 * (k as i32 + 1);
        if self.pos <= ecc_rx_pos {
            return None;
        }
        let call = self.build(k);
        self.state = State::Search;
        self.seen = 0; // make the next lock wait for a fresh window
        if call.is_some() {
            self.calls = self.calls.wrapping_add(1);
        }
        call
    }

    fn build(&self, k: usize) -> Option<Call> {
        let fs0 = self.combined(0)?;
        let fs1 = self.combined(1)?;
        if fs0 != fs1 || format_name(fs0) == "Unknown format" {
            return None;
        }
        let eos = self.combined(k)?;
        let ecc_rx = self.combined(k + 1)?;

        let mut body = [0u8; MAX_CONTENT];
        let mut repaired = 0u8;
        let mut lost = 0u8;
        let body_len = k - 2;
        for (i, out) in body.iter_mut().take(body_len).enumerate() {
            let idx = 2 + i;
            match (self.dx[idx], self.rx[idx]) {
                (Some(v), _) => *out = v,
                (None, Some(v)) => {
                    *out = v;
                    repaired = repaired.saturating_add(1);
                }
                (None, None) => lost = lost.saturating_add(1),
            }
        }

        // Even vertical parity over the format specifier (both copies), the
        // body and the end-of-sequence character.
        let mut info = [0u8; MAX_CONTENT + 2];
        let mut n = 0;
        info[n] = fs0;
        n += 1;
        info[n] = fs1;
        n += 1;
        for &v in &body[..body_len] {
            info[n] = v;
            n += 1;
        }
        info[n] = eos;
        n += 1;
        let ecc_ok = ecc(&info[..n]) == (ecc_rx & 0x7F);
        if !ecc_ok {
            return None;
        }

        Call::parse(fs0, &body[..body_len], eos, ecc_ok, repaired, lost)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::code::encode;
    use crate::message::{
        CAT_ROUTINE, EOS_OTHER, FMT_DISTRESS, FMT_INDIVIDUAL, NO_INFORMATION, PHASE_RX,
    };

    /// Build the interleaved element stream for a content character
    /// sequence (format specifier twice, body, EOS, ECC) exactly as the
    /// framer expects, and feed it bit by bit.
    fn stream(content: &[u8]) -> Vec<u8> {
        // DX array: 6x125, content, 2 EOS pads. RX array: phasing, content.
        let mut dx = vec![PHASE_DX; 6];
        dx.extend_from_slice(content);
        dx.push(EOS_OTHER);
        dx.push(EOS_OTHER);
        let mut rx: Vec<u8> = PHASE_RX.to_vec();
        rx.extend_from_slice(content);
        assert_eq!(dx.len(), rx.len());
        let mut bits = Vec::new();
        for i in 0..dx.len() {
            for &b in encode(dx[i]).iter() {
                bits.push(b);
            }
            for &b in encode(rx[i]).iter() {
                bits.push(b);
            }
        }
        bits
    }

    fn content_individual() -> Vec<u8> {
        let fs = FMT_INDIVIDUAL;
        let body = [
            31,
            61,
            23,
            45,
            60,
            CAT_ROUTINE,
            33,
            86,
            54,
            32,
            10,
            109,
            100,
            NO_INFORMATION,
            NO_INFORMATION,
        ];
        let mut info = vec![fs, fs];
        info.extend_from_slice(&body);
        info.push(EOS_OTHER);
        let e = crate::message::ecc(&info);
        let mut c = info;
        c.push(e);
        c
    }

    #[test]
    fn decodes_a_clean_individual_call() {
        let c = content_individual();
        let bits = stream(&c);
        let mut f = Framer::new();
        let mut got = None;
        for b in bits {
            if let Some(call) = f.bit(b) {
                got = Some(call);
            }
        }
        let call = got.expect("a call");
        assert_eq!(call.format, FMT_INDIVIDUAL);
        assert!(call.ecc_ok);
        assert_eq!(call.repaired, 0);
        assert_eq!(call.lost, 0);
        assert_eq!(call.self_id.unwrap().nine(), [3, 3, 8, 6, 5, 4, 3, 2, 1]);
        assert_eq!(f.calls(), 1);
    }

    #[test]
    fn repairs_a_mutilated_dx_copy_from_rx() {
        let c = content_individual();
        let mut dx = vec![PHASE_DX; 6];
        dx.extend_from_slice(&c);
        dx.push(EOS_OTHER);
        dx.push(EOS_OTHER);
        let mut rx: Vec<u8> = PHASE_RX.to_vec();
        rx.extend_from_slice(&c);
        // Mutilate the DX copy of body character 0 (self/address digit):
        // flip a check bit so its check fails but the RX copy is clean.
        let mutilate = 6 + 2; // dx index of content char 2 (first body)
        let mut bits = Vec::new();
        for i in 0..dx.len() {
            let mut d = encode(dx[i]);
            if i == mutilate {
                d[9] ^= 1;
            }
            bits.extend_from_slice(&d);
            bits.extend_from_slice(&encode(rx[i]));
        }
        let mut f = Framer::new();
        let mut got = None;
        for b in bits {
            if let Some(call) = f.bit(b) {
                got = Some(call);
            }
        }
        let call = got.expect("a call repaired from RX");
        assert!(call.ecc_ok);
        assert_eq!(call.repaired, 1);
        assert_eq!(call.address.unwrap().nine(), [3, 1, 6, 1, 2, 3, 4, 5, 6]);
    }

    #[test]
    fn decodes_a_distress_call() {
        let fs = FMT_DISTRESS;
        let body = [33, 86, 54, 32, 10, 105, 14, 11, 20, 70, 31, 13, 45, 100];
        let mut info = vec![fs, fs];
        info.extend_from_slice(&body);
        info.push(EOS_OTHER);
        let e = crate::message::ecc(&info);
        let mut c = info;
        c.push(e);
        let bits = stream(&c);
        let mut f = Framer::new();
        let mut got = None;
        for b in bits {
            if let Some(call) = f.bit(b) {
                got = Some(call);
            }
        }
        let call = got.expect("a distress call");
        assert!(call.is_distress());
        assert_eq!(call.nature, Some(105));
        assert!(call.position.unwrap().have);
    }

    #[test]
    fn a_bad_error_check_is_not_emitted() {
        let mut c = content_individual();
        let n = c.len();
        c[n - 1] ^= 0x01; // corrupt the ECC value (but keep it a valid symbol)
        let bits = stream(&c);
        let mut f = Framer::new();
        let mut got = None;
        for b in bits {
            if let Some(call) = f.bit(b) {
                got = Some(call);
            }
        }
        assert!(got.is_none());
    }
}
