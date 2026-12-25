//! JS8 frames as messages: reading a frame's 72 bits (heartbeat and CQ,
//! compound callsigns, directed commands, Huffman and JSC text) and
//! building a message's frames from text to send. Ported from JS8Core's
//! `src/protocol/varicode_frames.cpp` and `varicode_support.cpp` (MIT;
//! "This file is part of jsc, extracted from JS8Call. Copyright (C) 2018
//! Jordan Sherer"; see `LICENSE-js8core`), the same frame for the same
//! text. How a message is shown ([`render`]) is ShackBox's own.
//!
//! Frame bits: data frames start with a 1 (then 1 for JSC, 0 for Huffman);
//! the others start with a 3-bit type: 0 heartbeat, 1 compound, 2
//! compound-directed, 3 directed. A fast-data frame (type bit 4) is JSC
//! from its first bit.

use crate::code::{Frame, FAST, FIRST, LAST};
use crate::jsc::{self, BlockRead, Dict};
use crate::text::{is_space, starts_with, trim_left, Text};
use crate::varicode as vc;

/// Longest text one frame decodes to that we keep.
pub const TEXT_MAX: usize = 160;
/// Longest message [`build_frames`] takes (with its checksum).
pub const LINE_MAX: usize = 256;

const HEARTBEAT: u8 = 0;
const COMPOUND: u8 = 1;
const COMPOUND_DIRECTED: u8 = 2;
const DIRECTED: u8 = 3;

/// What a frame says.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Message {
    /// A heartbeat, or a CQ (`cq`): who, their grid, the kind number.
    Heartbeat {
        call: Text<16>,
        grid: Option<[u8; 4]>,
        cq: bool,
        num: u8,
    },
    /// A compound callsign, with a grid, or (compound-directed) a command.
    Compound {
        call: Text<16>,
        grid: Option<[u8; 4]>,
        cmd: Option<u8>,
        report: Option<i8>,
        directed: bool,
    },
    /// A directed command: from, to, the command number, its number.
    Directed {
        from: Text<16>,
        to: Text<16>,
        cmd: u8,
        num: Option<i8>,
    },
    /// Text (Huffman, or JSC with the dictionary).
    Text { text: Text<TEXT_MAX>, jsc: bool },
    /// JSC text, read without the dictionary: the words are not known.
    NeedsDict,
}

fn grid_of(v: u16) -> Option<[u8; 4]> {
    vc::unpack_grid(v)
}

/// The data bits of a frame from `from`, with JS8Core's padding (the last
/// 0 and the 1s after it) taken off: how many remain.
fn unpadded(f: &Frame, from: usize) -> usize {
    (from..72).rev().find(|&i| !f.bit(i)).unwrap_or(72)
}

/// Huffman text of bits `from..to` (stops where no code fits).
fn huffman(f: &Frame, from: usize, to: usize, out: &mut Text<TEXT_MAX>) -> bool {
    let (mut v, mut n) = (0u32, 0usize);
    for i in from..to {
        v = (v << 1) | f.bit(i) as u32;
        n += 1;
        let mut prefix = false;
        let mut hit = None;
        for (c, code) in vc::HUFFMAN.iter() {
            if code.len() < n {
                continue;
            }
            let head = u32::from_str_radix(&code[..n], 2).unwrap_or(u32::MAX);
            if head == v {
                if code.len() == n {
                    hit = Some(*c);
                } else {
                    prefix = true;
                }
            }
        }
        if let Some(c) = hit {
            if !out.push(c) {
                return false;
            }
            v = 0;
            n = 0;
        } else if !prefix {
            break;
        }
    }
    true
}

