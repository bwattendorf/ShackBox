//! APRS message inbox and outbox: a fixed-size state machine with retries,
//! acknowledgements, rejections, reply-acks, duplicate suppression and
//! bulletins.
//!
//! Nothing here transmits. [`MsgBox::tick`] *returns* the next info field
//! that is due; the firmware wraps it in a UI frame and asks its transmit
//! guard (`tx_guard`) whether it may go out, then reports back with
//! [`MsgBox::sent`] or [`MsgBox::refused`]. A refused frame is tried again
//! later and is not counted as a try. A frame that is neither reported
//! sent nor refused stays due and comes back from the next `tick`.
//!
//! Sizes are fixed: [`INBOX`] messages in, [`OUTBOX`] messages, bulletins
//! and announcements out, [`BOARD`] bulletins heard, [`SEEN`] remembered
//! messages for duplicate suppression and [`ACKQ`] acks waiting to go.
//! Times are milliseconds on a free-running `u32` clock; it may wrap (all
//! comparisons are by wrapping difference), but `tick` must be called at
//! least once every 24 days for the expiry of old entries to work.
//!
//! The protocol rules come from APRS 1.0.1 chapters 13 and 14 and the
//! APRS 1.1 reply-ack document (see [`crate::msg`]). Where the spec gives
//! no number (retry intervals, dedup window, repeat rates), the choice is
//! documented on [`Config`].

use crate::msg::{self, BuildError, Id, Kind, Reply, INFO_MAX, TEXT_MAX};
use core::mem::MaybeUninit;

/// Messages kept in the inbox.
pub const INBOX: usize = 16;
/// Messages, bulletins and announcements in the outbox.
pub const OUTBOX: usize = 8;
/// Bulletins, announcements and NWS bulletins heard.
pub const BOARD: usize = 8;
/// Received messages remembered for duplicate suppression.
pub const SEEN: usize = 32;
/// Acks (or rejs) waiting to be sent.
pub const ACKQ: usize = 8;

/// The addressees that make a message a group message: read, never
/// acknowledged (spec 1.0.1 chapter 14, message groups).
const GROUPS: [&[u8]; 3] = [b"ALL", b"QST", b"CQ"];

/// One fixed slot of a table. An empty slot is all zero bytes, so a
/// `static` [`MsgBox`] built by [`MsgBox::new`] goes into `.bss`, not
/// `.data` (no 5 KB copy in the firmware image). `Option<T>` could not do
/// this: its `None` is a non-zero niche value for these types.
#[derive(Clone, Copy)]
struct Slot<T: Copy> {
    used: bool,
    v: MaybeUninit<T>,
}

impl<T: Copy> Slot<T> {
    const EMPTY: Self = Slot {
        used: false,
        v: MaybeUninit::zeroed(),
    };

    fn get(&self) -> Option<&T> {
        if self.used {
            // SAFETY: `used` is only set by `put`, which wrote a T.
            Some(unsafe { self.v.assume_init_ref() })
        } else {
            None
        }
    }

    fn get_mut(&mut self) -> Option<&mut T> {
        if self.used {
            // SAFETY: as in `get`.
            Some(unsafe { self.v.assume_init_mut() })
        } else {
            None
        }
    }

    fn put(&mut self, v: T) {
        self.v = MaybeUninit::new(v);
        self.used = true;
    }

    fn clear(&mut self) {
        self.used = false;
    }

    fn is_free(&self) -> bool {
        !self.used
    }
}

/// Has `at` come (wrapping clock)?
fn due(now: u32, at: u32) -> bool {
    (now.wrapping_sub(at) as i32) >= 0
}

/// A station's callsign or an addressee, upper case, without padding, 1
/// to 9 printable characters (a trailing `-0` is dropped: SSID 0 is no
/// SSID).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Call {
    b: [u8; 9],
    n: u8,
}

impl Call {
    const EMPTY: Call = Call { b: [0; 9], n: 0 };

    pub fn new(s: &[u8]) -> Option<Call> {
        let s = s.strip_suffix(b"-0").unwrap_or(s);
        if s.is_empty() || s.len() > 9 || s.iter().any(|&c| !(0x21..0x7F).contains(&c) || c == b':')
        {
            return None;
        }
        let mut c = Call::EMPTY;
        for (d, &x) in c.b.iter_mut().zip(s) {
            *d = x.to_ascii_uppercase();
        }
        c.n = s.len() as u8;
        Some(c)
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.b.get(..self.n as usize).unwrap_or(&[])
    }
}

/// Up to 67 bytes of text.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Text {
    b: [u8; TEXT_MAX],
    n: u8,
}

impl Text {
    const EMPTY: Text = Text {
        b: [0; TEXT_MAX],
        n: 0,
    };

    /// Keeps the first 67 bytes of `s` (received text can be longer than
    /// the spec allows; it is cut, not refused).
    fn new(s: &[u8]) -> Text {
        let mut t = Text::EMPTY;
        let n = s.len().min(TEXT_MAX);
        for (d, &x) in t.b.iter_mut().zip(s.iter().take(n)) {
            *d = x;
        }
        t.n = n as u8;
        t
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.b.get(..self.n as usize).unwrap_or(&[])
    }
}

