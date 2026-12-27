//! A fixed-size jitter buffer for 20 ms GSM audio frames.
//!
//! Incoming audio arrives bunched and out of order over UDP; the player
//! wants one frame every 20 ms in order. This holds a few frames, releases
//! them in timestamp order once a target delay has passed, drops frames
//! that arrive too late and duplicates, and never allocates.
//!
//! Everything is in RTP timestamp units (the 8000 Hz media clock, [`PT_GSM`]
//! being 8000 Hz): one 20 ms frame advances the timestamp by 160. The play
//! clock passed to [`JitterBuffer::pop`] is in the same units, so the
//! firmware converts its millisecond clock to samples (`ms * 8`). Keeping
//! one unit avoids the sample/millisecond mix-ups that a dual-unit buffer
//! invites.
//!
//! [`PT_GSM`]: crate::rtp::PT_GSM

/// The largest payload a slot holds: EchoLink packs several 33-byte GSM
/// frames per datagram; 264 bytes is eight of them, more than observed.
pub const MAX_PAYLOAD: usize = 264;

/// How far the RTP timestamp advances per 20 ms GSM frame (8000 Hz).
pub const FRAME_TS: u32 = 160;

#[derive(Clone, Copy)]
struct Slot {
    timestamp: u32,
    len: usize,
    data: [u8; MAX_PAYLOAD],
    used: bool,
}

impl Slot {
    const fn empty() -> Self {
        Slot {
            timestamp: 0,
            len: 0,
            data: [0; MAX_PAYLOAD],
            used: false,
        }
    }
}

/// Why a [`JitterBuffer::push`] did not store a frame.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PushResult {
    /// Stored.
    Ok,
    /// Already played past this timestamp (arrived too late).
    Late,
    /// A frame with this timestamp is already held.
    Duplicate,
    /// The payload is larger than [`MAX_PAYLOAD`].
    TooBig,
    /// The buffer is full and this frame is not newer than the oldest held.
    Full,
}

/// What [`JitterBuffer::pop`] returns for the current play time.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PopResult {
    /// A frame is ready; `len` bytes were copied, carrying `timestamp`.
    Frame { timestamp: u32, len: usize },
    /// The next frame's play time has not arrived yet: play nothing.
    NotYet,
    /// The next expected frame never came: play silence (a gap) and advance.
    Gap,
    /// Nothing buffered and the clock has caught up: idle.
    Empty,
}

/// A jitter buffer of `N` slots. `target_delay` is in timestamp units (how
/// long a frame waits past its timestamp before it may play); for a 60 ms
/// cushion at 8000 Hz use 480.
pub struct JitterBuffer<const N: usize> {
    slots: [Slot; N],
    next_ts: Option<u32>,
    target_delay: u32,
    skew: Option<i64>,
}

impl<const N: usize> JitterBuffer<N> {
    /// A new buffer with the given target delay in timestamp units.
    pub fn new(target_delay_ts: u32) -> Self {
        JitterBuffer {
            slots: [Slot::empty(); N],
            next_ts: None,
            target_delay: target_delay_ts,
            skew: None,
        }
    }

    /// How many frames are held.
    pub fn len(&self) -> usize {
        self.slots.iter().filter(|s| s.used).count()
    }

    /// Whether no frames are held.
    pub fn is_empty(&self) -> bool {
        !self.slots.iter().any(|s| s.used)
    }

    /// Forget everything (a new call, or a reset between transmissions).
    pub fn reset(&mut self) {
        for s in self.slots.iter_mut() {
            s.used = false;
        }
        self.next_ts = None;
        self.skew = None;
    }

    /// Store a frame with its RTP timestamp. `now` is the current play clock
    /// in timestamp units, used once to learn the clock-to-timestamp offset.
    pub fn push(&mut self, timestamp: u32, payload: &[u8], now: u32) -> PushResult {
        if payload.len() > MAX_PAYLOAD {
            return PushResult::TooBig;
        }
        if self.skew.is_none() {
            self.skew = Some(timestamp as i64 - now as i64 - self.target_delay as i64);
        }
        if let Some(next) = self.next_ts {
            if ts_before(timestamp, next) {
                return PushResult::Late;
            }
        }
        if self
            .slots
            .iter()
            .any(|s| s.used && s.timestamp == timestamp)
        {
            return PushResult::Duplicate;
        }
        if let Some(slot) = self.slots.iter_mut().find(|s| !s.used) {
            store(slot, timestamp, payload);
            return PushResult::Ok;
        }
        // Full: evict the oldest if this frame is newer.
        let mut oldest_idx = 0usize;
        let mut oldest_ts = 0u32;
        let mut first = true;
        for (i, s) in self.slots.iter().enumerate() {
            if first || ts_before(s.timestamp, oldest_ts) {
                oldest_ts = s.timestamp;
                oldest_idx = i;
                first = false;
            }
        }
        if ts_before(oldest_ts, timestamp) {
            if let Some(slot) = self.slots.get_mut(oldest_idx) {
                store(slot, timestamp, payload);
                return PushResult::Ok;
            }
        }
        PushResult::Full
    }

    /// Hand back the frame to play at `now` (timestamp units), copying its
    /// bytes into `out`.
    pub fn pop(&mut self, now: u32, out: &mut [u8]) -> PopResult {
        let Some(skew) = self.skew else {
            return PopResult::Empty;
        };
        let due_ts = (now as i64 + skew) as u32;

        if self.next_ts.is_none() {
            let Some(oldest) = self.oldest_ts() else {
                return PopResult::Empty;
            };
            if ts_before(due_ts, oldest) {
                return PopResult::NotYet;
            }
            self.next_ts = Some(oldest);
        }
        let next = match self.next_ts {
            Some(t) => t,
            None => return PopResult::Empty,
        };
        if ts_before(due_ts, next) {
            return PopResult::NotYet;
        }
        if let Some(idx) = self
            .slots
            .iter()
            .position(|s| s.used && s.timestamp == next)
        {
            let (ts, n) = match self.slots.get_mut(idx) {
                Some(s) => {
                    let n = s.len.min(out.len());
                    if let (Some(dst), Some(src)) = (out.get_mut(..n), s.data.get(..n)) {
                        dst.copy_from_slice(src);
                    }
                    s.used = false;
                    (s.timestamp, n)
                }
                None => return PopResult::Empty,
            };
            self.next_ts = Some(next.wrapping_add(FRAME_TS));
            return PopResult::Frame {
                timestamp: ts,
                len: n,
            };
        }
        if self.is_empty() {
            PopResult::Empty
        } else {
            self.next_ts = Some(next.wrapping_add(FRAME_TS));
            PopResult::Gap
        }
    }

    fn oldest_ts(&self) -> Option<u32> {
        let mut oldest: Option<u32> = None;
        for s in self.slots.iter().filter(|s| s.used) {
            oldest = Some(match oldest {
                Some(o) if ts_before(o, s.timestamp) => o,
                _ => s.timestamp,
            });
        }
        oldest
    }
}

fn store(slot: &mut Slot, timestamp: u32, payload: &[u8]) {
    slot.timestamp = timestamp;
    slot.len = payload.len();
    if let (Some(dst), Some(src)) = (slot.data.get_mut(..payload.len()), payload.get(..)) {
        dst.copy_from_slice(src);
    }
    slot.used = true;
}

/// Is timestamp `a` before `b`, treating them as 32-bit values that wrap?
fn ts_before(a: u32, b: u32) -> bool {
    (a.wrapping_sub(b) as i32) < 0
}