/// Read a frame. JSC text needs the dictionary; without it a JSC frame
/// reads as [`Message::NeedsDict`] if its structure is good.
pub fn unpack<R: BlockRead>(f: &Frame, dict: Option<&mut Dict<R>>) -> Option<Message> {
    if f.kind & FAST != 0 {
        let n = unpadded(f, 0);
        return jsc_text(f, 0, n, dict);
    }
    if f.bit(0) {
        let jsc = f.bit(1);
        let n = unpadded(f, 2);
        if n <= 2 {
            return None;
        }
        if jsc {
            return jsc_text(f, 2, n, dict);
        }
        let mut text = Text::new();
        if !huffman(f, 2, n, &mut text) || text.is_empty() {
            return None;
        }
        return Some(Message::Text { text, jsc: false });
    }
    let kind = f.field(0, 3) as u8;
    match kind {
        HEARTBEAT | COMPOUND | COMPOUND_DIRECTED => {
            let call = vc::unpack_alphanumeric50(f.field(3, 50));
            let p11 = f.field(53, 11) as u16;
            let rem = f.field(64, 8) as u8;
            let num = (p11 << 5) | (rem >> 3) as u16;
            let bits3 = rem & 7;
            if kind == HEARTBEAT {
                return Some(Message::Heartbeat {
                    call,
                    grid: grid_of(num & 0x7FFF),
                    cq: num & 0x8000 != 0,
                    num: bits3,
                });
            }
            let (mut grid, mut cmd, mut report) = (None, None, None);
            if num <= vc::BASE_GRIDS {
                grid = grid_of(num);
            } else if (vc::USER_GRID_START..vc::MAX_GRID).contains(&num) {
                let (c, n) = vc::unpack_cmd((num - vc::USER_GRID_START) as u8);
                if vc::command_name(c as i8).is_some() && c < 128 {
                    cmd = Some(c);
                    if vc::is_snr_command(c as i8) {
                        report = Some(n as i8 - 31);
                    }
                }
            }
            Some(Message::Compound {
                call,
                grid,
                cmd,
                report,
                directed: kind == COMPOUND_DIRECTED,
            })
        }
        DIRECTED => {
            let rem = f.field(64, 8) as u8;
            let from = vc::unpack_callsign(f.field(3, 28) as u32, rem & 0x80 != 0);
            let to = vc::unpack_callsign(f.field(31, 28) as u32, rem & 0x40 != 0);
            let cmd = f.field(59, 5) as u8;
            let extra = rem % 64;
            Some(Message::Directed {
                from,
                to,
                cmd,
                num: (extra != 0).then_some(extra as i8 - 31),
            })
        }
        _ => None,
    }
}

fn jsc_text<R: BlockRead>(
    f: &Frame,
    from: usize,
    to: usize,
    dict: Option<&mut Dict<R>>,
) -> Option<Message> {
    let bit = |i: usize| f.bit(from + i);
    match dict {
        Some(d) => {
            let mut text = Text::new();
            jsc::decompress(d, to - from, bit, &mut text)?;
            if text.is_empty() {
                return None;
            }
            Some(Message::Text { text, jsc: true })
        }
        None => {
            let words = jsc::decode_bits(to - from, bit, jsc::JS8CORE_COUNT, |_, _| true)?;
            (words > 0).then_some(Message::NeedsDict)
        }
    }
}

/// [`unpack`] without a dictionary.
pub fn unpack_nodict(f: &Frame) -> Option<Message> {
    unpack::<&[u8]>(f, None)
}

/// Can the message layer read this frame (JS8Core's `frame_readable`,
/// without the dictionary: JSC frames by their structure)?
pub fn readable(f: &Frame) -> bool {
    unpack_nodict(f).is_some()
}