/// Timing choices. The spec says a numbered message is repeated until it
/// is acknowledged, cancelled or times out, without numbers; chapter 2
/// describes the "decay" pattern (send, then wait n seconds, doubling n
/// each time up to a ceiling), and chapter 14 that acks to duplicates
/// should be at least 30 s apart because digipeaters drop a copy of the
/// same frame heard within 30 s. Our defaults follow from that:
///
/// - a message is retried 30 s after the first send, then 60, 120, 240
///   and 480 s, then every 480 s (8 min, the cap), and is given up 480 s
///   after its 7th send: about 31 minutes in all. Never under 30 s
///   (a retry sooner would be dropped by the digipeaters anyway).
/// - received messages are remembered for duplicate suppression for 1
///   hour, longer than the sender's whole retry span, so every retry of
///   one message is shown once. After the window (the spec says nothing
///   about it) the same number from the same station counts as a new
///   message, since numbers are reused when they wrap.
/// - acks to the copies of one message go out at least 30 s apart.
/// - a refused transmission is tried again 15 s later.
/// - bulletins (`BLN0`..`BLN9`, "a few times an hour for a few hours"):
///   every 20 minutes, 12 times (4 hours). Announcements (`BLNA`..`BLNZ`,
///   "much less often, perhaps over several days"): every 4 hours, 12
///   times (2 days).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Config {
    pub retry_first_ms: u32,
    pub retry_cap_ms: u32,
    /// Sends before giving up (1..=20).
    pub max_tries: u8,
    pub refused_retry_ms: u32,
    pub dedup_window_ms: u32,
    pub ack_spacing_ms: u32,
    pub bulletin_period_ms: u32,
    pub bulletin_sends: u8,
    pub announce_period_ms: u32,
    pub announce_sends: u8,
    /// Use the reply-ack form `{MM}` / `{MM}AA` on our messages.
    pub reply_acks: bool,
}

impl Config {
    pub const DEFAULT: Config = Config {
        retry_first_ms: 30_000,
        retry_cap_ms: 480_000,
        max_tries: 7,
        refused_retry_ms: 15_000,
        dedup_window_ms: 3_600_000,
        ack_spacing_ms: 30_000,
        bulletin_period_ms: 1_200_000,
        bulletin_sends: 12,
        announce_period_ms: 14_400_000,
        announce_sends: 12,
        reply_acks: true,
    };

    /// Within the limits [`MsgBox::set_config`] accepts? Retries and ack
    /// spacing at least 30 s (the digipeaters' duplicate window), the cap
    /// at most an hour, at most 20 tries, a refused retry 1 s..10 min, a
    /// dedup window from the whole retry span (so retries are never shown
    /// twice) to 24 hours, bulletins at least 10 minutes apart and up to
    /// 7 days of repeats.
    pub fn valid(&self) -> bool {
        let span = self.retry_span_ms();
        (30_000..=3_600_000).contains(&self.retry_first_ms)
            && (self.retry_first_ms..=3_600_000).contains(&self.retry_cap_ms)
            && (1..=20).contains(&self.max_tries)
            && (1_000..=600_000).contains(&self.refused_retry_ms)
            && span.is_some_and(|s| s as u64 <= self.dedup_window_ms as u64)
            && self.dedup_window_ms <= 86_400_000
            && (30_000..=600_000).contains(&self.ack_spacing_ms)
            && (600_000..=86_400_000).contains(&self.bulletin_period_ms)
            && (600_000..=86_400_000).contains(&self.announce_period_ms)
            && (1..=100).contains(&self.bulletin_sends)
            && (1..=100).contains(&self.announce_sends)
            && self.bulletin_period_ms as u64 * self.bulletin_sends as u64 <= 604_800_000
            && self.announce_period_ms as u64 * self.announce_sends as u64 <= 604_800_000
    }

    /// The wait after the `k`-th send (k from 1): the first interval
    /// doubled each time, never above the cap.
    pub fn retry_after_ms(&self, k: u8) -> u32 {
        let shift = u32::from(k.saturating_sub(1)).min(31);
        let v = (self.retry_first_ms as u64) << shift;
        v.min(self.retry_cap_ms as u64) as u32
    }

    /// From the first send to giving up.
    pub fn retry_span_ms(&self) -> Option<u32> {
        (1..=self.max_tries).try_fold(0u32, |a, k| a.checked_add(self.retry_after_ms(k)))
    }
}

impl Config {
    const ZERO: Config = Config {
        retry_first_ms: 0,
        retry_cap_ms: 0,
        max_tries: 0,
        refused_retry_ms: 0,
        dedup_window_ms: 0,
        ack_spacing_ms: 0,
        bulletin_period_ms: 0,
        bulletin_sends: 0,
        announce_period_ms: 0,
        announce_sends: 0,
        reply_acks: false,
    };
}

impl Default for Config {
    fn default() -> Self {
        Config::DEFAULT
    }
}

/// What an outbox entry is.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum OutKind {
    /// A numbered message to `to`.
    Message,
    /// `BLN<line><group>`; `group` padded with zeros, `glen` long.
    Bulletin { line: u8, group: [u8; 5], glen: u8 },
    /// `BLN<letter>`.
    Announcement { letter: u8 },
}

/// Where an outbox entry is.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum OutState {
    /// Not sent yet.
    Queued,
    /// Sent at least once: a message waiting for its ack, a bulletin
    /// still repeating.
    Waiting,
    /// The other station acknowledged it (an ack or a reply-ack).
    Acked,
    /// The other station refused it (`rej`).
    Rejected,
    /// No ack after the last try.
    GaveUp,
    /// The operator cancelled it.
    Cancelled,
    /// A bulletin or announcement sent its last repeat.
    Done,
}

impl OutState {
    fn active(self) -> bool {
        matches!(self, OutState::Queued | OutState::Waiting)
    }
}

/// An outbox entry, as the screens see it.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct OutMsg {
    pub kind: OutKind,
    /// The addressee (`BLN...` for bulletins).
    pub to: Call,
    pub text: Text,
    /// The message number (messages only).
    pub id: Id,
    pub state: OutState,
    /// Sends so far.
    pub tries: u8,
    gen: u16,
    next_at: u32,
    seq: u32,
}

/// A message in the inbox.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct InMsg {
    pub from: Call,
    pub text: Text,
    pub id: Option<Id>,
    /// Sent to ALL, QST or CQ rather than to us.
    pub group: bool,
    pub unread: bool,
    /// When it arrived.
    pub at: u32,
    seq: u32,
}