/// The message as text, ShackBox's way: `CALL: @ALLCALL CQ CQ CQ FN42`,
/// `CALL: @HB HEARTBEAT FN42`, `FROM: TO SNR -08`, a compound call with its
/// grid or command, or the text.
pub fn render<const T: usize>(m: &Message, out: &mut Text<T>) {
    match m {
        Message::Heartbeat {
            call,
            grid,
            cq,
            num,
        } => {
            out.push_bytes(call.as_bytes());
            out.push_str(": ");
            if *cq {
                out.push_str("@ALLCALL ");
                out.push_str(vc::CQ_TYPES[*num as usize % 8]);
            } else {
                out.push_str("@HB HEARTBEAT");
            }
            if let Some(g) = grid {
                out.push(b' ');
                out.push_bytes(g);
            }
        }
        Message::Compound {
            call,
            grid,
            cmd,
            report,
            ..
        } => {
            out.push_bytes(call.as_bytes());
            if let Some(g) = grid {
                out.push(b' ');
                out.push_bytes(g);
            }
            if let Some(name) = cmd.and_then(|c| vc::command_name(c as i8)) {
                out.push_str(name);
            }
            if let Some(r) = report {
                let mut s: Text<8> = Text::new();
                vc::format_snr(*r as i32, &mut s);
                out.push(b' ');
                out.push_bytes(s.as_bytes());
            }
        }
        Message::Directed { from, to, cmd, num } => {
            out.push_bytes(from.as_bytes());
            out.push_str(": ");
            out.push_bytes(to.as_bytes());
            if let Some(name) = vc::command_name(*cmd as i8) {
                out.push_str(name);
            }
            if let Some(n) = num {
                out.push(b' ');
                if vc::is_snr_command(*cmd as i8) {
                    let mut s: Text<8> = Text::new();
                    vc::format_snr(*n as i32, &mut s);
                    out.push_bytes(s.as_bytes());
                } else {
                    out.push_int(*n as i32);
                }
            }
        }
        Message::Text { text, .. } => {
            out.push_bytes(text.as_bytes());
        }
        Message::NeedsDict => {
            out.push_str("[JSC text: dictionary not loaded]");
        }
    }
}

// ---------------------------------------------------------------------------
// Building frames (JS8Core build_message_frames and the packers it uses)
// ---------------------------------------------------------------------------

fn eq_ci(s: &[u8], at: usize, w: &[u8]) -> bool {
    at + w.len() <= s.len()
        && s[at..at + w.len()]
            .iter()
            .zip(w)
            .all(|(a, b)| a.eq_ignore_ascii_case(b))
}

fn skip_space(s: &[u8], mut at: usize) -> usize {
    while at < s.len() && is_space(s[at]) {
        at += 1;
    }
    at
}

fn grid4_at(s: &[u8], at: usize) -> bool {
    at + 4 <= s.len()
        && s[at..at + 2]
            .iter()
            .all(|c| (b'A'..=b'R').contains(&c.to_ascii_uppercase()))
        && s[at + 2].is_ascii_digit()
        && s[at + 3].is_ascii_digit()
}

fn grid_len_at(s: &[u8], at: usize) -> usize {
    if !grid4_at(s, at) {
        return 0;
    }
    if at + 6 <= s.len()
        && s[at + 4..at + 6]
            .iter()
            .all(|c| (b'A'..=b'X').contains(&c.to_ascii_uppercase()))
    {
        return 6;
    }
    4
}

fn is_call_char(c: u8) -> bool {
    c.is_ascii_alphanumeric() || c == b'@' || c == b'/'
}

const PUNCTUATION: [&[u8]; 10] = [
    b"AGN?",
    b"QSL?",
    b"HW CPY?",
    b"MSG TO:",
    b"SNR?",
    b"INFO?",
    b"GRID?",
    b"STATUS?",
    b"QUERY MSGS?",
    b"HEARING?",
];

const WORDS: [&[u8]; 21] = [
    b"STATUS",
    b"HEARING",
    b"QUERY CALL",
    b"QUERY MSGS",
    b"QUERY",
    b"CMD",
    b"MSG",
    b"NACK",
    b"ACK",
    b"73",
    b"YES",
    b"NO",
    b"HEARTBEAT SNR",
    b"SNR",
    b"QSL",
    b"RR",
    b"SK",
    b"FB",
    b"INFO",
    b"GRID",
    b"DIT DIT",
];