/// What a board entry is.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum PostKind {
    Bulletin,
    GroupBulletin,
    Announcement,
    Nws,
}

/// A bulletin, announcement or NWS bulletin heard.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Post {
    pub from: Call,
    /// The whole addressee (`BLN3`, `BLN4WX`, `BLNQ`, `NWS-WARN`).
    pub tag: Call,
    pub kind: PostKind,
    pub text: Text,
    pub unread: bool,
    /// Last heard.
    pub at: u32,
    seq: u32,
}

#[derive(Clone, Copy)]
struct Seen {
    from: Call,
    /// FNV-1a of the number, or of the text when unnumbered.
    key: u32,
    id: Option<Id>,
    reply: Reply,
    at: u32,
    last_ack: Option<u32>,
    rej: bool,
}

#[derive(Clone, Copy)]
struct AckSlot {
    to: Call,
    id: Id,
    reply: Reply,
    rej: bool,
    not_before: u32,
    gen: u16,
    seq: u32,
}

/// Names one frame handed out by [`MsgBox::tick`], for [`MsgBox::sent`]
/// and [`MsgBox::refused`]. A token goes stale when its entry changes (an
/// ack arrives meanwhile); reporting a stale token does nothing.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Token(pub u32);

const OUT_BASE: u32 = 0x40;

impl Token {
    fn new(code: u32, gen: u16) -> Token {
        Token(u32::from(gen) << 8 | code)
    }
    fn code(self) -> u32 {
        self.0 & 0xFF
    }
    fn gen(self) -> u16 {
        (self.0 >> 8) as u16
    }
}

/// An info field ready to go, and its token.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Frame {
    pub info: [u8; INFO_MAX],
    pub len: usize,
    pub token: Token,
}

impl Frame {
    pub fn bytes(&self) -> &[u8] {
        self.info.get(..self.len).unwrap_or(&[])
    }
}

/// What [`MsgBox::receive`] made of a packet.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Rx {
    /// Not an APRS message field, a bad source, or our own packet heard
    /// back through a digipeater.
    Ignored,
    /// A message or ack for someone else.
    NotForUs,
    /// A new message, now in inbox slot `slot` (an ack is queued if it
    /// was numbered and addressed to us).
    New { slot: usize },
    /// A copy of a message already in the inbox: not shown again; a
    /// numbered one is acknowledged again (at least 30 s after the last).
    Duplicate,
    /// The inbox is full of unread messages: a numbered message to us is
    /// refused with a `rej`; others are dropped.
    Refused,
    /// Our outbox message in `slot` was acknowledged.
    Acked { slot: usize },
    /// Our outbox message in `slot` was refused.
    Rejected { slot: usize },
    /// An ack or rej for nothing we have (or already settled).
    StaleAck,
    /// A bulletin, announcement or NWS bulletin, new or changed, in board
    /// slot `slot`.
    Post { slot: usize },
    /// A repeat of a bulletin we already show.
    PostRepeat,
    /// A telemetry definition message (PARM/UNIT/EQNS/BITS): not for
    /// display.
    Telemetry,
}

/// Why [`MsgBox::send`] and friends refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum SendError {
    Build(BuildError),
    /// Every outbox slot is still busy.
    Full,
}

/// The whole message store: 5204 bytes on the Cortex-A9, all zero when
/// new (a static of it goes into `.bss`); see `size_of` in the tests.
pub struct MsgBox {
    me: Call,
    /// Zero until `set_config`; [`Config::DEFAULT`] applies meanwhile (a
    /// zero start keeps the static in `.bss`).
    cfg: Config,
    cfg_set: bool,
    out: [Slot<OutMsg>; OUTBOX],
    inbox: [Slot<InMsg>; INBOX],
    board: [Slot<Post>; BOARD],
    seen: [Slot<Seen>; SEEN],
    acks: [Slot<AckSlot>; ACKQ],
    /// Last message number given out, 1..=1295 (two base-36 characters).
    num: u16,
    seq: u32,
    gen: u16,
}

fn fnv(s: &[u8]) -> u32 {
    s.iter().fold(0x811C_9DC5u32, |h, &c| {
        (h ^ u32::from(c)).wrapping_mul(0x0100_0193)
    })
}

/// Two base-36 characters for 1..=1295 ("01".."ZZ").
fn num_id(n: u16) -> Option<Id> {
    const D: &[u8; 36] = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    let hi = D.get(usize::from(n / 36))?;
    let lo = D.get(usize::from(n % 36))?;
    Id::new(&[*hi, *lo])
}

/// The highest message number we give out.
pub const NUM_MAX: u16 = 36 * 36 - 1;

impl MsgBox {
    /// An empty box for station `me` (set with [`MsgBox::set_call`]).
    pub const fn new() -> MsgBox {
        MsgBox {
            me: Call::EMPTY,
            cfg: Config::ZERO,
            cfg_set: false,
            out: [Slot::EMPTY; OUTBOX],
            inbox: [Slot::EMPTY; INBOX],
            board: [Slot::EMPTY; BOARD],
            seen: [Slot::EMPTY; SEEN],
            acks: [Slot::EMPTY; ACKQ],
            num: 0,
            seq: 0,
            gen: 0,
        }
    }

    /// Our callsign (`"W1BAW-9"`). False (nothing changed) if it is not 1
    /// to 9 printable characters.
    pub fn set_call(&mut self, call: &[u8]) -> bool {
        match Call::new(call) {
            Some(c) => {
                self.me = c;
                true
            }
            None => false,
        }
    }

    pub fn call(&self) -> &Call {
        &self.me
    }

    pub fn config(&self) -> &Config {
        if self.cfg_set {
            &self.cfg
        } else {
            &Config::DEFAULT
        }
    }

    /// Change the timing. Refused (false, nothing changed) outside the
    /// limits of [`Config::valid`].
    pub fn set_config(&mut self, cfg: Config) -> bool {
        if cfg.valid() {
            self.cfg = cfg;
            self.cfg_set = true;
            true
        } else {
            false
        }
    }

    /// Where the next message number starts counting (after a restart,
    /// from the card, so numbers are not reused at once). 1..=1295.
    pub fn set_next_number(&mut self, n: u16) -> bool {
        if (1..=NUM_MAX).contains(&n) {
            self.num = n - 1;
            true
        } else {
            false
        }
    }

    /// The last number given out (0 for none yet).
    pub fn last_number(&self) -> u16 {
        self.num
    }

    fn next_seq(&mut self) -> u32 {
        self.seq = self.seq.wrapping_add(1);
        self.seq
    }

    fn next_gen(&mut self) -> u16 {
        self.gen = self.gen.wrapping_add(1);
        self.gen
    }

    /// A number not used by any outbox entry, counting 1..=1295 and
    /// wrapping to 1.
    fn alloc_number(&mut self) -> Option<Id> {
        for _ in 0..NUM_MAX {
            self.num = if self.num >= NUM_MAX { 1 } else { self.num + 1 };
            let id = num_id(self.num)?;
            let used = self
                .out
                .iter()
                .filter_map(Slot::get)
                .any(|o| o.kind == OutKind::Message && o.id == id);
            if !used {
                return Some(id);
            }
        }
        None
    }

    /// A free outbox slot, or the oldest finished one.
    fn out_slot(&self) -> Option<usize> {
        if let Some(i) = self.out.iter().position(Slot::is_free) {
            return Some(i);
        }
        self.out
            .iter()
            .enumerate()
            .filter_map(|(i, o)| o.get().map(|o| (i, o)))
            .filter(|(_, o)| !o.state.active())
            .min_by_key(|(_, o)| o.seq)
            .map(|(i, _)| i)
    }

    fn put_out(
        &mut self,
        kind: OutKind,
        to: Call,
        text: &[u8],
        id: Id,
        now: u32,
    ) -> Result<usize, SendError> {
        let slot = self.out_slot().ok_or(SendError::Full)?;
        let gen = self.next_gen();
        let seq = self.next_seq();
        let e = self.out.get_mut(slot).ok_or(SendError::Full)?;
        e.put(OutMsg {
            kind,
            to,
            text: Text::new(text),
            id,
            state: OutState::Queued,
            tries: 0,
            gen,
            next_at: now,
            seq,
        });
        Ok(slot)
    }

    /// Queue a numbered message to `to`. Returns its outbox slot. Nothing
    /// is sent here: it comes out of [`MsgBox::tick`].
    pub fn send(&mut self, to: &[u8], text: &[u8], now: u32) -> Result<usize, SendError> {
        let mut scratch = [0u8; INFO_MAX];
        let probe = Id::new(b"ZZZZZ").ok_or(SendError::Full)?;
        msg::build_message(to, text, Some(&probe), Reply::Ack(probe), &mut scratch)
            .map_err(SendError::Build)?;
        let to = Call::new(to).ok_or(SendError::Build(BuildError::Addressee))?;
        self.out_slot().ok_or(SendError::Full)?;
        let id = self.alloc_number().ok_or(SendError::Full)?;
        self.put_out(OutKind::Message, to, text, id, now)
    }

    /// Queue a bulletin (`line` '0'..='9', `group` empty or up to 5
    /// letters/digits). Repeated on the bulletin schedule, never acked.
    pub fn bulletin(
        &mut self,
        line: u8,
        group: &[u8],
        text: &[u8],
        now: u32,
    ) -> Result<usize, SendError> {
        let mut scratch = [0u8; INFO_MAX];
        let n = msg::build_bulletin(line, group, text, &mut scratch).map_err(SendError::Build)?;
        let to = scratch
            .get(1..10)
            .map(|a| {
                let k = a.iter().rposition(|&c| c != b' ').map_or(0, |i| i + 1);
                a.get(..k).unwrap_or(&[])
            })
            .and_then(Call::new)
            .ok_or(SendError::Build(BuildError::Bulletin))?;
        let _ = n; // only the checks were wanted
        let mut g = [0u8; 5];
        for (d, &c) in g.iter_mut().zip(group) {
            *d = c.to_ascii_uppercase();
        }
        let kind = OutKind::Bulletin {
            line,
            group: g,
            glen: group.len() as u8,
        };
        self.put_out(kind, to, text, Id::default(), now)
    }

    /// Queue an announcement (`letter` 'A'..='Z'), repeated on the
    /// announcement schedule, never acked.
    pub fn announce(&mut self, letter: u8, text: &[u8], now: u32) -> Result<usize, SendError> {
        let mut scratch = [0u8; INFO_MAX];
        msg::build_announcement(letter, text, &mut scratch).map_err(SendError::Build)?;
        let to =
            Call::new(&[b'B', b'L', b'N', letter]).ok_or(SendError::Build(BuildError::Bulletin))?;
        self.put_out(
            OutKind::Announcement { letter },
            to,
            text,
            Id::default(),
            now,
        )
    }

    /// Stop retrying or repeating outbox entry `slot`.
    pub fn cancel(&mut self, slot: usize) -> bool {
        match self.out.get_mut(slot).and_then(Slot::get_mut) {
            Some(o) if o.state.active() => {
                o.state = OutState::Cancelled;
                true
            }
            _ => false,
        }
    }

    /// Forget outbox entry `slot` (any state).
    pub fn out_delete(&mut self, slot: usize) -> bool {
        match self.out.get_mut(slot) {
            Some(e) if e.used => {
                e.clear();
                true
            }
            _ => false,
        }
    }