/// A command at `pos` (or one space after it): its text (with that space)
/// as a range, and where it ends.
fn match_command(s: &[u8], pos: usize) -> Option<(usize, usize)> {
    let n = s.len();
    let attempt = |at: usize| -> Option<usize> {
        for c in PUNCTUATION {
            if eq_ci(s, at, c) {
                return Some(at + c.len());
            }
        }
        for c in WORDS {
            if eq_ci(s, at, c) {
                let after = at + c.len();
                if after == n || s[after] == b' ' {
                    return Some(after);
                }
            }
        }
        if at < n && matches!(s[at], b'?' | b'>' | b' ') {
            return Some(at + 1);
        }
        None
    };
    if pos < n && is_space(s[pos]) {
        if let Some(end) = attempt(pos + 1) {
            return Some((pos, end));
        }
    }
    attempt(pos).map(|end| (pos, end))
}

/// A packed frame and how much of the text it took.
type Packed = (Frame, usize);

fn compound_frame(call: &[u8], kind: u8, num: u16, bits3: u8) -> Option<Frame> {
    if kind == 4 || kind == DIRECTED {
        return None;
    }
    let p = vc::pack_alphanumeric50(call);
    if p == 0 {
        return None;
    }
    let p11 = ((num & (0x7FF << 5)) >> 5) as u64;
    let p8 = (((num & 0x1F) as u8) << 3) | (bits3 & 7);
    let value = ((kind as u64) << 61) | (p << 11) | p11;
    Some(Frame::from_parts(value, p8, 0))
}

const HB_TYPES: [&[u8]; 11] = [
    b"CQ CQ CQ",
    b"CQ DX",
    b"CQ QRP",
    b"CQ CONTEST",
    b"CQ FIELD",
    b"CQ FD",
    b"CQ CQ",
    b"CQ",
    b"HB ALT",
    b"HB",
    b"HEARTBEAT",
];

/// JS8Core `pack_heartbeat_message`.
pub fn pack_heartbeat(text: &[u8], mycall: &[u8]) -> Option<Packed> {
    let n = text.len();
    let mut pos = skip_space(text, 0);
    if eq_ci(text, pos, b"@ALLCALL") && pos + 8 < n && is_space(text[pos + 8]) {
        pos = skip_space(text, pos + 8);
    } else if eq_ci(text, pos, b"@HB") && pos + 3 < n && is_space(text[pos + 3]) {
        pos = skip_space(text, pos + 3);
    }
    let mut ty: Option<&[u8]> = None;
    for t in HB_TYPES {
        if !eq_ci(text, pos, t) {
            continue;
        }
        let end = pos + t.len();
        if end < n && (text[end].is_ascii_alphanumeric() || text[end] == b'_') {
            continue;
        }
        if t == b"HEARTBEAT" {
            let sp = skip_space(text, end);
            if sp > end && eq_ci(text, sp, b"SNR") {
                continue;
            }
        }
        ty = Some(&text[pos..end]);
        pos = end;
        break;
    }
    let ty = ty?;
    let g = skip_space(text, pos);
    let grid = (g > pos && grid4_at(text, g)).then(|| &text[g..g + 4]);
    if mycall.is_empty() {
        return None;
    }
    let cq = ty.starts_with(b"CQ");
    let mut extra = grid.map_or(vc::MAX_GRID, vc::pack_grid);
    let number = if cq {
        vc::CQ_TYPES
            .iter()
            .position(|c| c.as_bytes() == ty)
            .unwrap_or(0)
    } else {
        // JS8Core's heartbeat kinds are all "HB": "HB" is kind 0.
        0
    } as u8;
    if cq {
        extra |= 1 << 15;
    }
    Some((compound_frame(mycall, HEARTBEAT, extra, number)?, n))
}