    pub fn out_get(&self, slot: usize) -> Option<&OutMsg> {
        self.out.get(slot)?.get()
    }

    pub fn in_get(&self, slot: usize) -> Option<&InMsg> {
        self.inbox.get(slot)?.get()
    }

    pub fn post_get(&self, slot: usize) -> Option<&Post> {
        self.board.get(slot)?.get()
    }

    /// Inbox slots, newest first: the `n`-th (0 = newest).
    pub fn in_newest(&self, n: usize) -> Option<usize> {
        let mut v: [(u32, usize); INBOX] = [(0, usize::MAX); INBOX];
        let mut k = 0;
        for (i, m) in self.inbox.iter().enumerate() {
            if let (Some(m), Some(d)) = (m.get(), v.get_mut(k)) {
                *d = (m.seq, i);
                k += 1;
            }
        }
        let v = v.get_mut(..k)?;
        v.sort_unstable_by_key(|a| core::cmp::Reverse(a.0));
        v.get(n).map(|x| x.1)
    }

    pub fn in_count(&self) -> usize {
        self.inbox.iter().filter_map(Slot::get).count()
    }

    pub fn unread_count(&self) -> usize {
        self.inbox
            .iter()
            .filter_map(Slot::get)
            .filter(|m| m.unread)
            .count()
    }

    pub fn mark_read(&mut self, slot: usize) -> bool {
        match self.inbox.get_mut(slot).and_then(Slot::get_mut) {
            Some(m) => {
                m.unread = false;
                true
            }
            _ => false,
        }
    }

    pub fn in_delete(&mut self, slot: usize) -> bool {
        match self.inbox.get_mut(slot) {
            Some(e) if e.used => {
                e.clear();
                true
            }
            _ => false,
        }
    }

    pub fn post_read(&mut self, slot: usize) -> bool {
        match self.board.get_mut(slot).and_then(Slot::get_mut) {
            Some(p) => {
                p.unread = false;
                true
            }
            _ => false,
        }
    }

    pub fn post_delete(&mut self, slot: usize) -> bool {
        match self.board.get_mut(slot) {
            Some(e) if e.used => {
                e.clear();
                true
            }
            _ => false,
        }
    }

    /// Acks or rejs waiting to go.
    pub fn acks_pending(&self) -> usize {
        self.acks.iter().filter_map(Slot::get).count()
    }

    // ---- receiving --------------------------------------------------------

    /// A packet heard: `src` is the sender's callsign (`"N0CALL-7"`),
    /// `info` the APRS info field. Never panics, whatever the bytes.
    pub fn receive(&mut self, src: &[u8], info: &[u8], now: u32) -> Rx {
        self.expire(now);
        let Some(from) = Call::new(src) else {
            return Rx::Ignored;
        };
        if from == self.me || self.me.n == 0 {
            return Rx::Ignored;
        }
        let Some(m) = msg::parse(info) else {
            return Rx::Ignored;
        };
        let to = Call::new(m.addressee);
        let for_me = to == Some(self.me);
        match m.kind {
            Kind::Telemetry { .. } => Rx::Telemetry,
            Kind::Bulletin { group, text, .. } => {
                let kind = if group.is_empty() {
                    PostKind::Bulletin
                } else {
                    PostKind::GroupBulletin
                };
                self.post(from, m.addressee, kind, text, now)
            }
            Kind::Announcement { text, .. } => {
                self.post(from, m.addressee, PostKind::Announcement, text, now)
            }
            Kind::Nws { text, .. } => self.post(from, m.addressee, PostKind::Nws, text, now),
            // An ack echoes the number field it answers, so in `ackMM}AA`
            // the AA is the acker's own number (a reply-ack we sent it),
            // not one of ours: only MM is matched (replyacks.txt).
            Kind::Ack { id, .. } | Kind::Rej { id, .. } if for_me => {
                self.settle(from, id, matches!(m.kind, Kind::Rej { .. }))
            }
            Kind::Ack { .. } | Kind::Rej { .. } => Rx::NotForUs,
            Kind::Message { text, id, reply } => {
                let group = to.is_some_and(|t| GROUPS.contains(&t.as_bytes()));
                if !for_me && !group {
                    return Rx::NotForUs;
                }
                if for_me {
                    if let Reply::Ack(aa) = reply {
                        let _ = self.settle(from, aa, false);
                    }
                }
                self.incoming(from, text, id, reply, group, now)
            }
        }
    }

    /// An ack (or rej) from `from` for our message `id`.
    fn settle(&mut self, from: Call, id: Id, rej: bool) -> Rx {
        // The active entry first; a late ack can also settle one we gave
        // up on (the message did arrive).
        let mut best: Option<(usize, bool)> = None;
        for (i, o) in self.out.iter().enumerate() {
            if let Some(o) = o.get() {
                if o.kind == OutKind::Message && o.to == from && o.id == id {
                    let open = o.state.active() || o.state == OutState::GaveUp;
                    if open && best.is_none_or(|(_, act)| !act && o.state.active()) {
                        best = Some((i, o.state.active()));
                    }
                }
            }
        }
        let Some((slot, _)) = best else {
            return Rx::StaleAck;
        };
        match self.out.get_mut(slot).and_then(Slot::get_mut) {
            Some(o) => {
                o.state = if rej {
                    OutState::Rejected
                } else {
                    OutState::Acked
                };
                if rej {
                    Rx::Rejected { slot }
                } else {
                    Rx::Acked { slot }
                }
            }
            _ => Rx::StaleAck,
        }
    }

    fn find_seen(&self, from: Call, key: u32, id: Option<Id>) -> Option<usize> {
        self.seen.iter().position(|s| {
            s.get()
                .is_some_and(|s| s.from == from && s.key == key && s.id == id)
        })
    }