/// JS8Core `pack_compound_message` (text starting with a backquote).
pub fn pack_compound(text: &[u8]) -> Option<Packed> {
    let n = text.len();
    let mut pos = skip_space(text, 0);
    if pos >= n || text[pos] != b'`' {
        return None;
    }
    pos += 1;
    let cs = pos;
    while pos < n && is_call_char(text[pos]) {
        pos += 1;
    }
    if pos == cs {
        return None;
    }
    let call = &text[cs..pos];
    let mut grid: &[u8] = b"";
    let gs = skip_space(text, pos);
    if gs > pos {
        let len = grid_len_at(text, gs);
        if len != 0 {
            grid = &text[gs..gs + len];
            pos = gs + len;
        }
    }
    let mut command: &[u8] = b"";
    if let Some((a, end)) = match_command(text, pos) {
        command = &text[a..end];
        pos = end;
    }
    let number_start = pos;
    let mut cur = skip_space(text, pos);
    if cur < n && (text[cur] == b'+' || text[cur] == b'-') {
        cur += 1;
    }
    let digits = cur;
    while cur < n && text[cur].is_ascii_digit() && cur - digits < 3 {
        cur += 1;
    }
    let mut number: &[u8] = b"";
    if cur > digits {
        number = &text[number_start..cur];
        pos = cur;
    }
    if skip_space(text, pos) != n {
        return None;
    }
    let mut kind = COMPOUND;
    let mut extra = vc::MAX_GRID;
    match vc::command_number(command) {
        Some(c) if vc::command_allowed(c) => {
            let num = parse_int(trim_left(number)).map_or(0, vc::pack_num);
            extra = vc::USER_GRID_START + vc::pack_cmd(c as u8, num) as u16;
            kind = COMPOUND_DIRECTED;
        }
        _ => {
            if !grid.is_empty() {
                extra = vc::pack_grid(grid);
            }
        }
    }
    Some((compound_frame(call, kind, extra, 0)?, n))
}

/// C's `stoi` on a prefix: optional space, sign and digits.
fn parse_int(s: &[u8]) -> Option<i32> {
    let s = trim_left(s);
    let (neg, d) = match s.first() {
        Some(b'-') => (true, &s[1..]),
        Some(b'+') => (false, &s[1..]),
        _ => (false, s),
    };
    let k = d.iter().take_while(|c| c.is_ascii_digit()).count();
    if k == 0 {
        return None;
    }
    let mut v: i64 = 0;
    for &c in &d[..k.min(10)] {
        v = v * 10 + (c - b'0') as i64;
    }
    let v = if neg { -v } else { v };
    i32::try_from(v).ok()
}

fn snr_number_end(s: &[u8], mut pos: usize) -> usize {
    let begin = pos;
    if pos < s.len() && is_space(s[pos]) {
        pos += 1;
    }
    if pos < s.len() && (s[pos] == b'+' || s[pos] == b'-') {
        pos += 1;
    }
    if pos + 1 < s.len() && s[pos + 1].is_ascii_digit() {
        let (a, b) = (s[pos], s[pos + 1]);
        if (a == b'3' && (b == b'0' || b == b'1')) || (b'0'..=b'2').contains(&a) {
            return pos + 2;
        }
    }
    if pos < s.len() && s[pos].is_ascii_digit() {
        return pos + 1;
    }
    begin
}

/// A directed frame's parts, as `build_frames` needs them.
struct Directed {
    frame: Frame,
    len: usize,
    to: Text<16>,
    to_compound: bool,
    cmd: Text<16>,
    number: Text<8>,
}