    fn incoming(
        &mut self,
        from: Call,
        text: &[u8],
        id: Option<Id>,
        reply: Reply,
        group: bool,
        now: u32,
    ) -> Rx {
        let key = match &id {
            Some(i) => fnv(i.as_bytes()),
            None => fnv(text),
        };
        let numbered_to_me = id.is_some() && !group;
        if let Some(si) = self.find_seen(from, key, id) {
            // A copy within the window: shown once, acked (or rejected)
            // again, spaced.
            if let (true, Some(s), Some(i)) = (
                numbered_to_me,
                self.seen.get(si).and_then(Slot::get).copied(),
                id,
            ) {
                self.queue_ack(from, i, reply, s.rej, s.last_ack, now);
            }
            return Rx::Duplicate;
        }
        // Room in the inbox: a free slot, else drop the oldest read one.
        let slot = self.inbox.iter().position(Slot::is_free).or_else(|| {
            self.inbox
                .iter()
                .enumerate()
                .filter_map(|(i, m)| m.get().map(|m| (i, m)))
                .filter(|(_, m)| !m.unread)
                .min_by_key(|(_, m)| m.seq)
                .map(|(i, _)| i)
        });
        let rej = slot.is_none();
        if rej && !numbered_to_me {
            return Rx::Refused;
        }
        self.remember(Seen {
            from,
            key,
            id,
            reply,
            at: now,
            last_ack: None,
            rej,
        });
        if let (true, Some(i)) = (numbered_to_me, id) {
            self.queue_ack(from, i, reply, rej, None, now);
        }
        let Some(slot) = slot else {
            return Rx::Refused;
        };
        let seq = self.next_seq();
        if let Some(e) = self.inbox.get_mut(slot) {
            e.put(InMsg {
                from,
                text: Text::new(text),
                id,
                group,
                unread: true,
                at: now,
                seq,
            });
        }
        Rx::New { slot }
    }

    fn remember(&mut self, s: Seen) {
        let i = self.seen.iter().position(Slot::is_free).or_else(|| {
            self.seen
                .iter()
                .enumerate()
                .filter_map(|(i, x)| x.get().map(|x| (i, x)))
                .max_by_key(|(_, x)| s.at.wrapping_sub(x.at))
                .map(|(i, _)| i)
        });
        if let Some(e) = i.and_then(|i| self.seen.get_mut(i)) {
            e.put(s);
        }
    }

    /// Queue an ack (or rej) unless one for the same message already
    /// waits; not before `spacing` after the last one sent.
    fn queue_ack(
        &mut self,
        to: Call,
        id: Id,
        reply: Reply,
        rej: bool,
        last: Option<u32>,
        now: u32,
    ) {
        if self
            .acks
            .iter()
            .filter_map(Slot::get)
            .any(|a| a.to == to && a.id == id && a.rej == rej)
        {
            return;
        }
        let not_before = match last {
            Some(t) if !due(now, t.wrapping_add(self.config().ack_spacing_ms)) => {
                t.wrapping_add(self.config().ack_spacing_ms)
            }
            _ => now,
        };
        let gen = self.next_gen();
        let seq = self.next_seq();
        // Full: the oldest waiting ack makes room (its sender retries).
        let slot = self.acks.iter().position(Slot::is_free).or_else(|| {
            self.acks
                .iter()
                .enumerate()
                .filter_map(|(i, a)| a.get().map(|a| (i, a)))
                .min_by_key(|(_, a)| a.seq)
                .map(|(i, _)| i)
        });
        if let Some(e) = slot.and_then(|i| self.acks.get_mut(i)) {
            e.put(AckSlot {
                to,
                id,
                reply,
                rej,
                not_before,
                gen,
                seq,
            });
        }
    }

    fn post(&mut self, from: Call, tag: &[u8], kind: PostKind, text: &[u8], now: u32) -> Rx {
        let Some(tag) = Call::new(tag) else {
            return Rx::Ignored;
        };
        let text = Text::new(text);
        let seq = self.next_seq();
        if let Some(i) = self
            .board
            .iter()
            .position(|p| p.get().is_some_and(|p| p.from == from && p.tag == tag))
        {
            if let Some(p) = self.board.get_mut(i).and_then(Slot::get_mut) {
                p.at = now;
                if p.text == text {
                    return Rx::PostRepeat;
                }
                p.text = text;
                p.unread = true;
                p.seq = seq;
            }
            return Rx::Post { slot: i };
        }
        let slot = self.board.iter().position(Slot::is_free).or_else(|| {
            // Oldest read first, else the oldest.
            let it = self
                .board
                .iter()
                .enumerate()
                .filter_map(|(i, p)| p.get().map(|p| (i, p)));
            it.clone()
                .filter(|(_, p)| !p.unread)
                .min_by_key(|(_, p)| p.seq)
                .or_else(|| it.min_by_key(|(_, p)| p.seq))
                .map(|(i, _)| i)
        });
        match slot.and_then(|i| self.board.get_mut(i).map(|e| (i, e))) {
            Some((i, e)) => {
                e.put(Post {
                    from,
                    tag,
                    kind,
                    text,
                    unread: true,
                    at: now,
                    seq,
                });
                Rx::Post { slot: i }
            }
            None => Rx::Ignored,
        }
    }

    // ---- sending ----------------------------------------------------------

    /// Housekeeping: give up on messages whose last wait ran out, forget
    /// old duplicates. `tick` does this too.
    pub fn expire(&mut self, now: u32) {
        let max = self.config().max_tries;
        for o in self.out.iter_mut().filter_map(Slot::get_mut) {
            if o.kind == OutKind::Message
                && o.state == OutState::Waiting
                && o.tries >= max
                && due(now, o.next_at)
            {
                o.state = OutState::GaveUp;
            }
        }
        let w = self.config().dedup_window_ms;
        for s in self.seen.iter_mut() {
            if s.get().is_some_and(|x| now.wrapping_sub(x.at) >= w) {
                s.clear();
            }
        }
    }

    /// The reply-ack field for a message to `to`: the latest numbered
    /// message `to` sent us in the reply-ack form, else just `{MM}`.
    fn reply_for(&self, to: Call, now: u32) -> Reply {
        if !self.config().reply_acks {
            return Reply::None;
        }
        self.seen
            .iter()
            .filter_map(Slot::get)
            .filter(|s| s.from == to && s.reply != Reply::None && !s.rej)
            .min_by_key(|s| now.wrapping_sub(s.at))
            .and_then(|s| s.id)
            .map_or(Reply::Capable, Reply::Ack)
    }

    /// The next info field due at `now`, if any: waiting acks first, then
    /// the outbox entry most overdue. The caller wraps it in a UI frame,
    /// asks the transmit guard, and reports with [`MsgBox::sent`] or
    /// [`MsgBox::refused`].
    pub fn tick(&mut self, now: u32) -> Option<Frame> {
        self.expire(now);
        let mut info = [0u8; INFO_MAX];
        let ack = self
            .acks
            .iter()
            .enumerate()
            .filter_map(|(i, a)| a.get().map(|a| (i, a)))
            .filter(|(_, a)| due(now, a.not_before))
            .min_by_key(|(_, a)| a.seq)
            .map(|(i, a)| (i, *a));
        if let Some((i, a)) = ack {
            let len = msg::build_ack(a.to.as_bytes(), &a.id, a.reply, a.rej, &mut info).ok()?;
            return Some(Frame {
                info,
                len,
                token: Token::new(i as u32, a.gen),
            });
        }
        let next = self
            .out
            .iter()
            .enumerate()
            .filter_map(|(i, o)| o.get().map(|o| (i, o)))
            .filter(|(_, o)| o.state.active() && due(now, o.next_at))
            .filter(|(_, o)| !(o.kind == OutKind::Message && o.tries >= self.config().max_tries))
            .max_by_key(|(_, o)| now.wrapping_sub(o.next_at))
            .map(|(i, o)| (i, *o));
        let (i, o) = next?;
        let len = match o.kind {
            OutKind::Message => {
                let reply = self.reply_for(o.to, now);
                msg::build_message(
                    o.to.as_bytes(),
                    o.text.as_bytes(),
                    Some(&o.id),
                    reply,
                    &mut info,
                )
            }
            OutKind::Bulletin { line, group, glen } => msg::build_bulletin(
                line,
                group.get(..usize::from(glen)).unwrap_or(&[]),
                o.text.as_bytes(),
                &mut info,
            ),
            OutKind::Announcement { letter } => {
                msg::build_announcement(letter, o.text.as_bytes(), &mut info)
            }
        }
        .ok()?;
        Some(Frame {
            info,
            len,
            token: Token::new(OUT_BASE + i as u32, o.gen),
        })
    }

    /// The frame for `token` went out at `now`. False for a stale token.
    pub fn sent(&mut self, token: Token, now: u32) -> bool {
        let code = token.code();
        if code < OUT_BASE {
            let Some(e) = self.acks.get_mut(code as usize) else {
                return false;
            };
            let Some(a) = e.get().copied().filter(|a| a.gen == token.gen()) else {
                return false;
            };
            e.clear();
            let key = fnv(a.id.as_bytes());
            if let Some(s) = self
                .find_seen(a.to, key, Some(a.id))
                .and_then(|i| self.seen.get_mut(i))
                .and_then(Slot::get_mut)
            {
                s.last_ack = Some(now);
            }
            return true;
        }
        let cfg = *self.config();
        let Some(o) = self
            .out
            .get_mut((code - OUT_BASE) as usize)
            .and_then(Slot::get_mut)
        else {
            return false;
        };
        if o.gen != token.gen() || !o.state.active() {
            return false;
        }
        o.tries = o.tries.saturating_add(1);
        o.state = OutState::Waiting;
        match o.kind {
            OutKind::Message => {
                o.next_at = now.wrapping_add(cfg.retry_after_ms(o.tries));
            }
            OutKind::Bulletin { .. } | OutKind::Announcement { .. } => {
                let (period, sends) = if matches!(o.kind, OutKind::Bulletin { .. }) {
                    (cfg.bulletin_period_ms, cfg.bulletin_sends)
                } else {
                    (cfg.announce_period_ms, cfg.announce_sends)
                };
                if o.tries >= sends {
                    o.state = OutState::Done;
                } else {
                    o.next_at = now.wrapping_add(period);
                }
            }
        }
        true
    }

    /// The transmit guard refused the frame for `token`: try again later,
    /// not counted as a try. False for a stale token.
    pub fn refused(&mut self, token: Token, now: u32) -> bool {
        let code = token.code();
        let later = now.wrapping_add(self.config().refused_retry_ms);
        if code < OUT_BASE {
            return match self.acks.get_mut(code as usize).and_then(Slot::get_mut) {
                Some(a) if a.gen == token.gen() => {
                    a.not_before = later;
                    true
                }
                _ => false,
            };
        }
        match self
            .out
            .get_mut((code - OUT_BASE) as usize)
            .and_then(Slot::get_mut)
        {
            Some(o) if o.gen == token.gen() && o.state.active() => {
                o.next_at = later;
                true
            }
            _ => false,
        }
    }
}

// ---- conversation threads ------------------------------------------------

/// The most correspondents a thread list can hold at once: every direct
/// inbox message and outbox message is with one correspondent, so no more
/// than `INBOX + OUTBOX` distinct callsigns can appear.
pub const THREADS_MAX: usize = INBOX + OUTBOX;