/// JS8Core `pack_directed_message`.
fn pack_directed(text: &[u8], mycall: &[u8]) -> Option<Directed> {
    let n = text.len();
    let mut pos = skip_space(text, 0);
    let cs = pos;
    while pos < n && is_call_char(text[pos]) {
        pos += 1;
    }
    if pos == cs {
        return None;
    }
    let to = &text[cs..pos];
    if pos < n && text[pos] == b':' {
        pos += 1;
    }
    let (ca, cend) = match_command(text, pos)?;
    let command = &text[ca..cend];
    let mut consumed = cend;
    let mut number: &[u8] = b"";
    if command.len() >= 3 && command.ends_with(b"SNR") {
        let end = snr_number_end(text, consumed);
        if end != consumed {
            number = &text[consumed..end];
            consumed = end;
        }
    }
    let from: &[u8] = if vc::is_compound_callsign(mycall) {
        b"<....>"
    } else {
        mycall
    };
    let mut portable_from = false;
    let packed_from = vc::pack_callsign(from, &mut portable_from);
    if to == mycall {
        return None;
    }
    let to_compound = vc::callsign_kind(to)?;
    let allowed = |c: &[u8]| vc::command_number(c).is_some_and(vc::command_allowed);
    if !allowed(command) && !allowed(trim_left(command)) {
        return None;
    }
    let mut portable_to = false;
    let to_name: &[u8] = if to_compound { b"<....>" } else { to };
    let packed_to = vc::pack_callsign(to_name, &mut portable_to);
    if packed_from == 0 || packed_to == 0 {
        return None;
    }
    let mut spaced: Text<20> = Text::new();
    spaced.push(b' ');
    spaced.push_bytes(command);
    let cmd = vc::COMMANDS
        .iter()
        .find(|e| {
            !e.0.is_empty() && (e.0.as_bytes() == command || e.0.as_bytes() == spaced.as_bytes())
        })
        .map_or(0, |e| e.1 as u8);
    let num = parse_int(trim_left(number));
    let packed_number = num.map_or(0, vc::pack_num);
    let extra = ((portable_from as u8) << 7) | ((portable_to as u8) << 6) | packed_number;
    let value = ((DIRECTED as u64) << 61)
        | ((packed_from as u64 & 0x0FFF_FFFF) << 33)
        | ((packed_to as u64 & 0x0FFF_FFFF) << 5)
        | (cmd % 32) as u64;
    Some(Directed {
        frame: Frame::from_parts(value, extra, 0),
        len: consumed,
        to: Text::from(to)?,
        to_compound,
        cmd: Text::from(command)?,
        number: if num.is_some() {
            Text::from(number)?
        } else {
            Text::new()
        },
    })
}

/// Bits of a frame being built.
struct Bits {
    f: Frame,
    n: usize,
}

impl Bits {
    fn new() -> Bits {
        Bits {
            f: Frame::default(),
            n: 0,
        }
    }
    fn push(&mut self, v: u64, len: u32) {
        for i in (0..len).rev() {
            if (v >> i) & 1 != 0 {
                self.f.bits[self.n / 8] |= 1 << (7 - self.n % 8);
            }
            self.n += 1;
        }
    }
    /// JS8Core's padding: a 0, then 1s, to 72 bits.
    fn pad(mut self) -> Frame {
        let mut first = true;
        while self.n < 72 {
            self.push(!first as u64, 1);
            first = false;
        }
        self.f
    }
}

/// JS8Core `pack_huffman_frame` (text already upper case).
fn pack_huffman(text: &[u8]) -> Option<Packed> {
    if text
        .iter()
        .any(|&c| vc::huffman_code(c.to_ascii_uppercase()).is_none())
    {
        return None;
    }
    let mut b = Bits::new();
    b.push(0b10, 2);
    let mut used = 0;
    for &c in text {
        let code = vc::huffman_code(c)?;
        if b.n + code.len() >= 72 {
            break;
        }
        b.push(u64::from_str_radix(code, 2).ok()?, code.len() as u32);
        used += 1;
    }
    Some((b.pad(), used))
}

/// JS8Core `pack_jsc_frame` (prefix 11) and `pack_fast_data_message` (no
/// prefix): as many JSC codes as fit in under 72 bits.
fn pack_jsc<R: BlockRead>(dict: &mut Dict<R>, text: &[u8], prefix: bool) -> Packed {
    let mut up: Text<LINE_MAX> = Text::new();
    for &c in text {
        up.push(c.to_ascii_uppercase());
    }
    let mut b = Bits::new();
    if prefix {
        b.push(0b11, 2);
    }
    let mut used = 0;
    jsc::compress(dict, up.as_bytes(), |code, chars| {
        if b.n + (code.len as usize) < 72 {
            b.push(code.bits, code.len);
            used += chars;
            true
        } else {
            false
        }
    });
    (b.pad(), used)
}

/// JS8Core `pack_data_message`: the Huffman or JSC frame, whichever takes
/// more text (JSC on a tie). Huffman only without a dictionary.
fn pack_data<R: BlockRead>(text: &[u8], dict: Option<&mut Dict<R>>) -> Option<Packed> {
    let mut up: Text<LINE_MAX> = Text::new();
    for &c in text {
        up.push(c.to_ascii_uppercase());
    }
    let h = pack_huffman(up.as_bytes());
    let hn = h.map_or(0, |p| p.1);
    match dict {
        Some(d) => {
            let j = pack_jsc(d, text, true);
            if hn > j.1 {
                h
            } else {
                Some(j)
            }
        }
        None => h,
    }
}

fn find(s: &[u8], p: &[u8]) -> bool {
    crate::text::contains(s, p)
}

/// What to send, for [`build_frames`].
#[derive(Clone, Copy, Debug)]
pub struct Outgoing<'a> {
    /// The sending station and its grid.
    pub mycall: &'a [u8],
    pub mygrid: &'a [u8],
    /// The station the text goes to (empty: none).
    pub selected: &'a [u8],
    pub text: &'a [u8],
    /// Put `mycall:` in front of plain text.
    pub force_identify: bool,
    /// Send the text as data only.
    pub force_data: bool,
    pub sub: crate::Submode,
}