/// One line of a conversation thread (a direct message to or from one
/// station), as the screens and the web panel show it. Bulletins,
/// announcements and group messages (ALL/QST/CQ) are never in a thread.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct ThreadItem {
    /// Our message (true) or theirs (false).
    pub outgoing: bool,
    pub text: Text,
    /// The message number, if it had one.
    pub id: Option<Id>,
    /// The ordering key shared by the inbox and the outbox: items of a
    /// thread come back oldest first by this.
    pub seq: u32,
    /// The inbox slot (incoming) or outbox slot (outgoing) it lives in,
    /// for mark-read / cancel / delete.
    pub slot: usize,
    /// When it arrived (incoming only; 0 for outgoing, which keeps no
    /// arrival time).
    pub at: u32,
    /// Still unread (incoming only; always false for outgoing).
    pub unread: bool,
    /// Where it is (outgoing only; `None` for incoming).
    pub state: Option<OutState>,
    /// Sends so far (outgoing only; 0 for incoming).
    pub tries: u8,
}

/// A correspondent and the newest `seq` of any message with them.
#[derive(Clone, Copy)]
struct Corr {
    who: Call,
    newest: u32,
}

impl MsgBox {
    /// Gather the direct-message items of the thread with `who`, oldest
    /// first. Direct = an inbox message that is not a group broadcast, or
    /// an outbox entry of kind Message, whose other station is `who`.
    /// Returns the filled prefix of a fixed stack array (no allocation).
    fn thread_items(&self, who: &Call) -> ([ThreadItem; THREADS_MAX], usize) {
        let blank = ThreadItem {
            outgoing: false,
            text: Text::EMPTY,
            id: None,
            seq: 0,
            slot: 0,
            at: 0,
            unread: false,
            state: None,
            tries: 0,
        };
        let mut items = [blank; THREADS_MAX];
        let mut n = 0;
        for (slot, m) in self.inbox.iter().enumerate() {
            if let Some(m) = m.get() {
                if !m.group && m.from == *who {
                    if let Some(d) = items.get_mut(n) {
                        *d = ThreadItem {
                            outgoing: false,
                            text: m.text,
                            id: m.id,
                            seq: m.seq,
                            slot,
                            at: m.at,
                            unread: m.unread,
                            state: None,
                            tries: 0,
                        };
                        n += 1;
                    }
                }
            }
        }
        for (slot, o) in self.out.iter().enumerate() {
            if let Some(o) = o.get() {
                if o.kind == OutKind::Message && o.to == *who {
                    if let Some(d) = items.get_mut(n) {
                        *d = ThreadItem {
                            outgoing: true,
                            text: o.text,
                            id: Some(o.id),
                            seq: o.seq,
                            slot,
                            at: 0,
                            unread: false,
                            state: Some(o.state),
                            tries: o.tries,
                        };
                        n += 1;
                    }
                }
            }
        }
        if let Some(v) = items.get_mut(..n) {
            v.sort_unstable_by_key(|it| it.seq);
        }
        (items, n)
    }

    /// Every correspondent with at least one direct message, newest
    /// activity first (the most recent `seq`), filled prefix of a stack
    /// array.
    fn correspondents(&self) -> ([Corr; THREADS_MAX], usize) {
        let mut cs = [Corr {
            who: Call::EMPTY,
            newest: 0,
        }; THREADS_MAX];
        let mut n = 0;
        let note = |who: Call, seq: u32, cs: &mut [Corr], n: &mut usize| {
            for c in cs.iter_mut().take(*n) {
                if c.who == who {
                    if seq > c.newest {
                        c.newest = seq;
                    }
                    return;
                }
            }
            if let Some(d) = cs.get_mut(*n) {
                *d = Corr { who, newest: seq };
                *n += 1;
            }
        };
        for m in self.inbox.iter().filter_map(Slot::get) {
            if !m.group {
                note(m.from, m.seq, &mut cs, &mut n);
            }
        }
        for o in self.out.iter().filter_map(Slot::get) {
            if o.kind == OutKind::Message {
                note(o.to, o.seq, &mut cs, &mut n);
            }
        }
        if let Some(v) = cs.get_mut(..n) {
            v.sort_unstable_by_key(|c| core::cmp::Reverse(c.newest));
        }
        (cs, n)
    }

    /// How many correspondents have a direct-message thread.
    pub fn thread_count(&self) -> usize {
        self.correspondents().1
    }

    /// The `n`-th correspondent (0 = most recent activity), or `None`.
    pub fn thread_call(&self, n: usize) -> Option<Call> {
        let (cs, k) = self.correspondents();
        cs.get(..k)?.get(n).map(|c| c.who)
    }

    /// How many direct messages the thread with `who` holds.
    pub fn thread_len(&self, who: &Call) -> usize {
        self.thread_items(who).1
    }

    /// Unread incoming messages in the thread with `who`.
    pub fn thread_unread(&self, who: &Call) -> usize {
        let (items, n) = self.thread_items(who);
        items
            .get(..n)
            .unwrap_or(&[])
            .iter()
            .filter(|it| it.unread)
            .count()
    }

    /// The `i`-th message of the thread with `who`, oldest first.
    pub fn thread_item(&self, who: &Call, i: usize) -> Option<ThreadItem> {
        let (items, n) = self.thread_items(who);
        items.get(..n)?.get(i).copied()
    }

    /// Mark every unread incoming message of the thread with `who` read.
    /// Returns how many it changed.
    pub fn thread_mark_read(&mut self, who: &Call) -> usize {
        let mut k = 0;
        for m in self.inbox.iter_mut().filter_map(Slot::get_mut) {
            if !m.group && m.from == *who && m.unread {
                m.unread = false;
                k += 1;
            }
        }
        k
    }
}

impl Default for MsgBox {
    fn default() -> Self {
        Self::new()
    }
}