/// The frames of a message to send (JS8Core `build_message_frames`).
/// Writes the frames to `out` (types: first, last, fast) and returns
/// how many; `None` if the text cannot be sent (no encoder takes it, too
/// long for `out` or [`LINE_MAX`], or it needs the JSC dictionary).
pub fn build_frames<R: BlockRead>(
    msg: &Outgoing,
    mut dict: Option<&mut Dict<R>>,
    out: &mut [Frame],
) -> Option<usize> {
    let Outgoing {
        mycall,
        mygrid,
        selected,
        text,
        mut force_identify,
        force_data,
        sub,
    } = *msg;
    let compound_caller = vc::is_compound_callsign(mycall);
    let mut line: Text<LINE_MAX> = Text::from(text)?;
    let mut n_out = 0usize;
    let mut has_directed = false;
    let mut has_data = force_data;
    if force_data {
        force_identify = false;
    }
    {
        let l = line.as_bytes();
        let prefixed = l.len() > mycall.len()
            && starts_with(l, mycall)
            && (l[mycall.len()] == b':' || l[mycall.len()] == b' ');
        if prefixed {
            let rest: Text<LINE_MAX> = Text::from(trim_left(&l[mycall.len() + 1..]))?;
            line = rest;
        }
    }
    if !selected.is_empty()
        && !starts_with(line.as_bytes(), selected)
        && !starts_with(line.as_bytes(), b"`")
        && !force_data
    {
        let l = line.as_bytes();
        let starts_base =
            starts_with(l, b"@ALLCALL") || starts_with(l, b"CQ") || starts_with(l, b"HB");
        let sep = l
            .iter()
            .position(|&c| c == b' ' || c == b':')
            .unwrap_or(l.len());
        let tok = &l[..sep];
        let starts_call = vc::callsign_kind(tok).is_some() && tok.len() > 3;
        if !starts_base && !starts_call {
            let space = !starts_with(l, b" ");
            if space && !line.prepend(b" ") {
                return None;
            }
            if !line.prepend(selected) {
                return None;
            }
        }
    }
    let mut push = |f: Frame, n_out: &mut usize| -> bool {
        if *n_out == out.len() {
            return false;
        }
        out[*n_out] = f;
        *n_out += 1;
        true
    };
    while !line.is_empty() {
        let beacon = pack_heartbeat(line.as_bytes(), mycall);
        let compound = pack_compound(line.as_bytes());
        let directed = pack_directed(line.as_bytes(), mycall);
        if force_identify
            && n_out == 0
            && selected.is_empty()
            && directed.is_none()
            && beacon.is_none()
            && compound.is_none()
            && !find(line.as_bytes(), mycall)
        {
            let mut p: Text<24> = Text::new();
            p.push_bytes(mycall);
            p.push_str(": ");
            if !line.prepend(p.as_bytes()) {
                return None;
            }
        }
        let fast = sub.fast_data();
        let data = if fast {
            dict.as_deref_mut()
                .map(|d| pack_jsc(d, line.as_bytes(), false))
        } else {
            pack_data(line.as_bytes(), dict.as_deref_mut())
        };
        let data = data.filter(|d| d.1 > 0);
        let free = !has_directed && !has_data;
        if let (true, Some((f, len))) = (free, beacon) {
            if !push(f, &mut n_out) {
                return None;
            }
            line.drop_front(len);
        } else if let (true, Some(d)) = (free, directed.as_ref()) {
            has_directed = true;
            let mut standard = true;
            if compound_caller || d.to_compound {
                let mut id: Text<40> = Text::new();
                id.push(b'`');
                id.push_bytes(mycall);
                id.push(b' ');
                id.push_bytes(mygrid);
                if let Some((f, _)) = pack_compound(id.as_bytes()) {
                    if !push(f, &mut n_out) {
                        return None;
                    }
                }
                let mut cm: Text<48> = Text::new();
                cm.push(b'`');
                cm.push_bytes(d.to.as_bytes());
                cm.push_bytes(d.cmd.as_bytes());
                cm.push_bytes(d.number.as_bytes());
                if let Some((f, _)) = pack_compound(cm.as_bytes()) {
                    if !push(f, &mut n_out) {
                        return None;
                    }
                    standard = false;
                }
            }
            if standard && !push(d.frame, &mut n_out) {
                return None;
            }
            line.drop_front(d.len);
            let num = vc::command_number(d.cmd.as_bytes());
            let buffered = num.is_some_and(vc::command_buffered)
                || (d.cmd.as_bytes().contains(&b' ') && num.is_some_and(vc::command_allowed));
            if buffered && !line.is_empty() {
                let t: Text<LINE_MAX> = Text::from(trim_left(line.as_bytes()))?;
                line = t;
                let mut to_up: Text<16> = Text::new();
                for &c in d.to.as_bytes() {
                    to_up.push(c.to_ascii_uppercase());
                }
                let aprs = to_up.as_bytes() == b"@APRSIS"
                    && (d.cmd.as_bytes() == b" MSG" || d.cmd.as_bytes() == b" MSG TO:");
                let bits = if aprs {
                    0
                } else {
                    num.map_or(0, vc::command_checksum_bits)
                };
                if bits == 16 {
                    let c = vc::checksum16(line.as_bytes());
                    if !(line.push(b' ') && line.push_bytes(&c)) {
                        return None;
                    }
                }
            }
        } else if let (true, Some((f, len))) = (free, compound) {
            if !push(f, &mut n_out) {
                return None;
            }
            line.drop_front(len);
        } else if let Some((mut f, len)) = data {
            has_data = true;
            if fast {
                f.kind = FAST;
            }
            if !push(f, &mut n_out) {
                return None;
            }
            line.drop_front(len);
        } else {
            return None;
        }
    }
    if n_out > 0 {
        out[0].kind |= FIRST;
        out[n_out - 1].kind |= LAST;
    }
    Some(n_out)
}
